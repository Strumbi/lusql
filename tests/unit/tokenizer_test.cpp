#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common/ident.h"
#include "sql/keywords.h"
#include "sql/token.h"
#include "sql/tokenizer.h"

namespace lusql {
namespace {

using K = TokenKind;

std::vector<K> kindsOf(std::string_view sql) {
    std::vector<K> out;
    for (const Token& t : tokenize(sql)) {
        out.push_back(t.kind);
    }
    return out;
}

// Poziv koji mora baciti ParseError; vraća ga za provjeru poruke i pozicije.
ParseError expectParseError(std::string_view sql) {
    try {
        tokenize(sql);
    } catch (const ParseError& e) {
        return e;
    }
    ADD_FAILURE() << "očekivan ParseError za: " << sql;
    return ParseError(SourcePos{}, "nije bačen");
}

// ---- Korak 6.1: Token ----

TEST(Tokenizer, DefaultTokenIsEofWithNullValueAtOneOne) {
    const Token t;
    EXPECT_EQ(t.kind, K::Eof);
    EXPECT_TRUE(isNull(t.value));
    EXPECT_EQ(t.pos, (SourcePos{1, 1}));
    EXPECT_TRUE(t.text.empty());
}

TEST(Tokenizer, TokenizeAlwaysEndsWithEof) {
    for (const char* sql : {"", "   ", "SELECT", "a b c", "-- x", "'s'", "42;"}) {
        const auto toks = tokenize(sql);
        ASSERT_FALSE(toks.empty()) << sql;
        EXPECT_EQ(toks.back().kind, K::Eof) << sql;
    }
}

TEST(Tokenizer, NextAfterEofKeepsReturningEof) {
    Tokenizer tz("a");
    EXPECT_EQ(tz.next().kind, K::Identifier);
    EXPECT_EQ(tz.next().kind, K::Eof);
    EXPECT_EQ(tz.next().kind, K::Eof);
    EXPECT_EQ(tz.next().kind, K::Eof);
}

// ---- Korak 6.2: vrste tokena ----

TEST(Tokenizer, Identifier) {
    const auto toks = tokenize("users");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Identifier);
    EXPECT_EQ(toks[0].text, "users");
    EXPECT_TRUE(isNull(toks[0].value));
}

TEST(Tokenizer, IdentifierMayContainUnderscoreAndDigits) {
    const auto toks = tokenize("_a1 b_2");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].kind, K::Identifier);
    EXPECT_EQ(toks[0].text, "_a1");
    EXPECT_EQ(toks[1].kind, K::Identifier);
    EXPECT_EQ(toks[1].text, "b_2");
}

TEST(Tokenizer, IntegerLiteral) {
    const auto toks = tokenize("42");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Integer);
    EXPECT_EQ(toks[0].text, "42");
    EXPECT_EQ(toks[0].value, makeInt(42));
}

TEST(Tokenizer, IntegerMaxInt64Passes) {
    const auto toks = tokenize("9223372036854775807");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].value, makeInt(INT64_MAX));
}

TEST(Tokenizer, IntegerOverflowIsParseError) {
    const ParseError e = expectParseError("9223372036854775808");
    EXPECT_EQ(e.kind(), ErrorKind::Parse);
    EXPECT_NE(std::string(e.what()).find("out of range"), std::string::npos) << e.what();
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, IntegerOverflowPositionIsLiteralStart) {
    const ParseError e = expectParseError("x = 99999999999999999999");
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(*e.pos(), (SourcePos{1, 5}));
}

TEST(Tokenizer, IntegerWithLeadingZerosIsOne) {
    const auto toks = tokenize("00000000000000000000001");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Integer);
    EXPECT_EQ(toks[0].value, makeInt(1));
    EXPECT_EQ(toks[0].text, "00000000000000000000001");
}

