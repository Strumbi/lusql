#pragma once

// Web konzola (korak 12.1): spaja HttpServer i router i ispisuje adresu. Ne instalira signal
// handlere (to radi samo main); petlja provjerava zastavicu `stop` između konekcija.

#include <csignal>
#include <cstdint>
#include <iosfwd>

#include "lusql/engine.h"

namespace lusql::ui {

// Vraća izlazni kod: 0 nakon urednog gašenja (stop postavljen), 1 ako server ne može slušati.
int serveConsole(Engine& engine, std::uint16_t port, const volatile std::sig_atomic_t& stop,
                 std::ostream& out, std::ostream& err);

} // namespace lusql::ui
