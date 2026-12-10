// Korak 12.1: HttpServer nad pravim socketima (src/ui/server.h). Jedan thread, bez fork-a:
// listen(0) -> test se sam spoji (backlog) -> send -> serveOne(stub) -> čitanje do EOF-a.
#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <string>

#include "ui/server.h"

namespace {

using namespace lusql::ui;

// Broj otvorenih deskriptora procesa (/dev/fd postoji na macOS-u i Linuxu).
int countOpenFds() {
    int n = 0;
    DIR* d = ::opendir("/dev/fd");
    if (!d)
        return -1;
    while (::readdir(d) != nullptr)
        ++n;
    ::closedir(d);
    return n; // uključuje i fd samog DIR-a, ali identično prije i poslije
}

class Client {
  public:
    explicit Client(std::uint16_t port) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        EXPECT_GE(fd_, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        int rc = ::connect(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a);
        EXPECT_EQ(rc, 0) << std::strerror(errno);
        timeval tv{5, 0}; // zaštita od visenja testa
        ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() { closeNow(); }

    void send(const std::string& s) {
        std::size_t off = 0;
        while (off < s.size()) {
            ssize_t n = ::send(fd_, s.data() + off, s.size() - off, 0);
            ASSERT_GT(n, 0);
            off += static_cast<std::size_t>(n);
        }
    }
    std::string readAll() {
        std::string out;
        char buf[4096];
        for (;;) {
            ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
            if (n <= 0)
                break;
            out.append(buf, static_cast<std::size_t>(n));
        }
        return out;
    }
    void closeNow() {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = -1;
    }
    void resetClose() { // SO_LINGER{1,0}: close šalje RST
        linger l{1, 0};
        ::setsockopt(fd_, SOL_SOCKET, SO_LINGER, &l, sizeof l);
        closeNow();
    }

  private:
    int fd_ = -1;
};

Handler echoHandler() {
    return [](const HttpRequest& r) {
        HttpResponse resp;
        resp.contentType = "text/plain";
        resp.body = r.method + " " + r.path + " q=" + r.query + " body=" + r.body;
        return resp;
    };
}

std::string statusLine(const std::string& resp) {
    return resp.substr(0, resp.find("\r\n"));
}
std::string bodyOf(const std::string& resp) {
    auto p = resp.find("\r\n\r\n");
    return p == std::string::npos ? "" : resp.substr(p + 4);
}

} // namespace

TEST(UiServer, ListenOnPortZeroGivesRealPort) {
    auto s = HttpServer::listen(0);
    EXPECT_NE(s.port(), 0);
}

TEST(UiServer, BindAddressIsLoopbackOnPortZero) {
    auto s = HttpServer::listen(0);
    EXPECT_EQ(s.bindAddress(), "127.0.0.1");
}

TEST(UiServer, BindAddressIsLoopbackOnFixedPort) {
    std::uint16_t port;
    {
        auto probe = HttpServer::listen(0);
        port = probe.port();
    }
    auto s = HttpServer::listen(port);
    EXPECT_EQ(s.port(), port);
    EXPECT_EQ(s.bindAddress(), "127.0.0.1");
}

TEST(UiServer, BindAddressIsLoopbackAfterMove) {
    auto a = HttpServer::listen(0);
    HttpServer b = std::move(a);
    EXPECT_EQ(b.bindAddress(), "127.0.0.1");
    EXPECT_EQ(a.bindAddress(), ""); // NOLINT: moved-from nema socket
}

TEST(UiServer, ListenAddressIsLoopback) {
    // Dopuna bindAddress() testovima: peer adresa spojenog klijenta je 127.0.0.1.
    auto s = HttpServer::listen(0);
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(fd, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(s.port());
    ASSERT_EQ(::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a), 0);
    sockaddr_in peer{};
    socklen_t len = sizeof peer;
    ASSERT_EQ(::getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &len), 0);
    EXPECT_EQ(peer.sin_addr.s_addr, htonl(INADDR_LOOPBACK));
    ::close(fd);
}

