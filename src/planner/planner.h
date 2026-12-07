#pragma once

// Planer (faza 9, odjeljak 9b): bound naredba -> stablo plana (planner/plan.h).
//
// - Planer ne ovisi o storageu ni executoru. Broj redaka po slotu prima kao ulaz (rowCounts),
//   pa su njegove odluke deterministička funkcija ulaza.
// - Planer nikad ne baca korisničku grešku: sve semantičke greške odbija binder. Kršenje
//   ulaznih invarijanti daje internal("planner: ...").
// - Plan drži `const BoundExpr*` u bound naredbu; ona mora nadživjeti plan.
//
// Dodjela konjunkata (9b.1). Skup su redom: konjunkti joinConditions[0..], zatim konjunkti WHERE
// (unutarnji join, pa se ON i WHERE smiju spojiti). Po skupu slotova S koje konjunkt referencira:
// - |S| = 1: rezidualni Filter scana tog slota;
// - |S| >= 2: `on` najnižeg joina u kojem su svi slotovi iz S postavljeni;
// - |S| = 0 (konstanta): rezidualni Filter krajnje lijevog scana.
// Svaki konjunkt završava na točno jednom mjestu. Redoslijed unutar mjesta je redoslijed skupa.

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

#include "analyzer/bound.h"
#include "catalog/schema.h"
#include "planner/plan.h"

namespace lusql::planner {

// Rastavlja izraz po AND-ovima, s lijeva na desno. nullptr -> prazno.
Conjuncts splitConjuncts(const bound::BoundExpr* e);

// result[slot] je true ako izraz referencira stupac tog slota. Slot >= slotCount -> internal.
std::vector<bool> referencedSlots(const bound::BoundExpr& e, std::size_t slotCount);

// Plan SELECT-a. rowCounts[slot] je broj redaka tablice tog slota; za >= 2 tablice mora imati
// točno tables.size() elemenata (inače internal), za jednu tablicu smije biti prazan.
// Završni Project se izostavlja kad je mapiranje identitet (npr. SELECT * nad jednom tablicom).
PlanPtr planSelect(const bound::BoundSelect& s, std::span<const std::size_t> rowCounts);

// Pristup jednoj tablici za UPDATE/DELETE (slot 0 od 1). where == nullptr = svi retci.
std::unique_ptr<const ScanPlan> planTableAccess(const TableSchema& t,
                                                const bound::BoundExpr* where);

} // namespace lusql::planner
