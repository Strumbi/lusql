#pragma once

// Izvršavanje DML-a (faza 9, odjeljak 9c): INSERT, UPDATE, DELETE po načelu validate-then-apply.
//
// - COLLECT/BUILD samo čita: prikupi sve (RID, novi red) parove, odnosno izgradi sve nove
//   retke, i zatvori scan. Tek tada APPLY zove mutatore storagea. Skup redaka je zamrznut prije
//   prve izmjene, pa promjena indeksiranog stupca (i onog koji je pristupni put) ne mijenja skup
//   koji se obrađuje (Halloween problem).
// - Desne strane SET računaju se nad STARIM retkom: `SET a = b, b = a` zamjenjuje vrijednosti.
// - Rezultat je broj promijenjenih redaka: INSERT broj redaka u VALUES, UPDATE broj redaka za
//   koje je WHERE TRUE (i kad se vrijednost ne mijenja), DELETE broj obrisanih. Bez podudaranja
//   je 0 i nijedan mutator se ne poziva.
// - Plan pristupa (`access`) gradi pozivatelj kroz planner::planTableAccess; executor izvršava
//   planove, a ne gradi ih. Plan mora biti za tablicu naredbe i slot 0, inače internal.
// - Sve korisničke greške odbija binder prije executora; ovdje nastaju samo internal i bad_alloc.
// - Kompenzacija u fazi APPLY: INSERT i UPDATE na iznimci poništavaju već primijenjene izmjene
//   obrnutim redoslijedom i bacaju izvornu iznimku. DELETE se ne može kompenzirati postojećim
//   sučeljem StorageEngine (vidi runDelete u dml.cpp); to zatvara statement journal u fazi 11.
// - Izraz, plan i storage moraju nadživjeti poziv.

#include <cstddef>

#include "analyzer/bound.h"
#include "planner/plan.h"
#include "storage/storage_engine.h"

namespace lusql::executor {

std::size_t runInsert(const bound::BoundInsert& s, StorageEngine& storage);

std::size_t runUpdate(const bound::BoundUpdate& s, const planner::ScanPlan& access,
                      StorageEngine& storage);

std::size_t runDelete(const bound::BoundDelete& s, const planner::ScanPlan& access,
                      StorageEngine& storage);

} // namespace lusql::executor
