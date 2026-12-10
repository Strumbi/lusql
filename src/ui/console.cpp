#include "ui/console.h"

#include <ostream>

#include "ui/router.h"
#include "ui/server.h"

namespace lusql::ui {

int serveConsole(Engine& engine, std::uint16_t port, const volatile std::sig_atomic_t& stop,
                 std::ostream& out, std::ostream& err) {
    try {
        HttpServer server = HttpServer::listen(port);
        // Flush je nužan: testovi iz ispisa čitaju stvarni port.
        out << "lusql web console: http://127.0.0.1:" << server.port() << "/ (Ctrl-C to stop)"
            << std::endl;
        Handler handler = [&engine](const HttpRequest& req) { return handle(engine, req); };
        while (!stop)
            server.serveOne(handler, 200);
        return 0;
    } catch (const ServerError& e) {
        err << "error: " << e.what() << '\n';
        return 1;
    }
}

} // namespace lusql::ui
