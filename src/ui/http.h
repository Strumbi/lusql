#pragma once

// Minimalni HTTP/1.x sloj (korak 12.1): inkrementalni parser zahtjeva i serijalizacija odgovora.
// Čist, bez socketa. Podržane metode GET i POST; jedna konekcija nosi jedan zahtjev.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace lusql::ui {

struct HttpLimits {
    std::size_t maxHeaderBytes = 16 * 1024;
    std::size_t maxBodyBytes = 4 * 1024 * 1024;
};

struct HttpRequest {
    std::string method, target, path, query, version;         // query = sirovi dio iza '?'
    std::vector<std::pair<std::string, std::string>> headers; // imena lowercase
    std::string body;
    // Vrijednost prvog zaglavlja s tim (lowercase) imenom ili nullptr.
    const std::string* header(std::string_view lowerName) const;
};

struct HttpResponse {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
    std::vector<std::pair<std::string, std::string>> extraHeaders; // npr. Allow
};

struct HttpError {
    int status;
    std::string message;
};
struct ParseIncomplete {};
struct ParsedRequest {
    HttpRequest request;
    std::size_t consumed;
};
using ParseOutcome = std::variant<ParseIncomplete, ParsedRequest, HttpError>;

// Parsira zahtjev iz (dosad primljenog) buffera. ParseIncomplete = treba još bajtova.
// Greške: 400 (sintaksa), 411 (POST bez Content-Length), 413 (tijelo preveliko),
// 431 (header preveliki), 501 (Transfer-Encoding).
ParseOutcome parseRequest(std::string_view buffer, const HttpLimits& limits = {});

// Fiksni redoslijed zaglavlja, vidi http.cpp.
std::string serializeResponse(const HttpResponse& r);

// 200, 400, 403, 404, 405, 411, 413, 431, 500, 501; za ostalo "Error".
std::string_view reasonPhrase(int status) noexcept;

// %XX dekodiranje; nullopt kod neispravnog '%'.
std::optional<std::string> percentDecode(std::string_view s, bool plusIsSpace);

// Dijeli "a=b&c=d" na dekodirane parove; nullopt kod neispravnog '%'.
std::optional<std::vector<std::pair<std::string, std::string>>> parseQuery(std::string_view q);

} // namespace lusql::ui
