// Integracija indeksa u InMemoryStorage (koraci 5.6 i 5.7).
#include "storage/in_memory_storage.h"

#include "index/index.h"
#include "lusql/error.h"

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace lusql {
namespace {

using Rids = std::vector<RID>;

constexpr TableId kT = 1;

std::string errText(const std::function<void()>& f) {
    try {
        f();
    } catch (const InternalError& e) {
        return e.what();
    }
    return "<no exception>";
}

class StorageIndexTest : public ::testing::Test {
  protected:
    InMemoryStorage s;
    void mk(std::vector<Type> t = {Type::Integer, Type::Text}) { s.createTable(kT, std::move(t)); }
    RID ins(Value a, Value b = kNull) { return s.insert(kT, Row{std::move(a), std::move(b)}); }
    Rids look(const std::string& n, const Value& k) { return s.index(kT, n).lookup(k); }
    std::size_t cnt(const std::string& n) { return s.index(kT, n).entryCount(); }
};

TEST_F(StorageIndexTest, CreateOnEmptyThenInsertVisible) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_EQ(cnt("ix"), 0u);
    const RID r = ins(makeInt(5));
    EXPECT_EQ(look("ix", makeInt(5)), Rids{r});
}

TEST_F(StorageIndexTest, CreateOnPopulatedSkipsTombstones) {
    mk();
    const RID a = ins(makeInt(1));
    const RID b = ins(makeInt(1));
    const RID c = ins(makeInt(2));
    ins(kNull);
    s.remove(kT, b);
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{a});
    EXPECT_EQ(look("ix", makeInt(2)), Rids{c});
    EXPECT_EQ(cnt("ix"), 2u);
}

TEST_F(StorageIndexTest, CreateOnAddedColumnShortRowsNotIndexed) {
    mk({Type::Integer});
    const RID r0 = s.insert(kT, Row{makeInt(1)});
    s.addColumn(kT, Type::Integer);
    const RID r1 = s.insert(kT, Row{makeInt(2), makeInt(7)});
    s.createIndex(kT, "ix", 1, IndexKind::Hash);
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(7)), Rids{r1});
    s.update(kT, r0, Row{makeInt(1), makeInt(7)});
    EXPECT_EQ(cnt("ix"), 2u);
    EXPECT_EQ(look("ix", makeInt(7)), (Rids{r0, r1}));
}

TEST_F(StorageIndexTest, UpdateKeyChangeKeepsRid) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    const RID r = ins(makeInt(1));
    s.update(kT, r, Row{makeInt(2), kNull});
    for (const char* n : {"h", "b"}) {
        EXPECT_TRUE(look(n, makeInt(1)).empty()) << n;
        EXPECT_EQ(look(n, makeInt(2)), Rids{r}) << n;
        EXPECT_EQ(cnt(n), 1u) << n;
    }
    EXPECT_EQ(s.get(kT, r)[0], makeInt(2));
}

TEST_F(StorageIndexTest, UpdateSameKeyEntryCountUnchanged) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    const RID r = ins(makeInt(1), makeText("a"));
    s.update(kT, r, Row{makeInt(1), makeText("b")});
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
}

TEST_F(StorageIndexTest, UpdateNegativeZeroIsSameKey) {
    mk({Type::Double});
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    const RID r = s.insert(kT, Row{makeDouble(0.0)});
    s.update(kT, r, Row{makeDouble(-0.0)});
    for (const char* n : {"h", "b"}) {
        EXPECT_EQ(cnt(n), 1u) << n;
        EXPECT_EQ(look(n, makeDouble(0.0)), Rids{r}) << n;
        EXPECT_EQ(look(n, makeDouble(-0.0)), Rids{r}) << n;
    }
}

TEST_F(StorageIndexTest, UpdateToNullAndFromNull) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    const RID r = ins(makeInt(3));
    s.update(kT, r, Row{kNull, kNull});
    EXPECT_EQ(cnt("ix"), 0u);
    EXPECT_TRUE(look("ix", makeInt(3)).empty());
    s.update(kT, r, Row{makeInt(4), kNull});
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(4)), Rids{r});
}

