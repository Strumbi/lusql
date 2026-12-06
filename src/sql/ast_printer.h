#pragma once

#include <string>

#include "sql/ast.h"

namespace lusql::ast {

// Deterministički ispis AST-a kao S-izraza (korak 7.1). Služi testovima parsera
// i dijagnostici; nije SQL i ne parsira se natrag.
//
// Izrazi:
//   literal        toSqlLiteral(value): 1, -1, 'it''s', TRUE, NULL
//   stupac         name ili qualifier.name, kako je napisano
//   usporedba      (= a 1), (<> a 1), (< a 1), (<= a 1), (> a 1), (>= a 1)
//   logika         (AND l r), (OR l r), (NOT x)
//   IS NULL        (IS NULL a), (IS NOT NULL a)
//   BETWEEN        (BETWEEN a 1 10), (NOT BETWEEN a 1 10)
//
// Naredbe:
//   (CREATE TABLE t (a INTEGER) (b TEXT))           tip kako je napisan
//   (DROP TABLE t), (DROP TABLE IF EXISTS t)
//   (ALTER TABLE t ADD COLUMN (d INTEGER))
//   (CREATE INDEX i ON t (a) USING HASH|BTREE)
//   (INSERT t [(COLUMNS a b)] (VALUES (1 'a') (2 'b')))
//   (UPDATE t (SET (a 5) (b 'x')) [(WHERE e)])
//   (DELETE t [(WHERE e)])
//   (SELECT (*)|(a u.b) (FROM t [alias]) [(JOIN t [alias] e)]... [(WHERE e)])
std::string toString(const Expr& e);
std::string toString(const Statement& s);

} // namespace lusql::ast
