// Koraci 12.1 i 12.2: router (src/ui/router.h): sve rute, Host/path/metoda/CSRF guardovi.
#include <gtest/gtest.h>

#include <string>

#include "lusql/engine.h"
#include "storage_factory.h"
#include "ui/router.h"

namespace {

using namespace lusql::ui;

HttpRequest req(const std::string& method, const std::string& path,
                const std::string& host = "127.0.0.1:8765") {
    HttpRequest r;
    r.method = method;
    r.target = path;
    r.path = path;
    r.version = "HTTP/1.1";
    if (!host.empty())
        r.headers.emplace_back("host", host);
    return r;
}

HttpResponse call(const HttpRequest& r) {
    lusql::Engine e = lusql::Engine::inMemory();
    return handle(e, r);
}

HttpResponse callOn(lusql::Engine& e, const HttpRequest& r) {
    return handle(e, r);
}

HttpRequest post(const std::string& path, const std::string& body, bool csrf = true) {
    HttpRequest r = req("POST", path);
    r.body = body;
    if (csrf)
        r.headers.emplace_back("x-lusql-request", "1");
    return r;
}

HttpRequest get(const std::string& path, const std::string& query = "") {
    HttpRequest r = req("GET", path);
    r.query = query;
    return r;
}

lusql::Engine fixtureEngine() {
    lusql::Engine e = lusql::Engine::inMemory();
    for (const char* sql :
         {"CREATE TABLE users (id INTEGER, name TEXT, age INTEGER, city_id INTEGER)",
          "INSERT INTO users VALUES (1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20)",
          "CREATE INDEX ix_id ON users(id) USING HASH"}) {
        auto r = e.execute(sql);
        EXPECT_FALSE(std::holds_alternative<lusql::Error>(r)) << sql;
    }
    return e;
}

const std::string* extra(const HttpResponse& r, const std::string& name) {
    for (const auto& h : r.extraHeaders)
        if (h.first == name)
            return &h.second;
    return nullptr;
}

} // namespace

TEST(UiRouter, RootAndIndexHtmlServeHtml) {
    for (const char* p : {"/", "/index.html"}) {
        HttpResponse r = call(req("GET", p));
        EXPECT_EQ(r.status, 200) << p;
        EXPECT_EQ(r.contentType, "text/html; charset=utf-8") << p;
        EXPECT_FALSE(r.body.empty()) << p;
        const std::string* csp = extra(r, "Content-Security-Policy");
        ASSERT_NE(csp, nullptr) << p;
        EXPECT_NE(csp->find("default-src 'none'"), std::string::npos);
    }
}

TEST(UiRouter, UnknownPathIs404Json) {
    HttpResponse r = call(req("GET", "/nope"));
    EXPECT_EQ(r.status, 404);
    EXPECT_NE(r.contentType.find("application/json"), std::string::npos);
    EXPECT_NE(r.body.find("\"error\""), std::string::npos);
}

TEST(UiRouter, PathIsComparedExactly) {
    EXPECT_EQ(call(req("GET", "/index.html/")).status, 404);
    EXPECT_EQ(call(req("GET", "/INDEX.HTML")).status, 404);
    EXPECT_EQ(call(req("GET", "//")).status, 404);
    EXPECT_EQ(call(req("GET", "/%69ndex.html")).status, 404); // bez dekodiranja
    EXPECT_EQ(call(req("GET", "/../etc/passwd")).status, 404);
}

TEST(UiRouter, WrongMethodOnKnownPathIs405WithAllow) {
    for (const char* m : {"POST", "PUT", "DELETE", "HEAD", "OPTIONS", "PATCH"}) {
        for (const char* p : {"/", "/index.html"}) {
            HttpResponse r = call(req(m, p));
            EXPECT_EQ(r.status, 405) << m << " " << p;
            const std::string* allow = extra(r, "Allow");
            ASSERT_NE(allow, nullptr) << m << " " << p;
            EXPECT_EQ(*allow, "GET");
        }
    }
}

