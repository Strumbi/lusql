#pragma once

// Pomagala za testove planera, ispisa plana i select-a (faza 9b): SQL -> bound -> plan.

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "analyzer/bound.h"
#include "binder_test_util.h"
#include "executor_test_util.h"
#include "planner/plan.h"
#include "planner/plan_printer.h"
#include "planner/planner.h"

namespace lusql::testutil {

// Bound SELECT + plan; bound naredba mora nadživjeti plan, pa ih drži zajedno.
struct Planned {
    bound::BoundStmtPtr stmt;
    planner::PlanPtr plan;

    const bound::BoundSelect& select() const { return stmt->as<bound::BoundSelect>(); }
    std::string print() const { return planner::toString(*plan, select().tables); }
};

inline Planned planSql(const Catalog& cat, std::string_view sql) {
    Planned p;
    p.stmt = bindSql(cat, sql);
    const auto& s = p.stmt->as<bound::BoundSelect>();
    const std::vector<std::size_t> counts = s.tables.size() >= 2
                                                ? std::vector<std::size_t>(s.tables.size(), 0)
                                                : std::vector<std::size_t>{};
    p.plan = planner::planSelect(s, counts);
    return p;
}

// Obilazak stabla plana: svi listovi i joinovi (odozgo, lijevo prije desnog).
struct PlanWalk {
    std::vector<const planner::ScanPlan*> scans;
    std::vector<const planner::JoinPlan*> joins;
    const planner::ProjectPlan* project = nullptr;
};

inline void walkPlan(const planner::PlanNode& n, PlanWalk& w) {
    switch (n.kind()) {
    case planner::PlanKind::Scan:
        w.scans.push_back(&n.as<planner::ScanPlan>());
        return;
    case planner::PlanKind::Join: {
        const auto& j = n.as<planner::JoinPlan>();
        w.joins.push_back(&j);
        walkPlan(*j.left, w);
        walkPlan(*j.right, w);
        return;
    }
    case planner::PlanKind::Project:
        w.project = &n.as<planner::ProjectPlan>();
        walkPlan(*n.as<planner::ProjectPlan>().child, w);
        return;
    }
}

inline PlanWalk walk(const planner::PlanNode& n) {
    PlanWalk w;
    walkPlan(n, w);
    return w;
}

// Sortirana unija filter + consumed + on po cijelom stablu.
inline std::vector<const bound::BoundExpr*> placedConjuncts(const planner::PlanNode& n) {
    const PlanWalk w = walk(n);
    std::vector<const bound::BoundExpr*> out;
    for (const planner::ScanPlan* s : w.scans) {
        out.insert(out.end(), s->filter.begin(), s->filter.end());
        out.insert(out.end(), s->access.consumed.begin(), s->access.consumed.end());
    }
    for (const planner::JoinPlan* j : w.joins) {
        out.insert(out.end(), j->on.begin(), j->on.end());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Svi konjunkti naredbe (ON redom, zatim WHERE), sortirani po pokazivaču.
inline std::vector<const bound::BoundExpr*> allConjuncts(const bound::BoundSelect& s) {
    std::vector<const bound::BoundExpr*> out;
    for (const bound::BoundExprPtr& on : s.joinConditions) {
        const planner::Conjuncts c = planner::splitConjuncts(on.get());
        out.insert(out.end(), c.begin(), c.end());
    }
    const planner::Conjuncts w = planner::splitConjuncts(s.where.get());
    out.insert(out.end(), w.begin(), w.end());
    std::sort(out.begin(), out.end());
    return out;
}

// Provjera: LusqlError vrste Internal čija poruka počinje s "internal error: planner:" (ili
// "internal error: executor:" za executorov dio).
#define EXPECT_INTERNAL_WITH(stmt, fragment)                                                       \
    do {                                                                                           \
        try {                                                                                      \
            stmt;                                                                                  \
            ADD_FAILURE() << "očekivan internal error: " #stmt;                                    \
        } catch (const ::lusql::LusqlError& e_) {                                                  \
            EXPECT_EQ(e_.kind(), ::lusql::ErrorKind::Internal) << #stmt;                           \
            EXPECT_NE(std::string(e_.what()).find(fragment), std::string::npos)                    \
                << #stmt << " -> " << e_.what();                                                   \
        }                                                                                          \
    } while (0)

} // namespace lusql::testutil
