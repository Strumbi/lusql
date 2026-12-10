// Korak 12.1: percent-dekodiranje i parsiranje query stringa (src/ui/http.h).
#include <gtest/gtest.h>

#include <string>

#include "ui/http.h"

namespace {
using lusql::ui::parseQuery;
using lusql::ui::percentDecode;
using Pairs = std::vector<std::pair<std::string, std::string>>;
} // namespace

TEST(UiUrl, DecodesPercentHex) {
    EXPECT_EQ(percentDecode("%41", false), "A");
    EXPECT_EQ(percentDecode("%61%62", false), "ab");
    EXPECT_EQ(percentDecode("%4a%4A", false), "JJ"); // oba oblika hexa
}

TEST(UiUrl, DecodesUtf8Bytes) {
    EXPECT_EQ(percentDecode("%C5%A1", false), "\xc5\xa1"); // š
}

TEST(UiUrl, PlusHandling) {
    EXPECT_EQ(percentDecode("a+b", true), "a b");
    EXPECT_EQ(percentDecode("a+b", false), "a+b");
    EXPECT_EQ(percentDecode("%2B", true), "+");
    EXPECT_EQ(percentDecode("%2B", false), "+");
}

TEST(UiUrl, DecodedNulByteIsKept) {
    auto r = percentDecode("a%00b", false);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(*r, std::string("a\0b", 3));
}

TEST(UiUrl, InvalidPercentIsNullopt) {
    EXPECT_FALSE(percentDecode("%", false).has_value());
    EXPECT_FALSE(percentDecode("%4", false).has_value());
    EXPECT_FALSE(percentDecode("%zz", false).has_value());
    EXPECT_FALSE(percentDecode("%4z", false).has_value());
    EXPECT_FALSE(percentDecode("%z4", false).has_value());
    EXPECT_FALSE(percentDecode("ab%", false).has_value());
    EXPECT_FALSE(percentDecode("ab%4", false).has_value());
    EXPECT_FALSE(percentDecode("%%41", false).has_value());
}

TEST(UiUrl, PercentAtExactEndIsValid) {
    EXPECT_EQ(percentDecode("x%41", false), "xA");
}

TEST(UiUrl, EmptyInput) {
    EXPECT_EQ(percentDecode("", true), "");
    auto q = parseQuery("");
    ASSERT_TRUE(q.has_value());
    EXPECT_TRUE(q->empty());
}

TEST(UiUrl, ParseQueryBasic) {
    auto q = parseQuery("t=users&x=1");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"t", "users"}, {"x", "1"}}));
}

TEST(UiUrl, ParseQueryKeepsDuplicatesInOrder) {
    auto q = parseQuery("t=a&t=b");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"t", "a"}, {"t", "b"}}));
}

TEST(UiUrl, ParseQueryEmptyValueAndNoEquals) {
    auto q = parseQuery("t=");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"t", ""}}));
    auto q2 = parseQuery("t");
    ASSERT_TRUE(q2.has_value());
    EXPECT_EQ(*q2, (Pairs{{"t", ""}}));
}

TEST(UiUrl, ParseQuerySkipsEmptyParts) {
    auto q = parseQuery("a=1&&b=2");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"a", "1"}, {"b", "2"}}));
    auto q2 = parseQuery("&a=1&");
    ASSERT_TRUE(q2.has_value());
    EXPECT_EQ(*q2, (Pairs{{"a", "1"}}));
    auto q3 = parseQuery("&&&");
    ASSERT_TRUE(q3.has_value());
    EXPECT_TRUE(q3->empty());
}

TEST(UiUrl, ParseQueryDecodesKeysAndValues) {
    auto q = parseQuery("t=a+b&%6bey=%C5%A1%2B");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"t", "a b"}, {"key", "\xc5\xa1+"}}));
}

TEST(UiUrl, ParseQueryValueMayContainEquals) {
    auto q = parseQuery("t=a=b");
    ASSERT_TRUE(q.has_value());
    EXPECT_EQ(*q, (Pairs{{"t", "a=b"}}));
}

TEST(UiUrl, ParseQueryInvalidPercentIsNullopt) {
    EXPECT_FALSE(parseQuery("t=%zz").has_value());
    EXPECT_FALSE(parseQuery("t=%4").has_value());
    EXPECT_FALSE(parseQuery("t=ok&u=%").has_value());
    EXPECT_FALSE(parseQuery("%zz=1").has_value());
}
