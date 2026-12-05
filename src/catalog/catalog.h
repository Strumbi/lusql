// Ugovor modula catalog (zahtjevi §1):
// - Catalog drži samo metapodatke: imena, stupce i tipove, definicije indeksa i TableId.
//   Nikad ne drži retke ni vrijednosti (Value, Row, RID).
// - Ovisi samo o common/: lusql/type.h, lusql/error.h i common/ident.h.
// - Storage, indeksi i pipeline ovise o Catalogu, nikad obrnuto.
// - Catalog je vrijednosni tip (copy/move po defaultu).
#pragma once

#include "catalog/schema.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lusql {

// Catalog drži samo metapodatke (sheme i definicije indeksa), nikad retke.
// Sve usporedbe imena idu kroz nameKey(). Mutatori daju jaku garanciju:
// prvo se validira, tek onda mijenja stanje.
class Catalog {
  public:
    // Stvara tablicu i vraća njezin novi id (od 1, monotono, nikad ponovno).
    // Baca, ovim redoslijedom: internal (prazno ime ili prazna lista stupaca),
    // tableExists, duplicateColumn (drugo pojavljivanje imena stupca).
    // Jaka garancija: pri grešci catalog ostaje nepromijenjen.
    TableId createTable(std::string_view name, std::vector<ColumnDef> columns);

    // Briše tablicu zajedno s indeksima i vraća obrisanu shemu.
    // Baca noSuchTable.
    TableSchema dropTable(std::string_view name);

    // Dodaje stupac na kraj i vraća njegovu poziciju.
    // Baca, ovim redoslijedom: noSuchTable, duplicateColumn.
    // Jaka garancija: pri grešci shema ostaje nepromijenjena.
    std::size_t addColumn(std::string_view table, ColumnDef column);

    // Upisuje indeks u shemu tablice i vraća kanonski IndexDef (imena tablice i
    // stupca iz sheme). Baca, ovim redoslijedom: noSuchTable, noSuchColumn,
    // indexExists (ime indeksa je jedinstveno globalno, preko svih tablica,
    // bez obzira na velika i mala slova).
    // Jaka garancija: pri grešci shema ostaje nepromijenjena.
    IndexDef createIndex(std::string_view indexName, std::string_view table,
                         std::string_view column, IndexKind kind);

    // Uklanja sve indekse tablice i vraća ih. Baca noSuchTable.
    std::vector<IndexDef> dropIndexesOf(std::string_view table);

    // Referenca vrijedi do sljedećeg mutirajućeg poziva na ovom Catalogu.
    // Baca noSuchTable.
    const TableSchema& getTable(std::string_view name) const;
    const TableSchema* findTable(std::string_view name) const noexcept;
    bool hasTable(std::string_view name) const noexcept;

    // Izvorna imena, sortirano po nameKey.
    std::vector<std::string> listTables() const;
    // Isti poredak kao listTables; pokazivači vrijede do sljedeće mutacije.
    std::vector<const TableSchema*> tables() const;

    // Baca noSuchTable; nullopt ako stupca nema.
    std::optional<std::size_t> columnIndex(std::string_view table, std::string_view column) const;

    friend bool operator==(const Catalog&, const Catalog&) = default;

  private:
    std::map<std::string, TableSchema> tables_; // ključ = nameKey(name)
    TableId nextTableId_ = 1;
};

} // namespace lusql
