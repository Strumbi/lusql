#include "ui/router.h"

#include <cctype>
#include <string>
#include <variant>
#include <vector>

#include "ui/assets.h"
#include "ui/serialize.h"

namespace lusql::ui {

namespace {

HttpResponse jsonError(int status, std::string_view kind, std::string_view message) {
    HttpResponse r;
    r.status = status;
    r.body = requestErrorJson(kind, message);
    return r;
}

HttpResponse jsonOk(std::string body) {
    HttpResponse r;
    r.body = std::move(body);
    return r;
}

HttpResponse methodNotAllowed(const char* allow) {
    HttpResponse r = jsonError(405, "request", "method not allowed");
    r.extraHeaders.emplace_back("Allow", allow);
    return r;
}

// Host guard (DNS rebinding): samo 127.0.0.1 i localhost, bez obzira na veličinu slova.
bool hostAllowed(const std::string& host) {
    std::string name = host.substr(0, host.find(':'));
    for (char& c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return name == "127.0.0.1" || name == "localhost";
}

// CSRF guard: POST mora nositi X-Lusql-Request: 1 (custom zaglavlje tjera preglednik na preflight).
bool csrfOk(const HttpRequest& req) {
    const std::string* h = req.header("x-lusql-request");
    return h && *h == "1";
}

HttpResponse handleExecute(Engine& engine, const HttpRequest& req) {
    const std::vector<StatementText> stmts = splitStatements(req.body);
    std::vector<Result> results;
    results.reserve(stmts.size());
    // Semantika runScript: greška ne prekida skriptu; pozicije su apsolutne u tijelu.
    for (const StatementText& s : stmts)
        results.push_back(engine.execute(s.text, s.start));
    return jsonOk(executeResponseJson(stmts, results));
}

HttpResponse handlePlan(Engine& engine, const HttpRequest& req) {
    const std::vector<StatementText> stmts = splitStatements(req.body);
    if (stmts.size() != 1)
        return jsonError(400, "request", "plan takes exactly one statement");
    return jsonOk(planJson(engine.explain(stmts[0].text, stmts[0].start)));
}

HttpResponse handleSchema(Engine& engine, const HttpRequest& req) {
    auto params = parseQuery(req.query);
    if (!params)
        return jsonError(400, "request", "malformed query string");
    const std::string* name = nullptr;
    for (const auto& [k, v] : *params) {
        if (k == "t") {
            name = &v; // ako se t ponovi, vrijedi prvi
            break;
        }
    }
    if (!name)
        return jsonError(400, "request", "missing query parameter t");
    OrError<TableInfo> info = engine.describe(*name);
    if (const auto* t = std::get_if<TableInfo>(&info))
        return jsonOk(tableInfoJson(*t));
    const Error& e = std::get<Error>(info);
    HttpResponse r;
    r.status = 404;
    r.body = requestErrorJson(errorKindName(e.kind), e.message);
    return r;
}

HttpResponse handleIndex() {
    HttpResponse r;
    r.contentType = "text/html; charset=utf-8";
    r.body = std::string(indexHtml());
    r.extraHeaders.emplace_back("Content-Security-Policy",
                                "default-src 'none'; script-src 'unsafe-inline'; "
                                "style-src 'unsafe-inline'; connect-src 'self'; "
                                "img-src data:");
    return r;
}

} // namespace

HttpResponse handle(Engine& engine, const HttpRequest& req) {
    try {
        const std::string* host = req.header("host");
        if (!host)
            return jsonError(400, "request", "missing Host header");
        if (!hostAllowed(*host))
            return jsonError(403, "request", "forbidden Host");

        const bool isGet = req.method == "GET";
        const bool isPost = req.method == "POST";

        if (req.path == "/" || req.path == "/index.html")
            return isGet ? handleIndex() : methodNotAllowed("GET");

        if (req.path == "/tables")
            return isGet ? jsonOk(tableListJson(engine.tables())) : methodNotAllowed("GET");
        if (req.path == "/schema")
            return isGet ? handleSchema(engine, req) : methodNotAllowed("GET");
        if (req.path == "/stats")
            return isGet ? jsonOk(statsJson(engine.storageStats())) : methodNotAllowed("GET");

        if (req.path == "/execute" || req.path == "/plan") {
            if (!isPost)
                return methodNotAllowed("POST");
            if (!csrfOk(req))
                return jsonError(403, "request", "missing X-Lusql-Request header");
            return req.path == "/execute" ? handleExecute(engine, req) : handlePlan(engine, req);
        }
        return jsonError(404, "request", "not found");
    } catch (const std::exception& e) {
        return jsonError(500, "internal", std::string("internal error: ") + e.what());
    } catch (...) {
        return jsonError(500, "internal", "internal error");
    }
}

} // namespace lusql::ui
