#pragma once

// Opseg imena za Binder (faza 8, korak 2): tablice u FROM/JOIN redoslijedu i razrješavanje
// referenci na stupce u pozicije. Sve usporedbe imena idu kroz identEquals (ASCII fold);
// poruke o greškama navode ime kako je napisano.

#include <cstddef>
#include <string>
#include <vector>

#include "analyzer/bound.h"
#include "catalog/schema.h"
#include "sql/ast.h"

namespace lusql::analyzer {

class Scope {
  public:
    // Dodaje tablicu i vraća njezin slot (0, 1, 2, ...). `qualifier` je alias ili ime tablice,
    // kako je napisano. Ako je isti kvalifikator (identEquals) već u opsegu, baca
    // duplicateAlias(qualifier).
    std::size_t addTable(TableSchema schema, std::string qualifier);

    // Razrješava stupac među slotovima [0, visibleSlots).
    // - `q.c`: slot s kvalifikatorom q; ako ga nema ili tablica nema stupac c,
    //   noSuchColumn("q.c") kako je napisano. Kad tablica ima alias, ime tablice nije
    //   kvalifikator.
    // - `c`: nijedna tablica -> noSuchColumn(c); više tablica -> ambiguousColumn(c).
    // visibleSlots mora biti <= size() (inače internal).
    bound::BoundColumn resolve(const ast::ColumnRef& ref, std::size_t visibleSlots) const;

    std::size_t size() const noexcept { return tables_.size(); }
    // slot < size(); inače internal.
    const bound::BoundTableRef& table(std::size_t slot) const;

    // Predaje tablice (za BoundSelect); opseg je nakon toga prazan.
    std::vector<bound::BoundTableRef> release() noexcept;

  private:
    std::vector<bound::BoundTableRef> tables_;
};

} // namespace lusql::analyzer
