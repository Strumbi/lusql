#pragma once

// Stablo plana (faza 9, odjeljak 9b): izlaz planera, ulaz ispisa (.plan / explain) i
// executor/build.cpp, koji ga prevodi u stablo operatora.
//
// Pravila (isti obrazac kao bound.h):
// - Čvorovi žive samo na heapu, nekopirljivi su i nepomični; članovi su `const`, djeca
//   `std::unique_ptr<const PlanNode>`. Vrsta je oznaka (`kind()`), pristup kroz `as<T>()`.
//   Potrošači rade `switch` BEZ `default:`, pa -Wswitch uz -Werror javlja nepokrivenu vrstu.
// - Plan ne posjeduje izraze: Conjuncts su `const BoundExpr*` u bound naredbu, koja mora
//   nadživjeti plan i stablo operatora izgrađeno iz njega.
// - Plan ne zna za storage ni operatore: ispis radi samo nad podacima.
// - Konstruktori provjeravaju strukturne invarijante i bacaju internal("planner: ...");
//   to je druga linija obrane iza planera.
//
// Ovisnosti: samo analyzer/bound.h, catalog/schema.h, planner/, common/, lusql/ i std.

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "analyzer/bound.h"
#include "catalog/schema.h"
#include "common/compare.h"
#include "lusql/error.h"
#include "lusql/value.h"
#include "planner/slot_layout.h"

namespace lusql::planner {

// Konjunkti; ne posjeduje izraze (vidi zaglavlje).
using Conjuncts = std::vector<const bound::BoundExpr*>;

enum class PlanKind : std::uint8_t { Scan, Join, Project };

// Način pristupa tablici.
// - Seq:        puni scan.
// - IndexEq:    lookup(key) preko indeksa `index`.
// - IndexRange: range(lo, hi) preko BTREE indeksa `index`.
// - IndexParam: lookup ključem iz trenutnog lijevog reda joina (unutarnja strana NestedLoopJoina).
enum class Access : std::uint8_t { Seq, IndexEq, IndexRange, IndexParam };

// Raspon ključeva (planerova kopija executor::IndexRange). nullopt = bez granice.
struct KeyRange {
    std::optional<Value> lo, hi;
    bool loIncl = false, hiIncl = false;
};

struct ScanAccess {
    Access kind = Access::Seq;
    std::string index;              // IndexDef::name; prazno <=> Seq
    std::size_t column = 0;         // indeksirani stupac (Index*), pozicija u shemi
    Value key;                      // IndexEq
    KeyRange range;                 // IndexRange
    std::size_t outerPos = 0;       // IndexParam: pozicija ključa u LIJEVOM retku joina
    bound::BoundColumn outerColumn; // IndexParam: izvor ključa, samo za ispis
    Conjuncts consumed;             // IndexEq/IndexRange: konjunkti koje indeks pokriva
};

class PlanNode {
  public:
    PlanNode(const PlanNode&) = delete;
    PlanNode& operator=(const PlanNode&) = delete;
    virtual ~PlanNode() = default;

    PlanKind kind() const noexcept { return kind_; }

    template <class T> const T& as() const noexcept {
        assert(kind_ == T::kKind);
        return static_cast<const T&>(*this);
    }

  protected:
    explicit PlanNode(PlanKind k) noexcept : kind_(k) {}