TEST(UiRouter, MissingHostIs400) {
    HttpResponse r = call(req("GET", "/", ""));
    EXPECT_EQ(r.status, 400);
}

TEST(UiRouter, ForeignHostIs403) {
    for (const char* h : {"evil.com", "evil.com:8765", "127.0.0.1.evil.com", "localhost.evil.com",
                          "192.168.1.5", "[::1]", "0.0.0.0", ""}) {
        if (std::string(h).empty())
            continue; // prazan Host = zaglavlje prisutno, ali prazno; pokriveno niže
        HttpResponse r = call(req("GET", "/", h));
        EXPECT_EQ(r.status, 403) << h;
    }
}

TEST(UiRouter, EmptyHostValueIs403) {
    HttpRequest r = req("GET", "/", "");
    r.headers.emplace_back("host", "");
    EXPECT_EQ(call(r).status, 403);
}

TEST(UiRouter, AllowedHostsAnyCaseAndPort) {
    for (const char* h : {"127.0.0.1", "127.0.0.1:1", "localhost", "LOCALHOST:8765", "LocalHost"}) {
        EXPECT_EQ(call(req("GET", "/", h)).status, 200) << h;
    }
}

TEST(UiRouter, HostGuardRunsBeforePathAndMethod) {
    EXPECT_EQ(call(req("GET", "/nope", "evil.com")).status, 403);
    EXPECT_EQ(call(req("POST", "/", "evil.com")).status, 403);
    EXPECT_EQ(call(req("GET", "/nope", "")).status, 400);
}

TEST(UiRouter, ResponseIsDeterministic) {
    HttpResponse a = call(req("GET", "/"));
    HttpResponse b = call(req("GET", "/"));
    EXPECT_EQ(serializeResponse(a), serializeResponse(b));
}

// ---- 12.2: /execute ----

TEST(UiRouter, ExecuteScriptShapeAndResults) {
    lusql::Engine e = lusql::Engine::inMemory();
    HttpResponse r = callOn(e, post("/execute", "CREATE TABLE t (a INTEGER);\n"
                                                "INSERT INTO t VALUES (1),(NULL);\n"
                                                "SELECT a FROM t;"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.contentType, "application/json; charset=utf-8");
    EXPECT_EQ(r.body,
              R"j({"results":[{"sql":"CREATE TABLE t (a INTEGER)","start":{"line":1,"column":1},)j"
              R"("result":{"type":"ok"}},)"
              R"j({"sql":"INSERT INTO t VALUES (1),(NULL)","start":{"line":2,"column":1},)j"
              R"("result":{"type":"affected","count":2}},)"
              R"({"sql":"SELECT a FROM t","start":{"line":3,"column":1},)"
              R"("result":{"type":"rows","columns":[{"name":"a","type":"INTEGER"}],)"
              R"("rows":[["1"],[null]],"rowCount":2,"truncated":false}}]})");
}

TEST(UiRouter, ExecuteEmptyOrCommentOnlyBodyGivesEmptyResults) {
    for (const char* body : {"", "   \n ", "-- just a comment", "-- a\n-- b\n", ";;"}) {
        lusql::Engine e = lusql::Engine::inMemory();
        HttpResponse r = callOn(e, post("/execute", body));
        EXPECT_EQ(r.status, 200) << body;
        EXPECT_EQ(r.body, R"({"results":[]})") << body;
    }
}

TEST(UiRouter, ExecuteErrorInMiddleDoesNotStopScript) {
    lusql::Engine e = lusql::Engine::inMemory();
    HttpResponse r = callOn(e, post("/execute", "CREATE TABLE t (a INTEGER);\n"
                                                "SELECT * FROM missing;\n"
                                                "INSERT INTO t VALUES (7);"));
    EXPECT_EQ(r.status, 200);
    EXPECT_NE(r.body.find(R"("result":{"type":"error","error":{"kind":"unknown_table")"),
              std::string::npos)
        << r.body;
    // Treća naredba se ipak izvršila.
    EXPECT_NE(r.body.find(R"("result":{"type":"affected","count":1}})"), std::string::npos)
        << r.body;
    auto rows = callOn(e, post("/execute", "SELECT a FROM t"));
    EXPECT_NE(rows.body.find(R"("rows":[["7"]])"), std::string::npos) << rows.body;
}

TEST(UiRouter, ExecuteErrorPositionIsAbsoluteInBody) {
    lusql::Engine e = lusql::Engine::inMemory();
    HttpResponse r = callOn(e, post("/execute", "SELECT 1;\n\nSELECT FROM ;"));
    EXPECT_EQ(r.status, 200);
    EXPECT_NE(r.body.find(R"("start":{"line":3,"column":1})"), std::string::npos) << r.body;
    EXPECT_NE(r.body.find(R"("kind":"parse")"), std::string::npos) << r.body;
    EXPECT_NE(r.body.find(R"("pos":{"line":3,)"), std::string::npos) << r.body;
}

TEST(UiRouter, ExecuteIsDeterministic) {
    lusql::Engine e = fixtureEngine();
    HttpResponse a = callOn(e, post("/execute", "SELECT * FROM users ORDER BY id"));
    HttpResponse b = callOn(e, post("/execute", "SELECT * FROM users ORDER BY id"));
    EXPECT_EQ(a.status, 200);
    EXPECT_EQ(serializeResponse(a), serializeResponse(b));
    EXPECT_EQ(a.body, b.body);
}

TEST(UiRouter, ExecuteNullAndTripleLogicOverHttp) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, post("/execute", "SELECT id FROM users WHERE age <> 30"));
    EXPECT_NE(r.body.find(R"("rows":[["3"]],"rowCount":1)"), std::string::npos) << r.body;
}

