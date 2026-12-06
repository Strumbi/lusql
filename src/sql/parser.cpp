#include "sql/parser.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

#include "common/ident.h"
#include "lusql/value.h"
#include "sql/keywords.h"
#include "sql/tokenizer.h"

namespace lusql {

namespace {

using K = TokenKind;

constexpr auto kAggregates = std::to_array<std::string_view>({"COUNT", "SUM", "AVG", "MIN", "MAX"});

bool isAggregateName(std::string_view name) noexcept {
    for (std::string_view agg : kAggregates) {
        if (identEquals(name, agg)) {
            return true;
        }
    }
    return false;
}

bool isArithmetic(TokenKind k) noexcept {
    return k == K::Plus || k == K::Minus || k == K::Star || k == K::Slash;
}

std::optional<ast::CompareOp> compareOpOf(TokenKind k) noexcept {
    switch (k) {
    case K::Eq:
        return ast::CompareOp::Eq;
    case K::NotEq:
        return ast::CompareOp::NotEq;
    case K::Lt:
        return ast::CompareOp::Lt;
    case K::LtEq:
        return ast::CompareOp::LtEq;
    case K::Gt:
        return ast::CompareOp::Gt;
    case K::GtEq:
        return ast::CompareOp::GtEq;
    default:
        return std::nullopt;
    }
}

// Razina binarnog logičkog operatora; 0 znači "nije binarni logički operator".
int binaryPrec(TokenKind k) noexcept {
    if (k == K::KwOr) {
        return 1;
    }
    if (k == K::KwAnd) {
        return 2;
    }
    return 0;
}

// Upravo izgrađeni čvor smije imati visinu najviše kMaxExprDepth; inače parse greška na
// poziciji operatora koji ga je stvorio. Djeca su već provjerena (visina <= kMaxExprDepth),
// pa nijedno stablo dublje od kMaxExprDepth + 1 nikad ne nastane.
ast::ExprPtr limitHeight(ast::ExprPtr e, SourcePos at) {
    if (e->height() > static_cast<std::uint32_t>(kMaxExprDepth)) {
        throw errors::parse(at, "expression nested too deeply");
    }
    return e;
}

// Kanonski oblik rezervirane riječi ("ORDER" za "order").
std::string_view canonicalWord(const Token& t) noexcept {
    const KeywordEntry* kw = findKeyword(t.text);
    return kw != nullptr ? kw->word : std::string_view{t.text};
}

// Opis tokena za poruke: "end of input", "identifier 'x'", "integer literal 42",
// "string literal 'a''b'", "keyword FROM", "reserved word ORDER", "'('".
std::string describe(const Token& t) {
    if (t.kind == K::Eof) {
        return "end of input";
    }
    if (t.kind == K::Identifier) {
        return "identifier '" + t.text + "'";
    }
    if (t.kind == K::Integer) {
        return "integer literal " + t.text;
    }
    if (t.kind == K::String) {
        return "string literal " + t.text;
    }
    if (isKeyword(t.kind)) {
        return "keyword " + std::string{tokenKindName(t.kind)};
    }
    if (t.kind == K::ReservedUnsupported) {
        return "reserved word " + std::string{canonicalWord(t)};
    }
    return "'" + std::string{tokenKindName(t.kind)} + "'";
}

// Opis očekivane vrste: "NULL", "'('", "identifier", "end of input".
std::string describeKind(TokenKind k) {
    if (isKeyword(k) || k == K::Eof || k == K::Identifier || k == K::Integer || k == K::String ||
        k == K::ReservedUnsupported) {
        return std::string{tokenKindName(k)};
    }
    return "'" + std::string{tokenKindName(k)} + "'";
}

} // namespace

// ---------------------------------------------------------------------------
// Osnovne operacije nad nizom tokena
// ---------------------------------------------------------------------------

Parser::Parser(std::vector<Token> tokens) : toks_(std::move(tokens)) {
    if (toks_.empty() || toks_.back().kind != K::Eof) {
        throw errors::internal("parser: token stream must end with Eof");
    }
}

const Token& Parser::peek(std::size_t ahead) const noexcept {
    const std::size_t j = i_ + ahead;
    return j < toks_.size() ? toks_[j] : toks_.back();
}

const Token& Parser::advance() noexcept {
    const Token& t = toks_[i_];
    if (t.kind != K::Eof) {
        ++i_;
    }
    return t;
}

bool Parser::match(TokenKind k) {
    if (peek().kind == k) {
        advance();
        return true;
    }
    return false;
}

const Token& Parser::expect(TokenKind k, std::string_view what) {
    if (peek().kind != k) {
        if (what.empty()) {
            fail(peek(), describeKind(k));
        }
        fail(peek(), what);
    }
    return advance();
}

std::string Parser::expectName(std::string_view what) {
    const Token& t = peek();
    if (t.kind == K::Identifier) {
        return advance().text;
    }
    if (t.kind == K::ReservedUnsupported) {
        // Na mjestu imena rezervirana riječ je vjerojatno pokušaj imena, ne konstrukcija.
        throw errors::parse(t.pos, "expected " + std::string{what} + ", found " + describe(t));
    }
    fail(t, what);
}

void Parser::fail(const Token& at, std::string_view expected) {
    switch (at.kind) {
    case K::ReservedUnsupported: {
        const KeywordEntry* kw = findKeyword(at.text);
        throw errors::unsupported(kw != nullptr ? kw->feature : std::string_view{at.text}, at.pos);
    }
    case K::BangEq:
        throw errors::unsupported("operator != (use <>)", at.pos);
    case K::Plus:
    case K::Minus:
    case K::Slash:
        throw errors::unsupported("arithmetic", at.pos);
    case K::LParen: {
        // `(SELECT` bilo gdje je subquery; sljedeći token tražimo po položaju `at` u toks_.
        const Token* p = &at;
        const std::less<const Token*> before;
        if (!before(p, toks_.data()) && before(p, toks_.data() + toks_.size() - 1) &&
            (p + 1)->kind == K::KwSelect) {
            throw errors::unsupported("subqueries", at.pos);
        }
        break;
    }
    default:
        break;
    }
    if (expected.empty()) {
        throw errors::parse(at.pos, "unexpected " + describe(at));
    }
    throw errors::parse(at.pos, "expected " + std::string{expected} + ", found " + describe(at));
}

void Parser::rejectFunctionCall() const {
    const Token& name = peek();
    if (name.kind == K::Identifier && peek(1).kind == K::LParen) {
        throw errors::unsupported(isAggregateName(name.text) ? "aggregate functions" : "functions",
                                  name.pos);
    }
}

void Parser::rejectArithmetic() const {
    if (isArithmetic(peek().kind)) {
        throw errors::unsupported("arithmetic", peek().pos);
    }
}

// ---------------------------------------------------------------------------
// Naredbe
// ---------------------------------------------------------------------------

ast::StmtPtr Parser::parseStatement() {
    const Token& start = peek();
    ast::StmtPtr stmt;
    if (start.kind == K::KwCreate) {
        advance();
        if (peek().kind == K::KwTable) {
            stmt = parseCreateTable(start);
        } else if (peek().kind == K::KwIndex) {
            stmt = parseCreateIndex(start);
        } else {
            fail(peek(), "TABLE or INDEX");
        }
    } else if (start.kind == K::KwDrop) {
        stmt = parseDropTable(start);
    } else if (start.kind == K::KwAlter) {
        stmt = parseAlterTable(start);
    } else if (start.kind == K::KwInsert) {
        stmt = parseInsert(start);
    } else if (start.kind == K::KwUpdate) {
        stmt = parseUpdate(start);
    } else if (start.kind == K::KwDelete) {
        stmt = parseDelete(start);
    } else if (start.kind == K::KwSelect) {
        stmt = parseSelect(start);
    } else {
        fail(start);
    }
    match(K::Semicolon);
    if (peek().kind != K::Eof) {
        fail(peek());
    }
    return stmt;
}

// CREATE TABLE name "(" column_def {"," column_def} ")"
ast::StmtPtr Parser::parseCreateTable(const Token& start) {
    expect(K::KwTable);
    if (peek().kind == K::KwIf) {
        throw errors::unsupported("CREATE TABLE IF NOT EXISTS", peek().pos);
    }
    std::string table = expectName("table name");
    expect(K::LParen);
    std::vector<ast::ColumnDef> columns;
    while (true) {
        columns.push_back(parseColumnDef());
        if (match(K::Comma)) {
            continue;
        }
        if (match(K::RParen)) {
            break;
        }
        fail(peek(), "',' or ')'");
    }
    return std::make_unique<const ast::CreateTable>(std::move(table), std::move(columns),
                                                    start.pos);
}

// column_def = name type_name. Rezervirana riječ na početku (PRIMARY KEY (a), CONSTRAINT …)
// je ograničenje na razini tablice, pa daje unsupported, a ne parse grešku.
ast::ColumnDef Parser::parseColumnDef() {
    if (peek().kind == K::ReservedUnsupported) {
        fail(peek());
    }
    std::string name = expectName("column name");
    std::string type = expectName("type name");
    if (peek().kind == K::LParen) {
        throw errors::unsupported("type parameters", peek().pos);
    }
    if (peek().kind == K::KwNot) {
        throw errors::unsupported("constraints", peek().pos);
    }
    return ast::ColumnDef{std::move(name), std::move(type)};
}

// CREATE INDEX name ON name "(" name ")" USING (HASH | BTREE)
ast::StmtPtr Parser::parseCreateIndex(const Token& start) {
    expect(K::KwIndex);
    std::string index = expectName("index name");
    expect(K::KwOn);
    std::string table = expectName("table name");
    expect(K::LParen);
    std::string column = expectName("column name");
    if (peek().kind == K::Comma) {
        throw errors::unsupported("multi-column indexes", peek().pos);
    }
    expect(K::RParen);
    expect(K::KwUsing);
    const Token& method = peek();
    ast::IndexMethod m = ast::IndexMethod::Hash;
    if (method.kind == K::Identifier && identEquals(method.text, "HASH")) {
        m = ast::IndexMethod::Hash;
    } else if (method.kind == K::Identifier && identEquals(method.text, "BTREE")) {
        m = ast::IndexMethod::BTree;
    } else {
        fail(method, "HASH or BTREE");
    }
    advance();
    return std::make_unique<const ast::CreateIndex>(std::move(index), std::move(table),
                                                    std::move(column), m, start.pos);
}

// DROP TABLE [IF EXISTS] name
ast::StmtPtr Parser::parseDropTable(const Token& start) {
    expect(K::KwDrop);
    if (peek().kind == K::KwIndex) {
        throw errors::unsupported("DROP INDEX", peek().pos);
    }
    expect(K::KwTable);
    bool ifExists = false;
    if (match(K::KwIf)) {
        expect(K::KwExists);
        ifExists = true;
    }
    std::string table = expectName("table name");
    return std::make_unique<const ast::DropTable>(std::move(table), ifExists, start.pos);
}

// ALTER TABLE name ADD COLUMN column_def
ast::StmtPtr Parser::parseAlterTable(const Token& start) {
    expect(K::KwAlter);
    expect(K::KwTable);
    std::string table = expectName("table name");
    const Token& action = peek();
    if (action.kind != K::KwAdd) {
        if (action.kind == K::Eof || action.kind == K::Semicolon) {
            fail(action, "ADD");
        }
        throw errors::unsupported("ALTER TABLE other than ADD COLUMN", action.pos);
    }
    advance();
    expect(K::KwColumn);
    ast::ColumnDef column = parseColumnDef();
    return std::make_unique<const ast::AlterAddColumn>(std::move(table), std::move(column),
                                                       start.pos);
}

// INSERT INTO name ["(" name {"," name} ")"] VALUES row {"," row};  row = "(" expr {"," expr} ")"
ast::StmtPtr Parser::parseInsert(const Token& start) {
    expect(K::KwInsert);
    expect(K::KwInto);
    std::string table = expectName("table name");

    std::optional<std::vector<std::string>> columns;
    if (peek().kind == K::LParen) {
        if (peek(1).kind == K::KwSelect) {
            throw errors::unsupported("subqueries", peek().pos);
        }
        advance();
        columns.emplace();
        while (true) {
            columns->push_back(expectName("column name"));
            if (match(K::Comma)) {
                continue;
            }
            if (match(K::RParen)) {
                break;
            }
            fail(peek(), "',' or ')'");
        }
    }

    if (peek().kind == K::KwSelect) {
        throw errors::unsupported("subqueries", peek().pos);
    }
    expect(K::KwValues);

    std::vector<std::vector<ast::ExprPtr>> rows;
    do {
        expect(K::LParen);
        std::vector<ast::ExprPtr> row;
        while (true) {
            row.push_back(parseExpr(1));
            if (match(K::Comma)) {
                continue;
            }
            if (match(K::RParen)) {
                break;
            }
            fail(peek(), "',' or ')'");
        }
        rows.push_back(std::move(row));
    } while (match(K::Comma));

    return std::make_unique<const ast::Insert>(std::move(table), std::move(columns),
                                               std::move(rows), start.pos);
}

// UPDATE name SET name "=" expr {"," name "=" expr} [WHERE expr]
ast::StmtPtr Parser::parseUpdate(const Token& start) {
    expect(K::KwUpdate);
    std::string table = expectName("table name");
    expect(K::KwSet);
    std::vector<ast::Assignment> assignments;
    do {
        std::string column = expectName("column name");
        expect(K::Eq);
        assignments.push_back(ast::Assignment{std::move(column), parseExpr(1)});
    } while (match(K::Comma));
    ast::ExprPtr where = parseOptionalWhere();
    return std::make_unique<const ast::Update>(std::move(table), std::move(assignments),
                                               std::move(where), start.pos);
}

// DELETE FROM name [WHERE expr]
ast::StmtPtr Parser::parseDelete(const Token& start) {
    expect(K::KwDelete);
    expect(K::KwFrom);
    std::string table = expectName("table name");
    ast::ExprPtr where = parseOptionalWhere();
    return std::make_unique<const ast::Delete>(std::move(table), std::move(where), start.pos);
}

// SELECT ("*" | column_ref {"," column_ref}) FROM table_ref {[INNER] JOIN table_ref ON expr}
//        [WHERE expr]
ast::StmtPtr Parser::parseSelect(const Token& start) {
    expect(K::KwSelect);
    bool star = false;
    std::vector<std::unique_ptr<const ast::ColumnRef>> projections;
    if (match(K::Star)) {
        star = true;
    } else {
        // `*` je dopušten samo kao jedina stavka, pa iza zareza očekujemo samo ime stupca.
        projections.push_back(parseProjectionItem("column name or '*'"));
        while (match(K::Comma)) {
            projections.push_back(parseProjectionItem("column name"));
        }
    }
    expect(K::KwFrom);
    ast::TableRef from = parseTableRef();

    std::vector<ast::Join> joins;
    while (true) {
        if (peek().kind == K::Comma) {
            throw errors::unsupported("comma joins (use JOIN ... ON)", peek().pos);
        }
        if (peek().kind != K::KwJoin && peek().kind != K::KwInner) {
            break;
        }
        if (match(K::KwInner)) {
            expect(K::KwJoin);
        } else {
            advance(); // JOIN
        }
        ast::TableRef table = parseTableRef();
        if (peek().kind == K::KwUsing) {
            throw errors::unsupported("JOIN ... USING (use ON)", peek().pos);
        }
        expect(K::KwOn);
        joins.push_back(ast::Join{std::move(table), parseExpr(1)});
    }

    ast::ExprPtr where = parseOptionalWhere();
    return std::make_unique<const ast::Select>(star, std::move(projections), std::move(from),
                                               std::move(joins), std::move(where), start.pos);
}

// column_ref = name ["." name]; sve ostalo na mjestu projekcije je izvan opsega ili greška.
// `expected` je opis za poruku kad stavka nije ni stupac ni prepoznata konstrukcija.
std::unique_ptr<const ast::ColumnRef> Parser::parseProjectionItem(std::string_view expected) {
    const Token& first = peek();
    switch (first.kind) {
    case K::Identifier:
        break;
    case K::LParen:
        if (peek(1).kind == K::KwSelect) {
            throw errors::unsupported("subqueries", first.pos);
        }
        throw errors::unsupported("expressions in select list", first.pos);
    case K::KwExists:
        throw errors::unsupported("subqueries", first.pos);
    case K::Integer:
    case K::String:
    case K::KwTrue:
    case K::KwFalse:
    case K::KwNull:
        throw errors::unsupported("expressions in select list", first.pos);
    default:
        fail(first, expected);
    }

    rejectFunctionCall();
    std::optional<std::string> qualifier;
    std::string name = advance().text;
    if (match(K::Dot)) {
        if (peek().kind == K::Star) {
            throw errors::unsupported("qualified *", peek().pos);
        }
        qualifier = std::move(name);
        name = expectName("column name");
    }
    if (peek().kind == K::KwAs || peek().kind == K::Identifier) {
        throw errors::unsupported("column aliases", peek().pos);
    }
    rejectArithmetic();
    return std::make_unique<const ast::ColumnRef>(std::move(qualifier), std::move(name), first.pos);
}

// table_ref = name [[AS] name]
ast::TableRef Parser::parseTableRef() {
    ast::TableRef ref;
    ref.name = expectName("table name");
    if (match(K::KwAs)) {
        ref.alias = expectName("alias");
    } else if (peek().kind == K::Identifier) {
        ref.alias = advance().text;
    }
    return ref;
}

ast::ExprPtr Parser::parseOptionalWhere() {
    if (match(K::KwWhere)) {
        return parseExpr(1);
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Izrazi (precedence climbing)
// ---------------------------------------------------------------------------

ast::ExprPtr Parser::parseExpression() {
    ast::ExprPtr e = parseExpr(1);
    if (peek().kind != K::Eof) {
        fail(peek());
    }
    return e;
}

// Razine 1 (OR) i 2 (AND), lijeva asocijativnost.
// Lanac `a OR b OR ...` ne produbljuje rekurziju parsera, ali gradi lijevo duboko stablo;
// zato se svaki novi čvor provjerava po stvarnoj visini (limitHeight).
ast::ExprPtr Parser::parseExpr(int minPrec) {
    const SourcePos start = peek().pos;
    ast::ExprPtr lhs = parseNot();
    while (true) {
        const int prec = binaryPrec(peek().kind);
        if (prec == 0 || prec < minPrec) {
            break;
        }
        const Token& opTok = advance();
        ast::ExprPtr rhs = parseExpr(prec + 1);
        if (opTok.kind == K::KwAnd) {
            lhs = std::make_unique<const ast::And>(std::move(lhs), std::move(rhs), start);
        } else {
            lhs = std::make_unique<const ast::Or>(std::move(lhs), std::move(rhs), start);
        }
        lhs = limitHeight(std::move(lhs), opTok.pos);
    }
    return lhs;
}

// Razina 3: prefiks NOT (ponovljiv: NOT NOT a).
ast::ExprPtr Parser::parseNot() {
    if (peek().kind != K::KwNot) {
        return parsePredicate();
    }
    const Token& notTok = advance();
    if (++depth_ > kMaxExprDepth) {
        throw errors::parse(notTok.pos, "expression nested too deeply");
    }
    ast::ExprPtr operand = parseNot();
    --depth_;
    return limitHeight(std::make_unique<const ast::Not>(std::move(operand), notTok.pos),
                       notTok.pos);
}

// Razina 4, neasocijativno: primarni izraz i najviše jedan od
// cmpOp primarni | IS [NOT] NULL | [NOT] BETWEEN primarni AND primarni.
ast::ExprPtr Parser::parsePredicate() {
    const SourcePos start = peek().pos;
    ast::ExprPtr operand = parsePrimary();

    if (const auto op = compareOpOf(peek().kind)) {
        const SourcePos opPos = advance().pos;
        ast::ExprPtr rhs = parsePrimary();
        return limitHeight(
            std::make_unique<const ast::Compare>(*op, std::move(operand), std::move(rhs), start),
            opPos);
    }
    if (peek().kind == K::KwIs) {
        const SourcePos opPos = advance().pos;
        const bool negated = match(K::KwNot);
        expect(K::KwNull);
        return limitHeight(std::make_unique<const ast::IsNull>(std::move(operand), negated, start),
                           opPos);
    }
    const SourcePos opPos = peek().pos; // NOT ili BETWEEN
    bool negated = false;
    if (peek().kind == K::KwNot) {
        advance();
        if (peek().kind != K::KwBetween) {
            fail(peek(), "BETWEEN"); // NOT IN / NOT LIKE daju unsupported
        }
        negated = true;
    }
    if (match(K::KwBetween)) {
        // Granice su primarni izrazi, pa AND iza donje granice pripada BETWEEN-u.
        ast::ExprPtr low = parsePrimary();
        expect(K::KwAnd);
        ast::ExprPtr high = parsePrimary();
        return limitHeight(std::make_unique<const ast::Between>(std::move(operand), std::move(low),
                                                                std::move(high), negated, start),
                           opPos);
    }
    return operand;
}

// Razina 5: primarni izraz, iza kojeg ne smije slijediti aritmetički operator.
ast::ExprPtr Parser::parsePrimary() {
    ast::ExprPtr e = parseAtom();
    rejectArithmetic();
    return e;
}

// literal | ±INTEGER | TRUE | FALSE | NULL | name ["." name] | "(" expr ")"
ast::ExprPtr Parser::parseAtom() {
    const Token& t = peek();
    switch (t.kind) {
    case K::Integer:
    case K::String:
    case K::KwTrue:
    case K::KwFalse:
        advance();
        return std::make_unique<const ast::Literal>(t.value, t.pos);
    case K::KwNull:
        advance();
        return std::make_unique<const ast::Literal>(Value{kNull}, t.pos);
    case K::Plus:
    case K::Minus: {
        // Predznak samo neposredno ispred cjelobrojnog literala; INT64_MIN odbija tokenizer.
        if (peek(1).kind != K::Integer) {
            throw errors::unsupported("arithmetic", t.pos);
        }
        advance();
        const std::int64_t v = std::get<std::int64_t>(advance().value);
        return std::make_unique<const ast::Literal>(makeInt(t.kind == K::Minus ? -v : v), t.pos);
    }
    case K::Identifier: {
        rejectFunctionCall();
        advance();
        std::optional<std::string> qualifier;
        std::string name = t.text;
        if (match(K::Dot)) {
            qualifier = std::move(name);
            name = expectName("column name");
        }
        return std::make_unique<const ast::ColumnRef>(std::move(qualifier), std::move(name), t.pos);
    }
    case K::LParen: {
        if (peek(1).kind == K::KwSelect) {
            throw errors::unsupported("subqueries", t.pos);
        }
        advance();
        if (++depth_ > kMaxExprDepth) {
            throw errors::parse(t.pos, "expression nested too deeply");
        }
        ast::ExprPtr inner = parseExpr(1);
        expect(K::RParen);
        --depth_;
        return inner;
    }
    case K::KwExists:
        throw errors::unsupported("subqueries", t.pos);
    default:
        fail(t, "expression");
    }
}

// ---------------------------------------------------------------------------
// Slobodne funkcije
// ---------------------------------------------------------------------------

ast::StmtPtr parseStatement(std::string_view sql, SourcePos origin) {
    Parser p(tokenize(sql, origin));
    return p.parseStatement();
}

ast::ExprPtr parseExpression(std::string_view sql) {
    Parser p(tokenize(sql));
    return p.parseExpression();
}

} // namespace lusql
