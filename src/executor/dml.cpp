#include "executor/dml.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catalog/schema.h"
#include "common/rid.h"
#include "common/tri.h"
#include "executor/build.h"
#include "executor/eval.h"
#include "executor/operator.h"
#include "lusql/error.h"
#include "lusql/type.h"
#include "lusql/value.h"
#include "planner/slot_layout.h"

namespace lusql::executor {

namespace {

// RAII oko RowSource::close(): scan se zatvara i kad COLLECT baci.
struct CloseGuard {
    RowSource& source;
    explicit CloseGuard(RowSource& s) noexcept : source(s) {}
    CloseGuard(const CloseGuard&) = delete;
    CloseGuard& operator=(const CloseGuard&) = delete;
    ~CloseGuard() {
        try {
            source.close();
        } catch (...) { // close() u destruktoru ne smije propustiti iznimku
        }
    }
};

void requirePlanMatches(const TableSchema& t, const planner::ScanPlan& access) {
    if (access.table != t.id || access.slot != 0) {
        throw errors::internal("executor: DML plan does not match statement");
    }
}

// NULL prolazi nepromijenjen; INTEGER u DOUBLE stupac postaje double (iznad 2^53 gubi
// preciznost, kao svaka konverzija int64 -> double). Ostale razlike tipova binder je odbio.
Value coerceToColumn(Value v, const ColumnDef& c) {
    if (isNull(v)) {
        return v;
    }
    if (c.type == Type::Double) {
        if (const auto* i = std::get_if<std::int64_t>(&v)) {
            return makeDouble(static_cast<double>(*i));
        }
    }
    const std::optional<Type> t = typeOf(v);
    if (!t || *t != c.type) {
        throw errors::internal("executor: cannot store " +
                               std::string(t ? typeName(*t) : std::string_view("NULL")) + " in " +
                               std::string(typeName(c.type)) + " column " + c.name);
    }
    return v;
}

// Faza COLLECT za UPDATE i DELETE: samo čita. Vraća (RID, red dopunjen do pune širine) za svaki
// red za koji je rezidualni filter TRUE. Konjunkte iz access.consumed već jamči indeks.
// Scan je zatvoren prije povratka, pa pozivatelj smije mijenjati tablicu.
std::vector<ScanItem> collectMatching(const planner::ScanPlan& access, std::size_t schemaWidth,
                                      StorageEngine& storage) {
    std::vector<ScanItem> out;
    std::unique_ptr<RowSource> src = buildSource(access, storage, nullptr);
    {
        CloseGuard guard(*src);
        src->open();
        std::optional<RID> prev;
        while (std::optional<ScanItem> item = src->nextItem()) {
            if (item->second.size() != schemaWidth) {
                throw errors::internal("executor: row has " + std::to_string(item->second.size()) +
                                       " values, statement expects " + std::to_string(schemaWidth) +
                                       " (stale schema)");
            }
            // SeqScan i IndexScan jamče uzlazne RID-ove; time se nijedan red ne obradi dvaput.
            if (prev && item->first <= *prev) {
                throw errors::internal("executor: scan returned non-ascending RID");
            }
            prev = item->first;
            if (!isTrue(evalConjunction(access.filter, item->second, access.layout))) {
                continue;
            }
            out.push_back(std::move(*item));
        }
        // Ugovor RowIterator: tablica se ne mijenja dok iterator živi. close() eksplicitno,
        // prije prve izmjene; guard je tada no-op (close je idempotentan).
        src->close();
    }
    return out;
}

} // namespace

std::size_t runInsert(const bound::BoundInsert& s, StorageEngine& storage) {
    const std::vector<ColumnDef>& cols = s.table.columns;

    // BUILD: svi retci prije prvog upisa. Prazan layout: referenca na stupac daje internal
    // (binder ih u VALUES ionako ne dopušta).
    const Row noRow;
    const planner::SlotLayout noLayout;
    std::vector<Row> rows;
    rows.reserve(s.rows.size());
    for (const std::vector<bound::BoundExprPtr>& exprs : s.rows) {
        if (exprs.size() != cols.size()) {
            throw errors::internal("executor: INSERT row has " + std::to_string(exprs.size()) +
                                   " values, table " + s.table.name + " has " +
                                   std::to_string(cols.size()) + " columns");
        }
        Row row;
        row.reserve(cols.size());
        for (std::size_t j = 0; j < cols.size(); ++j) {
            if (!exprs[j]) {
                throw errors::internal("executor: null INSERT expression");
            }
            row.push_back(coerceToColumn(evalValue(*exprs[j], noRow, noLayout), cols[j]));
        }
        rows.push_back(std::move(row));
    }

    // APPLY. reserve unaprijed: push_back nakon uspješnog inserta ne smije baciti, inače bi
    // upisani red ostao izvan popisa za kompenzaciju.
    std::vector<RID> inserted;
    inserted.reserve(rows.size());
    try {
        for (const Row& row : rows) {
            inserted.push_back(storage.insert(s.table.id, row));
        }
    } catch (...) {
        // Kompenzacija: obrnutim redoslijedom ukloni već upisane retke. Ostaju tombstonei
        // (RID-ovi su potrošeni, ali nevidljivi). Iznimka iz kompenzacije se guta: izvorna
        // iznimka je važnija, a stanje je tada djelomično (zatvara statement journal, faza 11).
        try {
            for (auto it = inserted.rbegin(); it != inserted.rend(); ++it) {
                storage.remove(s.table.id, *it);
            }
        } catch (...) {
        }
        throw;
    }
    return rows.size();
}

std::size_t runUpdate(const bound::BoundUpdate& s, const planner::ScanPlan& access,
                      StorageEngine& storage) {
    requirePlanMatches(s.table, access);
    const std::vector<ColumnDef>& cols = s.table.columns;

    struct Pending {
        RID rid;
        Row oldRow;
        Row newRow;
    };

    // COLLECT: novi red gradi se iz dopunjenog (punog) reda, nikad iz spremljenog kratkog.
    // Sve desne strane SET računaju se nad STARIM redom.
    std::vector<Pending> pending;
    for (ScanItem& item : collectMatching(access, cols.size(), storage)) {
        Row newRow = item.second;
        for (const bound::BoundAssignment& a : s.assignments) {
            if (a.column >= cols.size() || !a.value) {
                throw errors::internal("executor: invalid SET assignment");
            }
            newRow[a.column] =
                coerceToColumn(evalValue(*a.value, item.second, access.layout), cols[a.column]);
        }
        pending.push_back(Pending{item.first, std::move(item.second), std::move(newRow)});
    }

    // APPLY. Broji se svaki red za koji je WHERE TRUE, i kad se vrijednost ne mijenja.
    std::size_t applied = 0;
    try {
        for (const Pending& p : pending) {
            storage.update(s.table.id, p.rid, p.newRow);
            ++applied;
        }
    } catch (...) {
        // Kompenzacija: vrati stare retke obrnutim redoslijedom. Iznimka iz kompenzacije se
        // guta (izvorna je važnija); stanje je tada djelomično do statement journala (faza 11).
        try {
            while (applied > 0) {
                --applied;
                storage.update(s.table.id, pending[applied].rid, pending[applied].oldRow);
            }
        } catch (...) {
        }
        throw;
    }
    return pending.size();
}

std::size_t runDelete(const bound::BoundDelete& s, const planner::ScanPlan& access,
                      StorageEngine& storage) {
    requirePlanMatches(s.table, access);

    std::vector<ScanItem> matching = collectMatching(access, s.table.columns.size(), storage);

    // APPLY. OGRANIČENJE (odluka korisnika, faza 9): DELETE se NE kompenzira. remove postavlja
    // tombstone, a StorageEngine nema operaciju koja bi obrisani RID vratio u život (restore je
    // odbijen), dok bi ponovni insert dao novi RID i prekršio stabilnost RID-a. Kvar na k-tom
    // od n poziva remove (u fazi 9 moguć samo internal ili bad_alloc) ostavlja prvih k redaka
    // obrisanima. Zatvara ga statement journal u fazi 11.
    for (const ScanItem& item : matching) {
        storage.remove(s.table.id, item.first);
    }
    return matching.size();
}

} // namespace lusql::executor
