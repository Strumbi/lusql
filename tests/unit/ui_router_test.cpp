// Korak 12.1: kostur routera (src/ui/router.h): GET / i /index.html, 404, 405, Host guard.
// Puni opseg (sve rute, CSRF guard) dolazi u koraku 12.2.
#include <gtest/gtest.h>

#include <string>

#include "lusql/engine.h"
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
