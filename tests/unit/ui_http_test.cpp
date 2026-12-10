// Korak 12.1: HTTP parser i serijalizacija odgovora (src/ui/http.h). Čisti testovi, bez socketa.
#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <variant>

#include "ui/http.h"

namespace {

using namespace lusql::ui;

const HttpError* asError(const ParseOutcome& o) {
    return std::get_if<HttpError>(&o);
}
const ParsedRequest* asParsed(const ParseOutcome& o) {
    return std::get_if<ParsedRequest>(&o);
}
bool incomplete(const ParseOutcome& o) {
    return std::holds_alternative<ParseIncomplete>(o);
}

int statusOf(std::string_view raw, const HttpLimits& lim = {}) {
    auto o = parseRequest(raw, lim);
    const HttpError* e = asError(o);
    return e ? e->status : 0;
}

const char* const kGet = "GET /tables?x=1 HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: */*\r\n\r\n";
const char* const kPost =
    "POST /execute HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 11\r\n\r\nSELECT 1;\r\n";

} // namespace

TEST(UiHttp, ParsesGetWithoutBody) {
    auto o = parseRequest(kGet);
    const ParsedRequest* p = asParsed(o);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->request.method, "GET");
    EXPECT_EQ(p->request.target, "/tables?x=1");
    EXPECT_EQ(p->request.path, "/tables");
    EXPECT_EQ(p->request.query, "x=1");
    EXPECT_EQ(p->request.version, "HTTP/1.1");
    EXPECT_TRUE(p->request.body.empty());
    EXPECT_EQ(p->consumed, std::string_view(kGet).size());
}

TEST(UiHttp, ParsesPostWithBody) {
    auto o = parseRequest(kPost);
    const ParsedRequest* p = asParsed(o);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->request.method, "POST");
    EXPECT_EQ(p->request.path, "/execute");
    EXPECT_EQ(p->request.query, "");
    EXPECT_EQ(p->request.body, "SELECT 1;\r\n");
    EXPECT_EQ(p->consumed, std::string_view(kPost).size());
}

TEST(UiHttp, Http10IsAccepted) {
    auto o = parseRequest("GET / HTTP/1.0\r\nHost: localhost\r\n\r\n");
    ASSERT_NE(asParsed(o), nullptr);
    EXPECT_EQ(asParsed(o)->request.version, "HTTP/1.0");
}

TEST(UiHttp, EverySplitPointGivesIncompleteThenSameRequest) {
    for (const char* raw : {kGet, kPost}) {
        std::string_view full(raw);
        auto whole = parseRequest(full);
        ASSERT_NE(asParsed(whole), nullptr);
        for (std::size_t i = 0; i < full.size(); ++i) {
            auto o = parseRequest(full.substr(0, i));
            EXPECT_TRUE(incomplete(o)) << "prefiks duljine " << i << " od " << full.size();
        }
        auto again = parseRequest(full);
        ASSERT_NE(asParsed(again), nullptr);
        EXPECT_EQ(asParsed(again)->request.body, asParsed(whole)->request.body);
        EXPECT_EQ(asParsed(again)->consumed, asParsed(whole)->consumed);
    }
}

TEST(UiHttp, HeaderNamesAreLowercaseAndValuesTrimmed) {
    auto o = parseRequest("GET / HTTP/1.1\r\nHOST:   127.0.0.1 \t\r\nX-My-Header:\tv  v \r\n\r\n");
    const ParsedRequest* p = asParsed(o);
    ASSERT_NE(p, nullptr);
    ASSERT_NE(p->request.header("host"), nullptr);
    EXPECT_EQ(*p->request.header("host"), "127.0.0.1");
    ASSERT_NE(p->request.header("x-my-header"), nullptr);
    EXPECT_EQ(*p->request.header("x-my-header"), "v  v");
    EXPECT_EQ(p->request.header("Host"), nullptr); // lookup prima lowercase ime
    EXPECT_EQ(p->request.header("nope"), nullptr);
}

