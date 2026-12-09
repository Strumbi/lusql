#pragma once

// Bound struktura (faza 8, §5): izlaz Bindera, ulaz planera i executora.
//
// Pravila (isti obrazac kao AST, LOG faza 7, odluka 2):
// - Čvorovi žive samo na heapu, nekopirljivi su i nepomični; članovi su `const`, djeca
//   `std::unique_ptr<const T>`. Vrsta je oznaka (`kind()`), pristup kroz `as<T>()`.
//   Potrošači rade `switch` BEZ `default:`, pa -Wswitch uz -Werror javlja nepokrivenu vrstu.
// - Imena su već pretvorena u pozicije: stupac je BoundColumn{tableSlot, columnIndex, type}.
// - `tableSlot` je logički indeks tablice u FROM redoslijedu (FROM = 0, i-ti JOIN = i+1;
//   UPDATE/DELETE uvijek 0). To NIJE pomak u spojenom retku: planer bira redoslijed joina i
//   sam računa pomak po slotu, a završni Project mapira OutputColumn::source u njega.
// - Tip izraza je ExprType; nullopt znači netipizirani NULL literal (kompatibilan sa svime).
// - Svaki bound čvor nastaje iz točno jednog AST čvora, pa je visina bound stabla jednaka
//   visini AST-a (<= kMaxExprDepth). Rekurzivni obilasci zato imaju ograničenu dubinu.
// - Sheme tablica su snimke (TableSchema po vrijednosti), ne reference u Catalog: DDL mutira
//   Catalog, a snimka vrijedi za cijeli život bound naredbe.

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catalog/schema.h"
#include "common/compare.h"
#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql::bound {

// Tip rezultata izraza; nullopt = netipizirani NULL literal.
using ExprType = std::optional<Type>;

// Razriješen stupac: pozicija tablice (slot), pozicija stupca u shemi i njegov tip.
struct BoundColumn {
    std::size_t tableSlot = 0;
    std::size_t columnIndex = 0;
    Type type = Type::Integer;

    friend bool operator==(const BoundColumn&, const BoundColumn&) = default;
};

// ---------------------------------------------------------------------------
// Izrazi
// ---------------------------------------------------------------------------

enum class BoundExprKind : std::uint8_t { Literal, Column, Compare, And, Or, Not, IsNull, Between };

class BoundExpr {
  public:
    BoundExpr(const BoundExpr&) = delete;
    BoundExpr& operator=(const BoundExpr&) = delete;
    virtual ~BoundExpr() = default;

    BoundExprKind kind() const noexcept { return kind_; }
    // Tip rezultata; predikati su uvijek BOOLEAN, NULL literal je nullopt.
    const ExprType& type() const noexcept { return type_; }
    // Visina podstabla (list = 1), jednaka visini izvornog AST čvora.
    std::uint32_t height() const noexcept { return height_; }

    template <class T> const T& as() const noexcept {
        assert(kind_ == T::kKind);
        return static_cast<const T&>(*this);
    }

  protected:
    BoundExpr(BoundExprKind k, ExprType t, std::uint32_t h) noexcept
        : kind_(k), type_(t), height_(h) {}

  private:
    const BoundExprKind kind_;
    const ExprType type_;
    const std::uint32_t height_;
};

// nullptr znači "nema" (npr. naredba bez WHERE).
using BoundExprPtr = std::unique_ptr<const BoundExpr>;

namespace detail {
inline std::uint32_t heightOf(const BoundExprPtr& e) noexcept {
    return e ? e->height() : 0;
}
} // namespace detail

struct BoundLiteral final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Literal;
    explicit BoundLiteral(Value v) : BoundExpr(kKind, typeOf(v), 1), value(std::move(v)) {}

    const Value value;
};

struct BoundColumnRef final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Column;
    explicit BoundColumnRef(BoundColumn c) noexcept : BoundExpr(kKind, c.type, 1), column(c) {}

    const BoundColumn column;
};

