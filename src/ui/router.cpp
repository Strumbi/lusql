#include "ui/router.h"

#include <cctype>
#include <string>

#include "ui/json.h"

namespace lusql::ui {

namespace {

// Privremeni HTML; zamjenjuje ga ugrađeni index.html u koraku 12.2.
constexpr const char* kPlaceholderHtml =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>lusql</title></head>"
    "<body><h1>lusql</h1><p>web console</p></body></html>\n";

HttpResponse jsonError(int status, std::string_view kind, std::string_view message) {
    JsonWriter w;
    w.beginObject()
        .key("error")
        .beginObject()
        .key("kind")
        .string(kind)
        .key("message")
        .string(message)
        .key("pos")
        .null()
        .endObject()
        .endObject();
    HttpResponse r;
    r.status = status;
    r.body = std::move(w).take();
    return r;
}

// Host guard (DNS rebinding): samo 127.0.0.1 i localhost, bez obzira na veličinu slova.
bool hostAllowed(const std::string& host) {
    std::string name = host.substr(0, host.find(':'));
    for (char& c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return name == "127.0.0.1" || name == "localhost";
}

} // namespace

HttpResponse handle(Engine& /*engine*/, const HttpRequest& req) {
    try {
        const std::string* host = req.header("host");
        if (!host)
            return jsonError(400, "request", "missing Host header");
        if (!hostAllowed(*host))
            return jsonError(403, "request", "forbidden Host");

        if (req.path == "/" || req.path == "/index.html") {
            if (req.method != "GET") {
                HttpResponse r = jsonError(405, "request", "method not allowed");
                r.extraHeaders.emplace_back("Allow", "GET");
                return r;
            }
            HttpResponse r;
            r.contentType = "text/html; charset=utf-8";
            r.body = kPlaceholderHtml;
            r.extraHeaders.emplace_back("Content-Security-Policy",
                                        "default-src 'none'; script-src 'unsafe-inline'; "
                                        "style-src 'unsafe-inline'; connect-src 'self'; "
                                        "img-src data:");
            return r;
        }
        return jsonError(404, "request", "not found");
    } catch (const std::exception& e) {
        return jsonError(500, "internal", std::string("internal error: ") + e.what());
    } catch (...) {
        return jsonError(500, "internal", "internal error");
    }
}

} // namespace lusql::ui
