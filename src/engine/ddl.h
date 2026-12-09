#pragma once

// Izvršavanje DDL-a (faza 9, korak 9c.3): CREATE TABLE, DROP TABLE, ALTER TABLE ADD COLUMN i
// CREATE INDEX, uz jaku garanciju na razini naredbe.
//
// DDL je u engineu, a ne u executoru: executor (ctest executor_deps) ne smije uključiti
// catalog/catalog.h, pa mehanički ne može promijeniti Catalog. Kompenzacija storagea, kad
// zatreba, ionako pripada engineu (ugovor uz StorageEngine::dropIndex).
//
// Obrazac (svaka naredba):
//   Catalog next = catalog;     // kopija; može baciti samo bad_alloc, ništa nije promijenjeno
//   next.<mutator>(...);        // jaka garancija; druga linija validacije iza bindera
//   storage.<mutator>(...);     // jedini preostali pogrešiv korak = točka bez povratka
//   catalog = std::move(next);  // noexcept (static_assert u ddl.cpp) = commit
// Pri bilo kojoj iznimci Catalog i storage ostaju nepromijenjeni.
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
// DROP TABLE IF EXISTS nad nepostojećom tablicom (exists = false) je no-op bez poziva storagea.
void executeDdl(const bound::BoundStatement& s, Catalog& catalog, StorageEngine& storage);

} // namespace lusql::engine