struct BoundCompare final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Compare;
    BoundCompare(CmpOp o, BoundExprPtr l, BoundExprPtr r)
        : BoundExpr(kKind, Type::Boolean, 1 + std::max(detail::heightOf(l), detail::heightOf(r))),
          op(o), left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const CmpOp op;
    const BoundExprPtr left;
    const BoundExprPtr right;
};

struct BoundAnd final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::And;
    BoundAnd(BoundExprPtr l, BoundExprPtr r)
        : BoundExpr(kKind, Type::Boolean, 1 + std::max(detail::heightOf(l), detail::heightOf(r))),
          left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const BoundExprPtr left;
    const BoundExprPtr right;
};

struct BoundOr final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Or;
    BoundOr(BoundExprPtr l, BoundExprPtr r)
        : BoundExpr(kKind, Type::Boolean, 1 + std::max(detail::heightOf(l), detail::heightOf(r))),
          left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const BoundExprPtr left;
    const BoundExprPtr right;
};

struct BoundNot final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Not;
    explicit BoundNot(BoundExprPtr o)
        : BoundExpr(kKind, Type::Boolean, 1 + detail::heightOf(o)), operand(std::move(o)) {
        assert(operand);
    }

    const BoundExprPtr operand;
};

// `x IS NULL` (negated = false) ili `x IS NOT NULL` (negated = true).
struct BoundIsNull final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::IsNull;
    BoundIsNull(BoundExprPtr o, bool neg)
        : BoundExpr(kKind, Type::Boolean, 1 + detail::heightOf(o)), operand(std::move(o)),
          negated(neg) {
        assert(operand);
    }

    const BoundExprPtr operand;
    const bool negated;
};

// `x [NOT] BETWEEN low AND high`.
struct BoundBetween final : BoundExpr {
    static constexpr auto kKind = BoundExprKind::Between;
    BoundBetween(BoundExprPtr o, BoundExprPtr lo, BoundExprPtr hi, bool neg)
        : BoundExpr(
              kKind, Type::Boolean,
              1 + std::max({detail::heightOf(o), detail::heightOf(lo), detail::heightOf(hi)})),
          operand(std::move(o)), low(std::move(lo)), high(std::move(hi)), negated(neg) {
        assert(operand && low && high);
    }

    const BoundExprPtr operand;
    const BoundExprPtr low;
    const BoundExprPtr high;
    const bool negated;
};

// ---------------------------------------------------------------------------
// Pomoćni agregati (pomični, unutar vektora; nakon izgradnje dohvatljivi samo kao const)
// ---------------------------------------------------------------------------

// Tablica u opsegu. `qualifier` je alias ili ime tablice, kako je napisano u upitu.
struct BoundTableRef {
    TableSchema schema;
    std::string qualifier;
};

// Stupac rezultata. `name`: kod `*` deklarirano ime iz sheme, inače kako je napisano
// (`u.name`, `NAME`).
struct OutputColumn {
    std::string name;
    Type type = Type::Integer;
    BoundColumn source;
};

// `SET column = value`; column je pozicija u shemi ciljne tablice (slot 0).
struct BoundAssignment {
    std::size_t column = 0;
    BoundExprPtr value;
};

// ---------------------------------------------------------------------------
// Naredbe
// ---------------------------------------------------------------------------

enum class BoundStmtKind : std::uint8_t {
    CreateTable,
    DropTable,
    AlterAddColumn,
    CreateIndex,
    Insert,
    Update,
    Delete,
    Select
};

class BoundStatement {
  public:
    BoundStatement(const BoundStatement&) = delete;
    BoundStatement& operator=(const BoundStatement&) = delete;
    virtual ~BoundStatement() = default;

    BoundStmtKind kind() const noexcept { return kind_; }

    template <class T> const T& as() const noexcept {
        assert(kind_ == T::kKind);
        return static_cast<const T&>(*this);
    }

