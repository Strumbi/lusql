#include "ui/http.h"

#include <cctype>
#include <cstdint>

namespace lusql::ui {

namespace {

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

std::string_view trimOws(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
        s.remove_suffix(1);
    return s;
}

bool isTokenChar(char c) {
    unsigned char u = static_cast<unsigned char>(c);
    if (std::isalnum(u))
        return true;
    switch (c) {
    case '!':
    case '#':
    case '$':
    case '%':
    case '&':
    case '\'':
    case '*':
    case '+':
    case '-':
    case '.':
    case '^':
    case '_':
    case '`':
    case '|':
    case '~':
        return true;
    default:
        return false;
    }
}

// Postoji li '\n' kojem ne prethodi '\r'.
bool hasBareLf(std::string_view s) {
    for (std::size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r'))
            return true;
    return false;
}

int hexVal(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

} // namespace

const std::string* HttpRequest::header(std::string_view lowerName) const {
    for (const auto& h : headers)
        if (h.first == lowerName)
            return &h.second;
    return nullptr;
}

ParseOutcome parseRequest(std::string_view buffer, const HttpLimits& limits) {
    std::size_t headerEnd = buffer.find("\r\n\r\n");
    if (headerEnd == std::string_view::npos) {
        if (hasBareLf(buffer))
            return HttpError{400, "line endings must be CRLF"};
        if (buffer.size() > limits.maxHeaderBytes)
            return HttpError{431, "request header too large"};
        return ParseIncomplete{};
    }
    if (headerEnd + 4 > limits.maxHeaderBytes)
        return HttpError{431, "request header too large"};

    std::string_view head = buffer.substr(0, headerEnd);
    if (hasBareLf(head))
        return HttpError{400, "line endings must be CRLF"};

    HttpRequest req;
    // Request line.
    std::size_t lineEnd = head.find("\r\n");
    std::string_view line = head.substr(0, lineEnd);
    std::size_t sp1 = line.find(' ');
    std::size_t sp2 = sp1 == std::string_view::npos ? sp1 : line.find(' ', sp1 + 1);
    if (sp1 == std::string_view::npos || sp2 == std::string_view::npos)
        return HttpError{400, "malformed request line"};
    std::string_view method = line.substr(0, sp1);
    std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string_view version = line.substr(sp2 + 1);
    if (method.empty())
        return HttpError{400, "malformed request line"};
    for (char c : method)
        if (!isTokenChar(c))
            return HttpError{400, "malformed method"};
    if (target.empty() || target[0] != '/')
        return HttpError{400, "target must start with '/'"};
    for (char c : target)
        if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
            return HttpError{400, "malformed target"};
    if (version != "HTTP/1.1" && version != "HTTP/1.0")
        return HttpError{400, "unsupported HTTP version"};
    req.method = std::string(method);
    req.target = std::string(target);
    req.version = std::string(version);
    std::size_t q = target.find('?');
    req.path = std::string(target.substr(0, q));
    if (q != std::string_view::npos)
        req.query = std::string(target.substr(q + 1));

    // Zaglavlja.
    std::size_t pos = lineEnd == std::string_view::npos ? head.size() : lineEnd + 2;
    while (pos < head.size()) {
        std::size_t e = head.find("\r\n", pos);
        std::string_view h = head.substr(pos, e == std::string_view::npos ? e : e - pos);
        pos = e == std::string_view::npos ? head.size() : e + 2;
        std::size_t colon = h.find(':');
        if (colon == std::string_view::npos || colon == 0)
            return HttpError{400, "malformed header line"};
        std::string_view name = h.substr(0, colon);
        for (char c : name)
            if (!isTokenChar(c))
                return HttpError{400, "malformed header name"};
        req.headers.emplace_back(lower(name), std::string(trimOws(h.substr(colon + 1))));
    }

    if (req.header("transfer-encoding"))
        return HttpError{501, "Transfer-Encoding is not supported"};

    // Content-Length: samo znamenke, bez overflowa, svi primjerci jednaki.
    std::optional<std::uint64_t> contentLength;
    for (const auto& h : req.headers) {
        if (h.first != "content-length")
            continue;
        const std::string& v = h.second;
        if (v.empty() || v.size() > 19)
            return HttpError{400, "invalid Content-Length"};
        std::uint64_t n = 0;
        for (char c : v) {
            if (c < '0' || c > '9')
                return HttpError{400, "invalid Content-Length"};
            n = n * 10 + static_cast<std::uint64_t>(c - '0');
        }
        if (contentLength && *contentLength != n)
            return HttpError{400, "conflicting Content-Length headers"};
        contentLength = n;
    }
    if (!contentLength && req.method == "POST")
        return HttpError{411, "Content-Length required"};
    std::uint64_t bodyLen = contentLength.value_or(0);
    if (bodyLen > limits.maxBodyBytes)
        return HttpError{413, "request body too large"};

    std::size_t bodyStart = headerEnd + 4;
    if (buffer.size() - bodyStart < bodyLen)
        return ParseIncomplete{};
    req.body = std::string(buffer.substr(bodyStart, static_cast<std::size_t>(bodyLen)));
    return ParsedRequest{std::move(req), bodyStart + static_cast<std::size_t>(bodyLen)};
}

std::string_view reasonPhrase(int status) noexcept {
    switch (status) {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 411:
        return "Length Required";
    case 413:
        return "Payload Too Large";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 501:
        return "Not Implemented";
    default:
        return "Error";
    }
}

std::string serializeResponse(const HttpResponse& r) {
    std::string out = "HTTP/1.1 ";
    out += std::to_string(r.status);
    out += ' ';
    out += reasonPhrase(r.status);
    out += "\r\nContent-Type: ";
    out += r.contentType;
    out += "\r\nContent-Length: ";
    out += std::to_string(r.body.size());
    out +=
        "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n";
    for (const auto& h : r.extraHeaders) {
        out += h.first;
        out += ": ";
        out += h.second;
        out += "\r\n";
    }
    out += "\r\n";
    out += r.body;
    return out;
}

std::optional<std::string> percentDecode(std::string_view s, bool plusIsSpace) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '%') {
            if (i + 2 >= s.size())
                return std::nullopt; // odrezan %XX
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi < 0 || lo < 0)
                return std::nullopt;
            out.push_back(static_cast<char>(hi * 16 + lo));
            i += 2;
        } else if (c == '+' && plusIsSpace) {
            out.push_back(' ');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::optional<std::vector<std::pair<std::string, std::string>>> parseQuery(std::string_view q) {
    std::vector<std::pair<std::string, std::string>> out;
    std::size_t pos = 0;
    while (pos <= q.size()) {
        std::size_t amp = q.find('&', pos);
        std::string_view part = q.substr(pos, amp == std::string_view::npos ? amp : amp - pos);
        pos = amp == std::string_view::npos ? q.size() + 1 : amp + 1;
        if (part.empty())
            continue;
        std::size_t eq = part.find('=');
        std::string_view k = part.substr(0, eq);
        std::string_view v =
            eq == std::string_view::npos ? std::string_view{} : part.substr(eq + 1);
        auto dk = percentDecode(k, true);
        auto dv = percentDecode(v, true);
        if (!dk || !dv)
            return std::nullopt;
        out.emplace_back(std::move(*dk), std::move(*dv));
    }
    return out;
}

} // namespace lusql::ui