// ---- 12.2: /plan ----

TEST(UiRouter, PlanSelect) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, post("/plan", "SELECT * FROM users WHERE id = 1"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body.rfind(R"({"type":"plan","plan":")", 0), 0u) << r.body;
    EXPECT_NE(r.body.find("users"), std::string::npos);
}

TEST(UiRouter, PlanDoesNotExecute) {
    lusql::Engine e = fixtureEngine();
    callOn(e, post("/plan", "DELETE FROM users"));
    HttpResponse r = callOn(e, post("/execute", "SELECT id FROM users"));
    EXPECT_NE(r.body.find(R"("rowCount":3)"), std::string::npos) << r.body;
}

TEST(UiRouter, PlanOfValidInsertIsUnsupportedError200) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, post("/plan", "INSERT INTO users VALUES (9,'X',1,1)"));
    EXPECT_EQ(r.status, 200);
    EXPECT_NE(r.body.find(R"({"type":"error","error":{"kind":"unsupported")"), std::string::npos)
        << r.body;
}

TEST(UiRouter, PlanOfInvalidInsertIsValueCountNotUnsupported) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, post("/plan", "INSERT INTO users VALUES (1)"));
    EXPECT_EQ(r.status, 200);
    EXPECT_NE(r.body.find(R"("kind":"value_count")"), std::string::npos) << r.body;
}

TEST(UiRouter, PlanRequiresExactlyOneStatement) {
    const char* const expected =
        R"({"error":{"kind":"request","message":"plan takes exactly one statement","pos":null}})";
    for (const char* body : {"", "-- only comment", "SELECT 1; SELECT 2;"}) {
        lusql::Engine e = fixtureEngine();
        HttpResponse r = callOn(e, post("/plan", body));
        EXPECT_EQ(r.status, 400) << body;
        EXPECT_EQ(r.body, expected) << body;
    }
}

TEST(UiRouter, PlanSyntaxErrorIs200WithErrorType) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, post("/plan", "SELECT FROM"));
    EXPECT_EQ(r.status, 200);
    EXPECT_NE(r.body.find(R"({"type":"error","error":{"kind":"parse")"), std::string::npos)
        << r.body;
}

