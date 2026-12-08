#pragma once

// Pomagala za testove executora: tablica u Catalogu i u InMemoryStorageu s istim TableId.
// Executor se testira bez parsera; izrazi se grade izravno kao bound čvorovi.

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "analyzer/bound.h"
#include "catalog/catalog.h"
#include "executor/eval.h"
#include "executor/operator.h"
#include "lusql/error.h"
#include "lusql/value.h"
#include "planner/slot_layout.h"
#include "storage/in_memory_storage.h"

namespace lusql::testutil {

// --- Izgradnja bound izraza -------------------------------------------------

inline bound::BoundExprPtr lit(Value v) {
    return std::make_unique<bound::BoundLiteral>(std::move(v));
}
inline bound::BoundExprPtr litInt(std::int64_t v) {
    return lit(makeInt(v));
}
inline bound::BoundExprPtr litNull() {
    return lit(Value{kNull});
}
inline bound::BoundExprPtr litBool(bool b) {
    return lit(makeBool(b));
}
inline bound::BoundExprPtr col(std::size_t slot, std::size_t idx, Type t = Type::Integer) {
    return std::make_unique<bound::BoundColumnRef>(bound::BoundColumn{slot, idx, t});
}
inline bound::BoundExprPtr cmp(CmpOp op, bound::BoundExprPtr l, bound::BoundExprPtr r) {
    return std::make_unique<bound::BoundCompare>(op, std::move(l), std::move(r));
}
inline bound::BoundExprPtr andE(bound::BoundExprPtr l, bound::BoundExprPtr r) {
    return std::make_unique<bound::BoundAnd>(std::move(l), std::move(r));
}
inline bound::BoundExprPtr orE(bound::BoundExprPtr l, bound::BoundExprPtr r) {
    return std::make_unique<bound::BoundOr>(std::move(l), std::move(r));
}
inline bound::BoundExprPtr notE(bound::BoundExprPtr o) {
    return std::make_unique<bound::BoundNot>(std::move(o));
}
inline bound::BoundExprPtr isNullE(bound::BoundExprPtr o, bool negated = false) {
    return std::make_unique<bound::BoundIsNull>(std::move(o), negated);
}
inline bound::BoundExprPtr betweenE(bound::BoundExprPtr o, bound::BoundExprPtr lo,
                                    bound::BoundExprPtr hi, bool negated = false) {
    return std::make_unique<bound::BoundBetween>(std::move(o), std::move(lo), std::move(hi),
                                                 negated);
}

// Predikat konstante s zadanom istinitosnom vrijednošću (True / False / Unknown).
inline bound::BoundExprPtr triConst(Tri t) {
    switch (t) {
    case Tri::True:
        return litBool(true);
    case Tri::False:
        return litBool(false);
    case Tri::Unknown:
        return litNull();
    }
    return litNull();
}

// --- Tablica u catalogu i storageu ------------------------------------------

struct ExecFixture {
    Catalog catalog;
    InMemoryStorage storage;
    TableId users = kInvalidTableId;

    // users(id INTEGER, name TEXT, age INTEGER); isti TableId u catalogu i storageu.
    ExecFixture() {
        users = catalog.createTable(
            "users", {{"id", Type::Integer}, {"name", Type::Text}, {"age", Type::Integer}});
        storage.createTable(users, {Type::Integer, Type::Text, Type::Integer});
    }

    RID addUser(std::int64_t id, std::string name, std::optional<std::int64_t> age) {
        return storage.insert(
            users, {makeInt(id), makeText(std::move(name)), age ? makeInt(*age) : Value{kNull}});
    }

    // Proširuje shemu u catalogu i storageu (stari retci ostaju kratki).
    void addColumn(const std::string& name, Type t) {
        catalog.addColumn("users", {name, t});
        storage.addColumn(users, t);
    }
};

inline std::vector<Row> drain(executor::Operator& op) {
    std::vector<Row> out;
    op.open();
    while (std::optional<Row> r = op.next()) {
        out.push_back(std::move(*r));
    }
    op.close();
    return out;
}

inline planner::SlotLayout layout1() {
    return planner::SlotLayout::single(1, 0);
}

// Iscrpi list s RID-ovima (open/nextItem.../close).
inline std::vector<ScanItem> drainItems(executor::RowSource& op) {
    std::vector<ScanItem> out;
    op.open();
    while (std::optional<ScanItem> it = op.nextItem()) {
        out.push_back(std::move(*it));
    }
    op.close();
    return out;
}

// Referentni scan: sve žive retke tablice za koje je predikat True (SeqScan + Filter semantika,
// ali s RID-ovima). Predikat adresira slot 0 s pomakom 0.
inline std::vector<ScanItem> scanWhere(StorageEngine& s, TableId t, const bound::BoundExpr& pred) {
    std::vector<ScanItem> out;
    const planner::SlotLayout l = layout1();
    std::unique_ptr<RowIterator> it = s.scan(t);
    while (std::optional<ScanItem> item = it->next()) {
        if (isTrue(executor::evalPredicate(pred, item->second, l))) {
            out.push_back(std::move(*item));
        }
    }
    return out;
}

} // namespace lusql::testutil
