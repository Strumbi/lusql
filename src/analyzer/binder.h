#pragma once

// Binder (faza 8, §5): AST + Catalog -> bound struktura.
//
// - Razrješava imena (tablica, alias, stupac) u pozicije i provjerava tipove odozdo prema gore.
// - Ovisi samo o `const Catalog&`: ne mijenja ga, nema stanja ni keša, i nema pristup storageu,
//   pa sve semantičke greške nastaju prije nego executor dotakne ijedan red.
// - Binding se radi pri svakom izvršavanju naredbe (nema keša planova, pa nema problema s DDL-om).
// - Prva greška pobjeđuje. Redoslijed je deterministički: unutar izraza post-order, lijevo pa
//   desno (ime se razrješava prije provjere tipa čvora). SELECT: tablice redom (postojanje,
//   zatim jedinstvenost kvalifikatora), projekcije, ON uvjeti redom, WHERE. DELETE: tablica, WHERE.
//   INSERT: tablica; lista stupaca slijeva nadesno (nepoznat, pa ponovljen); zatim svaki red
//   redom: broj vrijednosti, pa izrazi slijeva nadesno (prazan opseg) i provjera dodjele.
//   UPDATE: tablica; dodjele slijeva nadesno (stupac, ponovljen, desna strana, dodjela); WHERE.
//   DDL prati redoslijed Cataloga: CREATE TABLE: tablica postoji, pa stupci slijeva nadesno
//   (ponovljen, pa nepoznat tip); DROP TABLE: ne postoji (uz IF EXISTS no-op); ALTER ADD COLUMN:
//   tablica, ponovljen, tip; CREATE INDEX: tablica, stupac, ime indeksa (globalno).
//   DDL se samo validira; Catalog mijenja executor.
//
// Pravila tipova (jedan izvor: comparable() i assignable() iz common/compare.h):
// - netipizirani NULL literal prolazi svaku provjeru;
// - usporedba: tipovi moraju biti comparable, npr. "type mismatch: INTEGER > TEXT";
// - AND/OR/NOT: operand BOOLEAN, npr. "type mismatch: AND operand must be BOOLEAN, got INTEGER";
// - BETWEEN: svi tipizirani operandi međusobno comparable,
//   npr. "type mismatch: INTEGER BETWEEN INTEGER AND TEXT";
// - WHERE / ON: BOOLEAN, npr. "type mismatch: WHERE must be BOOLEAN, got INTEGER";
// - INSERT VALUES / UPDATE SET: assignable(stupac, izraz),
//   npr. "type mismatch: cannot assign TEXT to INTEGER column age" (ime stupca iz sheme);
// - IS [NOT] NULL: bilo koji tip.

#include <cstddef>
#include <string_view>

#include "analyzer/bound.h"
#include "analyzer/scope.h"
#include "catalog/catalog.h"
#include "sql/ast.h"

namespace lusql::analyzer {

// Veže izraz u danom opsegu; vidljivi su slotovi [0, visibleSlots).
bound::BoundExprPtr bindExpr(const ast::Expr& e, const Scope& scope, std::size_t visibleSlots);

// Baca typeMismatch("<context> must be BOOLEAN, got <T>") ako je izraz tipiziran, a nije BOOLEAN.
// context je npr. "WHERE" ili "ON".
void requireBoolean(const bound::BoundExpr& e, std::string_view context);

class Binder {
  public:
    explicit Binder(const Catalog& catalog) noexcept : catalog_(catalog) {}

    // Vraća bound naredbu ili baca LusqlError (prva greška).
    bound::BoundStmtPtr bind(const ast::Statement& stmt) const;

  private:
    bound::BoundStmtPtr bindSelect(const ast::Select& s) const;
    bound::BoundStmtPtr bindDelete(const ast::Delete& d) const;
    bound::BoundStmtPtr bindInsert(const ast::Insert& ins) const;
    bound::BoundStmtPtr bindUpdate(const ast::Update& u) const;
    bound::BoundStmtPtr bindCreateTable(const ast::CreateTable& c) const;
    bound::BoundStmtPtr bindDropTable(const ast::DropTable& d) const;
    bound::BoundStmtPtr bindAlterAddColumn(const ast::AlterAddColumn& a) const;
    bound::BoundStmtPtr bindCreateIndex(const ast::CreateIndex& c) const;

    // Snimka sheme ili noSuchTable(name kako je napisano).
    TableSchema snapshot(std::string_view name) const;

    const Catalog& catalog_;
};

} // namespace lusql::analyzer
