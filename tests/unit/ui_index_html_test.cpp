// Korak 12.2: statička provjera ugrađenog index.html (ui/assets.h). Izlaz iz generiranog .cpp-a,
// dakle provjerava i samo ugrađivanje. Zabranjeno: sirovi HTML sinkovi, eval, vanjski resursi.
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <string>

#include "ui/assets.h"

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const std::string html{lusql::ui::indexHtml()};

TEST(UiIndexHtml, EmbeddedAndLooksLikeHtml) {
    ASSERT_FALSE(html.empty());
    EXPECT_EQ(html.rfind("<!doctype html>", 0), 0u);
    EXPECT_NE(html.find("</html>"), std::string::npos);
    EXPECT_EQ(html.find('\0'), std::string::npos);
}

TEST(UiIndexHtml, NoForbiddenConstructs) {
    const std::string l = lower(html);
    for (const char* bad : {"innerhtml", "outerhtml", "insertadjacenthtml", "eval(", "http://",
                            "https://", "document.write"}) {
        EXPECT_EQ(l.find(bad), std::string::npos) << "found forbidden: " << bad;
    }
}

TEST(UiIndexHtml, HasTitleAndRequiredIds) {
    EXPECT_NE(html.find("<title>lusql"), std::string::npos);
    for (const char* id :
         {"editor", "run", "explain", "file", "results", "tables", "plan", "stats"}) {
        const std::string dq = std::string("id=\"") + id + "\"";
        EXPECT_NE(html.find(dq), std::string::npos) << "missing id " << id;
    }
}

TEST(UiIndexHtml, IdsAreUnique) {
    for (const char* id :
         {"editor", "run", "explain", "file", "results", "tables", "plan", "stats"}) {
        const std::string dq = std::string("id=\"") + id + "\"";
        const auto first = html.find(dq);
        ASSERT_NE(first, std::string::npos) << id;
        EXPECT_EQ(html.find(dq, first + 1), std::string::npos) << "duplicate id " << id;
    }
}

} // namespace
