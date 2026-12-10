// Ubacivanje padova za testove trajnosti (§9, korak 11c.1).
//
//   LUSQL_CRASH_AT=ime[:n]  n-ti pogodak točke `ime` -> raise(SIGKILL) (vjerna simulacija kill -9:
//                           bez destruktora i bez flusha stdio-a)
//   LUSQL_FAIL_AT=ime[:n]   n-ti pogodak točke `ime` -> baca errors::internal
//
// n je od 1 (zadano 1). Varijabla se čita pri SVAKOM pozivu (bez cachea): dijete nakon fork()
// i testovi u istom procesu mogu je mijenjati. Brojač pogodaka resetira se kad se vrijednost
// varijable promijeni. Bez postavljene varijable cijena je jedan getenv po točki.
#pragma once

#include <string_view>

namespace lusql::fault {

void crashPoint(std::string_view name) noexcept;
void failPoint(std::string_view name);

} // namespace lusql::fault
