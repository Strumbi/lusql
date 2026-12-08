#include "executor/build.h"

#include <memory>
#include <utility>

#include "executor/operators.h"
#include "executor/scan.h"
#include "lusql/error.h"

namespace lusql::executor {

namespace {

OperatorPtr buildNode(const planner::PlanNode& plan, StorageEngine& s, const OuterRowRef* outer);

OperatorPtr buildScan(const planner::ScanPlan& scan, StorageEngine& s, const OuterRowRef* outer) {
    OperatorPtr source = buildSource(scan, s, outer);
    if (scan.filter.empty()) {
        return source;
    }
    return std::make_unique<Filter>(std::move(source), scan.filter, scan.layout);
}

OperatorPtr buildJoin(const planner::JoinPlan& join, StorageEngine& s) {
    const bool param = join.rightScan().access.kind == planner::Access::IndexParam;
    auto ref = std::make_unique<OuterRowRef>();
    // OuterRowRef je na heapu: adresa preživi premještanje u NestedLoopJoin.
    OperatorPtr right = buildScan(join.rightScan(), s, param ? ref.get() : nullptr);
    OperatorPtr left = buildNode(*join.left, s, nullptr);
    return std::make_unique<NestedLoopJoin>(std::move(left), std::move(right), join.on, join.layout,
                                            param ? std::move(ref) : nullptr);
}

OperatorPtr buildNode(const planner::PlanNode& plan, StorageEngine& s, const OuterRowRef* outer) {
    switch (plan.kind()) {
    case planner::PlanKind::Scan:
        return buildScan(plan.as<planner::ScanPlan>(), s, outer);
    case planner::PlanKind::Join:
        return buildJoin(plan.as<planner::JoinPlan>(), s);
    case planner::PlanKind::Project: {
        const auto& p = plan.as<planner::ProjectPlan>();
        return std::make_unique<Project>(buildNode(*p.child, s, nullptr), p.positions);
    }
    }
    throw errors::internal("executor: unknown plan node kind"); // nedostižno
}

} // namespace

OperatorPtr build(const planner::PlanNode& plan, StorageEngine& s) {
    return buildNode(plan, s, nullptr);
}

std::unique_ptr<RowSource> buildSource(const planner::ScanPlan& scan, StorageEngine& s,
                                       const OuterRowRef* outer) {
    const planner::ScanAccess& a = scan.access;
    switch (a.kind) {
    case planner::Access::Seq:
        return std::make_unique<SeqScan>(s, scan.table);
    case planner::Access::IndexEq:
        return IndexScan::eq(s, scan.table, a.index, a.key);
    case planner::Access::IndexRange:
        return IndexScan::range(s, scan.table, a.index,
                                IndexRange{a.range.lo, a.range.hi, a.range.loIncl, a.range.hiIncl});
    case planner::Access::IndexParam:
        if (outer == nullptr) {
            throw errors::internal("executor: IndexParam scan of " + scan.tableName +
                                   " without an outer row");
        }
        return IndexScan::param(s, scan.table, a.index, *outer, a.outerPos);
    }
    throw errors::internal("executor: unknown scan access kind"); // nedostižno
}

} // namespace lusql::executor