// ---- 12.2: /tables, /schema, /stats ----

TEST(UiRouter, TablesEmptyAndSorted) {
    lusql::Engine e = lusql::Engine::inMemory();
    EXPECT_EQ(callOn(e, get("/tables")).body, R"({"tables":[]})");
    ASSERT_FALSE(std::holds_alternative<lusql::Error>(e.execute("CREATE TABLE Zeta (a INTEGER)")));
    ASSERT_FALSE(std::holds_alternative<lusql::Error>(e.execute("CREATE TABLE alpha (a INTEGER)")));
    HttpResponse r = callOn(e, get("/tables"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body, R"({"tables":["alpha","Zeta"]})");
}

TEST(UiRouter, SchemaShape) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, get("/schema", "t=users"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body, R"({"name":"users","columns":[{"name":"id","type":"INTEGER"},)"
                      R"({"name":"name","type":"TEXT"},{"name":"age","type":"INTEGER"},)"
                      R"({"name":"city_id","type":"INTEGER"}],)"
                      R"("indexes":[{"name":"ix_id","column":"id","kind":"HASH"}]})");
}

TEST(UiRouter, SchemaNameComesFromSchemaNotFromQuery) {
    lusql::Engine e = fixtureEngine();
    for (const char* q : {"t=USERS", "t=%75sers", "t=users&t=nope", "t=UsErS&x=1"}) {
        HttpResponse r = callOn(e, get("/schema", q));
        EXPECT_EQ(r.status, 200) << q;
        EXPECT_EQ(r.body.rfind(R"({"name":"users",)", 0), 0u) << q << " " << r.body;
    }
}

TEST(UiRouter, SchemaFirstRepeatedParamWins) {
    lusql::Engine e = fixtureEngine();
    EXPECT_EQ(callOn(e, get("/schema", "t=nope&t=users")).status, 404);
}

TEST(UiRouter, SchemaMissingParamIs400) {
    lusql::Engine e = fixtureEngine();
    for (const char* q : {"", "x=1", "tt=users"}) {
        HttpResponse r = callOn(e, get("/schema", q));
        EXPECT_EQ(r.status, 400) << q;
        EXPECT_NE(r.body.find(R"("kind":"request")"), std::string::npos) << q;
    }
}

TEST(UiRouter, SchemaMalformedPercentIs400) {
    lusql::Engine e = fixtureEngine();
    EXPECT_EQ(callOn(e, get("/schema", "t=%zz")).status, 400);
}

