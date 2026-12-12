#pragma once

// Rezultat jedne naredbe (faza 10, korak 10.2; §10, §12). Javni API: ovisi samo o lusql/ i std.
//
// Result je std::variant, pa std::visit s overloaded lambdama (ili switch po index()) ne prevede
// ako alternativa nije pokrivena.
// - RowSet:   SELECT. Stupci redoslijedom iz upita, s imenom i tipom; retci redoslijedom executora.
//             Imena se mogu ponavljati (SELECT name, name).
//             Rezultat je potpuno materijaliziran: Volcano operatori rade red po red, ali
//             src/executor/select.cpp:runSelect skupi cijeli izlaz u RowSet prije nego išta
//             izađe iz enginea. Posljedica: SELECT čiji je rezultat veći od dostupne memorije
//             sruši proces, pa "rad s podacima većima od memorije" vrijedi za skeniranje
//             stranica, ne za veličinu rezultata. To je svjesno prihvaćeno, trajno ograničenje,
//             a ne otvoreno pitanje: streaming traži kursor u Result, dakle promjenu javnog
//             API-ja (i CLI-ja, UI-ja i testova), što izlazi iz opsega projekta.
//             Vidi docs/ARHITEKTURA.md §5.
// - Affected: INSERT / UPDATE / DELETE; točan broj promijenjenih redaka (0 bez podudaranja).
// - Ok:       DDL (uključujući DROP TABLE IF EXISTS nad nepostojećom tablicom).
// - Error:    bilo koja greška; message je LusqlError::what() BEZ prefiksa "error: " (dodaje ga
//             formatter), kind je vrsta iz §12 (errorKindName daje strojno ime), pos je pozicija
//             u izvornom tekstu kad postoji (uvijek kod Parse, ponekad kod Unsupported).

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "lusql/error.h"
#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql {

struct ResultColumn {
    std::string name; // kod `*` ime iz sheme, inače kako je napisano u upitu (`u.name`)
    Type type = Type::Integer;

    friend bool operator==(const ResultColumn&, const ResultColumn&) = default;
};

struct RowSet {
    std::vector<ResultColumn> columns;
    std::vector<Row> rows; // svaki red ima točno columns.size() vrijednosti

    friend bool operator==(const RowSet&, const RowSet&) = default;
};

struct Affected {
    std::size_t count = 0;

    friend bool operator==(const Affected&, const Affected&) = default;
};

struct Ok {
    friend bool operator==(const Ok&, const Ok&) = default;
};

struct Error {
    ErrorKind kind = ErrorKind::Internal;
    std::string message;
    std::optional<SourcePos> pos;

    friend bool operator==(const Error&, const Error&) = default;
};

using Result = std::variant<RowSet, Affected, Ok, Error>;

// Vrijednost ili greška; isti ugovor kao Result (npr. Engine::explain, Engine::describe).
template <class T> using OrError = std::variant<T, Error>;

} // namespace lusql
