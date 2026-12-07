#pragma once

// Evaluator bound izraza nad retkom (faza 9, korak 9a.7).
//
// - Stupac se čita po poziciji layout.position(c); nema traženja po imenu.
//   Stupac čiji slot nije u layoutu ili pozicija >= row.size() daju internal("executor: ...").
// - Jedina usporedba vrijednosti je compare(); trostruka logika ide kroz triAnd/triOr/triNot.
// - evalValue za predikat vraća BOOLEAN: True -> true, False -> false, Unknown -> NULL.
// - evalPredicate za stupac ili literal: bool -> Tri, NULL -> Unknown, ostali tipovi -> internal.

#include <span>

#include "analyzer/bound.h"
#include "common/tri.h"
#include "lusql/value.h"
#include "planner/slot_layout.h"

namespace lusql::executor {

Value evalValue(const bound::BoundExpr& e, const Row& row, const planner::SlotLayout& l);

Tri evalPredicate(const bound::BoundExpr& e, const Row& row, const planner::SlotLayout& l);

// Konjunkcija predikata (triAnd). Prazan popis je True; staje na prvom False.
Tri evalConjunction(std::span<const bound::BoundExpr* const> cs, const Row& row,
                    const planner::SlotLayout& l);

} // namespace lusql::executor
