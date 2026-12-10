#pragma once

// Izvršavanje DDL-a (faza 9, korak 9c.3): CREATE TABLE, DROP TABLE, ALTER TABLE ADD COLUMN i
// CREATE INDEX, uz jaku garanciju na razini naredbe.
//
// DDL je u engineu, a ne u executoru: executor (ctest executor_deps) ne smije uključiti
// catalog/catalog.h, pa mehanički ne može promijeniti Catalog.
//
// Obrazac (svaka naredba, faza 11, korak 11c.3):
//   Catalog next = catalog;          // kopija; može baciti samo bad_alloc
//   next.<mutator>(...);             // jaka garancija; druga linija validacije iza bindera
//   auto bytes = next.serialize();   // posljednji bad_alloc prije nego se storage dirne
//   storage.<mutator>(...);          // izmjena storagea, poništiva u rollbackStatement()
//   storage.persistCatalog(bytes);   // DDL COMMIT TOČKA (atomarna zamjena catalog.bin)
//   catalog = std::move(next);       // noexcept (static_assert u ddl.cpp)
// Pri bilo kojoj iznimci Catalog ostaje nepromijenjen, a storage vraća Engine::execute pozivom
// rollbackStatement(). Engine ovdje nema catch ni kompenzaciju (razlog u ddl.cpp).
// storage.dropIndex engine ne zove: DROP INDEX ne postoji u gramatici.
//
// Move-dodjela Cataloga poništava sve reference iz catalog.getTable/tables(); bound naredbe
// drže snimke shema po vrijednosti, pa to njih ne pogađa.

#include "analyzer/bound.h"
#include "catalog/catalog.h"
#include "storage/storage_engine.h"

namespace lusql::engine {

// True za CreateTable, DropTable, AlterAddColumn i CreateIndex.
bool isDdl(bound::BoundStmtKind k) noexcept;

// Izvršava DDL naredbu. Za ne-DDL vrstu ili zastarjelu bound naredbu (DDL između bind i
// execute: drugi id tablice, druga pozicija stupca) baca internal("engine: ...").
// Provjeru id-a imaju DROP TABLE, ALTER ADD COLUMN i CREATE INDEX, pa zastarjeli DROP nakon
// DROP + CREATE iste tablice ne briše novu tablicu ("changed between bind and execute").
// Engine::execute ionako veže pri svakom pozivu i ne kešira planove; ovo je obrana u dubinu.
// DROP TABLE IF EXISTS nad nepostojećom tablicom (exists = false) je no-op bez poziva storagea
// (ni persistCatalog).
void executeDdl(const bound::BoundStatement& s, Catalog& catalog, StorageEngine& storage);

} // namespace lusql::engine
