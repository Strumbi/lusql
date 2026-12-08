#pragma once

// Prevođenje stabla plana (planner/plan.h) u stablo operatora (faza 9, odjeljak 9b).
//
// Executor izvršava planove, a ne gradi ih: ovisi o planner/plan.h, nikad o planner/planner.h.
// - Scan:    buildSource (SeqScan / IndexScan) + Filter(filter, layout) ako je rezidual neprazan.
// - Join:    NestedLoopJoin(left, right, on, layout). Ako je desni scan IndexParam, join dobiva
//            OuterRowRef (na heapu, stabilna adresa), a desni IndexScan čita ključ iz njega.
// - Project: Project(child, positions).
// Plan i bound naredba (izrazi) te storage moraju nadživjeti izgrađeno stablo.

#include <memory>

#include "executor/operator.h"
#include "planner/plan.h"
#include "storage/storage_engine.h"

namespace lusql::executor {

OperatorPtr build(const planner::PlanNode& plan, StorageEngine& s);

// Samo list (bez Filtera), za DML koji treba RID-ove (nextItem). `outer` je obavezan za
// IndexParam (inače internal) i ignorira se za ostale pristupe.
std::unique_ptr<RowSource> buildSource(const planner::ScanPlan& scan, StorageEngine& s,
                                       const OuterRowRef* outer);

} // namespace lusql::executor
