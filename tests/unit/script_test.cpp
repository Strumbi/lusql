#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

#include "lusql/error.h"
#include "sql/parser.h"
#include "sql/script.h"
#include "sql/tokenizer.h"

namespace lusql {
namespace {

// B4: isSqlSpace je constexpr.
static_assert(isSqlSpace(' '));
static_assert(isSqlSpace('\t'));
static_assert(isSqlSpace('\n'));
static_assert(isSqlSpace('\r'));
static_assert(isSqlSpace('\f'));
static_assert(isSqlSpace('\v'));
static_assert(!isSqlSpace('a'));
static_assert(!isSqlSpace('0'));
static_assert(!isSqlSpace(';'));
static_assert(!isSqlSpace('\0'));
static_assert(!isSqlSpace(static_cast<char>(0xC4)));

struct Expect {
    std::string text;
    SourcePos start;
    bool terminated;
};

void expectScript(std::string_view sql, const std::vector<Expect>& want, SourcePos origin = {}) {
    SCOPED_TRACE(std::string{sql});
    const auto got = parseScript(sql, origin);
    ASSERT_EQ(got.size(), want.size());
    for (std::size_t i = 0; i < want.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(got[i].text, want[i].text);
        EXPECT_EQ(got[i].start, want[i].start);
        EXPECT_EQ(got[i].terminated, want[i].terminated);
    }
}

TEST(IsSqlSpace, SpaceAndNonSpace) {
    for (char c : {' ', '\t', '\n', '\r', '\f', '\v'}) {
        EXPECT_TRUE(isSqlSpace(c));
    }
    for (char c : {'a', '0', ';', '\0', static_cast<char>(0xC4)}) {
        EXPECT_FALSE(isSqlSpace(c));
    }
}

TEST(ParseScript, TwoTerminated) {
    expectScript("CREATE TABLE a (x INTEGER); DROP TABLE a;",
                 {{"CREATE TABLE a (x INTEGER)", {1, 1}, true}, {"DROP TABLE a", {1, 29}, true}});
}

TEST(ParseScript, SemicolonInString) {
    expectScript(
        "INSERT INTO t VALUES ('a;b'); DELETE FROM t",
        {{"INSERT INTO t VALUES ('a;b')", {1, 1}, true}, {"DELETE FROM t", {1, 31}, false}});
}

TEST(ParseScript, DoubledQuoteDoesNotCloseString) {
    expectScript("SELECT * FROM t WHERE s = 'it''s;'",
                 {{"SELECT * FROM t WHERE s = 'it''s;'", {1, 1}, false}});
}

TEST(ParseScript, DashesInsideString) {
    const auto got = parseScript("SELECT * FROM t WHERE s = '--'");
    ASSERT_EQ(got.size(), 1u);
    EXPECT_EQ(got[0].text, "SELECT * FROM t WHERE s = '--'");
}

TEST(ParseScript, SemicolonInCommentIsNotBoundary) {
    expectScript("SELECT * FROM t -- a;b\nWHERE a = 1;",
                 {{"SELECT * FROM t -- a;b\nWHERE a = 1", {1, 1}, true}});
}

TEST(ParseScript, ApostropheInCommentDoesNotOpenString) {
    expectScript("-- it's\nDELETE FROM t; DROP TABLE t;",
                 {{"DELETE FROM t", {2, 1}, true}, {"DROP TABLE t", {2, 16}, true}});
}

TEST(ParseScript, EmptyStatementsDropped) {
    EXPECT_EQ(parseScript(";;  ; \n -- c\n").size(), 0u);
    EXPECT_EQ(parseScript("").size(), 0u);
    EXPECT_EQ(parseScript("   ").size(), 0u);
}

TEST(ParseScript, DoubleSemicolon) {
    expectScript("DROP TABLE a;;DROP TABLE b",
                 {{"DROP TABLE a", {1, 1}, true}, {"DROP TABLE b", {1, 15}, false}});
}

TEST(ParseScript, PositionAfterBlankLines) {
    const auto got = parseScript("DROP TABLE a;\n\n  DROP TABLE b;");
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[1].start, (SourcePos{3, 3}));
}

TEST(ParseScript, PositionAfterCrLf) {
    const auto got = parseScript("DROP TABLE a;\r\nDROP TABLE b;");
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[1].start, (SourcePos{2, 1}));
}