TEST(Tokenizer, StringLiteral) {
    const auto toks = tokenize("'hello world'");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::String);
    EXPECT_EQ(toks[0].text, "'hello world'");
    EXPECT_EQ(toks[0].value, makeText("hello world"));
}

TEST(Tokenizer, StringMayContainNewline) {
    const auto toks = tokenize("'a\nb' x");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].value, makeText("a\nb"));
    EXPECT_EQ(toks[1].pos, (SourcePos{2, 4}));
}

TEST(Tokenizer, TrueAndFalseCarryBool) {
    const auto toks = tokenize("TRUE false");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].kind, K::KwTrue);
    EXPECT_EQ(toks[0].value, makeBool(true));
    EXPECT_EQ(toks[1].kind, K::KwFalse);
    EXPECT_EQ(toks[1].text, "false");
    EXPECT_EQ(toks[1].value, makeBool(false));
}

TEST(Tokenizer, NullKeywordHasNullValue) {
    const auto toks = tokenize("null");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::KwNull);
    EXPECT_TRUE(isNull(toks[0].value));
}

TEST(Tokenizer, ComparisonOperators) {
    EXPECT_EQ(kindsOf("= <> < <= > >="),
              (std::vector<K>{K::Eq, K::NotEq, K::Lt, K::LtEq, K::Gt, K::GtEq, K::Eof}));
}

TEST(Tokenizer, BangEqual) {
    const auto toks = tokenize("!=");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::BangEq);
    EXPECT_EQ(toks[0].text, "!=");
}

TEST(Tokenizer, GreedyOperatorsWithoutSpaces) {
    EXPECT_EQ(kindsOf("<><=>=!==="),
              (std::vector<K>{K::NotEq, K::LtEq, K::GtEq, K::BangEq, K::Eq, K::Eq, K::Eof}));
}

TEST(Tokenizer, ArithmeticOperatorsAreTokens) {
    EXPECT_EQ(kindsOf("+ - /"), (std::vector<K>{K::Plus, K::Minus, K::Slash, K::Eof}));
}

TEST(Tokenizer, Punctuation) {
    const auto toks = tokenize("( ) , ; . *");
    EXPECT_EQ(
        (std::vector<K>{toks[0].kind, toks[1].kind, toks[2].kind, toks[3].kind, toks[4].kind,
                        toks[5].kind, toks[6].kind}),
        (std::vector<K>{K::LParen, K::RParen, K::Comma, K::Semicolon, K::Dot, K::Star, K::Eof}));
    EXPECT_EQ(toks[0].text, "(");
    EXPECT_EQ(toks[5].text, "*");
}

TEST(Tokenizer, EofTokenHasEmptyTextAndNullValue) {
    const auto toks = tokenize("");
    ASSERT_EQ(toks.size(), 1u);
    EXPECT_EQ(toks[0].kind, K::Eof);
    EXPECT_TRUE(toks[0].text.empty());
    EXPECT_TRUE(isNull(toks[0].value));
}

TEST(Tokenizer, FullStatement) {
    const auto toks = tokenize("SELECT u.name FROM users u WHERE age >= 30;");
    EXPECT_EQ(kindsOf("SELECT u.name FROM users u WHERE age >= 30;"),
              (std::vector<K>{K::KwSelect, K::Identifier, K::Dot, K::Identifier, K::KwFrom,
                              K::Identifier, K::Identifier, K::KwWhere, K::Identifier, K::GtEq,
                              K::Integer, K::Semicolon, K::Eof}));
    EXPECT_EQ(toks[10].value, makeInt(30));
}

TEST(Tokenizer, NegativeNumberIsMinusThenInteger) {
    EXPECT_EQ(kindsOf("-5"), (std::vector<K>{K::Minus, K::Integer, K::Eof}));
}

// ---- Korak 6.3: velika i mala slova ----

