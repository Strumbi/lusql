#include <unistd.h>

#include <charconv>
#include <cstddef>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "cli/repl.h"
#include "lusql/engine.h"
#include "lusql/error.h"

namespace {

void usage(std::ostream& os) {
    os << "usage: lusql [--db <dir> [--pool <pages>]] [<script.sql>]\n"
          "  no arguments     interactive REPL (in-memory database)\n"
          "  <script.sql>     execute every statement in the file\n"
          "  --db <dir>       persistent database stored in <dir> (created if missing)\n"
          "  --pool <pages>   buffer pool size in pages, at least 8 (default 256; needs --db)\n";
}

} // namespace

// Izlazni kodovi: 0 = uspjeh (i kad pojedine naredbe skripte završe greškom; greške su dio
// izlaza), 1 = greška pokretanja (nepostojeća datoteka, otvaranje --db), 2 = krivi argumenti (i
// --pool).
int main(int argc, char** argv) {
    std::string script;
    std::string dbDir;
    bool haveDb = false;
    bool havePool = false;
    std::size_t poolPages = 0;
    bool haveScript = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db") {
            if (i + 1 >= argc || haveDb) {
                std::cerr << "error: --db needs exactly one directory argument\n";
                usage(std::cerr);
                return 2;
            }
            dbDir = argv[++i];
            haveDb = true;
        } else if (a == "--pool") {
            if (i + 1 >= argc || havePool) {
                std::cerr << "error: --pool needs exactly one argument (pages, at least 8)\n";
                usage(std::cerr);
                return 2;
            }
            std::string v = argv[++i];
            std::size_t pages = 0;
            const char* end = v.data() + v.size();
            auto [p, ec] = std::from_chars(v.data(), end, pages);
            if (v.empty() || ec != std::errc{} || p != end || pages < 8) {
                std::cerr << "error: --pool: expected an integer >= 8, got '" << v << "'\n";
                usage(std::cerr);
                return 2;
            }
            poolPages = pages;
            havePool = true;
        } else if (a == "-h" || a == "--help") {
            usage(std::cout);
            return 0;
        } else if (a.size() > 1 && a[0] == '-') {
            std::cerr << "error: unknown option: " << a << '\n';
            usage(std::cerr);
            return 2;
        } else if (haveScript) {
            std::cerr << "error: only one script file is allowed\n";
            usage(std::cerr);
            return 2;
        } else {
            script = a;
            haveScript = true;
        }
    }

    if (havePool && !haveDb) {
        // Tiho ignoriranje bi sugeriralo da je postavka primljena, a in-memory baza nema pool.
        std::cerr << "error: --pool requires --db\n";
        usage(std::cerr);
        return 2;
    }

    try {
        // Engine drži zaključavanje direktorija dok živi; ovdje nastaje jedina instanca.
        lusql::Engine engine = [&] {
            if (!haveDb)
                return lusql::Engine::inMemory();
            lusql::PersistentOptions opts;
            if (havePool)
                opts.poolPages = poolPages;
            return lusql::Engine::persistent(dbDir, opts);
        }();
        if (haveScript) {
            std::ifstream f(script, std::ios::binary);
            if (!f) {
                std::cerr << "error: cannot open file: " << script << '\n';
                return 1;
            }
            std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            lusql::cli::runScript(engine, text, std::cout);
            return 0;
        }
        lusql::cli::runRepl(engine, std::cin, std::cout, isatty(STDIN_FILENO) != 0);
        return 0;
    } catch (const lusql::LusqlError& e) {
        // Greška pri otvaranju baze (zaključana, oštećena, premali pool, datotečni sustav).
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "error: internal error: " << e.what() << '\n';
        return 1;
    }
}
