#include "engine/ddl.h"

#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "catalog/schema.h"
#include "lusql/error.h"
#include "lusql/type.h"

namespace lusql::engine {

// Commit DDL-a je `catalog = std::move(next)`: mora biti noexcept, inače bi se nakon izmjene
// storagea Catalog mogao ne ažurirati. Kopija mora postojati jer se mijenja kopija.
static_assert(std::is_copy_constructible_v<Catalog> && std::is_nothrow_move_assignable_v<Catalog>,
              "DDL atomicity relies on a copyable Catalog with noexcept move assignment");

// Zašto u fazi 9 nema kompenzacije: korak u Catalogu radi se na kopiji i PRIJE storagea, a iza
// storagea dolazi samo noexcept commit. ZADATAK ZA FAZU 11: kad se iza storagea pojavi pogrešiv
// zapis cataloga (tmp -> fsync -> rename), treba kompenzacija: CREATE INDEX -> storage.dropIndex,
// CREATE TABLE -> storage.dropTable; ADD COLUMN i DROP TABLE nisu kompenzabilni i trebaju journal.

namespace {

// Trenutna shema tablice u kopiji; mora biti ista tablica (id) kao u bound naredbi.
const TableSchema& requireSameTable(const Catalog& next, const std::string& name, TableId id) {
    const TableSchema* cur = next.findTable(name);
    if (cur == nullptr || cur->id != id) {
        throw errors::internal("engine: table " + name + " changed between bind and execute");
    }
    return *cur;
}

const TableSchema& requireSameTable(const Catalog& next, const TableSchema& snapshot) {
    return requireSameTable(next, snapshot.name, snapshot.id);
}

void createTable(const bound::BoundCreateTable& s, Catalog& catalog, StorageEngine& storage) {
    Catalog next = catalog;
    // nextTableId_ raste samo u kopiji; pri grešci storagea id nije potrošen.
    const TableId id = next.createTable(s.name, s.columns);
    std::vector<Type> types;
    types.reserve(s.columns.size());
    for (const ColumnDef& c : s.columns) {
        types.push_back(c.type);
    }
    storage.createTable(id, std::move(types));
    catalog = std::move(next);
}

void dropTable(const bound::BoundDropTable& s, Catalog& catalog, StorageEngine& storage) {
    if (!s.exists) {
        return; // IF EXISTS nad nepostojećom tablicom: no-op
    }
    Catalog next = catalog;
    // Zastarjeli DROP (DROP + CREATE iste tablice između bind i execute) ne smije obrisati
    // novu tablicu: id mora biti onaj iz trenutka vezanja (BoundDropTable::id, faza 10).
    const TableId id = requireSameTable(next, s.name, s.id).id;
    next.dropTable(s.name);
    storage.dropTable(id); // posljednji pogrešiv korak, jer je nepovratan
    catalog = std::move(next);
}

void addColumn(const bound::BoundAlterAddColumn& s, Catalog& catalog, StorageEngine& storage) {
    Catalog next = catalog;
    const TableId id = requireSameTable(next, s.table).id;
    next.addColumn(s.table.name, s.column);
    storage.addColumn(id, s.column.type);
    catalog = std::move(next);
}

void createIndex(const bound::BoundCreateIndex& s, Catalog& catalog, StorageEngine& storage) {
    if (s.column >= s.table.columns.size()) {
        throw errors::internal("engine: CREATE INDEX column position out of range");
    }
    Catalog next = catalog;
    const TableId id = requireSameTable(next, s.table).id;
    const std::string& column = s.table.columns[s.column].name;
    // Catalog provjerava globalnu jedinstvenost imena indeksa (storage samo unutar tablice).
    IndexDef def = next.createIndex(s.index, s.table.name, column, s.indexKind);
    if (next.columnIndex(s.table.name, column) != std::optional<std::size_t>(s.column)) {
        throw errors::internal("engine: column " + column + " changed position since bind");
    }
    // Ime točno kako je u Catalogu: storage uspoređuje bajtove.
    storage.createIndex(id, std::move(def.name), s.column, s.indexKind);
    catalog = std::move(next);
}

} // namespace

bool isDdl(bound::BoundStmtKind k) noexcept {
    switch (k) {
    case bound::BoundStmtKind::CreateTable:
    case bound::BoundStmtKind::DropTable:
    case bound::BoundStmtKind::AlterAddColumn:
    case bound::BoundStmtKind::CreateIndex:
        return true;
    case bound::BoundStmtKind::Insert:
    case bound::BoundStmtKind::Update:
    case bound::BoundStmtKind::Delete:
    case bound::BoundStmtKind::Select:
        return false;
    }
    return false; // nedostižno za valjane enum vrijednosti
}

void executeDdl(const bound::BoundStatement& s, Catalog& catalog, StorageEngine& storage) {
    switch (s.kind()) {
    case bound::BoundStmtKind::CreateTable:
        createTable(s.as<bound::BoundCreateTable>(), catalog, storage);
        return;
    case bound::BoundStmtKind::DropTable:
        dropTable(s.as<bound::BoundDropTable>(), catalog, storage);
        return;
    case bound::BoundStmtKind::AlterAddColumn:
        addColumn(s.as<bound::BoundAlterAddColumn>(), catalog, storage);
        return;
    case bound::BoundStmtKind::CreateIndex:
        createIndex(s.as<bound::BoundCreateIndex>(), catalog, storage);
        return;
    case bound::BoundStmtKind::Insert:
    case bound::BoundStmtKind::Update:
    case bound::BoundStmtKind::Delete:
    case bound::BoundStmtKind::Select:
        break;
    }
    throw errors::internal("engine: executeDdl called with a non-DDL statement");
}

} // namespace lusql::engine