TEST(UiHttp, HeaderLookupReturnsFirst) {
    auto o = parseRequest("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n");
    ASSERT_NE(asParsed(o), nullptr);
    EXPECT_EQ(*asParsed(o)->request.header("host"), "a");
}

TEST(UiHttp, ExtraBytesAfterBodyAreNotInBody) {
    std::string raw = "POST /x HTTP/1.1\r\nContent-Length: 3\r\n\r\nabcGET / HTTP/1.1\r\n\r\n";
    auto o = parseRequest(raw);
    const ParsedRequest* p = asParsed(o);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->request.body, "abc");
    EXPECT_LT(p->consumed, raw.size());
}

TEST(UiHttp, PostWithoutContentLengthIs411) {
    EXPECT_EQ(statusOf("POST /execute HTTP/1.1\r\nHost: x\r\n\r\n"), 411);
}

TEST(UiHttp, GetWithoutContentLengthIsFine) {
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\nHost: x\r\n\r\n"), 0);
}

TEST(UiHttp, OtherMethodsWithoutContentLengthAreParsedNot411) {
    // Router vraća 405; parser prihvaća svaki valjan token.
    for (const char* m : {"DELETE", "PUT", "OPTIONS", "HEAD", "PATCH", "FOO"}) {
        std::string raw = std::string(m) + " /execute HTTP/1.1\r\nHost: x\r\n\r\n";
        auto o = parseRequest(raw);
        ASSERT_NE(asParsed(o), nullptr) << m;
        EXPECT_EQ(asParsed(o)->request.method, m);
    }
}

TEST(UiHttp, InvalidContentLengthIs400) {
    for (const char* v : {"-1", "+1", "1a", "", " ", "1 2", "0x10", "1.5"}) {
        std::string raw = std::string("POST /x HTTP/1.1\r\nContent-Length: ") + v + "\r\n\r\n";
        EXPECT_EQ(statusOf(raw), 400) << "'" << v << "'";
    }
}

TEST(UiHttp, HugeContentLengthIs400) {
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 99999999999999999999\r\n\r\n"), 400);
    // Točno 20 znamenki, pa 19 znamenki koje prelaze limit tijela (413, a ne 400).
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 10000000000000000000\r\n\r\n"), 400);
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 9999999999999999999\r\n\r\n"), 413);
}

TEST(UiHttp, ConflictingContentLengthIs400) {
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 3\r\nContent-Length: 4\r\n\r\nabc"),
              400);
}

TEST(UiHttp, DuplicateEqualContentLengthIsAllowed) {
    auto o = parseRequest("POST /x HTTP/1.1\r\nContent-Length: 3\r\nContent-Length: 3\r\n\r\nabc");
    const ParsedRequest* p = asParsed(o);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->request.body, "abc");
}

TEST(UiHttp, BodyOverLimitIs413WithoutBodyInBuffer) {
    HttpLimits lim;
    lim.maxBodyBytes = 10;
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 11\r\n\r\n", lim), 413);
    // Na granici prolazi (ali čeka tijelo).
    auto o = parseRequest("POST /x HTTP/1.1\r\nContent-Length: 10\r\n\r\n", lim);
    EXPECT_TRUE(incomplete(o));
    // 413 dolazi i kad je tijelo djelomično stiglo.
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nContent-Length: 11\r\n\r\nabc", lim), 413);
}

TEST(UiHttp, HeaderTooLargeWithoutTerminatorIs431) {
    std::string raw = "GET / HTTP/1.1\r\nX: ";
    raw.append(16 * 1024 + 1 - raw.size(), 'a');
    ASSERT_EQ(raw.size(), 16u * 1024 + 1);
    EXPECT_EQ(statusOf(raw), 431);
    // Točno na limitu bez terminatora: još čekamo.
    raw.pop_back();
    EXPECT_TRUE(incomplete(parseRequest(raw)));
}

