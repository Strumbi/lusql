#pragma once

// Unutarnji operatori (faza 9). Filter (9a.4) i Project (9a.5); NestedLoopJoin dolazi u K2.

#include <cstddef>
#include <optional>
#include <vector>

#include "analyzer/bound.h"
#include "executor/operator.h"
#include "lusql/value.h"
#include "planner/slot_layout.h"

namespace lusql::executor {

// Propušta samo retke za koje je konjunkcija predikata True (Unknown i False se odbacuju).
// Izrazi nisu u vlasništvu operatora: pripadaju bound naredbi, koja mora nadživjeti stablo.
// Layout opisuje redak djeteta.
class Filter final : public Operator {
  public:
    Filter(OperatorPtr child, std::vector<const bound::BoundExpr*> conjuncts,
           planner::SlotLayout layout);

    void open() override;
    std::optional<Row> next() override;
    void close() override;

  private:
    OperatorPtr child_;
    std::vector<const bound::BoundExpr*> conjuncts_;
    planner::SlotLayout layout_;
    bool open_ = false;
};

// Gradi izlazni red od gotovih pozicija u retku djeteta, redoslijedom iz upita.
// Pozicija izvan retka daje internal; prazan popis pozicija daje prazan red.
class Project final : public Operator {
  public:
    Project(OperatorPtr child, std::vector<std::size_t> positions);

    void open() override;
    std::optional<Row> next() override;
    void close() override;

  private:
    OperatorPtr child_;
    std::vector<std::size_t> positions_;
    bool open_ = false;
};

} // namespace lusql::executor
