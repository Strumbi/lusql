#include "common/ident.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace lusql {
namespace {

TEST(Ident, LowerAsciiOnly) {
    EXPECT_EQ(asciiLower('A'), 'a');
    EXPECT_EQ(asciiLower('Z'), 'z');
    for (char c : {'a', 'z', '0', '_', '@', '[', '`', '{'}) {
        EXPECT_EQ(asciiLower(c), c);
    }
    EXPECT_EQ(identKey("UsErS_1"), "users_1");
}

TEST(Ident, EqualsIgnoresCase) {
    EXPECT_TRUE(identEquals("users", "USERS"));
    EXPECT_TRUE(identEquals("UsErS", "uSeRs"));
    EXPECT_TRUE(identEquals("", ""));
    EXPECT_FALSE(identEquals("users", "user_"));
}

TEST(Ident, NonAsciiComparedExactly) {
    EXPECT_FALSE(identEquals("Č", "č"));
    EXPECT_EQ(identKey("Č"), "Č");
    EXPECT_TRUE(identEquals("ČVOR", "Čvor"));
    EXPECT_FALSE(identEquals("Čvor", "čVOR"));
}

TEST(Ident, DifferentLengthNotEqual) {
    EXPECT_FALSE(identEquals("abc", "abcd"));
    EXPECT_FALSE(identEquals("abcd", "abc"));
    EXPECT_FALSE(identEquals("", "a"));
}

TEST(Ident, NegativeCharUnchanged) {
    for (int i = -128; i <= -1; ++i) {
        const char c = static_cast<char>(i);
        EXPECT_EQ(asciiLower(c), c) << i;
    }
}

TEST(Ident, KeyPreservesLengthAndNonLetters) {
    const std::string in = "Ab_1 -Z\xC4\x8C\x00x";
    const std::string s(in.data(), in.size());
    const std::string key = identKey(s);
    ASSERT_EQ(key.size(), s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const bool upper = s[i] >= 'A' && s[i] <= 'Z';
        EXPECT_EQ(key[i], upper ? static_cast<char>(s[i] + 32) : s[i]) << i;
    }
}

TEST(Ident, EqualsMatchesKey) {
    const std::string_view samples[] = {"",  "a",    "A",    "Users", "uSERS", "Č",
                                        "č", "ČVOR", "Čvor", "x_1",   "X_1",   "x_2"};
    for (auto a : samples) {
        for (auto b : samples) {
            EXPECT_EQ(identEquals(a, b), identKey(a) == identKey(b)) << a << " vs " << b;
        }
    }
}

TEST(Ident, Constexpr) {
    static_assert(asciiLower('A') == 'a');
    static_assert(asciiLower('z') == 'z');
    static_assert(asciiLower('@') == '@');
    static_assert(asciiLower(static_cast<char>(0xC4)) == static_cast<char>(0xC4));
    SUCCEED();
}

} // namespace
} // namespace lusql