TEST(Tokenizer, KeywordCaseInsensitiveKindPreservedText) {
    for (const char* w : {"select", "SELECT", "SeLeCt"}) {
        const auto toks = tokenize(w);
        ASSERT_EQ(toks.size(), 2u) << w;
        EXPECT_EQ(toks[0].kind, K::KwSelect) << w;
        EXPECT_EQ(toks[0].text, w);
    }
}

TEST(Tokenizer, IdentifierKeepsOriginalCase) {
    const auto toks = tokenize("UsErS");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Identifier);
    EXPECT_EQ(toks[0].text, "UsErS");
}

TEST(Tokenizer, TypeAndIndexWordsAreIdentifiers) {
    for (const char* w : {"INTEGER", "hash", "btree", "count", "TEXT", "BOOLEAN"}) {
        const auto toks = tokenize(w);
        EXPECT_EQ(toks[0].kind, K::Identifier) << w;
        EXPECT_EQ(toks[0].text, w);
    }
}

TEST(Tokenizer, KeywordPrefixIsIdentifier) {
    EXPECT_EQ(kindsOf("selected fromage"), (std::vector<K>{K::Identifier, K::Identifier, K::Eof}));
}

// ---- Korak 6.4: tablica ----

TEST(Keywords, TableHas61Entries) {
    EXPECT_EQ(allKeywords().size(), 61u);
}

TEST(Keywords, EverySupportedAndUnsupportedCountMatches) {
    int supported = 0;
    int unsupported = 0;
    for (const auto& e : allKeywords()) {
        if (e.kind == K::ReservedUnsupported) {
            ++unsupported;
        } else {
            ++supported;
        }
    }
    EXPECT_EQ(supported, 31);
    EXPECT_EQ(unsupported, 30);
}

TEST(Keywords, WordsAreUppercaseAndUnique) {
    std::set<std::string> seen;
    for (const auto& e : allKeywords()) {
        const std::string w{e.word};
        EXPECT_FALSE(w.empty());
        for (char c : w) {
            EXPECT_TRUE(c >= 'A' && c <= 'Z') << w;
        }
        EXPECT_TRUE(seen.insert(identKey(w)).second) << "duplikat: " << w;
    }
}

TEST(Keywords, FindIsCaseInsensitiveAndSameEntry) {
    const KeywordEntry* a = findKeyword("select");
    const KeywordEntry* b = findKeyword("SELECT");
    const KeywordEntry* c = findKeyword("SeLeCt");
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a, b);
    EXPECT_EQ(a, c);
    EXPECT_EQ(a->kind, K::KwSelect);
}

TEST(Keywords, NonReservedWordsNotFound) {
    for (const char* w : {"INTEGER", "count", "hash", "by", "name", "", "selec", "selects"}) {
        EXPECT_EQ(findKeyword(w), nullptr) << w;
    }
}

TEST(Keywords, FeaturePresentOnlyForUnsupported) {
    for (const auto& e : allKeywords()) {
        if (e.kind == K::ReservedUnsupported) {
            EXPECT_FALSE(e.feature.empty()) << e.word;
        } else {
            EXPECT_TRUE(e.feature.empty()) << e.word;
            EXPECT_TRUE(isKeyword(e.kind)) << e.word;
        }
    }
}

TEST(Keywords, GroupFeatureIsGroupBy) {
    const KeywordEntry* g = findKeyword("group");
    ASSERT_NE(g, nullptr);
    EXPECT_EQ(g->kind, K::ReservedUnsupported);
    EXPECT_EQ(g->feature, "GROUP BY");
}

TEST(Keywords, TokenizerReturnsReservedUnsupportedWithoutThrowing) {
    const auto toks = tokenize("GROUP order");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].kind, K::ReservedUnsupported);
    EXPECT_EQ(toks[0].text, "GROUP");
    EXPECT_EQ(toks[1].kind, K::ReservedUnsupported);
    EXPECT_EQ(toks[1].text, "order");
}

