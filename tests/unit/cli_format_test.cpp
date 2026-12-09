// CLI formatter (korak 10.3): poravnanje, NULL, prazan rezultat, jednina/množina, escapeanje,
// UTF-8 širina, kratki redovi, rtrim, DML/DDL/greške, .tables i .schema tekst.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "cli/format.h"

using namespace lusql;
using namespace lusql::cli;

namespace {

RowSet makeRs(std::vector<ResultColumn> cols, std::vector<Row> rows) {
    RowSet rs;
    rs.columns = std::move(cols);
    rs.rows = std::move(rows);
    return rs;
}

TEST(CliFormat, IntegerRightTextLeftAligned) {
    RowSet rs =
        makeRs({{"id", Type::Integer}, {"name", Type::Text}, {"age", Type::Integer}},
               {{Value{std::int64_t{1}}, Value{std::string("Ada")}, Value{std::int64_t{30}}},
                {Value{std::int64_t{1000}}, Value{std::string("Zoe")}, kNull}});
    EXPECT_EQ(formatRowSet(rs), "  id | name |  age\n"
                                "-----+------+-----\n"
                                "   1 | Ada  |   30\n"
                                "1000 | Zoe  | NULL\n"
                                "(2 rows)\n");
}

TEST(CliFormat, DoubleRightBooleanLeft) {
    RowSet rs = makeRs({{"d", Type::Double}, {"flag", Type::Boolean}, {"x", Type::Text}},
                       {{Value{2.0}, Value{true}, Value{std::string("a")}},
                        {Value{10.5}, Value{false}, Value{std::string("bb")}}});
    EXPECT_EQ(formatRowSet(rs), "   d | flag  | x\n"
                                "-----+-------+---\n"
                                " 2.0 | TRUE  | a\n"
                                "10.5 | FALSE | bb\n"
                                "(2 rows)\n");
}

TEST(CliFormat, EmptyResultKeepsHeaderAndSeparator) {
    RowSet rs = makeRs({{"id", Type::Integer}, {"name", Type::Text}}, {});
    EXPECT_EQ(formatRowSet(rs), "id | name\n"
                                "---+-----\n"
                                "(0 rows)\n");
}

TEST(CliFormat, SingularRowCount) {
    RowSet rs = makeRs({{"a", Type::Integer}}, {{Value{std::int64_t{7}}}});
    EXPECT_EQ(formatRowSet(rs), "a\n-\n7\n(1 row)\n");
}

TEST(CliFormat, NullPrintedAsNullInEveryType) {
    RowSet rs = makeRs({{"i", Type::Integer}, {"t", Type::Text}, {"b", Type::Boolean}},
                       {{kNull, kNull, kNull}});
    EXPECT_EQ(formatRowSet(rs), "   i | t    | b\n"
                                "-----+------+-----\n"
                                "NULL | NULL | NULL\n"
                                "(1 row)\n");
}

TEST(CliFormat, TrailingSpacesAreTrimmedOnEveryLine) {
    // Zadnji stupac je TEXT (lijevo), pa bi bez rtrim-a svaki redak imao završne razmake.
    RowSet rs = makeRs({{"a", Type::Integer}, {"longheader", Type::Text}},
                       {{Value{std::int64_t{1}}, Value{std::string("x")}}});
    std::string out = formatRowSet(rs);
    EXPECT_EQ(out, "a | longheader\n"
                   "--+-----------\n"
                   "1 | x\n"
                   "(1 row)\n");
    std::size_t pos = 0;
    while (pos < out.size()) {
        std::size_t nl = out.find('\n', pos);
        ASSERT_NE(nl, std::string::npos);
        if (nl > pos) {
            EXPECT_NE(out[nl - 1], ' ') << "linija zavrsava razmakom";
        }
        pos = nl + 1;
    }
}

TEST(CliFormat, NewlineCarriageReturnTabAreEscaped) {
    RowSet rs = makeRs(
        {{"s", Type::Text}},
        {{Value{std::string("a\nb")}}, {Value{std::string("c\td")}}, {Value{std::string("e\rf")}}});
    EXPECT_EQ(formatRowSet(rs), "s\n"
                                "----\n"
                                "a\\nb\n"
                                "c\\td\n"
                                "e\\rf\n"
                                "(3 rows)\n");
}

TEST(CliFormat, BackslashIsNotEscaped) {
    RowSet rs = makeRs({{"s", Type::Text}}, {{Value{std::string("a\\b")}}});
    EXPECT_EQ(formatRowSet(rs), "s\n---\na\\b\n(1 row)\n");
}

TEST(CliFormat, WidthIsMeasuredInUtf8CharactersNotBytes) {
    // "čšž" ima 3 znaka i 6 bajtova: stupac mora biti širok 3, ne 6.
    RowSet rs = makeRs({{"s", Type::Text}, {"n", Type::Integer}},
                       {{Value{std::string("čšž")}, Value{std::int64_t{1}}},
                        {Value{std::string("ab")}, Value{std::int64_t{22}}}});
    EXPECT_EQ(formatRowSet(rs), "s   |  n\n"
                                "----+---\n"
                                "čšž |  1\n"
                                "ab  | 22\n"
                                "(2 rows)\n");
}

TEST(CliFormat, RowShorterThanHeaderIsPaddedWithNull) {
    RowSet rs = makeRs({{"a", Type::Integer}, {"b", Type::Text}, {"c", Type::Integer}},
                       {{Value{std::int64_t{1}}}});
    EXPECT_EQ(formatRowSet(rs), "a | b    |    c\n"
                                "--+------+-----\n"
                                "1 | NULL | NULL\n"
                                "(1 row)\n");
}

TEST(CliFormat, DuplicateColumnNamesAreAllowed) {
    RowSet rs = makeRs({{"name", Type::Text}, {"name", Type::Text}},
                       {{Value{std::string("a")}, Value{std::string("b")}}});
    EXPECT_EQ(formatRowSet(rs), "name | name\n"
                                "-----+-----\n"
                                "a    | b\n"
                                "(1 row)\n");
}

TEST(CliFormat, AffectedSingularPluralZero) {
    EXPECT_EQ(formatResult(Result{Affected{0}}), "0 rows affected\n");
    EXPECT_EQ(formatResult(Result{Affected{1}}), "1 row affected\n");
    EXPECT_EQ(formatResult(Result{Affected{2}}), "2 rows affected\n");
    EXPECT_EQ(formatResult(Result{Affected{1000}}), "1000 rows affected\n");
}

TEST(CliFormat, DdlIsOk) {
    EXPECT_EQ(formatResult(Result{Ok{}}), "OK\n");
}

TEST(CliFormat, ErrorHasPrefixAndNewline) {
    Error e;
    e.kind = ErrorKind::UnknownTable;
    e.message = "no such table: x";
    EXPECT_EQ(formatError(e), "error: no such table: x\n");
    EXPECT_EQ(formatResult(Result{e}), "error: no such table: x\n");
}

TEST(CliFormat, ResultDispatchesRowSet) {
    RowSet rs = makeRs({{"a", Type::Integer}}, {});
    EXPECT_EQ(formatResult(Result{rs}), formatRowSet(rs));
}

TEST(CliFormat, TableListOnePerLineAndEmpty) {
    EXPECT_EQ(formatTableList({}), "(no tables)\n");
    EXPECT_EQ(formatTableList({"alpha", "Zeta"}), "alpha\nZeta\n");
}

TEST(CliFormat, TableInfoColumnsAndIndexes) {
    TableInfo t;
    t.name = "users";
    t.columns = {{"id", Type::Integer}, {"name", Type::Text}};
    t.indexes = {{"idx_users_id", "id", "HASH"}, {"idx_users_name", "name", "BTREE"}};
    EXPECT_EQ(formatTableInfo(t), "TABLE users\n"
                                  "  id INTEGER\n"
                                  "  name TEXT\n"
                                  "INDEX idx_users_id HASH ON users (id)\n"
                                  "INDEX idx_users_name BTREE ON users (name)\n");
}

TEST(CliFormat, TableInfoWithoutIndexes) {
    TableInfo t;
    t.name = "t";
    t.columns = {{"a", Type::Boolean}};
    EXPECT_EQ(formatTableInfo(t), "TABLE t\n  a BOOLEAN\n");
}

} // namespace