TEST(UiServer, BasicGet) {
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("GET /tables?a=b HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    std::string resp = c.readAll();
    EXPECT_EQ(statusLine(resp), "HTTP/1.1 200 OK");
    EXPECT_EQ(bodyOf(resp), "GET /tables q=a=b body=");
    EXPECT_NE(resp.find("Connection: close\r\n"), std::string::npos);
    EXPECT_NE(resp.find("Content-Type: text/plain\r\n"), std::string::npos);
}

TEST(UiServer, BasicPostWithBody) {
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("POST /execute HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 9\r\n\r\nSELECT 1;");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(bodyOf(c.readAll()), "POST /execute q= body=SELECT 1;");
}

TEST(UiServer, RequestSplitAcrossTwoSendsIsAssembled) {
    // Prvi komad je stigao prije serveOne; drugi mora stići prije recv-a u serveru.
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("POST /x HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Le");
    c.send("ngth: 4\r\n\r\nab");
    c.send("cd");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(bodyOf(c.readAll()), "POST /x q= body=abcd");
}

TEST(UiServer, ServeOneWithoutClientReturnsFalse) {
    auto s = HttpServer::listen(0);
    EXPECT_FALSE(s.serveOne(echoHandler(), 0));
    EXPECT_FALSE(s.serveOne(echoHandler(), 10));
}

TEST(UiServer, ClientClosesWithoutSendingServeOneReturnsTrueNoResponse) {
    auto s = HttpServer::listen(0);
    {
        Client c(s.port());
        c.closeNow();
        ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    }
    // Server je i dalje upotrebljiv.
    Client c2(s.port());
    c2.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(c2.readAll()), "HTTP/1.1 200 OK");
}

TEST(UiServer, BadRequestGets400JsonFromServer) {
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("GARBAGE\r\n\r\n");
    bool handlerCalled = false;
    ASSERT_TRUE(s.serveOne(
        [&](const HttpRequest&) {
            handlerCalled = true;
            return HttpResponse{};
        },
        1000));
    std::string resp = c.readAll();
    EXPECT_FALSE(handlerCalled);
    EXPECT_EQ(statusLine(resp), "HTTP/1.1 400 Bad Request");
    EXPECT_NE(bodyOf(resp).find("\"kind\":\"request\""), std::string::npos);
}

TEST(UiServer, Oversized413IsDeliveredWithoutSendingBody) {
    HttpLimits lim;
    lim.maxBodyBytes = 16;
    auto s = HttpServer::listen(0, lim);
    Client c(s.port());
    c.send("POST /x HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 17\r\n\r\n");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(c.readAll()), "HTTP/1.1 413 Payload Too Large");
}

TEST(UiServer, Oversized413IsDeliveredEvenWhenBodyWasSent) {
    // Nepročitano tijelo ne smije pretvoriti zatvaranje u RST koji pojede odgovor.
    HttpLimits lim;
    lim.maxBodyBytes = 16;
    auto s = HttpServer::listen(0, lim);
    Client c(s.port());
    c.send("POST /x HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 20000\r\n\r\n" +
           std::string(20000, 'a'));
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(c.readAll()), "HTTP/1.1 413 Payload Too Large");
}

TEST(UiServer, HeaderTooLarge431) {
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("GET / HTTP/1.1\r\nX: " + std::string(17 * 1024, 'a'));
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(c.readAll()), "HTTP/1.1 431 Request Header Fields Too Large");
}

