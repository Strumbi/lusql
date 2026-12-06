#pragma once

// Recursive-descent parser podržanog SQL podskupa (§3, §4, koraci 7.2–7.6).
//
// - Naredbe se parsiraju rekurzivnim spustom, a izrazi precedence climbingom:
//   OR (1) < AND (2) < prefiks NOT (3) < usporedbe / IS [NOT] NULL / [NOT] BETWEEN (4,
//   neasocijativno) < primarni izrazi (5).
// - Granice BETWEEN-a parsiraju se na razini primarnog izraza, pa `AND` koji pripada
//   BETWEEN-u nikad ne postaje logički `AND`.
// - Parser provjerava samo sintaksu i ne zna za catalog. Konstrukcije izvan opsega (§4)
//   javljaju se kao errors::unsupported(feature, pos), a ostale greške kao errors::parse.

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "lusql/error.h"
#include "sql/ast.h"
#include "sql/token.h"

namespace lusql {

// Granica dubine izraza, s dvije primjene i istom porukom "expression nested too deeply":
// 1. visina svakog izgrađenog čvora (ast::Expr::height(), list = 1) je najviše kMaxExprDepth;
//    analyzer i executor zato smiju rekurzivno obilaziti izraze;
// 2. rekurzija samog parsera: broj otvorenih zagrada i prefiksnih NOT-ova je najviše
//    kMaxExprDepth (zagrade ne povećavaju visinu stabla, ali produbljuju stog parsera).
inline constexpr int kMaxExprDepth = 200;

class Parser {
  public:
    // Zadnji token mora biti Eof, inače errors::internal.
    explicit Parser(std::vector<Token> tokens);

    // Jedna naredba, opcionalni ';', zatim Eof.
    ast::StmtPtr parseStatement();

    // Cijeli ulaz je jedan izraz, zatim Eof (za testove).
    ast::ExprPtr parseExpression();

  private:
    // Iza kraja vraća Eof.
    const Token& peek(std::size_t ahead = 0) const noexcept;
    // Vraća trenutni token i pomiče se; nikad ne prelazi Eof.
    const Token& advance() noexcept;
    // Ako je trenutni token vrste k, konzumira ga i vraća true.
    bool match(TokenKind k);
    // Konzumira token vrste k ili baca grešku "expected <what>, found ...".
    // Prazan `what` znači opis same vrste (NULL, '(').
    const Token& expect(TokenKind k, std::string_view what = {});
    // Identifikator na mjestu imena ("table name", "column name", ...). Rezervirana riječ
    // ovdje daje parse grešku, ne unsupported.
    std::string expectName(std::string_view what);

    // Baca grešku na tokenu `at` (mora biti iz toks_). Konstrukcije izvan opsega daju
    // unsupported; inače "expected <expected>, found <D>" ili "unexpected <D>".
    [[noreturn]] void fail(const Token& at, std::string_view expected = {});

    // Ako trenutni identifikator započinje poziv funkcije `f(`, baca unsupported.
    void rejectFunctionCall() const;
    // Ako trenutni token započinje aritmetiku (+ - * /), baca unsupported.
    void rejectArithmetic() const;

    // Naredbe
    ast::StmtPtr parseCreateTable(const Token& start);
    ast::StmtPtr parseCreateIndex(const Token& start);
    ast::StmtPtr parseDropTable(const Token& start);
    ast::StmtPtr parseAlterTable(const Token& start);
    ast::StmtPtr parseInsert(const Token& start);
    ast::StmtPtr parseUpdate(const Token& start);
    ast::StmtPtr parseDelete(const Token& start);
    ast::StmtPtr parseSelect(const Token& start);
    ast::ColumnDef parseColumnDef();
    ast::TableRef parseTableRef();
    // expected: "column name or '*'" za prvu stavku, "column name" za svaku iza zareza.
    std::unique_ptr<const ast::ColumnRef> parseProjectionItem(std::string_view expected);
    ast::ExprPtr parseOptionalWhere();

    // Izrazi
    ast::ExprPtr parseExpr(int minPrec);
    ast::ExprPtr parseNot();
    ast::ExprPtr parsePredicate();
    ast::ExprPtr parsePrimary();
    ast::ExprPtr parseAtom();

    std::vector<Token> toks_;
    std::size_t i_ = 0;
    int depth_ = 0; // otvorene zagrade + prefiksni NOT-ovi (rekurzija parsera)
};

// Tokenizira i parsira jednu naredbu. origin je pozicija prvog bajta sql-a u izvornom tekstu.
ast::StmtPtr parseStatement(std::string_view sql, SourcePos origin = {});

// Tokenizira i parsira jedan izraz (za testove).
ast::ExprPtr parseExpression(std::string_view sql);

} // namespace lusql
