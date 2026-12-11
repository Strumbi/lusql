#include "ui/server.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <utility>
#include <variant>

namespace lusql::ui {

namespace {

// RAII nad deskriptorom: ASan ne vidi curenje fd-ova, pa zatvaranje ne smije ovisiti o putanji.
class UniqueFd {
  public:
    explicit UniqueFd(int fd = -1) : fd_(fd) {}
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;
    UniqueFd(UniqueFd&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
    UniqueFd& operator=(UniqueFd&& o) noexcept {
        if (this != &o) {
            reset();
            fd_ = std::exchange(o.fd_, -1);
        }
        return *this;
    }
    ~UniqueFd() { reset(); }
    int get() const { return fd_; }
    int release() { return std::exchange(fd_, -1); }
    void reset() {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = -1;
    }

  private:
    int fd_;
};

// SOCK_CLOEXEC ne postoji na macOS-u, pa fcntl.
void setCloexec(int fd) {
    int flags = ::fcntl(fd, F_GETFD);
    if (flags >= 0)
        ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
}

void setTimeouts(int fd, int ms) {
    timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = static_cast<decltype(tv.tv_usec)>((ms % 1000) * 1000);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

// Šalje sve; false kod EPIPE/ECONNRESET/timeouta.
bool sendAll(int fd, const std::string& data) {
#ifdef MSG_NOSIGNAL
    constexpr int kFlags = MSG_NOSIGNAL;
#else
    constexpr int kFlags = 0;
#endif
    std::size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::send(fd, data.data() + off, data.size() - off, kFlags);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        off += static_cast<std::size_t>(n);
    }
    return true;
}

// Nakon odgovora: zatvori pisanje i kratko isprazni ulaz, inače bi close() s nepročitanim
// tijelom (npr. 413) poslao RST i klijent ne bi vidio odgovor.
void drain(int fd) {
    ::shutdown(fd, SHUT_WR);
    setTimeouts(fd, 200);
    char buf[4096];
    std::size_t total = 0;
    while (total < 64 * 1024) {
        ssize_t n = ::recv(fd, buf, sizeof buf, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        total += static_cast<std::size_t>(n);
    }
}

HttpResponse errorResponse(const HttpError& e) {
    HttpResponse r;
    r.status = e.status;
    // Poruke su naše fiksne ASCII poruke, bez znakova koje treba escapirati.
    const char* kind = e.status >= 500 ? "internal" : "request";
    r.body = std::string("{\"error\":{\"kind\":\"") + kind + "\",\"message\":\"" + e.message +
             "\",\"pos\":null}}";
    return r;
}

void handleConnection(UniqueFd conn, const Handler& handler, const HttpLimits& limits,
                      int ioTimeoutMs) {
    int fd = conn.get();
    setCloexec(fd);
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    setTimeouts(fd, ioTimeoutMs);

    std::string buffer;
    char chunk[16 * 1024];
    HttpResponse response;
    for (;;) {
        ParseOutcome outcome = parseRequest(buffer, limits);
        if (auto* err = std::get_if<HttpError>(&outcome)) {
            response = errorResponse(*err);
            break;
        }
        if (auto* parsed = std::get_if<ParsedRequest>(&outcome)) {
            try {
                response = handler(parsed->request);
            } catch (...) {
                response = errorResponse({500, "internal error"});
            }
            break;
        }
        ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return; // zatvoreno ili timeout: bez odgovora
        buffer.append(chunk, static_cast<std::size_t>(n));
    }
    if (sendAll(fd, serializeResponse(response)))
        drain(fd);
}

} // namespace

HttpServer::HttpServer(int fd, std::uint16_t port, HttpLimits limits, int ioTimeoutMs)
    : fd_(fd), port_(port), limits_(limits), ioTimeoutMs_(ioTimeoutMs) {}

HttpServer::HttpServer(HttpServer&& o) noexcept
    : fd_(std::exchange(o.fd_, -1)), port_(o.port_), limits_(o.limits_),
      ioTimeoutMs_(o.ioTimeoutMs_) {}

HttpServer& HttpServer::operator=(HttpServer&& o) noexcept {
    if (this != &o) {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = std::exchange(o.fd_, -1);
        port_ = o.port_;
        limits_ = o.limits_;
        ioTimeoutMs_ = o.ioTimeoutMs_;
    }
    return *this;
}

HttpServer::~HttpServer() {
    if (fd_ >= 0)
        ::close(fd_);
}

HttpServer HttpServer::listen(std::uint16_t port, HttpLimits limits, int ioTimeoutMs) {
    auto fail = [&](int err) {
        return ServerError("cannot listen on 127.0.0.1:" + std::to_string(port) + ": " +
                           std::strerror(err));
    };
    UniqueFd fd(::socket(AF_INET, SOCK_STREAM, 0));
    if (fd.get() < 0)
        throw fail(errno);
    setCloexec(fd.get());
    int one = 1;
    ::setsockopt(fd.get(), SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::bind(fd.get(), reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0)
        throw fail(errno);
    if (::listen(fd.get(), 16) < 0)
        throw fail(errno);

    sockaddr_in bound{};
    socklen_t len = sizeof bound;
    if (::getsockname(fd.get(), reinterpret_cast<sockaddr*>(&bound), &len) < 0)
        throw fail(errno);
    return HttpServer(fd.release(), ntohs(bound.sin_port), limits, ioTimeoutMs);
}

std::string HttpServer::bindAddress() const {
    sockaddr_in a{};
    socklen_t len = sizeof a;
    if (fd_ < 0 || ::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &len) < 0 ||
        a.sin_family != AF_INET)
        return {};
    char buf[INET_ADDRSTRLEN] = {};
    if (!::inet_ntop(AF_INET, &a.sin_addr, buf, sizeof buf))
        return {};
    return buf;
}

bool HttpServer::serveOne(const Handler& h, int waitMs) {
    pollfd p{};
    p.fd = fd_;
    p.events = POLLIN;
    int r = ::poll(&p, 1, waitMs);
    if (r <= 0 || (p.revents & POLLIN) == 0)
        return false; // timeout ili signal (EINTR)
    UniqueFd conn(::accept(fd_, nullptr, nullptr));
    if (conn.get() < 0)
        return false;
    handleConnection(std::move(conn), h, limits_, ioTimeoutMs_);
    return true;
}

} // namespace lusql::ui
