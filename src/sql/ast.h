#pragma once

// Nepromjenjivo apstraktno sintaksno stablo (AST) podržanog SQL podskupa (§4, korak 7.1).
//
// Pravila:
// - Čvorovi žive samo na heapu, nekopirljivi su i nepomični. Svi članovi su `const`,
//   a djeca se drže kao `std::unique_ptr<const T>`. Nema settera.
// - Vrsta čvora je oznaka (`kind()`), a pristup konkretnom tipu ide kroz `as<T>()`.
//   Potrošači rade `switch (x.kind())` BEZ `default:`, pa -Wswitch uz -Werror javlja
//   svaku novu vrstu koja nije pokrivena.
// - AST ne zna za catalog: imena su stringovi kako su napisani, tip stupca također.
// - `pos()` je pozicija prvog tokena izraza ili naredbe.
// - `Expr::height()` je visina podstabla (list = 1, inače 1 + najveća visina djeteta).
//   Računa se u konstruktoru iz već izgrađene djece, dakle inkrementalno i bez obilaska.
//   Parser odbija izraz s visinom većom od kMaxExprDepth (sql/parser.h), pa svaki
//   rekurzivni obilazak izraza (printer, analyzer, executor, destruktor) ima ograničenu dubinu.

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lusql/error.h" // SourcePos
#include "lusql/value.h"

namespace lusql::ast {

// ---------------------------------------------------------------------------
// Izrazi
// ---------------------------------------------------------------------------

enum class ExprKind : std::uint8_t { Literal, ColumnRef, Compare, And, Or, Not, IsNull, Between };

class Expr {
  public:
    Expr(const Expr&) = delete;
    Expr& operator=(const Expr&) = delete;
    virtual ~Expr() = default;

    ExprKind kind() const noexcept { return kind_; }
    SourcePos pos() const noexcept { return pos_; }
    // Visina podstabla: Literal i ColumnRef su 1, ostali 1 + najveća visina djeteta.
    std::uint32_t height() const noexcept { return height_; }

    template <class T> const T& as() const noexcept {
        assert(kind_ == T::kKind);
        return static_cast<const T&>(*this);
    }

  protected:
    Expr(ExprKind k, SourcePos p, std::uint32_t h) noexcept : kind_(k), pos_(p), height_(h) {}

  private:
    const ExprKind kind_;
    const SourcePos pos_;
    const std::uint32_t height_;
};

// nullptr znači "nema" (npr. naredba bez WHERE).
using ExprPtr = std::unique_ptr<const Expr>;

namespace detail {
// Visina djeteta; nullptr (kršenje invarijante, hvata ga assert u konstruktoru) vrijedi 0.
inline std::uint32_t heightOf(const ExprPtr& e) noexcept {
    return e ? e->height() : 0;
}
} // namespace detail

enum class CompareOp : std::uint8_t { Eq, NotEq, Lt, LtEq, Gt, GtEq };

// "=", "<>", "<", "<=", ">", ">="
inline std::string_view compareOpSymbol(CompareOp op) noexcept {
    switch (op) {
    case CompareOp::Eq:
        return "=";
    case CompareOp::NotEq:
        return "<>";
    case CompareOp::Lt:
        return "<";
    case CompareOp::LtEq:
        return "<=";
    case CompareOp::Gt:
        return ">";
    case CompareOp::GtEq:
        return ">=";
    }
    return "?"; // nedostižno za ispravnu vrijednost enuma
}

// INTEGER, TEXT, BOOLEAN ili NULL; unarni predznak je već primijenjen (-5 je Literal -5).
struct Literal final : Expr {
    static constexpr auto kKind = ExprKind::Literal;
    Literal(Value v, SourcePos p) : Expr(kKind, p, 1), value(std::move(v)) {}