TEST_F(StorageIndexTest, UpdateToNaNRemovesFromIndex) {
    mk({Type::Double});
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    const RID r = s.insert(kT, Row{makeDouble(1.0)});
    s.update(kT, r, Row{makeDouble(std::numeric_limits<double>::quiet_NaN())});
    EXPECT_EQ(cnt("ix"), 0u);
    s.update(kT, r, Row{makeDouble(2.0)});
    EXPECT_EQ(look("ix", makeDouble(2.0)), Rids{r});
}

TEST_F(StorageIndexTest, RemoveRemovesFromAllIndexes) {
    mk();
    s.createIndex(kT, "i0h", 0, IndexKind::Hash);
    s.createIndex(kT, "i0b", 0, IndexKind::BTree);
    s.createIndex(kT, "i1", 1, IndexKind::Hash);
    const RID a = ins(makeInt(1), makeText("x"));
    const RID b = ins(makeInt(1), makeText("x"));
    s.remove(kT, a);
    EXPECT_EQ(look("i0h", makeInt(1)), Rids{b});
    EXPECT_EQ(look("i0b", makeInt(1)), Rids{b});
    EXPECT_EQ(look("i1", makeText("x")), Rids{b});
    s.remove(kT, b);
    EXPECT_EQ(cnt("i0h"), 0u);
    EXPECT_EQ(cnt("i0b"), 0u);
    EXPECT_EQ(cnt("i1"), 0u);
}