  private:
    const PlanKind kind_;
};

using PlanPtr = std::unique_ptr<const PlanNode>;

namespace detail {

inline void requireConjuncts(const Conjuncts& cs, const char* what) {
    for (const bound::BoundExpr* c : cs) {
        if (c == nullptr) {
            throw errors::internal(std::string("planner: null conjunct in ") + what);
        }
    }
}

inline void requireIndexableBound(const std::optional<Value>& b) {
    if (b && !isIndexableKey(*b)) {
        throw errors::internal("planner: IndexRange bound is NULL or NaN");
    }
}

inline void validateAccess(const ScanAccess& a) {
    if ((a.kind == Access::Seq) != a.index.empty()) {
        throw errors::internal(a.kind == Access::Seq ? "planner: SeqScan with an index name"
                                                     : "planner: IndexScan without an index name");
    }
    requireConjuncts(a.consumed, "index access");
    switch (a.kind) {
    case Access::Seq:
    case Access::IndexParam:
        if (!a.consumed.empty()) {
            throw errors::internal("planner: consumed conjuncts without IndexEq/IndexRange");
        }
        return;
    case Access::IndexEq:
        if (!isIndexableKey(a.key)) {
            throw errors::internal("planner: IndexEq key is NULL or NaN");
        }
        return;
    case Access::IndexRange:
        requireIndexableBound(a.range.lo);
        requireIndexableBound(a.range.hi);
        return;
    }
}

} // namespace detail

// List: pristup jednoj tablici (slot u FROM redoslijedu) i rezidualni Filter iznad njega.
// `layout` je SlotLayout::single(slotCount, slot): redak scana sadrži samo taj slot, s pomakom 0.
struct ScanPlan final : PlanNode {
    static constexpr auto kKind = PlanKind::Scan;
    ScanPlan(std::size_t sl, TableId t, std::string name, ScanAccess a, Conjuncts f, SlotLayout l)
        : PlanNode(kKind), slot(sl), table(t), tableName(std::move(name)), access(std::move(a)),
          filter(std::move(f)), layout(std::move(l)) {
        detail::validateAccess(access);
        detail::requireConjuncts(filter, "scan filter");
        if (slot >= layout.offset.size() || layout.offset[slot] != 0) {
            throw errors::internal("planner: scan layout does not place its slot at offset 0");
        }
    }

    const std::size_t slot;
    const TableId table;
    const std::string tableName;
    const ScanAccess access;
    const Conjuncts filter; // rezidual; prazno = bez Filtera
    const SlotLayout layout;
};

// Left-deep nested-loop join: `right` je uvijek ScanPlan. `on` su svi konjunkti (iz ON i WHERE)
// kojima su slotovi postavljeni tek ovim joinom; prazno = kartezijev produkt.
// `layout` opisuje spojeni red (lijevi ++ desni).
struct JoinPlan final : PlanNode {
    static constexpr auto kKind = PlanKind::Join;
    JoinPlan(PlanPtr l, PlanPtr r, Conjuncts o, SlotLayout lay)
        : PlanNode(kKind), left(std::move(l)), right(std::move(r)), on(std::move(o)),
          layout(std::move(lay)) {
        if (!left || !right) {
            throw errors::internal("planner: JoinPlan with null child");
        }
        if (right->kind() != PlanKind::Scan) {
            throw errors::internal("planner: JoinPlan right side is not a scan");
        }
        detail::requireConjuncts(on, "join condition");
    }

    const PlanPtr left;
    const PlanPtr right;
    const Conjuncts on;
    const SlotLayout layout;

    const ScanPlan& rightScan() const noexcept { return right->as<ScanPlan>(); }
};

// Završni Project: positions[i] je pozicija i-tog stupca rezultata u retku djeteta,
// names[i] njegovo ime iz upita (OutputColumn::name).
struct ProjectPlan final : PlanNode {
    static constexpr auto kKind = PlanKind::Project;
    ProjectPlan(PlanPtr c, std::vector<std::size_t> pos, std::vector<std::string> ns)
        : PlanNode(kKind), child(std::move(c)), positions(std::move(pos)), names(std::move(ns)) {
        if (!child) {
            throw errors::internal("planner: ProjectPlan with null child");
        }
        if (positions.size() != names.size()) {
            throw errors::internal("planner: ProjectPlan positions and names differ in size");
        }
    }

    const PlanPtr child;
    const std::vector<std::size_t> positions;
    const std::vector<std::string> names;
};

} // namespace lusql::planner