TEST(UiRouter, SchemaUnknownTableIs404UnknownTable) {
    lusql::Engine e = fixtureEngine();
    HttpResponse r = callOn(e, get("/schema", "t=nope"));
    EXPECT_EQ(r.status, 404);
    EXPECT_EQ(r.body.rfind(R"({"error":{"kind":"unknown_table","message":")", 0), 0u) << r.body;
    EXPECT_NE(r.body.find(R"("pos":null}})"), std::string::npos) << r.body;
}

TEST(UiRouter, StatsInMemoryIsNullPool) {
    HttpResponse r = call(req("GET", "/stats"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body, R"({"pool":null})");
}

TEST(UiRouter, StatsPersistentIsPoolObject) {
    lusql::testutil::TempDir dir;
    lusql::Engine e = lusql::Engine::persistent(dir.path().string());
    ASSERT_FALSE(std::holds_alternative<lusql::Error>(e.execute("CREATE TABLE t (a INTEGER)")));
    HttpResponse r = callOn(e, get("/stats"));
    EXPECT_EQ(r.status, 200);
    EXPECT_EQ(r.body.rfind(R"({"pool":{"capacity":256,"resident":)", 0), 0u) << r.body;
    for (const char* k :
         {"\"maxResident\":", "\"dirty\":", "\"hits\":", "\"misses\":", "\"evictions\":"})
        EXPECT_NE(r.body.find(k), std::string::npos) << k;
}

TEST(UiRouter, ReadOnlyRoutesRejectOtherMethodsWithAllowGet) {
    for (const char* p : {"/tables", "/schema", "/stats"}) {
        for (const char* m : {"POST", "PUT", "DELETE"}) {
            HttpResponse r = call(req(m, p));
            EXPECT_EQ(r.status, 405) << m << " " << p;
            const std::string* allow = extra(r, "Allow");
            ASSERT_NE(allow, nullptr) << m << " " << p;
            EXPECT_EQ(*allow, "GET");
        }
    }
}

// ---- 12.2: guardovi ----

TEST(UiRouter, PostWithoutCsrfHeaderIs403) {
    for (const char* p : {"/execute", "/plan"}) {
        lusql::Engine e = fixtureEngine();
        HttpResponse r = callOn(e, post(p, "DELETE FROM users", false));
        EXPECT_EQ(r.status, 403) << p;
        EXPECT_EQ(r.body.rfind(R"({"error":{"kind":"request",)", 0), 0u) << r.body;
        // Ništa se nije izvršilo.
        HttpResponse c = callOn(e, post("/execute", "SELECT id FROM users"));
        EXPECT_NE(c.body.find(R"("rowCount":3)"), std::string::npos) << p;
    }
}

TEST(UiRouter, CsrfHeaderValueMustBeExactlyOne) {
    for (const char* v : {"0", "", "true", "1 ", "11"}) {
        HttpRequest r = req("POST", "/execute");
        r.headers.emplace_back("x-lusql-request", v);
        EXPECT_EQ(call(r).status, 403) << "'" << v << "'";
    }
}

TEST(UiRouter, GetOnPostRoutesIs405WithAllowPostBeforeCsrf) {
    for (const char* p : {"/execute", "/plan"}) {
        HttpResponse r = call(req("GET", p)); // bez CSRF zaglavlja: metoda se provjerava prva
        EXPECT_EQ(r.status, 405) << p;
        const std::string* allow = extra(r, "Allow");
        ASSERT_NE(allow, nullptr) << p;
        EXPECT_EQ(*allow, "POST");
        EXPECT_EQ(call(req("PUT", p)).status, 405) << p;
        EXPECT_EQ(call(req("DELETE", p)).status, 405) << p;
    }
}

TEST(UiRouter, GuardOrderHostPathMethodCsrf) {
    // Host prije svega.
    EXPECT_EQ(call(req("POST", "/execute", "evil.com")).status, 403);
    EXPECT_EQ(call(req("POST", "/nope", "evil.com")).status, 403);
    EXPECT_EQ(call(req("POST", "/execute", "")).status, 400);
    // Path prije metode i CSRF-a.
    EXPECT_EQ(call(req("POST", "/nope")).status, 404);
    // Metoda prije CSRF-a.
    EXPECT_EQ(call(req("GET", "/execute")).status, 405);
    // Tek onda CSRF.
    EXPECT_EQ(call(req("POST", "/execute")).status, 403);
    lusql::Engine e = lusql::Engine::inMemory();
    EXPECT_EQ(callOn(e, post("/execute", "")).status, 200);
}

TEST(UiRouter, ForeignHostIsRejectedOnEveryRoute) {
    for (const char* p : {"/tables", "/schema", "/stats", "/execute", "/plan"}) {
        HttpRequest r = post(p, "SELECT 1", true);
        r.headers.clear();
        r.headers.emplace_back("host", "evil.com");
        r.headers.emplace_back("x-lusql-request", "1");
        EXPECT_EQ(call(r).status, 403) << p;
    }
}

TEST(UiRouter, ErrorBodiesAreJsonWithRequestKind) {
    HttpResponse r = call(req("GET", "/nope"));
    EXPECT_EQ(r.body, R"({"error":{"kind":"request","message":"not found","pos":null}})");
    HttpResponse m = call(req("DELETE", "/tables"));
    EXPECT_EQ(m.body, R"({"error":{"kind":"request","message":"method not allowed","pos":null}})");
}
