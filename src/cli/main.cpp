#include <unistd.h>

#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include "cli/repl.h"
#include "lusql/engine.h"

namespace {

void usage(std::ostream& os) {
    os << "usage: lusql [--db <dir>] [<script.sql>]\n"
          "  no arguments   interactive REPL\n"
          "  <script.sql>   execute every statement in the file\n"
          "  --db <dir>     persistent storage (not available before phase 11)\n";
}

} // namespace

// Izlazni kodovi: 0 = uspjeh (i kad pojedine naredbe skripte završe greškom; greške su dio
// izlaza), 1 = greška pokretanja (nepostojeća datoteka, --db), 2 = krivi argumenti.
int main(int argc, char** argv) {
    std::string script;
    std::string dbDir;
    bool haveDb = false;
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

    if (haveDb) {
        // Faza 11 donosi PersistentStorage; do tada ne smijemo tiho koristiti memoriju.
        std::cerr << "error: --db " << dbDir
                  << ": persistent storage is not available yet (arrives in phase 11)\n";
        return 1;
    }

    try {
        lusql::Engine engine = lusql::Engine::inMemory();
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
    } catch (const std::exception& e) {
        std::cerr << "error: internal error: " << e.what() << '\n';
        return 1;
    }
}
