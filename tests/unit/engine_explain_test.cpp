// Engine::explain: prvi end-to-end dokaz ispisa plana iz §14 (tekst nastaje iz stvarnog Catalog
// indeksa kroz parser, binder i planer), te dokaz da explain ništa ne čita niti piše.

#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

#include "engine_test_util.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

using Rows = std::vector<std::string>;

class EngineExplain : public ::testing::Test {
  protected:
    Engine e = makeFixtureEngine();
};

TEST_F(EngineExplain, IndexScanExactlyAsInSection14) {
    EXPECT_EQ(textOf(e.explain("SELECT * FROM users WHERE id = 1000")),
              "IndexScan(users, idx_users_id, id = 1000)\n");
}

TEST_F(EngineExplain, SeqScanWithFilterExactlyAsInSection14) {
    EXPECT_EQ(textOf(e.explain("SELECT * FROM users WHERE name = 'Ada'")),
              "SeqScan(users) + Filter\n");
}

TEST_F(EngineExplain, TextEndsWithNewlineAndAcceptsTrailingSemicolon) {
    const std::string s = textOf(e.explain("SELECT * FROM users WHERE id = 1000;"));
    EXPECT_EQ(s, "IndexScan(users, idx_users_id, id = 1000)\n");
    ASSERT_FALSE(s.empty());
    EXPECT_EQ(s.back(), '\n');
}

TEST_F(EngineExplain, BtreeRangeUsesIndex) {
    const std::string s = textOf(e.explain("SELECT * FROM users WHERE age >= 30"));
    EXPECT_EQ(s.rfind("IndexScan(users, idx_users_age", 0), 0u) << s;
    EXPECT_EQ(s.back(), '\n');
}

TEST_F(EngineExplain, ProjectOverScan) {
    EXPECT_EQ(textOf(e.explain("SELECT name FROM users WHERE name = 'Ada'")),
              "Project([name])\n└─ SeqScan(users) + Filter\n");
}

TEST_F(EngineExplain, TwoTableJoinTree) {
    EXPECT_EQ(textOf(e.explain("SELECT * FROM users u JOIN cities c ON u.city_id = c.id")),
              "NestedLoopJoin(on: u.city_id = c.id)\n"
              "├─ SeqScan(users)\n"
              "└─ SeqScan(cities)\n");
}

TEST_F(EngineExplain, ThreeTableJoinTree) {
    EXPECT_EQ(textOf(e.explain("SELECT u.name, c.name, o.total FROM users u JOIN cities c ON "
                               "u.city_id = c.id JOIN orders o ON o.user_id = u.id")),
              // Planer preuređuje join prema brojevima redaka i indeksima (indeks idx_users_id
              // postoji u fixtureu), pa stablo nije u redoslijedu upita; format je iz §6.
              "Project([u.name, c.name, o.total])\n"
              "└─ NestedLoopJoin(on: u.city_id = c.id)\n"
              "   ├─ NestedLoopJoin(on: o.user_id = u.id)\n"
              "   │  ├─ SeqScan(orders)\n"
              "   │  └─ IndexScan(users, idx_users_id, id = o.user_id)\n"
              "   └─ SeqScan(cities)\n");
}

// Zaključava da planer preuređuje join: upit piše users-cities-orders, a u stablu je vanjski
// join na cities, a unutarnji o.user_id = u.id s IndexScanom nad users. Tiha promjena
// heuristike mora razbiti ovaj test.
TEST_F(EngineExplain, ThreeTableJoinIsReorderedRelativeToQueryOrder) {
    const std::string s = textOf(e.explain("SELECT u.name, c.name, o.total FROM users u JOIN "
                                           "cities c ON u.city_id = c.id JOIN orders o ON "
                                           "o.user_id = u.id"));
    const std::size_t outer = s.find("NestedLoopJoin(on: u.city_id = c.id)");
    const std::size_t inner = s.find("NestedLoopJoin(on: o.user_id = u.id)");
    ASSERT_NE(outer, std::string::npos) << s;
    ASSERT_NE(inner, std::string::npos) << s;
    EXPECT_LT(outer, inner) << s;
    EXPECT_NE(s.find("IndexScan(users, idx_users_id, id = o.user_id)"), std::string::npos) << s;
}

TEST_F(EngineExplain, UpdateAndDeleteGiveAccessPlan) {
    EXPECT_EQ(textOf(e.explain("UPDATE users SET age = 1 WHERE id = 1000")),
              "IndexScan(users, idx_users_id, id = 1000)\n");
    EXPECT_EQ(textOf(e.explain("DELETE FROM users WHERE name = 'Ada'")),
              "SeqScan(users) + Filter\n");
    EXPECT_EQ(textOf(e.explain("DELETE FROM users")), "SeqScan(users)\n");
}

TEST_F(EngineExplain, InsertAndDdlAreUnsupported) {
    const std::vector<std::pair<const char*, const char*>> cases = {
        {"INSERT INTO cities VALUES (40,'Pula')", "unsupported: plan for INSERT"},
        {"CREATE TABLE t (a INTEGER)", "unsupported: plan for CREATE TABLE"},
        {"DROP TABLE cities", "unsupported: plan for DROP TABLE"},
        {"ALTER TABLE cities ADD COLUMN p INTEGER", "unsupported: plan for ALTER TABLE"},
        {"CREATE INDEX ic ON cities(id) USING HASH", "unsupported: plan for CREATE INDEX"},
    };
    for (const auto& [sql, msg] : cases) {
        const Error err = errOf(e.explain(sql));
        EXPECT_EQ(err.kind, ErrorKind::Unsupported) << sql;
        EXPECT_EQ(err.message, msg) << sql;
        EXPECT_FALSE(err.pos.has_value()) << sql;
    }
    // Ništa od toga se nije izvršilo.
    EXPECT_EQ(select(e, "SELECT * FROM cities").size(), 3u);
    EXPECT_FALSE(e.catalog().hasTable("t"));
    EXPECT_TRUE(e.catalog().hasTable("cities"));
}