TEST(Keywords, IsKeywordRange) {
    EXPECT_TRUE(isKeyword(K::KwSelect));
    EXPECT_TRUE(isKeyword(K::KwFalse));
    EXPECT_FALSE(isKeyword(K::Identifier));
    EXPECT_FALSE(isKeyword(K::ReservedUnsupported));
    EXPECT_FALSE(isKeyword(K::Eof));
}

// ---- Korak 6.5: komentari ----

TEST(Tokenizer, CommentOnlyGivesEof) {
    EXPECT_EQ(kindsOf("-- x"), (std::vector<K>{K::Eof}));
}

TEST(Tokenizer, CommentRightAfterIdentifier) {
    const auto toks = tokenize("a--b");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Identifier);
    EXPECT_EQ(toks[0].text, "a");
    EXPECT_EQ(toks[1].kind, K::Eof);
}

TEST(Tokenizer, CommentEndsAtNewline) {
    const auto toks = tokenize("a -- x\nb");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].text, "a");
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 1}));
    EXPECT_EQ(toks[1].text, "b");
    EXPECT_EQ(toks[1].pos, (SourcePos{2, 1}));
}

TEST(Tokenizer, CommentAtEndWithoutNewline) {
    const auto toks = tokenize("a -- kraj");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[1].kind, K::Eof);
}

TEST(Tokenizer, DashesInsideStringAreContent) {
    const auto toks = tokenize("'a--b'");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::String);
    EXPECT_EQ(toks[0].value, makeText("a--b"));
}

TEST(Tokenizer, SingleDashIsMinus) {
    EXPECT_EQ(kindsOf("a - b"), (std::vector<K>{K::Identifier, K::Minus, K::Identifier, K::Eof}));
}

TEST(Tokenizer, BlockCommentIsParseError) {
    const ParseError e = expectParseError("/* x */");
    EXPECT_EQ(e.kind(), ErrorKind::Parse);
    EXPECT_NE(std::string(e.what()).find("block comments are not supported"), std::string::npos)
        << e.what();
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, SlashAloneIsSlash) {
    EXPECT_EQ(kindsOf("a / b"), (std::vector<K>{K::Identifier, K::Slash, K::Identifier, K::Eof}));
}

// ---- Korak 6.6: greške ----

