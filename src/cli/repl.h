#pragma once

// REPL i script mode (koraci 10.4 i 10.5). Samo čita tekst, zove Engine i ispisuje formatter.
// Sav izlaz (i greške) ide na ISTI ostream (stdout), pa je redoslijed stabilan i golden-friendly.

#include <iosfwd>
#include <string_view>

#include "lusql/engine.h"

namespace lusql::cli {

// Izvršava sve naredbe iz teksta (zadnja i bez ';'). Greške se ispisuju i ne prekidaju skriptu.
// Pozicije grešaka su apsolutne u tekstu. Vraća broj naredbi koje su završile greškom.
int runScript(Engine& engine, std::string_view sql, std::ostream& out);

// Interaktivna petlja. `prompts` uključuje prompt "lusql> " / "   ...> " (main ga uključuje samo
// kad je stdin terminal, da pipe izlaz ostane čist). Banner se ispisuje uvijek.
// Vraća se na .exit ili EOF.
void runRepl(Engine& engine, std::istream& in, std::ostream& out, bool prompts);

// Tekst bannera i .help (za testove).
std::string bannerText();
std::string helpText();

} // namespace lusql::cli
