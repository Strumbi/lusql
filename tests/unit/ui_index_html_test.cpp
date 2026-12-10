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

// ---- Korak 12.3: statička provjera sadržaja frontenda. JS se ovdje NE izvršava; testovi samo
// ---- potvrđuju prisutnost/odsutnost uzoraka u izvoru.

size_t count(const std::string& hay, const std::string& needle) {
    size_t n = 0;
    for (size_t p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + 1))
        ++n;
    return n;
}

// Tijelo funkcije `function <name>(`: od naziva do sljedeće deklaracije `function ` na istoj razini
// uvlake (dovoljno za IIFE sa ravnim popisom funkcija).
std::string functionBody(const std::string& name) {
    const std::string head = "function " + name + "(";
    const auto b = html.find(head);
    if (b == std::string::npos)
        return {};
    const auto e = html.find("\n  function ", b + 1);
    return html.substr(b, e == std::string::npos ? std::string::npos : e - b);
}

TEST(UiIndexHtml, ForbiddenConstructsCaseInsensitiveAndNoExternalResources) {
    const std::string l = lower(html);
    for (const char* bad :
         {"innerhtml", "outerhtml", "insertadjacenthtml", "eval(", "document.write", "http://",
          "https://", "<script src", "src=", "@import", "stylesheet", "url(", "new function",
          "settimeout(\"", "xmlhttprequest"}) {
        EXPECT_EQ(l.find(bad), std::string::npos) << "found forbidden: " << bad;
    }
}

TEST(UiIndexHtml, OnlyInlineScriptAndStyle) {
    EXPECT_EQ(count(html, "<script"), 1u);
    EXPECT_EQ(count(html, "</script>"), 1u);
    EXPECT_EQ(count(html, "<style"), 1u);
    EXPECT_EQ(count(html, "</style>"), 1u);
    EXPECT_NE(html.find("<link rel=\"icon\" href=\"data:,\">"), std::string::npos);
    EXPECT_EQ(count(html, "<link"), 1u); // samo ikona
}

TEST(UiIndexHtml, EveryRequiredIdExactlyOnce) {
    for (const char* id :
         {"editor", "run", "explain", "file", "results", "tables", "plan", "stats"}) {
        EXPECT_EQ(count(html, std::string("id=\"") + id + "\""), 1u) << id;
    }
}

TEST(UiIndexHtml, ContainsContractPatterns) {
    for (const char* p : {"X-Lusql-Request", "/execute", "/plan", "/tables", "/stats",
                          "/schema?t=", "encodeURIComponent", "readAsText", "0xFEFF", "ctrlKey",
                          "metaKey", "selectionStart", "no buffer pool", "rows affected", "showing",
                          "accept=\".sql\"", "<link rel=\"icon\" href=\"data:,\">"}) {
        EXPECT_NE(html.find(p), std::string::npos) << "missing: " << p;
    }
}

TEST(UiIndexHtml, RunClearsPlanAndExplainClearsResultsAndPlanBeforeRequest) {
    const std::string run = functionBody("run");
    const std::string explain = functionBody("explain");
    ASSERT_FALSE(run.empty());
    ASSERT_FALSE(explain.empty());
    // Tijela moraju biti pravi (ne uhvaćena cijela skripta).
    EXPECT_LT(run.size(), 800u);
    EXPECT_LT(explain.size(), 1200u);

    const auto runCall = run.find("call('POST', '/execute'");
    ASSERT_NE(runCall, std::string::npos);
    const auto runClear = run.find("clear(planEl)");
    ASSERT_NE(runClear, std::string::npos);
    EXPECT_LT(runClear, runCall);

    const auto exCall = explain.find("call('POST', '/plan'");
    ASSERT_NE(exCall, std::string::npos);
    const auto exRes = explain.find("clear(resultsEl)");
    const auto exPlan = explain.find("clear(planEl)");
    ASSERT_NE(exRes, std::string::npos);
    ASSERT_NE(exPlan, std::string::npos);
    EXPECT_LT(exRes, exCall);
    EXPECT_LT(exPlan, exCall);
}

TEST(UiIndexHtml, PostsRawSqlWithCsrfHeaderNotJson) {
    EXPECT_NE(html.find("opts.headers['X-Lusql-Request'] = '1'"), std::string::npos);
    EXPECT_NE(html.find("opts.body = sql"), std::string::npos);
    EXPECT_NE(html.find("text/plain"), std::string::npos);
    EXPECT_EQ(html.find("JSON.stringify"), std::string::npos);
    EXPECT_EQ(html.find("application/json"), std::string::npos);
}

TEST(UiIndexHtml, HandlesAllResultTypesAndRequestErrors) {
    for (const char* t : {"'rows'", "'affected'", "'ok'", "'error'", "'plan'"}) {
        EXPECT_NE(html.find(std::string("=== ") + t), std::string::npos) << t;
    }
    // Greška zahtjeva oblika {"error":{...}} (4xx/5xx) obrađena i za execute i za plan.
    EXPECT_NE(html.find("if (body.error)"), std::string::npos);
    EXPECT_NE(html.find("b.error"), std::string::npos);
    // Ćelija: null se prikazuje kao NULL; vrijednost ide kroz textContent (el()), ne kao broj.
    EXPECT_NE(html.find("cell === null"), std::string::npos);
    EXPECT_NE(html.find("e.textContent = String(text)"), std::string::npos);
    for (const char* bad : {"parseInt(", "parseFloat(", "Number(", "+cell", "toFixed("}) {
        EXPECT_EQ(html.find(bad), std::string::npos) << "cell numeric coercion: " << bad;
    }
}

TEST(UiIndexHtml, AlignmentComesFromColumnTypes) {
    EXPECT_NE(html.find("c.type === 'INTEGER'") != std::string::npos ||
                  html.find("type === 'INTEGER'") != std::string::npos,
              false);
    EXPECT_NE(html.find("type === 'DOUBLE'"), std::string::npos);
    EXPECT_NE(html.find("isNumeric(cols[i].type)"), std::string::npos);
    EXPECT_NE(html.find("td.num"), std::string::npos); // CSS desno poravnanje
}

TEST(UiIndexHtml, ClientDoesNotParsePlanText) {
    // Plan se pridjeljuje doslovno kao textContent u <pre>; nijedna druga upotreba b.plan.
    EXPECT_EQ(count(html, "b.plan"), 1u);
    EXPECT_NE(html.find("planEl.textContent = b.plan"), std::string::npos);
    EXPECT_NE(html.find("<pre id=\"plan\">"), std::string::npos);
    for (const char* bad : {".plan.split", ".plan.match", ".plan.replace", "RegExp"}) {
        EXPECT_EQ(html.find(bad), std::string::npos) << bad;
    }
}

} // namespace