TEST_F(EngineExplain, ErrorsComeAsErrorNotAsException) {
    OrError<std::string> r;
    ASSERT_NO_THROW(r = e.explain("SELET * FROM users"));
    EXPECT_EQ(errOf(r).kind, ErrorKind::Parse);
    ASSERT_NO_THROW(r = e.explain("SELECT * FROM nope"));
    EXPECT_EQ(errOf(r).kind, ErrorKind::UnknownTable);
    EXPECT_EQ(errOf(r).message, "no such table: nope");
    ASSERT_NO_THROW(r = e.explain("SELECT foo FROM users"));
    EXPECT_EQ(errOf(r).kind, ErrorKind::UnknownColumn);
    ASSERT_NO_THROW(r = e.explain(""));
    EXPECT_EQ(errOf(r).kind, ErrorKind::Parse);
    ASSERT_NO_THROW(r = e.explain("SELECT * FROM users; SELECT * FROM users"));
    EXPECT_EQ(errOf(r).kind, ErrorKind::Parse);
}

TEST_F(EngineExplain, ParseErrorHonoursOrigin) {
    const Error err = errOf(e.explain("SELET", SourcePos{7, 4}));
    ASSERT_TRUE(err.pos.has_value());
    EXPECT_EQ(*err.pos, (SourcePos{7, 4}));
}

TEST_F(EngineExplain, DoesNotExecuteDeleteOrUpdate) {
    ASSERT_EQ(textOf(e.explain("DELETE FROM users")), "SeqScan(users)\n");
    EXPECT_EQ(select(e, "SELECT * FROM users").size(), 4u);
    ASSERT_EQ(textOf(e.explain("UPDATE users SET age = 99")), "SeqScan(users)\n");
    EXPECT_EQ(select(e, "SELECT age FROM users WHERE id = 1"), (Rows{"30"}));
}

TEST(EngineExplainNoAccess, TouchesNeitherRowsNorIndexesNorCatalog) {
    CountedEngine ce;
    Engine& e = *ce.engine;
    for (const char* sql : kFixtureSql) {
        ASSERT_FALSE(std::holds_alternative<Error>(e.execute(sql))) << sql;
    }
    // Pozitivna kontrola: isti dvojnik MORA brojati kad se upit stvarno izvrši. Bez ovoga bi
    // tvrdnje "0 poziva" ispod prošle i kad brojači nikad ne bi rasli (greška u dvojniku ili
    // CountedEngine koji ne omotava stvarni put), pa ne bi dokazivale ništa. Ne brisati.
    ce.raw->resetCounters();
    ASSERT_EQ(select(e, "SELECT * FROM users WHERE name = 'Ada'").size(), 1u);
    EXPECT_GT(ce.raw->count(Op::Scan), 0u);
    EXPECT_GT(ce.raw->count(Op::Next), 0u);
    ce.raw->resetCounters();
    ASSERT_EQ(select(e, "SELECT * FROM users WHERE id = 1000").size(), 1u);
    EXPECT_GT(ce.raw->count(Op::Index), 0u);
    EXPECT_GT(ce.raw->count(Op::Get), 0u);
    ce.raw->resetCounters();
    ASSERT_EQ(e.execute("UPDATE users SET age = 31 WHERE id = 1"), Result{Affected{1}});
    ASSERT_EQ(e.execute("UPDATE users SET age = 30 WHERE id = 1"), Result{Affected{1}});
    EXPECT_GT(ce.raw->writes(), 0u);

    const Catalog before = e.catalog();
    const auto bytes = before.serialize();
    const char* queries[] = {
        "SELECT * FROM users WHERE id = 1000",
        "SELECT * FROM users WHERE name = 'Ada'",
        "SELECT * FROM users u JOIN cities c ON u.city_id = c.id",
        ("SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
         "JOIN orders o ON o.user_id = u.id"),
        "UPDATE users SET age = 1 WHERE id = 1",
        "DELETE FROM users",
        "INSERT INTO cities VALUES (1,'x')",
        "CREATE TABLE t (a INTEGER)",
        "SELECT * FROM nope",
        "SELET",
    };
    for (const char* q : queries) {
        ce.raw->resetCounters();
        (void)e.explain(q);
        EXPECT_EQ(ce.raw->count(Op::Scan), 0u) << q;
        EXPECT_EQ(ce.raw->count(Op::Next), 0u) << q;
        EXPECT_EQ(ce.raw->count(Op::Get), 0u) << q;
        EXPECT_EQ(ce.raw->count(Op::Index), 0u) << q;
        EXPECT_EQ(ce.raw->writes(), 0u) << q;
        EXPECT_TRUE(e.catalog() == before) << q;
        EXPECT_EQ(e.catalog().serialize(), bytes) << q;
    }
    EXPECT_EQ(select(e, "SELECT * FROM users").size(), 4u);
}

} // namespace