TEST(UiServer, ResetClientDoesNotKillProcessWithSigpipe) {
    // Ako server dobije SIGPIPE (nema SO_NOSIGPIPE/MSG_NOSIGNAL), proces umire i test ne
    // stigne do kraja. Dispozicija signala procesa se ne smije mijenjati.
    struct sigaction before{};
    ASSERT_EQ(::sigaction(SIGPIPE, nullptr, &before), 0);

    auto s = HttpServer::listen(0);
    for (int i = 0; i < 3; ++i) {
        Client c(s.port());
        c.send("GET /big HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        c.resetClose(); // RST prije nego server odgovori
        Handler big = [](const HttpRequest&) {
            HttpResponse r;
            r.body.assign(60 * 1024, 'x');
            return r;
        };
        EXPECT_TRUE(s.serveOne(big, 1000));
    }
    // Server nastavlja raditi.
    Client ok(s.port());
    ok.send("GET /ok HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(ok.readAll()), "HTTP/1.1 200 OK");

    struct sigaction after{};
    ASSERT_EQ(::sigaction(SIGPIPE, nullptr, &after), 0);
    EXPECT_EQ(before.sa_handler, after.sa_handler)
        << "biblioteka je promijenila SIGPIPE dispoziciju";
}

TEST(UiServer, ListenOnBusyPortThrowsServerError) {
    auto a = HttpServer::listen(0);
    try {
        auto b = HttpServer::listen(a.port());
        FAIL() << "očekivan ServerError";
    } catch (const ServerError& e) {
        EXPECT_EQ(std::string(e.what()), "cannot listen on 127.0.0.1:" + std::to_string(a.port()) +
                                             ": Address already in use");
    }
}

TEST(UiServer, PortCanBeReusedAfterServerIsDestroyed) {
    std::uint16_t port = 0;
    {
        auto a = HttpServer::listen(0);
        port = a.port();
        Client c(port);
        c.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        ASSERT_TRUE(a.serveOne(echoHandler(), 1000));
        c.readAll();
    }
    // SO_REUSEADDR: ponovno slušanje odmah, unatoč TIME_WAIT.
    EXPECT_NO_THROW({ auto b = HttpServer::listen(port); });
}

TEST(UiServer, HandlerExceptionGives500) {
    auto s = HttpServer::listen(0);
    Client c(s.port());
    c.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    ASSERT_TRUE(s.serveOne(
        [](const HttpRequest&) -> HttpResponse { throw std::runtime_error("x"); }, 1000));
    std::string resp = c.readAll();
    EXPECT_EQ(statusLine(resp), "HTTP/1.1 500 Internal Server Error");
    // Plan (odjeljak 4): 5xx nosi kind "internal".
    EXPECT_NE(bodyOf(resp).find("\"kind\":\"internal\""), std::string::npos) << bodyOf(resp);
}

TEST(UiServer, MovedServerKeepsWorking) {
    auto a = HttpServer::listen(0);
    std::uint16_t port = a.port();
    HttpServer b = std::move(a);
    EXPECT_EQ(b.port(), port);
    Client c(port);
    c.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    ASSERT_TRUE(b.serveOne(echoHandler(), 1000));
    EXPECT_EQ(statusLine(c.readAll()), "HTTP/1.1 200 OK");
}

TEST(UiServer, SlowClientTimesOutWithoutResponse) {
    // I/O timeout 100 ms: klijent se spoji i pošalje samo pola zahtjeva.
    auto s = HttpServer::listen(0, {}, 100);
    Client c(s.port());
    c.send("GET / HTTP/1.1\r\nHost: 127.0");
    EXPECT_TRUE(s.serveOne(echoHandler(), 1000));
    EXPECT_EQ(c.readAll(), ""); // veza zatvorena bez odgovora
}

TEST(UiServer, NoFileDescriptorLeak) {
    int before = countOpenFds();
    ASSERT_GE(before, 0);
    {
        auto s = HttpServer::listen(0);
        for (int i = 0; i < 5; ++i) {
            Client c(s.port());
            c.send("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
            ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
            c.readAll();
        }
        {
            Client c(s.port()); // prazna konekcija
            c.closeNow();
            ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
        }
        {
            Client c(s.port()); // loš zahtjev
            c.send("BAD\r\n\r\n");
            ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
            c.readAll();
        }
        {
            Client c(s.port()); // iznimka handlera
            c.send("GET / HTTP/1.1\r\n\r\n");
            ASSERT_TRUE(s.serveOne([](const HttpRequest&) -> HttpResponse { throw 1; }, 1000));
            c.readAll();
        }
        {
            Client c(s.port()); // RST
            c.send("GET / HTTP/1.1\r\n\r\n");
            c.resetClose();
            ASSERT_TRUE(s.serveOne(echoHandler(), 1000));
        }
    }
    EXPECT_EQ(countOpenFds(), before);
}