TEST_F(StorageIndexTest, FailedOperationsDoNotMoveIndexes) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 1, IndexKind::BTree);
    const RID r = ins(makeInt(1), makeText("a"));
    const RID dead = ins(makeInt(2), makeText("b"));
    s.remove(kT, dead);
    auto check = [&] {
        EXPECT_EQ(cnt("h"), 1u);
        EXPECT_EQ(cnt("b"), 1u);
        EXPECT_EQ(look("h", makeInt(1)), Rids{r});
        EXPECT_TRUE(look("h", makeInt(2)).empty());
        EXPECT_EQ(look("b", makeText("a")), Rids{r});
        EXPECT_EQ(s.get(kT, r), (Row{makeInt(1), makeText("a")}));
    };
    EXPECT_THROW(s.insert(kT, Row{makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.insert(kT, Row{makeInt(9), makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.insert(kT, Row{makeText("q"), makeText("z")}), InternalError);
    check();
    EXPECT_THROW(s.update(kT, r, Row{makeInt(9)}), InternalError);
    check();
    // Prvi stupac ispravan (promijenio bi indeks h), drugi kriv tip.
    EXPECT_THROW(s.update(kT, r, Row{makeInt(9), makeInt(9)}), InternalError);
    check();
    EXPECT_THROW(s.update(kT, dead, Row{makeInt(5), makeText("c")}), InternalError);
    check();
    EXPECT_THROW(s.remove(kT, dead), InternalError);
    check();
    EXPECT_THROW(s.remove(kT, RID{0, 999}), InternalError);
    check();
    // Neuspjeli insert ne smije potrošiti RID-ove ni ostaviti trag u scanu.
    auto it = s.scan(kT);
    int n = 0;
    while (it->next())
        ++n;
    EXPECT_EQ(n, 1);
}

TEST_F(StorageIndexTest, ErrorMessages) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_EQ(errText([&] { s.createIndex(kT, "ix", 1, IndexKind::BTree); }),
              "internal error: storage: index ix already exists in table 1");
    EXPECT_EQ(errText([&] { s.createIndex(kT, "n", 2, IndexKind::Hash); }),
              "internal error: storage: column 2 out of range in table 1");
    EXPECT_EQ(errText([&] { s.dropIndex(kT, "nope"); }),
              "internal error: storage: unknown index nope in table 1");
    EXPECT_EQ(errText([&] { (void)s.index(kT, "nope"); }),
              "internal error: storage: unknown index nope in table 1");
    EXPECT_EQ(errText([&] { s.createIndex(9, "ix", 0, IndexKind::Hash); }),
              "internal error: storage: unknown table id 9");
    EXPECT_EQ(errText([&] { s.dropIndex(9, "ix"); }),
              "internal error: storage: unknown table id 9");
    EXPECT_EQ(errText([&] { (void)s.index(9, "ix"); }),
              "internal error: storage: unknown table id 9");
    // Neuspjeli createIndex ne ostavlja trag.
    EXPECT_EQ(errText([&] { s.createIndex(kT, "n", 2, IndexKind::Hash); }),
              "internal error: storage: column 2 out of range in table 1");
    EXPECT_THROW((void)s.index(kT, "n"), InternalError);
}

TEST_F(StorageIndexTest, DuplicateNameFailureLeavesOriginalIntact) {
    mk();
    const RID r = ins(makeInt(1));
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    EXPECT_THROW(s.createIndex(kT, "ix", 0, IndexKind::BTree), InternalError);
    EXPECT_FALSE(s.index(kT, "ix").supportsRange());
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
}

TEST_F(StorageIndexTest, NamesAreCaseSensitiveByteWise) {
    mk();
    const RID r = ins(makeInt(1));
    s.createIndex(kT, "Ix", 0, IndexKind::Hash);
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    EXPECT_FALSE(s.index(kT, "Ix").supportsRange());
    EXPECT_TRUE(s.index(kT, "ix").supportsRange());
    s.dropIndex(kT, "Ix");
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
    EXPECT_THROW((void)s.index(kT, "Ix"), InternalError);
}

TEST_F(StorageIndexTest, DropThenRecreateSameName) {
    mk();
    const RID r = ins(makeInt(1), makeText("a"));
    s.createIndex(kT, "a", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 1, IndexKind::Hash);
    s.createIndex(kT, "c", 0, IndexKind::BTree);
    s.dropIndex(kT, "b");
    s.createIndex(kT, "b", 1, IndexKind::BTree);
    EXPECT_TRUE(s.index(kT, "b").supportsRange());
    EXPECT_EQ(look("b", makeText("a")), Rids{r});
    // Preostali indeksi i dalje rade i primaju izmjene.
    const RID r2 = ins(makeInt(1), makeText("a"));
    EXPECT_EQ(look("a", makeInt(1)), (Rids{r, r2}));
    EXPECT_EQ(look("c", makeInt(1)), (Rids{r, r2}));
    EXPECT_EQ(look("b", makeText("a")), (Rids{r, r2}));
    s.dropIndex(kT, "a");
    EXPECT_THROW(s.dropIndex(kT, "a"), InternalError);
    s.remove(kT, r);
    EXPECT_EQ(look("c", makeInt(1)), Rids{r2});
}

TEST_F(StorageIndexTest, DropTableThenRecreateForgetsIndexes) {
    mk();
    s.createIndex(kT, "ix", 0, IndexKind::Hash);
    s.dropTable(kT);
    mk();
    EXPECT_EQ(errText([&] { (void)s.index(kT, "ix"); }),
              "internal error: storage: unknown index ix in table 1");
    s.createIndex(kT, "ix", 0, IndexKind::Hash); // ime je opet slobodno
}

TEST_F(StorageIndexTest, AddColumnDoesNotTouchIndexes) {
    mk();
    const RID r = ins(makeInt(1), makeText("a"));
    s.createIndex(kT, "ix", 0, IndexKind::BTree);
    s.addColumn(kT, Type::Boolean);
    EXPECT_EQ(cnt("ix"), 1u);
    EXPECT_EQ(look("ix", makeInt(1)), Rids{r});
    const RID r2 = s.insert(kT, Row{makeInt(1), kNull, makeBool(true)});
    EXPECT_EQ(look("ix", makeInt(1)), (Rids{r, r2}));
}

TEST_F(StorageIndexTest, SupportsRangeByKind) {
    mk();
    s.createIndex(kT, "h", 0, IndexKind::Hash);
    s.createIndex(kT, "b", 0, IndexKind::BTree);
    EXPECT_FALSE(s.index(kT, "h").supportsRange());
    EXPECT_TRUE(s.index(kT, "b").supportsRange());
    EXPECT_EQ(s.index(kT, "h").keyType(), Type::Integer);
}

TEST_F(StorageIndexTest, KeyTypeFollowsColumnType) {
    mk();
    s.createIndex(kT, "t", 1, IndexKind::Hash);
    EXPECT_EQ(s.index(kT, "t").keyType(), Type::Text);
}

} // namespace
} // namespace lusql
