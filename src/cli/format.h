#pragma once

// Formatter rezultata za REPL i script mode (korak 10.3). Čista funkcija Result -> tekst, bez
// stanja i bez ikakve logike enginea. Izlaz je deterministički (bez vremena, adresa, okoline).
//
// Oblik (zaključan golden testovima):
//   SELECT:  zaglavlje, separator, redci, pa "(N rows)" ("(1 row)" za N == 1).
//            Stupci su odvojeni s " | ", separator je "-+-". Nema vanjskih okvira.
//            INTEGER i DOUBLE se poravnavaju desno, TEXT i BOOLEAN lijevo (zaglavlje isto kao
//            stupac). Širina = max(zaglavlje, vrijednosti) u UTF-8 znakovima (ne bajtovima).
//            Završni razmaci svakog retka se brišu. NULL se ispisuje kao NULL.
//            Prazan rezultat i dalje ispisuje zaglavlje i separator, pa "(0 rows)".
//            Znakovi \n, \r i \t u vrijednostima ispisuju se kao dvoznakovne sekvence \n, \r, \t
//            da jedan redak rezultata uvijek zauzima jedan redak ispisa.
//   DML:     "N rows affected" ("1 row affected" za N == 1).
//   DDL:     "OK".
//   greška:  "error: <poruka>".
// Svaka funkcija vraća tekst koji završava s '\n'.

#include <string>

#include "lusql/engine.h"
#include "lusql/result.h"

namespace lusql::cli {

std::string formatRowSet(const RowSet& rs);
std::string formatResult(const Result& r);
std::string formatError(const Error& e);

// .schema: "TABLE t", stupci uvučeni s dva razmaka, pa "INDEX <ime> <HASH|BTREE> ON t (<stupac>)".
std::string formatTableInfo(const TableInfo& info);
// .tables: jedno ime po retku; bez tablica "(no tables)".
std::string formatTableList(const std::vector<std::string>& names);

} // namespace lusql::cli