    const Value value;
};

// `name` ili `qualifier.name`, oboje kako su napisani.
struct ColumnRef final : Expr {
    static constexpr auto kKind = ExprKind::ColumnRef;
    ColumnRef(std::optional<std::string> q, std::string n, SourcePos p)
        : Expr(kKind, p, 1), qualifier(std::move(q)), name(std::move(n)) {}

    const std::optional<std::string> qualifier;
    const std::string name;
};

struct Compare final : Expr {
    static constexpr auto kKind = ExprKind::Compare;
    Compare(CompareOp o, ExprPtr l, ExprPtr r, SourcePos p)
        : Expr(kKind, p, 1 + std::max(detail::heightOf(l), detail::heightOf(r))), op(o),
          left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const CompareOp op;
    const ExprPtr left;
    const ExprPtr right;
};

// Binarno; lanac `a AND b AND c` je lijevo asocijativan: And(And(a, b), c).
struct And final : Expr {
    static constexpr auto kKind = ExprKind::And;
    And(ExprPtr l, ExprPtr r, SourcePos p)
        : Expr(kKind, p, 1 + std::max(detail::heightOf(l), detail::heightOf(r))),
          left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const ExprPtr left;
    const ExprPtr right;
};

struct Or final : Expr {
    static constexpr auto kKind = ExprKind::Or;
    Or(ExprPtr l, ExprPtr r, SourcePos p)
        : Expr(kKind, p, 1 + std::max(detail::heightOf(l), detail::heightOf(r))),
          left(std::move(l)), right(std::move(r)) {
        assert(left && right);
    }

    const ExprPtr left;
    const ExprPtr right;
};

// Prefiks `NOT x`. `x NOT BETWEEN ...` nije Not, nego Between{negated = true}.
struct Not final : Expr {
    static constexpr auto kKind = ExprKind::Not;
    Not(ExprPtr o, SourcePos p) : Expr(kKind, p, 1 + detail::heightOf(o)), operand(std::move(o)) {
        assert(operand);
    }

    const ExprPtr operand;
};

// `x IS NULL` (negated = false) ili `x IS NOT NULL` (negated = true).
struct IsNull final : Expr {
    static constexpr auto kKind = ExprKind::IsNull;
    IsNull(ExprPtr o, bool neg, SourcePos p)
        : Expr(kKind, p, 1 + detail::heightOf(o)), operand(std::move(o)), negated(neg) {
        assert(operand);
    }

    const ExprPtr operand;
    const bool negated;
};

// `x [NOT] BETWEEN low AND high`.
struct Between final : Expr {
    static constexpr auto kKind = ExprKind::Between;
    Between(ExprPtr o, ExprPtr lo, ExprPtr hi, bool neg, SourcePos p)
        : Expr(kKind, p,
               1 + std::max({detail::heightOf(o), detail::heightOf(lo), detail::heightOf(hi)})),
          operand(std::move(o)), low(std::move(lo)), high(std::move(hi)), negated(neg) {
        assert(operand && low && high);
    }

    const ExprPtr operand;
    const ExprPtr low;
    const ExprPtr high;
    const bool negated;
};

// ---------------------------------------------------------------------------
// Naredbe
// ---------------------------------------------------------------------------

enum class StmtKind : std::uint8_t {
    CreateTable,
    DropTable,
    AlterAddColumn,
    CreateIndex,
    Insert,
    Update,
    Delete,
    Select
};

class Statement {
  public:
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    virtual ~Statement() = default;

    StmtKind kind() const noexcept { return kind_; }
    SourcePos pos() const noexcept { return pos_; }

    template <class T> const T& as() const noexcept {
        assert(kind_ == T::kKind);
        return static_cast<const T&>(*this);
    }

  protected:
    Statement(StmtKind k, SourcePos p) noexcept : kind_(k), pos_(p) {}