TEST(UiHttp, HeaderTooLargeWithTerminatorIs431) {
    HttpLimits lim;
    lim.maxHeaderBytes = 40;
    // headerEnd + 4 == 41 > 40
    std::string raw = "GET / HTTP/1.1\r\nX: ";
    raw.append(41 - 4 - raw.size(), 'a');
    raw += "\r\n\r\n";
    ASSERT_EQ(raw.size(), 41u);
    EXPECT_EQ(statusOf(raw, lim), 431);
    // headerEnd + 4 == 40 prolazi.
    std::string ok = "GET / HTTP/1.1\r\nX: ";
    ok.append(40 - 4 - ok.size(), 'a');
    ok += "\r\n\r\n";
    ASSERT_EQ(ok.size(), 40u);
    EXPECT_EQ(statusOf(ok, lim), 0);
}

TEST(UiHttp, TransferEncodingIs501) {
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"), 501);
    EXPECT_EQ(statusOf("GET /x HTTP/1.1\r\ntransfer-encoding: identity\r\n\r\n"), 501);
}

TEST(UiHttp, TransferEncodingWinsOverContentLengthChecks) {
    // 501 dolazi prije provjere Content-Length (neispravan CL, i POST bez CL).
    EXPECT_EQ(
        statusOf("POST /x HTTP/1.1\r\nTransfer-Encoding: chunked\r\nContent-Length: abc\r\n\r\n"),
        501);
    EXPECT_EQ(statusOf("POST /x HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"), 501);
}

TEST(UiHttp, BareLfIs400Immediately) {
    EXPECT_EQ(statusOf("GET / HTTP/1.1\nHost: x\n\n"), 400);
    EXPECT_EQ(statusOf("GET / HTTP/1.1\nHost: x\n"), 400); // ne čeka terminator, ni 431
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\nHost: x\nY: z\r\n\r\n"), 400);
}

TEST(UiHttp, MalformedRequestLineIs400) {
    for (const char* raw : {
             "GET /\r\n\r\n",                  // nema verzije
             "GET\r\n\r\n",                    // samo metoda
             "\r\n\r\n",                       // prazno
             "GET  / HTTP/1.1\r\n\r\n",        // dva razmaka
             "GET / HTTP/1.1 \r\n\r\n",        // razmak na kraju
             "GET / HTTP/1.1 extra\r\n\r\n",   // četiri dijela
             " GET / HTTP/1.1\r\n\r\n",        // vodeći razmak
             "GET / HTTP/2.0\r\n\r\n",         // verzija
             "GET / HTTP/1.2\r\n\r\n",         //
             "GET / http/1.1\r\n\r\n",         // case-sensitive
             "GET / HTTP/1\r\n\r\n",           //
             "G(T / HTTP/1.1\r\n\r\n",         // neispravan token metode
             "GET http://a/ HTTP/1.1\r\n\r\n", // absolute-form
             "GET x HTTP/1.1\r\n\r\n",         // target bez '/'
             "CONNECT a:80 HTTP/1.1\r\n\r\n",  // authority-form
             "GET * HTTP/1.1\r\n\r\n",         // asterisk-form
         }) {
        EXPECT_EQ(statusOf(raw), 400) << raw;
    }
}

TEST(UiHttp, TargetWithControlCharIs400) {
    EXPECT_EQ(statusOf(std::string("GET /a\x01z HTTP/1.1\r\n\r\n")), 400);
    EXPECT_EQ(statusOf(std::string("GET /a\tz HTTP/1.1\r\n\r\n")), 400);
    EXPECT_EQ(statusOf(std::string("GET /a\x7f HTTP/1.1\r\n\r\n")), 400);
}

