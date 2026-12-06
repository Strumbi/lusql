#pragma once

#include <string>

#include "analyzer/bound.h"

namespace lusql::bound {

// Deterministički ispis bound strukture kao S-izraza (faza 8). Služi testovima bindera i
// dijagnostici; nije SQL i ne parsira se natrag.
//
// Izrazi:
//   literal        toSqlLiteral(value): 1, -1, 'it''s', TRUE, NULL
//   stupac         #slot.stupac, npr. #0.2
//   usporedba      (= a b), (<> a b), (< a b), (<= a b), (> a b), (>= a b)
//   logika         (AND l r), (OR l r), (NOT x)
//   IS NULL        (IS NULL x), (IS NOT NULL x)
//   BETWEEN        (BETWEEN x lo hi), (NOT BETWEEN x lo hi)
//
// Naredbe (sheme su ispisane imenom iz sheme, tipovi kanonski):
//   (SELECT (OUTPUT (ime #s.c TIP)...) (FROM (#0 tablica AS kvalifikator))
//           [(JOIN (#i tablica AS kvalifikator) e)]... [(WHERE e)])
//   (DELETE tablica [(WHERE e)])
//   (INSERT tablica (VALUES (e e ...) ...))
//   (UPDATE tablica (SET (#0.c e) ...) [(WHERE e)])
//   (CREATE TABLE t (a INTEGER) (b TEXT))
//   (DROP TABLE t), (DROP TABLE t NOOP)          NOOP = IF EXISTS nad nepostojećom tablicom
//   (ALTER TABLE t ADD COLUMN (d INTEGER))
//   (CREATE INDEX i ON t (#0.c) USING HASH|BTREE)
std::string toString(const BoundExpr& e);
std::string toString(const BoundStatement& s);

} // namespace lusql::bound
