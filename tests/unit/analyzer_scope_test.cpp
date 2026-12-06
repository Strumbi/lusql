#include <gtest/gtest.h>

#include <optional>
#include <string>

#include "analyzer/scope.h"
#include "binder_test_util.h"

using namespace lusql;
using lusql::analyzer::Scope;
using lusql::bound::BoundColumn;

namespace {

ast::ColumnRef col(std::optional<std::string> q, std::string n) {
    return ast::ColumnRef(std::move(q), std::move(n), SourcePos{});
}

TableSchema usersSchema() {
    Catalog cat = testutil::makeFixtureCatalog();
    return *cat.findTable("users");
}

template <class F> void expectScopeErr(F&& f, ErrorKind kind, const std::string& msg) {
    try {
        f();
        ADD_FAILURE() << "očekivana greška: " << msg;
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), kind);
        EXPECT_EQ(std::string(e.what()), msg);
    }
}

} // namespace

TEST(AnalyzerScope, UnqualifiedSingleTable) {
    Scope s;
    EXPECT_EQ(s.addTable(usersSchema(), "users"), 0u);
    auto c = s.resolve(col(std::nullopt, "id"), 1);
    EXPECT_EQ(c, (BoundColumn{0, 0, Type::Integer}));
}

TEST(AnalyzerScope, QualifiedByAlias) {
    Scope s;
    s.addTable(usersSchema(), "u");
    EXPECT_EQ(s.resolve(col("u", "name"), 1), (BoundColumn{0, 1, Type::Text}));
    EXPECT_EQ(s.resolve(col("U", "NAME"), 1), (BoundColumn{0, 1, Type::Text}));
}

TEST(AnalyzerScope, AliasHidesTableName) {
    Scope s;
    s.addTable(usersSchema(), "u");
    expectScopeErr([&] { s.resolve(col("users", "name"), 1); }, ErrorKind::UnknownColumn,
                   "no such column: users.name");
}

TEST(AnalyzerScope, UnknownQualifier) {
    Scope s;
    s.addTable(usersSchema(), "users");
    expectScopeErr([&] { s.resolve(col("x", "id"), 1); }, ErrorKind::UnknownColumn,
                   "no such column: x.id");
}

TEST(AnalyzerScope, DuplicateAlias) {
    Scope s;
    s.addTable(usersSchema(), "users");
    expectScopeErr([&] { s.addTable(usersSchema(), "users"); }, ErrorKind::DuplicateAlias,
                   "duplicate table alias: users");
    EXPECT_EQ(s.size(), 1u);
}

TEST(AnalyzerScope, VisibleSlotsLimitsResolution) {
    Catalog cat = testutil::makeFixtureCatalog();
    Scope s;
    s.addTable(*cat.findTable("users"), "u");
    s.addTable(*cat.findTable("cities"), "c");
    EXPECT_EQ(s.resolve(col("c", "name"), 2), (BoundColumn{1, 1, Type::Text}));
    expectScopeErr([&] { s.resolve(col("c", "name"), 1); }, ErrorKind::UnknownColumn,
                   "no such column: c.name");
    // Nekvalificirani id je dvosmislen tek kad su vidljive obje tablice.
    EXPECT_EQ(s.resolve(col(std::nullopt, "id"), 1), (BoundColumn{0, 0, Type::Integer}));
    expectScopeErr([&] { s.resolve(col(std::nullopt, "id"), 2); }, ErrorKind::AmbiguousColumn,
                   "ambiguous column: id");
}

TEST(AnalyzerScope, VisibleSlotsOutOfRangeIsInternal) {
    Scope s;
    s.addTable(usersSchema(), "users");
    try {
        s.resolve(col(std::nullopt, "id"), 2);
        ADD_FAILURE();
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Internal);
    }
}