  private:
    const StmtKind kind_;
    const SourcePos pos_;
};

using StmtPtr = std::unique_ptr<const Statement>;

// Pomoćni agregati. Članovi NISU const jer moraju biti pomični unutar vektora,
// ali su dohvatljivi samo kroz const člana čvora, pa su nakon izgradnje nepromjenjivi.

// Tip je string kako je napisan; parseType() zove analyzer (faza 8).
struct ColumnDef {
    std::string name;
    std::string typeName;
};

struct TableRef {
    std::string name;
    std::optional<std::string> alias;
};

// INNER JOIN; `on` nikad nije nullptr.
struct Join {
    TableRef table;
    ExprPtr on;
};

struct Assignment {
    std::string column;
    ExprPtr value;
};

// Parserov enum metode indeksa; analyzer ga preslikava u catalog::IndexKind.
enum class IndexMethod : std::uint8_t { Hash, BTree };

struct CreateTable final : Statement {
    static constexpr auto kKind = StmtKind::CreateTable;
    CreateTable(std::string t, std::vector<ColumnDef> cols, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), columns(std::move(cols)) {}

    const std::string table;
    const std::vector<ColumnDef> columns;
};

struct DropTable final : Statement {
    static constexpr auto kKind = StmtKind::DropTable;
    DropTable(std::string t, bool ifEx, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), ifExists(ifEx) {}

    const std::string table;
    const bool ifExists;
};

struct AlterAddColumn final : Statement {
    static constexpr auto kKind = StmtKind::AlterAddColumn;
    AlterAddColumn(std::string t, ColumnDef c, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), column(std::move(c)) {}

    const std::string table;
    const ColumnDef column;
};

struct CreateIndex final : Statement {
    static constexpr auto kKind = StmtKind::CreateIndex;
    CreateIndex(std::string idx, std::string t, std::string col, IndexMethod m, SourcePos p)
        : Statement(kKind, p), index(std::move(idx)), table(std::move(t)), column(std::move(col)),
          method(m) {}

    const std::string index;
    const std::string table;
    const std::string column;
    const IndexMethod method;
};

// `columns` je nullopt kad lista stupaca nije napisana. Svaki red je lista izraza
// (u podskupu samo literali, ali to provjerava analyzer).
struct Insert final : Statement {
    static constexpr auto kKind = StmtKind::Insert;
    Insert(std::string t, std::optional<std::vector<std::string>> cols,
           std::vector<std::vector<ExprPtr>> rs, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), columns(std::move(cols)), rows(std::move(rs)) {}

    const std::string table;
    const std::optional<std::vector<std::string>> columns;
    const std::vector<std::vector<ExprPtr>> rows;
};

struct Update final : Statement {
    static constexpr auto kKind = StmtKind::Update;
    Update(std::string t, std::vector<Assignment> asg, ExprPtr w, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), assignments(std::move(asg)),
          where(std::move(w)) {}

    const std::string table;
    const std::vector<Assignment> assignments;
    const ExprPtr where; // nullptr = bez WHERE
};

struct Delete final : Statement {
    static constexpr auto kKind = StmtKind::Delete;
    Delete(std::string t, ExprPtr w, SourcePos p)
        : Statement(kKind, p), table(std::move(t)), where(std::move(w)) {}

    const std::string table;
    const ExprPtr where; // nullptr = bez WHERE
};

// `SELECT *` ima star = true i praznu listu projekcija.
struct Select final : Statement {
    static constexpr auto kKind = StmtKind::Select;
    Select(bool st, std::vector<std::unique_ptr<const ColumnRef>> proj, TableRef f,
           std::vector<Join> js, ExprPtr w, SourcePos p)
        : Statement(kKind, p), star(st), projections(std::move(proj)), from(std::move(f)),
          joins(std::move(js)), where(std::move(w)) {
        assert(star == projections.empty());
    }

    const bool star;
    const std::vector<std::unique_ptr<const ColumnRef>> projections;
    const TableRef from;
    const std::vector<Join> joins;
    const ExprPtr where; // nullptr = bez WHERE
};

} // namespace lusql::ast
