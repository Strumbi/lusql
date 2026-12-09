// Dokaz da je javni header samodostatan: ovaj cilj nema src/ u include pathu, uključuje samo
// <lusql/engine.h> i koristi Engine preko javnog API-ja. Kompilacija je glavni dokaz; izvršavanje
// provjerava da linkanje na lusql::core radi i da fasada vraća očekivane rezultate.

#include <lusql/engine.h>

#include <cstdlib>
#include <iostream>
#include <variant>

int main() {
    lusql::Engine e = lusql::Engine::inMemory();
    const lusql::Result created = e.execute("CREATE TABLE t (a INTEGER)");
    if (!std::holds_alternative<lusql::Ok>(created)) {
        std::cerr << "CREATE TABLE nije vratio Ok\n";
        return EXIT_FAILURE;
    }
    const lusql::Result inserted = e.execute("INSERT INTO t VALUES (1), (2)");
    const auto* affected = std::get_if<lusql::Affected>(&inserted);
    if (affected == nullptr || affected->count != 2) {
        std::cerr << "INSERT nije vratio Affected{2}\n";
        return EXIT_FAILURE;
    }
    const lusql::Result selected = e.execute("SELECT a FROM t");
    const auto* rows = std::get_if<lusql::RowSet>(&selected);
    if (rows == nullptr || rows->rows.size() != 2 || rows->columns.size() != 1) {
        std::cerr << "SELECT nije vratio RowSet 2x1\n";
        return EXIT_FAILURE;
    }
    const auto info = e.describe("t");
    if (!std::holds_alternative<lusql::TableInfo>(info) || e.tables().size() != 1) {
        std::cerr << "describe/tables ne rade\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