TEST(Tokenizer, UnterminatedStringReportsOpeningQuote) {
    const ParseError e = expectParseError("'abc\ndef");
    EXPECT_NE(std::string(e.what()).find("unterminated string literal"), std::string::npos)
        << e.what();
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, UnterminatedStringAfterEscapedQuote) {
    const ParseError e = expectParseError("'a''");
    EXPECT_NE(std::string(e.what()).find("unterminated string literal"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, UnterminatedStringPositionOnLaterLine) {
    const ParseError e = expectParseError("x\n  'abc");
    EXPECT_EQ(*e.pos(), (SourcePos{2, 3}));
}

TEST(Tokenizer, UnterminatedLoneQuote) {
    const ParseError e = expectParseError("'");
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, UnexpectedAtSign) {
    const ParseError e = expectParseError("@");
    EXPECT_NE(std::string(e.what()).find("unexpected character '@'"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, UnexpectedLoneBang) {
    const ParseError e = expectParseError("a !");
    EXPECT_NE(std::string(e.what()).find("unexpected character '!'"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 3}));
}

TEST(Tokenizer, UnexpectedDoubleQuote) {
    const ParseError e = expectParseError("\"x\"");
    EXPECT_NE(std::string(e.what()).find("unexpected character '\"'"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, UnexpectedCharacterOnSecondLine) {
    const ParseError e = expectParseError("SELECT\n  a @ b");
    EXPECT_EQ(*e.pos(), (SourcePos{2, 5}));
}

TEST(Tokenizer, NulByteOutsideStringIsError) {
    const std::string sql("\0", 1);
    const ParseError e = expectParseError(sql);
    EXPECT_NE(std::string(e.what()).find("unexpected character 0x00"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, NulByteInsideStringIsContent) {
    const std::string sql("'a\0b'", 5);
    const auto toks = tokenize(sql);
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::String);
    EXPECT_EQ(toks[0].value, makeText(std::string("a\0b", 3)));
}

TEST(Tokenizer, InvalidNumberLiteralLetters) {
    const ParseError e = expectParseError("1abc");
    EXPECT_NE(std::string(e.what()).find("invalid number literal: 1abc"), std::string::npos)
        << e.what();
    EXPECT_EQ(*e.pos(), (SourcePos{1, 1}));
}

TEST(Tokenizer, InvalidNumberLiteralExponent) {
    const ParseError e = expectParseError("1e5");
    EXPECT_NE(std::string(e.what()).find("invalid number literal: 1e5"), std::string::npos)
        << e.what();
}

TEST(Tokenizer, DecimalLiteralIsUnsupportedNotParse) {
    try {
        tokenize("1.5");
        FAIL() << "očekivana iznimka";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
        EXPECT_EQ(dynamic_cast<const ParseError*>(&e), nullptr);
    }
}

TEST(Tokenizer, IntegerFollowedByDotWithoutDigitIsIntegerThenDot) {
    EXPECT_EQ(kindsOf("1."), (std::vector<K>{K::Integer, K::Dot, K::Eof}));
}

TEST(Tokenizer, LexicalErrorsAreParseErrorsWithPos) {
    for (const char* sql : {"'abc", "@", "!", "1abc", "/* x */", "9223372036854775808"}) {
        try {
            tokenize(sql);
            ADD_FAILURE() << "očekivana greška za: " << sql;
        } catch (const ParseError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::Parse) << sql;
            EXPECT_TRUE(e.pos().has_value()) << sql;
        }
    }
}

TEST(Tokenizer, ParseErrorWhatHasFullFormat) {
    const ParseError e = expectParseError("SELECT\n  @");
    EXPECT_STREQ(e.what(), "parse error at line 2, column 3: unexpected character '@'");
}

TEST(Tokenizer, UnterminatedStringWhatHasFullFormat) {
    const ParseError e = expectParseError("'abc");
    EXPECT_STREQ(e.what(), "parse error at line 1, column 1: unterminated string literal");
}

// ---- Escape navodnika ----

TEST(Tokenizer, EscapedQuoteOnlyString) {
    const auto toks = tokenize("''''");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::String);
    EXPECT_EQ(toks[0].value, makeText("'"));
    EXPECT_EQ(toks[0].text, "''''");
}

TEST(Tokenizer, EmptyString) {
    const auto toks = tokenize("''");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::String);
    EXPECT_EQ(toks[0].value, makeText(""));
}

TEST(Tokenizer, EscapedQuoteInMiddle) {
    const auto toks = tokenize("'it''s'");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].text, "'it''s'");
    EXPECT_EQ(toks[0].value, makeText("it's"));
}

TEST(Tokenizer, TwoAdjacentStringsWithSpace) {
    const auto toks = tokenize("'a' 'b'");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].value, makeText("a"));
    EXPECT_EQ(toks[1].value, makeText("b"));
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 5}));
}

// ---- Pozicije ----

TEST(Tokenizer, PositionsMultilineWithTabAndCrLf) {
    const auto toks = tokenize("SELECT\t a\r\n  b");
    ASSERT_EQ(toks.size(), 4u);
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 1}));
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 9}));
    EXPECT_EQ(toks[2].pos, (SourcePos{2, 3}));
    EXPECT_EQ(toks[3].pos, (SourcePos{2, 4}));
}

TEST(Tokenizer, CrLfIsSingleLineBreak) {
    const auto toks = tokenize("a\r\nb");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[1].text, "b");
    EXPECT_EQ(toks[1].pos, (SourcePos{2, 1}));
}

TEST(Tokenizer, TabCountsAsOneColumn) {
    const auto toks = tokenize("\ta");
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 2}));
}