TEST(ParseScript, TrailingSpacesTrimmed) {
    expectScript("DROP TABLE a  ;", {{"DROP TABLE a", {1, 1}, true}});
}

TEST(ParseScript, TrailingCommentWithoutSemicolonKept) {
    expectScript("SELECT 1 -- c", {{"SELECT 1 -- c", {1, 1}, false}});
}

TEST(ParseScript, CommentAfterLastSemicolonIsNotAStatement) {
    expectScript("DROP TABLE a; -- kraj", {{"DROP TABLE a", {1, 1}, true}});
}

TEST(ParseScript, Origin) {
    expectScript("DROP TABLE a;", {{"DROP TABLE a", {5, 7}, true}}, SourcePos{5, 7});
}

// B2
TEST(ParseScript, NeverThrowsOnContent) {
    EXPECT_NO_THROW((void)parseScript("@;"));
    EXPECT_NO_THROW((void)parseScript(std::string("x\0y;", 4)));
    EXPECT_NO_THROW((void)parseScript("/* ; */"));
}

TEST(ParseScript, LexicalGarbageSplitsOnSemicolon) {
    const std::string in("@; /* ; */ x\0y;", 15);
    const auto got = parseScript(in);
    ASSERT_EQ(got.size(), 3u);
    EXPECT_EQ(got[0].text, "@");
    EXPECT_EQ(got[1].text, "/*");
    EXPECT_EQ(got[2].text, std::string("*/ x\0y", 6));
}

// B3
TEST(ParseScriptChain, ErrorInSecondStatementHasAbsolutePosition) {
    const auto got = parseScript("DROP TABLE a;\nSELECT * FORM t;");
    ASSERT_EQ(got.size(), 2u);
    EXPECT_NO_THROW((void)parseStatement(got[0].text, got[0].start));
    try {
        (void)parseStatement(got[1].text, got[1].start);
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(std::string{e.what()},
                  "parse error at line 2, column 10: expected FROM, found identifier 'FORM'");
    }
}

TEST(ParseScriptChain, UnterminatedStringSwallowsRestAtAbsolutePosition) {
    const auto got = parseScript("DROP TABLE a;\nINSERT INTO t VALUES ('abc;\nDROP TABLE b;");
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[1].start, (SourcePos{2, 1}));
    EXPECT_FALSE(got[1].terminated);
    EXPECT_NE(got[1].text.find("DROP TABLE b;"), std::string::npos);
    EXPECT_NO_THROW((void)parseStatement(got[0].text, got[0].start));
    try {
        (void)parseStatement(got[1].text, got[1].start);
        FAIL() << "očekivana greška";
    } catch (const LusqlError& e) {
        EXPECT_EQ(std::string{e.what()},
                  "parse error at line 2, column 23: unterminated string literal");
    }
}

TEST(ParseScriptChain, ParsableCommentStatement) {
    const auto got = parseScript("DELETE FROM t -- c");
    ASSERT_EQ(got.size(), 1u);
    EXPECT_NO_THROW((void)parseStatement(got[0].text, got[0].start));
}

// B5
TEST(ParseScriptStress, HundredThousandStatements) {
    std::string in;
    for (int i = 0; i < 100000; ++i) {
        in += "DROP TABLE a;";
    }
    const auto got = parseScript(in);
    ASSERT_EQ(got.size(), 100000u);
    EXPECT_EQ(got.back().text, "DROP TABLE a");
    EXPECT_TRUE(got.back().terminated);
}

TEST(ParseScriptStress, HugeUnterminatedString) {
    std::string in = "SELECT '";
    in.append(4u * 1024 * 1024, 'x');
    in += ";\nDROP TABLE a;";
    const auto got = parseScript(in);
    ASSERT_EQ(got.size(), 1u);
    EXPECT_FALSE(got[0].terminated);
    EXPECT_EQ(got[0].text.size(), in.size());
}

} // namespace
} // namespace lusql