TEST(UiHttp, MalformedHeaderLinesAre400) {
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\nNoColonHere\r\n\r\n"), 400);
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\n: value\r\n\r\n"), 400);     // prazno ime
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\nBad Name: v\r\n\r\n"), 400); // razmak u imenu
    EXPECT_EQ(statusOf("GET / HTTP/1.1\r\nHost : v\r\n\r\n"), 400);    // razmak prije ':'
}

TEST(UiHttp, EmptyHeaderValueIsAllowed) {
    auto o = parseRequest("GET / HTTP/1.1\r\nX-Empty:\r\n\r\n");
    ASSERT_NE(asParsed(o), nullptr);
    ASSERT_NE(asParsed(o)->request.header("x-empty"), nullptr);
    EXPECT_EQ(*asParsed(o)->request.header("x-empty"), "");
}

TEST(UiHttp, ReasonPhrases) {
    EXPECT_EQ(reasonPhrase(200), "OK");
    EXPECT_EQ(reasonPhrase(400), "Bad Request");
    EXPECT_EQ(reasonPhrase(403), "Forbidden");
    EXPECT_EQ(reasonPhrase(404), "Not Found");
    EXPECT_EQ(reasonPhrase(405), "Method Not Allowed");
    EXPECT_EQ(reasonPhrase(411), "Length Required");
    EXPECT_EQ(reasonPhrase(413), "Payload Too Large");
    EXPECT_EQ(reasonPhrase(431), "Request Header Fields Too Large");
    EXPECT_EQ(reasonPhrase(500), "Internal Server Error");
    EXPECT_EQ(reasonPhrase(501), "Not Implemented");
    EXPECT_EQ(reasonPhrase(418), "Error");
    EXPECT_EQ(reasonPhrase(0), "Error");
}

TEST(UiHttp, SerializeResponse200ExactBytes) {
    HttpResponse r;
    r.body = "{\"a\":1}";
    EXPECT_EQ(serializeResponse(r), "HTTP/1.1 200 OK\r\n"
                                    "Content-Type: application/json; charset=utf-8\r\n"
                                    "Content-Length: 7\r\n"
                                    "Connection: close\r\n"
                                    "Cache-Control: no-store\r\n"
                                    "X-Content-Type-Options: nosniff\r\n"
                                    "\r\n"
                                    "{\"a\":1}");
}

TEST(UiHttp, SerializeResponse405WithAllowExactBytes) {
    HttpResponse r;
    r.status = 405;
    r.contentType = "text/plain";
    r.body = "no";
    r.extraHeaders.emplace_back("Allow", "GET");
    EXPECT_EQ(serializeResponse(r), "HTTP/1.1 405 Method Not Allowed\r\n"
                                    "Content-Type: text/plain\r\n"
                                    "Content-Length: 2\r\n"
                                    "Connection: close\r\n"
                                    "Cache-Control: no-store\r\n"
                                    "X-Content-Type-Options: nosniff\r\n"
                                    "Allow: GET\r\n"
                                    "\r\n"
                                    "no");
}

TEST(UiHttp, SerializeResponseEmptyBodyAndMultipleExtras) {
    HttpResponse r;
    r.status = 418;
    r.extraHeaders.emplace_back("A", "1");
    r.extraHeaders.emplace_back("B", "2");
    EXPECT_EQ(serializeResponse(r), "HTTP/1.1 418 Error\r\n"
                                    "Content-Type: application/json; charset=utf-8\r\n"
                                    "Content-Length: 0\r\n"
                                    "Connection: close\r\n"
                                    "Cache-Control: no-store\r\n"
                                    "X-Content-Type-Options: nosniff\r\n"
                                    "A: 1\r\n"
                                    "B: 2\r\n"
                                    "\r\n");
}

TEST(UiHttp, ContentLengthCountsBytesNotCharacters) {
    HttpResponse r;
    r.body = "šđ"; // 4 bajta
    EXPECT_NE(serializeResponse(r).find("Content-Length: 4\r\n"), std::string::npos);
}
