#pragma once

// Unutarnji operatori (faza 9). Filter (9a.4), Project (9a.5) i NestedLoopJoin (9a.6).

#include <cstddef>
#include <memory>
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

// Nested-loop join (left-deep). Za svaki lijevi red iznova otvara desnu stranu; izlazni red je
// konkatenacija lijevi ++ desni. Propušta samo parove za koje je konjunkcija ON predikata True,
// pa se NULL ključ nikad ne spaja (NULL = x je Unknown). Prazan popis konjunkata = kartezijev
// produkt. Prazna lijeva strana: desna se nikad ne otvara.
// Layout opisuje spojeni red. `outer` (smije biti null) dobiva adresu trenutnog lijevog reda
// prije svakog right->open(), za parametrizirani IndexScan unutarnje strane; close() ga vraća na
// nullptr. Izrazi pripadaju bound naredbi, koja mora nadživjeti stablo.
class NestedLoopJoin final : public Operator {
  public:
    NestedLoopJoin(OperatorPtr left, OperatorPtr right,
                   std::vector<const bound::BoundExpr*> conjuncts, planner::SlotLayout layout,
                   std::unique_ptr<OuterRowRef> outer);

    void open() override;
    std::optional<Row> next() override;
    void close() override;

    // Adresa za parametrizirani unutarnji operator; nullptr ako join nema OuterRowRef.
    const OuterRowRef* outerRef() const noexcept { return outer_.get(); }

  private:
    OperatorPtr left_;
    OperatorPtr right_;
    std::vector<const bound::BoundExpr*> conjuncts_;
    planner::SlotLayout layout_;
    std::unique_ptr<OuterRowRef> outer_;
    std::optional<Row> currentLeft_; // nullopt = treba dohvatiti sljedeći lijevi red
    bool rightOpen_ = false;
    bool open_ = false;
};

} // namespace lusql::executor