TEST(Tokenizer, EofPositionEmptyInput) {
    const auto toks = tokenize("");
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 1}));
}

TEST(Tokenizer, EofPositionAfterTrailingNewline) {
    const auto toks = tokenize("a\n");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[1].pos, (SourcePos{2, 1}));
}

TEST(Tokenizer, TokenPositionsOnOneLine) {
    const auto toks = tokenize("a  <=  'x'");
    ASSERT_EQ(toks.size(), 4u);
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 1}));
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 4}));
    EXPECT_EQ(toks[2].pos, (SourcePos{1, 8}));
    EXPECT_EQ(toks[3].pos, (SourcePos{1, 11}));
}

TEST(Tokenizer, Utf8IdentifierColumnsAreBytes) {
    const auto toks = tokenize("\xC4\x8Cvor");
    ASSERT_EQ(toks.size(), 2u);
    EXPECT_EQ(toks[0].kind, K::Identifier);
    EXPECT_EQ(toks[0].text, "\xC4\x8Cvor");
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 6}));
}

TEST(Tokenizer, PosAccessorTracksPosition) {
    Tokenizer tz("ab c");
    EXPECT_EQ(tz.pos(), (SourcePos{1, 1}));
    tz.next();
    EXPECT_EQ(tz.pos(), (SourcePos{1, 3}));
}

// ---- tokenKindName ----

TEST(Tokenizer, TokenKindNames) {
    EXPECT_EQ(tokenKindName(K::Eof), "end of input");
    EXPECT_EQ(tokenKindName(K::Identifier), "identifier");
    EXPECT_EQ(tokenKindName(K::Integer), "integer literal");
    EXPECT_EQ(tokenKindName(K::String), "string literal");
    EXPECT_EQ(tokenKindName(K::ReservedUnsupported), "reserved word");
    EXPECT_EQ(tokenKindName(K::NotEq), "<>");
    EXPECT_EQ(tokenKindName(K::KwSelect), "SELECT");
}

// ---- Slučajevi koje tvrdi docs/GRAMATIKA.md ----

TEST(Tokenizer, IntegerDotWithoutDigitIsIntegerThenDot) {
    const auto toks = tokenize("1.");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].kind, K::Integer);
    EXPECT_EQ(toks[0].value, makeInt(1));
    EXPECT_EQ(toks[1].kind, K::Dot);
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 2}));
    EXPECT_EQ(toks[2].kind, K::Eof);
    EXPECT_EQ(toks[2].pos, (SourcePos{1, 3}));
}

TEST(Tokenizer, LoneCarriageReturnDoesNotMoveColumnNorLine) {
    const auto toks = tokenize("a\rb");
    ASSERT_EQ(toks.size(), 3u);
    EXPECT_EQ(toks[0].text, "a");
    EXPECT_EQ(toks[0].pos, (SourcePos{1, 1}));
    EXPECT_EQ(toks[1].text, "b");
    EXPECT_EQ(toks[1].pos, (SourcePos{1, 2}));
    EXPECT_EQ(toks[2].pos, (SourcePos{1, 3}));
}

TEST(Tokenizer, DoubleQuoteIsUnexpectedCharacter) {
    const ParseError e = expectParseError("a \"x\"");
    EXPECT_EQ(std::string(e.what()), "parse error at line 1, column 3: unexpected character '\"'");
    ASSERT_TRUE(e.pos().has_value());
    EXPECT_EQ(*e.pos(), (SourcePos{1, 3}));
}

TEST(Tokenizer, DigitFollowedByUtf8ByteIsInvalidNumberWithWholeRun) {
    const ParseError e = expectParseError("1\xC3\xA9");
    EXPECT_EQ(std::string(e.what()),
              "parse error at line 1, column 1: invalid number literal: 1\xC3\xA9");
}

} // namespace
} // namespace lusql