  protected:
    explicit BoundStatement(BoundStmtKind k) noexcept : kind_(k) {}

  private:
    const BoundStmtKind kind_;
};

using BoundStmtPtr = std::unique_ptr<const BoundStatement>;

// Ime kako je napisano; tipovi su već razriješeni.
struct BoundCreateTable final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::CreateTable;
    BoundCreateTable(std::string n, std::vector<ColumnDef> cols)
        : BoundStatement(kKind), name(std::move(n)), columns(std::move(cols)) {}

    const std::string name;
    const std::vector<ColumnDef> columns;
};

// exists = false samo uz IF EXISTS nad nepostojećom tablicom: naredba je no-op, a id je
// kInvalidTableId. Za postojeću tablicu id je TableId iz trenutka vezanja; executeDdl ga
// uspoređuje s Catalogom, pa zastarjeli DROP (DROP + CREATE iste tablice između bind i
// execute) ne može obrisati novu tablicu (faza 10, obrana u dubinu uz "nema keša planova").
struct BoundDropTable final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::DropTable;
    BoundDropTable(std::string n, TableId tid, bool ex)
        : BoundStatement(kKind), name(std::move(n)), id(tid), exists(ex) {}

    const std::string name;
    const TableId id;
    const bool exists;
};

struct BoundAlterAddColumn final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::AlterAddColumn;
    BoundAlterAddColumn(TableSchema t, ColumnDef c)
        : BoundStatement(kKind), table(std::move(t)), column(std::move(c)) {}

    const TableSchema table;
    const ColumnDef column;
};

struct BoundCreateIndex final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::CreateIndex;
    BoundCreateIndex(std::string idx, TableSchema t, std::size_t col, IndexKind k)
        : BoundStatement(kKind), index(std::move(idx)), table(std::move(t)), column(col),
          indexKind(k) {}

    const std::string index;
    const TableSchema table;
    const std::size_t column;
    const IndexKind indexKind;
};

// Svaki red ima točno table.columns.size() izraza, redoslijedom deklaracije;
// nenavedeni stupci su BoundLiteral(NULL).
struct BoundInsert final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::Insert;
    BoundInsert(TableSchema t, std::vector<std::vector<BoundExprPtr>> rs)
        : BoundStatement(kKind), table(std::move(t)), rows(std::move(rs)) {}

    const TableSchema table;
    const std::vector<std::vector<BoundExprPtr>> rows;
};

struct BoundUpdate final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::Update;
    BoundUpdate(TableSchema t, std::vector<BoundAssignment> asg, BoundExprPtr w)
        : BoundStatement(kKind), table(std::move(t)), assignments(std::move(asg)),
          where(std::move(w)) {}

    const TableSchema table;
    const std::vector<BoundAssignment> assignments;
    const BoundExprPtr where; // nullptr = svi retci
};

struct BoundDelete final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::Delete;
    BoundDelete(TableSchema t, BoundExprPtr w)
        : BoundStatement(kKind), table(std::move(t)), where(std::move(w)) {}

    const TableSchema table;
    const BoundExprPtr where; // nullptr = svi retci
};

// tables[slot] u FROM redoslijedu; joinConditions[i] pripada tables[i + 1].
struct BoundSelect final : BoundStatement {
    static constexpr auto kKind = BoundStmtKind::Select;
    BoundSelect(std::vector<BoundTableRef> ts, std::vector<BoundExprPtr> ons, BoundExprPtr w,
                std::vector<OutputColumn> out)
        : BoundStatement(kKind), tables(std::move(ts)), joinConditions(std::move(ons)),
          where(std::move(w)), output(std::move(out)) {
        assert(!tables.empty() && joinConditions.size() + 1 == tables.size());
    }

    const std::vector<BoundTableRef> tables;
    const std::vector<BoundExprPtr> joinConditions;
    const BoundExprPtr where; // nullptr = bez WHERE
    const std::vector<OutputColumn> output;
};

} // namespace lusql::bound
