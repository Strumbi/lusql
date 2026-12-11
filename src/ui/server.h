#pragma once

// Minimalni HTTP server nad POSIX socketima (korak 12.1). Jedan thread, jedna konekcija odjednom,
// jedan zahtjev po konekciji (Connection: close). Sluša samo 127.0.0.1. Ne zna za Engine: prima
// Handler, pa se testira sa stub handlerom. Ne mijenja dispoziciju signala (SIGPIPE se rješava
// po socketu).

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>

#include "ui/http.h"

namespace lusql::ui {

using Handler = std::function<HttpResponse(const HttpRequest&)>;

class ServerError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

class HttpServer {
  public:
    // Baca ServerError ("cannot listen on 127.0.0.1:<port>: <strerror>"). Port 0 = bilo koji
    // slobodan.
    static HttpServer listen(std::uint16_t port, HttpLimits limits = {}, int ioTimeoutMs = 5000);

    // Stvarni port (getsockname), bitno za port 0.
    std::uint16_t port() const noexcept { return port_; }

    // Adresa na kojoj listen socket stvarno sluša (getsockname na živom fd-u), dotted-quad, npr.
    // "127.0.0.1". Prazan string ako se ne može dohvatiti. Dokaz da server ne sluša na 0.0.0.0.
    std::string bindAddress() const;

    // Čeka najviše waitMs na konekciju pa je obradi (čita zahtjev, zove handler, šalje odgovor,
    // zatvara). false = nije bilo konekcije (timeout ili prekid signalom).
    bool serveOne(const Handler& h, int waitMs);

    HttpServer(HttpServer&&) noexcept;
    HttpServer& operator=(HttpServer&&) noexcept;
    ~HttpServer(); // zatvara fd
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

  private:
    HttpServer(int fd, std::uint16_t port, HttpLimits limits, int ioTimeoutMs);

    int fd_ = -1;
    std::uint16_t port_ = 0;
    HttpLimits limits_;
    int ioTimeoutMs_ = 5000;
};

} // namespace lusql::ui
