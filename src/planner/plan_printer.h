#pragma once

// Ispis plana kao stabla (faza 9, korak 9b.5; format iz §6 i §14).
//
// Retci po vrsti čvora:
//   SeqScan(users)
//   IndexScan(users, idx_users_id, id = 1000)          IndexEq/IndexRange: pokriveni konjunkti
//   IndexScan(cities, idx_cities_id, id = u.city_id)   IndexParam: stupac = vanjski stupac
//   ... + Filter                                       neprazan rezidual (GOL, bez predikata, §14)
//   NestedLoopJoin(on: u.city_id = c.id AND u.age > c.minAge)   svi konjunkti joina pod on:
//   NestedLoopJoin(cross)                              join bez konjunkata
//   Project([u.name, c.name])                          imena stupaca kako su napisana u upitu
// Djeca dobivaju prefikse "├─ " / "└─ ", a njihov nastavak "│  " / "   ". Svaki redak završava
// s '\n'. Ime tablice je schema.name (ne alias), pa self-join daje dva jednaka retka.
//
// Izrazi su infiksni; literal ide kroz toSqlLiteral. U scanu je stupac vlastitog slota
// nekvalificiran (`age > 30`), a svi ostali stupci su `qualifier.column` (`u.id = o.user_id`).
// Prioriteti: OR < AND < NOT < predikat (usporedba, IS [NOT] NULL, [NOT] BETWEEN) < atom; dijete
// nižeg prioriteta ide u zagrade, a desno dijete AND/OR istog prioriteta također (čuva stablo).
// Ispis ovisi samo o planu i imenima. Neispravan slot ili stupac daje internal("planner: ...").

#include <span>
#include <string>

#include "analyzer/bound.h"
#include "catalog/schema.h"
#include "planner/plan.h"

namespace lusql::planner {

// `tables` su tablice bound SELECT-a po slotu (BoundSelect::tables).
std::string toString(const PlanNode& p, std::span<const bound::BoundTableRef> tables);

// Plan nad jednom tablicom (planTableAccess za UPDATE/DELETE): slot 0 je `t`.
std::string toString(const PlanNode& p, const TableSchema& t);

} // namespace lusql::planner
