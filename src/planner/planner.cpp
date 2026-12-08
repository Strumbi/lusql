#include "planner/planner.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "common/compare.h"
#include "lusql/error.h"
#include "lusql/value.h"

namespace lusql::planner {

namespace {

void appendConjuncts(Conjuncts& out, const bound::BoundExpr* e) {
    if (e == nullptr) {
        return;
    }
    if (e->kind() == bound::BoundExprKind::And) {
        const auto& a = e->as<bound::BoundAnd>();
        appendConjuncts(out, a.left.get());
        appendConjuncts(out, a.right.get());
        return;
    }
    out.push_back(e);
}

void markSlots(const bound::BoundExpr& e, std::vector<bool>& out) {
    using bound::BoundExprKind;
    switch (e.kind()) {
    case BoundExprKind::Literal:
        return;
    case BoundExprKind::Column: {
        const std::size_t slot = e.as<bound::BoundColumnRef>().column.tableSlot;
        if (slot >= out.size()) {
            throw errors::internal("planner: column slot " + std::to_string(slot) +
                                   " out of range for " + std::to_string(out.size()) + " tables");
        }
        out[slot] = true;
        return;
    }
    case BoundExprKind::Compare: {
        const auto& c = e.as<bound::BoundCompare>();
        markSlots(*c.left, out);
        markSlots(*c.right, out);
        return;
    }
    case BoundExprKind::And: {
        const auto& a = e.as<bound::BoundAnd>();
        markSlots(*a.left, out);
        markSlots(*a.right, out);
        return;
    }
    case BoundExprKind::Or: {
        const auto& o = e.as<bound::BoundOr>();
        markSlots(*o.left, out);
        markSlots(*o.right, out);
        return;
    }
    case BoundExprKind::Not:
        markSlots(*e.as<bound::BoundNot>().operand, out);
        return;
    case BoundExprKind::IsNull:
        markSlots(*e.as<bound::BoundIsNull>().operand, out);
        return;
    case BoundExprKind::Between: {
        const auto& b = e.as<bound::BoundBetween>();
        markSlots(*b.operand, out);
        markSlots(*b.low, out);
        markSlots(*b.high, out);
        return;
    }
    }
}

// ---------------------------------------------------------------------------
// Indeksi u snimci sheme
// ---------------------------------------------------------------------------

// Prvi indeks (po redoslijedu kreiranja) na stupcu `column`; uz `btreeOnly` samo BTREE.
const IndexDef* firstIndexOn(const TableSchema& t, std::size_t column, bool btreeOnly) {
    for (const IndexDef& def : t.indexes) {
        if (btreeOnly && def.kind != IndexKind::BTree) {
            continue;
        }
        const std::optional<std::size_t> c = t.columnIndex(def.column);
        if (c && *c == column) {
            return &def;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Odabir pristupa (9b.2)
// ---------------------------------------------------------------------------

// Konjunkt koji indeks može pokriti: `col = lit` (eq) ili granice raspona na stupcu `column`.
struct Sargable {
    std::size_t column = 0;
    bool eq = false;
    Value key; // eq
    std::optional<Value> lo, hi;
    bool loIncl = false, hiIncl = false;
};

// Je li literal smije biti ključ indeksa stupca tipa `colType`: nije NULL ni NaN i tip mu je
// točno tip stupca. JEDINO mjesto na kojem planer pušta literal prema indeksu: NULL se ne
// upisuje u indeks, pa bi lookup s NULL/NaN ključem vratio pogrešne retke (§8).
const Value* indexableLiteral(const bound::BoundExpr& e, Type colType) {
    if (e.kind() != bound::BoundExprKind::Literal) {
        return nullptr;
    }
    const Value& v = e.as<bound::BoundLiteral>().value;
    if (!isIndexableKey(v) || typeOf(v) != std::optional<Type>(colType)) {
        return nullptr;
    }
    return &v;
}

// Stupac slota `slot` čiji je tip jednak tipu u shemi, ili nullopt.
std::optional<std::size_t> slotColumn(const bound::BoundExpr& e, std::size_t slot,
                                      const TableSchema& t) {
    if (e.kind() != bound::BoundExprKind::Column) {
        return std::nullopt;
    }
    const bound::BoundColumn& c = e.as<bound::BoundColumnRef>().column;
    if (c.tableSlot != slot || c.columnIndex >= t.columns.size() ||
        t.columns[c.columnIndex].type != c.type) {
        return std::nullopt;
    }
    return c.columnIndex;
}

// Prepoznaje sargable konjunkt. Nikad: <>, IS [NOT] NULL, NOT, OR, NOT BETWEEN, NULL/NaN
// literal, literal drugog tipa, stupac-stupac, gol stupac.
std::optional<Sargable> matchSargable(const bound::BoundExpr& c, std::size_t slot,
                                      const TableSchema& t) {
    if (c.kind() == bound::BoundExprKind::Compare) {
        const auto& cmp = c.as<bound::BoundCompare>();
        if (cmp.op == CmpOp::Ne) {
            return std::nullopt;
        }
        CmpOp op = cmp.op;
        const bound::BoundExpr* colSide = cmp.left.get();
        const bound::BoundExpr* litSide = cmp.right.get();
        if (colSide->kind() != bound::BoundExprKind::Column) {
            std::swap(colSide, litSide); // lit op col -> col flip(op) lit
            op = flip(op);
        }
        const std::optional<std::size_t> col = slotColumn(*colSide, slot, t);
        if (!col) {
            return std::nullopt;
        }
        const Value* lit = indexableLiteral(*litSide, t.columns[*col].type);
        if (lit == nullptr) {
            return std::nullopt;
        }
        Sargable s;
        s.column = *col;
        switch (op) {
        case CmpOp::Eq:
            s.eq = true;
            s.key = *lit;
            break;
        case CmpOp::Lt:
        case CmpOp::Le:
            s.hi = *lit;
            s.hiIncl = op == CmpOp::Le;
            break;
        case CmpOp::Gt:
        case CmpOp::Ge:
            s.lo = *lit;
            s.loIncl = op == CmpOp::Ge;
            break;
        case CmpOp::Ne:
            return std::nullopt; // isključeno gore
        }
        return s;
    }
    if (c.kind() == bound::BoundExprKind::Between) {
        const auto& b = c.as<bound::BoundBetween>();
        if (b.negated) {
            return std::nullopt;
        }
        const std::optional<std::size_t> col = slotColumn(*b.operand, slot, t);
        if (!col) {
            return std::nullopt;
        }
        const Value* lo = indexableLiteral(*b.low, t.columns[*col].type);
        const Value* hi = indexableLiteral(*b.high, t.columns[*col].type);
        if (lo == nullptr || hi == nullptr) {
            return std::nullopt;
        }
        Sargable s;
        s.column = *col;
        s.lo = *lo;
        s.hi = *hi;
        s.loIncl = true;
        s.hiIncl = true;
        return s;
    }
    return std::nullopt;
}

// Suzi granicu `cur` granicom `nb`. `tighter` je Gt za donju i Lt za gornju granicu;
// kod jednakih vrijednosti pobjeđuje isključiva. Usporedba isključivo kroz compare().
void narrow(std::optional<Value>& cur, bool& curIncl, const std::optional<Value>& nb, bool nbIncl,
            CmpOp tighter) {
    if (!nb) {
        return;
    }
    if (!cur || compare(*nb, tighter, *cur) == Tri::True) {
        cur = nb;
        curIncl = nbIncl;
    } else if (compare(*nb, CmpOp::Eq, *cur) == Tri::True) {
        curIncl = curIncl && nbIncl;
    }
}

void removeConsumed(Conjuncts& filter, const Conjuncts& consumed) {
    std::erase_if(filter, [&](const bound::BoundExpr* c) {
        return std::find(consumed.begin(), consumed.end(), c) != consumed.end();
    });
}

// Pristup tablici iz njezinih jednotabličnih konjunkata. Konjunkte koje pristup pokriva
// premješta u ScanAccess::consumed, a ostali ostaju u `filter` (rezidual).
// 1. Prvi Eq-sargable konjunkt čiji stupac ima ikakav indeks -> IndexEq (prvi indeks po kreiranju).
// 2. Inače prvi range-sargable konjunkt čiji stupac ima BTREE -> IndexRange (prvi BTREE); svi
//    range-sargable konjunkti na istom stupcu stapaju se u najužu granicu.
// 3. Inače SeqScan. Raspon nikad ne ide na HASH.
ScanAccess chooseAccess(const TableSchema& t, std::size_t slot, Conjuncts& filter) {
    std::vector<std::optional<Sargable>> sarg;
    sarg.reserve(filter.size());
    for (const bound::BoundExpr* c : filter) {
        sarg.push_back(matchSargable(*c, slot, t));
    }

    for (std::size_t i = 0; i < filter.size(); ++i) {
        if (!sarg[i] || !sarg[i]->eq) {
            continue;
        }
        const IndexDef* idx = firstIndexOn(t, sarg[i]->column, false);
        if (idx == nullptr) {
            continue;
        }
        ScanAccess a;
        a.kind = Access::IndexEq;
        a.index = idx->name;
        a.column = sarg[i]->column;
        a.key = sarg[i]->key;
        a.consumed.push_back(filter[i]);
        removeConsumed(filter, a.consumed);
        return a;
    }

    for (std::size_t i = 0; i < filter.size(); ++i) {
        if (!sarg[i] || sarg[i]->eq) {
            continue;
        }
        const IndexDef* idx = firstIndexOn(t, sarg[i]->column, true);
        if (idx == nullptr) {
            continue;
        }
        ScanAccess a;
        a.kind = Access::IndexRange;
        a.index = idx->name;
        a.column = sarg[i]->column;
        for (std::size_t j = i; j < filter.size(); ++j) {
            if (!sarg[j] || sarg[j]->eq || sarg[j]->column != a.column) {
                continue;
            }
            narrow(a.range.lo, a.range.loIncl, sarg[j]->lo, sarg[j]->loIncl, CmpOp::Gt);
            narrow(a.range.hi, a.range.hiIncl, sarg[j]->hi, sarg[j]->hiIncl, CmpOp::Lt);
            a.consumed.push_back(filter[j]);
        }
        removeConsumed(filter, a.consumed);
        return a;
    }

    return ScanAccess{};
}

std::unique_ptr<const ScanPlan> makeScan(const TableSchema& t, std::size_t slot,
                                         std::size_t slotCount, Conjuncts filter) {
    ScanAccess access = chooseAccess(t, slot, filter);
    return std::make_unique<const ScanPlan>(slot, t.id, t.name, std::move(access),
                                            std::move(filter), SlotLayout::single(slotCount, slot));
}

// ---------------------------------------------------------------------------
// Redoslijed joina (9b.3)
// ---------------------------------------------------------------------------

// Konjunkt s pripadnim skupom slotova.
struct SlottedConjunct {
    const bound::BoundExpr* expr = nullptr;
    std::vector<bool> slots;
    std::size_t count = 0;
};

// Parametrizirani lookup unutarnje tablice: konjunkt `inner = outer`, indeks na `inner`.
struct Probe {
    bound::BoundColumn inner;
    bound::BoundColumn outer;
    const IndexDef* index = nullptr;
};

// probe(s, L): prvi konjunkt (redoslijedom skupa) oblika `s.c = t.c'` (bilo koja orijentacija)
// s t iz L, t != s, gdje `s.c` ima indeks bilo koje vrste i tipovi oba stupca su jednaki.
std::optional<Probe> findProbe(const bound::BoundSelect& s, const std::vector<SlottedConjunct>& all,
                               std::size_t slot, const std::vector<bool>& placed) {
    const TableSchema& t = s.tables[slot].schema;
    for (const SlottedConjunct& sc : all) {
        if (sc.count != 2 || !sc.slots[slot] || sc.expr->kind() != bound::BoundExprKind::Compare) {
            continue;
        }
        const auto& cmp = sc.expr->as<bound::BoundCompare>();
        if (cmp.op != CmpOp::Eq || cmp.left->kind() != bound::BoundExprKind::Column ||
            cmp.right->kind() != bound::BoundExprKind::Column) {
            continue;
        }
        bound::BoundColumn inner = cmp.left->as<bound::BoundColumnRef>().column;
        bound::BoundColumn outer = cmp.right->as<bound::BoundColumnRef>().column;
        if (inner.tableSlot != slot) {
            std::swap(inner, outer);
        }
        if (inner.tableSlot != slot || outer.tableSlot == slot ||
            outer.tableSlot >= placed.size() || !placed[outer.tableSlot] ||
            inner.type != outer.type || inner.columnIndex >= t.columns.size() ||
            t.columns[inner.columnIndex].type != inner.type) {
            continue;
        }
        const IndexDef* idx = firstIndexOn(t, inner.columnIndex, false);
        if (idx == nullptr) {
            continue;
        }
        return Probe{inner, outer, idx};
    }
    return std::nullopt;
}

// connected(s, L): postoji konjunkt s |S| >= 2, s iz S i S ⊆ L ∪ {s}.
bool isConnected(const std::vector<SlottedConjunct>& all, std::size_t slot,
                 const std::vector<bool>& placed) {
    for (const SlottedConjunct& sc : all) {
        if (sc.count < 2 || !sc.slots[slot]) {
            continue;
        }
        bool covered = true;
        for (std::size_t k = 0; k < sc.slots.size(); ++k) {
            if (sc.slots[k] && k != slot && !placed[k]) {
                covered = false;
                break;
            }
        }
        if (covered) {
            return true;
        }
    }
    return false;
}

// Pohlepan left-deep redoslijed (order[0] je krajnje lijevi scan, tj. vanjska tablica).
// 1. Vanjska: najveći ključ (hasJoinIndex ? 0 : 1, rowCount); izjednačenje -> manji slot.
// 2. Sljedeća unutarnja: najmanji ključ (probe ? 0 : 1, connected ? 0 : 1, rowCount, slot).
// Za dvije tablice: tablica s indeksom na stupcu iz ON ide unutra, inače unutra ide manja.
std::vector<std::size_t> chooseJoinOrder(const bound::BoundSelect& s,
                                         const std::vector<SlottedConjunct>& all,
                                         std::span<const std::size_t> rowCounts) {
    const std::size_t n = s.tables.size();
    if (n == 1) {
        return {0};
    }

    std::vector<std::size_t> order;
    order.reserve(n);
    std::vector<bool> placed(n, false);

    std::size_t outer = 0;
    std::tuple<int, std::size_t> best{-1, 0};
    for (std::size_t slot = 0; slot < n; ++slot) {
        std::vector<bool> others(n, true);
        others[slot] = false;
        const int noIndex = findProbe(s, all, slot, others) ? 0 : 1;
        const std::tuple<int, std::size_t> key{noIndex, rowCounts[slot]};
        if (key > best) { // strogo: izjednačenje zadržava manji slot
            best = key;
            outer = slot;
        }
    }
    order.push_back(outer);
    placed[outer] = true;

    while (order.size() < n) {
        std::optional<std::tuple<int, int, std::size_t, std::size_t>> bestInner;
        for (std::size_t slot = 0; slot < n; ++slot) {
            if (placed[slot]) {
                continue;
            }
            const std::tuple<int, int, std::size_t, std::size_t> key{
                findProbe(s, all, slot, placed) ? 0 : 1, isConnected(all, slot, placed) ? 0 : 1,
                rowCounts[slot], slot};
            if (!bestInner || key < *bestInner) {
                bestInner = key;
            }
        }
        const std::size_t next = std::get<3>(*bestInner);
        order.push_back(next);
        placed[next] = true;
    }
    return order;
}

} // namespace

Conjuncts splitConjuncts(const bound::BoundExpr* e) {
    Conjuncts out;
    appendConjuncts(out, e);
    return out;
}

std::vector<bool> referencedSlots(const bound::BoundExpr& e, std::size_t slotCount) {
    std::vector<bool> out(slotCount, false);
    markSlots(e, out);
    return out;
}

PlanPtr planSelect(const bound::BoundSelect& s, std::span<const std::size_t> rowCounts) {
    const std::size_t n = s.tables.size();
    if (n == 0 || s.joinConditions.size() + 1 != n) {
        throw errors::internal("planner: malformed SELECT (tables and join conditions)");
    }
    if (n >= 2 ? rowCounts.size() != n : rowCounts.size() > 1) {
        throw errors::internal("planner: expected " + std::to_string(n) + " row counts, got " +
                               std::to_string(rowCounts.size()));
    }

    // 1. Skup konjunkata: ON uvjeti redom, zatim WHERE; uz svaki skup slotova koje referencira.
    Conjuncts flat;
    for (const bound::BoundExprPtr& on : s.joinConditions) {
        appendConjuncts(flat, on.get());
    }
    appendConjuncts(flat, s.where.get());
    std::vector<SlottedConjunct> all;
    all.reserve(flat.size());
    for (const bound::BoundExpr* c : flat) {
        SlottedConjunct sc{c, referencedSlots(*c, n), 0};
        sc.count = static_cast<std::size_t>(std::count(sc.slots.begin(), sc.slots.end(), true));
        all.push_back(std::move(sc));
    }

    // 2. Redoslijed joina.
    const std::vector<std::size_t> order = chooseJoinOrder(s, all, rowCounts);
    if (order.size() != n) {
        throw errors::internal("planner: join order does not cover all tables");
    }
    // depth[slot] = pozicija slota u left-deep redoslijedu.
    std::vector<std::size_t> depth(n, n);
    for (std::size_t p = 0; p < n; ++p) {
        if (order[p] >= n || depth[order[p]] != n) {
            throw errors::internal("planner: join order is not a permutation of slots");
        }
        depth[order[p]] = p;
    }

    // 3. Dodjela: scanFilter po slotu, joinOn po poziciji u redoslijedu (0 se ne koristi).
    std::vector<Conjuncts> scanFilter(n);
    std::vector<Conjuncts> joinOn(n);
    for (const SlottedConjunct& sc : all) {
        std::size_t only = 0;
        std::size_t deepest = 0;
        for (std::size_t slot = 0; slot < n; ++slot) {
            if (sc.slots[slot]) {
                only = slot;
                deepest = std::max(deepest, depth[slot]);
            }
        }
        if (sc.count == 0) {
            scanFilter[order[0]].push_back(sc.expr);
        } else if (sc.count == 1) {
            scanFilter[only].push_back(sc.expr);
        } else {
            joinOn[deepest].push_back(sc.expr);
        }
    }

    // 4. Left-deep stablo i layout spojenog reda. Unutarnja tablica s probe dobiva IndexParam
    //    (ključ iz LIJEVOG retka), a njezini jednotablični konjunkti ostaju rezidual.
    SlotLayout layout;
    layout.offset.assign(n, SlotLayout::kAbsent);
    layout.offset[order[0]] = 0;
    std::size_t width = s.tables[order[0]].schema.columns.size();
    std::vector<bool> placed(n, false);
    placed[order[0]] = true;
    PlanPtr cur = makeScan(s.tables[order[0]].schema, order[0], n, std::move(scanFilter[order[0]]));
    for (std::size_t p = 1; p < n; ++p) {
        const std::size_t slot = order[p];
        const TableSchema& t = s.tables[slot].schema;
        std::unique_ptr<const ScanPlan> right;
        if (const std::optional<Probe> probe = findProbe(s, all, slot, placed)) {
            const std::optional<std::size_t> outerPos = layout.position(probe->outer);
            if (!outerPos) {
                throw errors::internal("planner: index lookup key is not in the left row");
            }
            ScanAccess access;
            access.kind = Access::IndexParam;
            access.index = probe->index->name;
            access.column = probe->inner.columnIndex;
            access.outerPos = *outerPos;
            access.outerColumn = probe->outer;
            right = std::make_unique<const ScanPlan>(slot, t.id, t.name, std::move(access),
                                                     std::move(scanFilter[slot]),
                                                     SlotLayout::single(n, slot));
        } else {
            right = makeScan(t, slot, n, std::move(scanFilter[slot]));
        }
        layout.offset[slot] = width;
        width += t.columns.size();
        placed[slot] = true;
        cur = std::make_unique<const JoinPlan>(std::move(cur), std::move(right),
                                               std::move(joinOn[p]), layout);
    }

    // 5. Završni Project: stupci rezultata redoslijedom iz upita (source je u slot koordinatama,
    //    pa preslagivanje tablica na njega ne utječe).
    std::vector<std::size_t> positions;
    std::vector<std::string> names;
    positions.reserve(s.output.size());
    names.reserve(s.output.size());
    bool identity = s.output.size() == width;
    for (const bound::OutputColumn& o : s.output) {
        const std::optional<std::size_t> pos = layout.position(o.source);
        if (!pos || *pos >= width) {
            throw errors::internal("planner: output column " + o.name + " is not in the plan");
        }
        identity = identity && *pos == positions.size();
        positions.push_back(*pos);
        names.push_back(o.name);
    }
    if (identity) {
        return cur;
    }
    return std::make_unique<const ProjectPlan>(std::move(cur), std::move(positions),
                                               std::move(names));
}

std::unique_ptr<const ScanPlan> planTableAccess(const TableSchema& t,
                                                const bound::BoundExpr* where) {
    Conjuncts filter = splitConjuncts(where);
    for (const bound::BoundExpr* c : filter) {
        (void)referencedSlots(*c, 1); // stupac izvan slota 0 -> internal
    }
    return makeScan(t, 0, 1, std::move(filter));
}

} // namespace lusql::planner
