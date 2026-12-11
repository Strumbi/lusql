// Korak 12.1: JSON writer web konzole (src/ui/json.h). Čisti testovi, bez mreže.
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

#include "ui/json.h"

namespace {

using lusql::ui::appendJsonString;
using lusql::ui::JsonWriter;

std::string esc(std::string_view s) {
    std::string out;
    appendJsonString(out, s);
    return out;
}

const char* const kFffd = "\xEF\xBF\xBD";

} // namespace

TEST(UiJson, EscapesQuoteAndBackslash) {
    EXPECT_EQ(esc("a\"b\\c"), "\"a\\\"b\\\\c\"");
}

TEST(UiJson, ShortEscapes) {
    EXPECT_EQ(esc("\b\f\n\r\t"), "\"\\b\\f\\n\\r\\t\"");
}

TEST(UiJson, OtherControlCharsUseLowercaseU00xx) {
    EXPECT_EQ(esc("\x01"), "\"\\u0001\"");
    EXPECT_EQ(esc("\x1f"), "\"\\u001f\"");
    EXPECT_EQ(esc("\x0b"), "\"\\u000b\"");
    EXPECT_EQ(esc("\x1a"), "\"\\u001a\"");
}

TEST(UiJson, EmbeddedNulInStringView) {
    EXPECT_EQ(esc(std::string_view("a\0b", 3)), "\"a\\u0000b\"");
}

TEST(UiJson, SlashAndDelAreNotEscaped) {
    EXPECT_EQ(esc("a/b\x7f"), "\"a/b\x7f\"");
}

TEST(UiJson, EmptyString) {
    EXPECT_EQ(esc(""), "\"\"");
}

TEST(UiJson, ValidUtf8PassesThrough) {
    const std::string s = "šđž€😀";
    EXPECT_EQ(esc(s), "\"" + s + "\"");
}

TEST(UiJson, StrayContinuationByteBecomesFffd) {
    EXPECT_EQ(esc("\xff"), std::string("\"") + kFffd + "\"");
    EXPECT_EQ(esc("\x80"), std::string("\"") + kFffd + "\"");
}

TEST(UiJson, TruncatedSequenceAtEndBecomesOneFffd) {
    EXPECT_EQ(esc("\xc3"), std::string("\"") + kFffd + "\"");
    EXPECT_EQ(esc("a\xe2\x82"), std::string("\"a") + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xf0\x9f\x98"), std::string("\"") + kFffd + kFffd + kFffd + "\"");
}

TEST(UiJson, SurrogatesAreInvalid) {
    EXPECT_EQ(esc("\xed\xa0\x80"), std::string("\"") + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xed\xbf\xbf"), std::string("\"") + kFffd + kFffd + kFffd + "\"");
    // ED 9F BF (U+D7FF) je još valjan.
    EXPECT_EQ(esc("\xed\x9f\xbf"), "\"\xed\x9f\xbf\"");
}

TEST(UiJson, OverlongSequencesAreInvalid) {
    EXPECT_EQ(esc("\xc0\x80"), std::string("\"") + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xc1\xbf"), std::string("\"") + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xe0\x80\x80"), std::string("\"") + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xe0\x9f\xbf"), std::string("\"") + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xf0\x80\x80\x80"), std::string("\"") + kFffd + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xf0\x8f\xbf\xbf"), std::string("\"") + kFffd + kFffd + kFffd + kFffd + "\"");
    // Najmanji valjani 3- i 4-bajtni niz prolazi.
    EXPECT_EQ(esc("\xe0\xa0\x80"), "\"\xe0\xa0\x80\"");
    EXPECT_EQ(esc("\xf0\x90\x80\x80"), "\"\xf0\x90\x80\x80\"");
}

TEST(UiJson, AboveU10FFFFIsInvalid) {
    EXPECT_EQ(esc("\xf4\x90\x80\x80"), std::string("\"") + kFffd + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xf5\x80\x80\x80"), std::string("\"") + kFffd + kFffd + kFffd + kFffd + "\"");
    EXPECT_EQ(esc("\xf8"), std::string("\"") + kFffd + "\"");
    // Najveći valjani: U+10FFFF.
    EXPECT_EQ(esc("\xf4\x8f\xbf\xbf"), "\"\xf4\x8f\xbf\xbf\"");
}

TEST(UiJson, ResumesAfterInvalidByte) {
    // Neispravan bajt ne guta idući valjani znak.
    EXPECT_EQ(esc("\xc3(\xc3\xa9"), std::string("\"") + kFffd + "(\xc3\xa9\"");
}

TEST(UiJson, WriterObjectWithCommas) {
    JsonWriter w;
    w.beginObject()
        .key("a")
        .number(static_cast<std::int64_t>(1))
        .key("b")
        .string("x")
        .key("c")
        .boolean(true)
        .key("d")
        .null()
        .endObject();
    EXPECT_EQ(std::move(w).take(), R"({"a":1,"b":"x","c":true,"d":null})");
}

TEST(UiJson, WriterNestedArraysAndObjects) {
    JsonWriter w;
    w.beginObject().key("rows").beginArray();
    w.beginArray().string("1").null().endArray();
    w.beginArray().string("2").string("b").endArray();
    w.endArray();
    w.key("meta").beginObject().key("n").number(static_cast<std::uint64_t>(2)).endObject();
    w.key("empty").beginArray().endArray();
    w.key("eo").beginObject().endObject();
    w.endObject();
    EXPECT_EQ(std::move(w).take(),
              R"({"rows":[["1",null],["2","b"]],"meta":{"n":2},"empty":[],"eo":{}})");
}

TEST(UiJson, WriterTopLevelArrayOfObjects) {
    JsonWriter w;
    w.beginArray();
    w.beginObject().key("k").boolean(false).endObject();
    w.beginObject().endObject();
    w.endArray();
    EXPECT_EQ(std::move(w).take(), R"([{"k":false},{}])");
}

TEST(UiJson, WriterInt64Bounds) {
    JsonWriter w;
    w.beginArray()
        .number(std::numeric_limits<std::int64_t>::min())
        .number(std::numeric_limits<std::int64_t>::max())
        .number(std::numeric_limits<std::uint64_t>::max())
        .number(static_cast<std::int64_t>(-1))
        .number(static_cast<std::uint64_t>(0))
        .endArray();
    EXPECT_EQ(std::move(w).take(),
              "[-9223372036854775808,9223372036854775807,18446744073709551615,-1,0]");
}

TEST(UiJson, WriterEscapesKeysAndValues) {
    JsonWriter w;
    w.beginObject().key("a\"b").string("l1\nl2").endObject();
    EXPECT_EQ(std::move(w).take(), R"({"a\"b":"l1\nl2"})");
}

TEST(UiJson, WriterIsDeterministic) {
    auto build = [] {
        JsonWriter w;
        w.beginObject().key("x").string("\xff").key("y").number(static_cast<std::int64_t>(7));
        w.endObject();
        return std::move(w).take();
    };
    EXPECT_EQ(build(), build());
}
