#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lusql/error.h"
#include "sql/ast_printer.h"
#include "sql/parser.h"
#include "sql/token.h"

namespace lusql {
namespace {

std::string st(std::string_view sql) {
    return ast::toString(*parseStatement(sql));
}
std::string ex(std::string_view sql) {
    return ast::toString(*parseExpression(sql));
}

std::string perr(unsigned line, unsigned col, const std::string& detail) {
    return "parse error at line " + std::to_string(line) + ", column " + std::to_string(col) +
           ": " + detail;
}
std::string uerr(unsigned line, unsigned col, const std::string& feature) {
    return "unsupported at line " + std::to_string(line) + ", column " + std::to_string(col) +
           ": " + feature;
}

// Poziva f i provjerava vrstu, točan tekst i pos() iznimke.
void expectError(const std::function<void()>& f, ErrorKind kind, const std::string& message,
                 std::optional<SourcePos> pos) {
    try {
        f();
        ADD_FAILURE() << "nije bačena iznimka, očekivano: " << message;
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), kind) << e.what();
        EXPECT_EQ(std::string{e.what()}, message);
        EXPECT_EQ(e.pos(), pos) << e.what();
    }
}

void expectStmtError(std::string_view sql, ErrorKind kind, const std::string& message,
                     SourcePos pos) {
    SCOPED_TRACE(std::string{sql});
    expectError([&] { (void)parseStatement(sql); }, kind, message, pos);
}
void expectExprError(std::string_view sql, ErrorKind kind, const std::string& message,
                     SourcePos pos) {
    SCOPED_TRACE(std::string{sql});
    expectError([&] { (void)parseExpression(sql); }, kind, message, pos);
}

// Sve na retku 1.
void expectParseStmt(std::string_view sql, unsigned col, const std::string& detail) {
    expectStmtError(sql, ErrorKind::Parse, perr(1, col, detail), {1, col});
}
void expectParseExpr(std::string_view sql, unsigned col, const std::string& detail) {
    expectExprError(sql, ErrorKind::Parse, perr(1, col, detail), {1, col});
}
void expectUnsupportedStmt(std::string_view sql, unsigned col, const std::string& feature) {
    expectStmtError(sql, ErrorKind::Unsupported, uerr(1, col, feature), {1, col});
}
void expectUnsupportedExpr(std::string_view sql, unsigned col, const std::string& feature) {
    expectExprError(sql, ErrorKind::Unsupported, uerr(1, col, feature), {1, col});
}

// n članova odvojenih separatorom: "a OR a OR a".
std::string chain(std::size_t n, const std::string& member, const std::string& sep) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) {
            s += sep;
        }
        s += member;
    }
    return s;
}
std::string repeat(std::size_t n, const std::string& s) {
    std::string r;
    r.reserve(n * s.size());
    for (std::size_t i = 0; i < n; ++i) {
        r += s;
    }
    return r;
}

// ---- B1: ispisi valjanih naredbi ----

struct Case {
    const char* sql;
    const char* expected;
};

TEST(ParserStatements, PrinterContractsThroughParser) {
    const std::vector<Case> cases = {
        {"CREATE TABLE t (a INTEGER, b TEXT, c BOOLEAN);",
         "(CREATE TABLE t (a INTEGER) (b TEXT) (c BOOLEAN))"},
        {"DROP TABLE t;", "(DROP TABLE t)"},
        {"DROP TABLE IF EXISTS t;", "(DROP TABLE IF EXISTS t)"},
        {"ALTER TABLE t ADD COLUMN d INTEGER;", "(ALTER TABLE t ADD COLUMN (d INTEGER))"},
        {"CREATE INDEX idx_t_a ON t(a) USING HASH;", "(CREATE INDEX idx_t_a ON t (a) USING HASH)"},
        {"CREATE INDEX idx_t_b ON t(b) USING btree;",
         "(CREATE INDEX idx_t_b ON t (b) USING BTREE)"},
        {"INSERT INTO t VALUES (1, 'a', TRUE), (2, 'b', NULL);",
         "(INSERT t (VALUES (1 'a' TRUE) (2 'b' NULL)))"},
        {"INSERT INTO t (a, b) VALUES (3, 'c');", "(INSERT t (COLUMNS a b) (VALUES (3 'c')))"},
        {"UPDATE t SET a = 5, b = 'x' WHERE c = TRUE;",
         "(UPDATE t (SET (a 5) (b 'x')) (WHERE (= c TRUE)))"},
        {"DELETE FROM t WHERE a = 1;", "(DELETE t (WHERE (= a 1)))"},
        {"DELETE FROM t;", "(DELETE t)"},
        {"SELECT * FROM t;", "(SELECT (*) (FROM t))"},
        {"SELECT b, a FROM t;", "(SELECT (b a) (FROM t))"},
        {"SELECT a FROM t WHERE a > 1 AND (b = 'x' OR c = TRUE);",
         "(SELECT (a) (FROM t) (WHERE (AND (> a 1) (OR (= b 'x') (= c TRUE)))))"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.sql);
        EXPECT_EQ(st(c.sql), c.expected);
    }
}

TEST(ParserStatements, JoinsFromSection4) {
    EXPECT_EQ(st("SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id WHERE "
                 "u.age > 20;"),
              "(SELECT (u.name c.name) (FROM users u) (JOIN cities c (= u.city_id c.id)) "
              "(WHERE (> u.age 20)))");
    EXPECT_EQ(st("SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
                 "JOIN orders o ON o.user_id = u.id;"),
              "(SELECT (u.name c.name o.total) (FROM users u) (JOIN cities c (= u.city_id c.id)) "
              "(JOIN orders o (= o.user_id u.id)))");
}

TEST(ParserStatements, EquivalentForms) {
    EXPECT_EQ(st("SELECT * FROM users AS u"), st("SELECT * FROM users u"));
    EXPECT_EQ(st("SELECT * FROM users AS u"), "(SELECT (*) (FROM users u))");
    EXPECT_EQ(st("SELECT * FROM a INNER JOIN b ON a.x = b.x"),
              st("SELECT * FROM a JOIN b ON a.x = b.x"));
    EXPECT_EQ(st("SELECT * FROM a INNER JOIN b ON a.x = b.x"),
              "(SELECT (*) (FROM a) (JOIN b (= a.x b.x)))");
    EXPECT_EQ(st("SELECT * FROM t;"), st("SELECT * FROM t"));
    EXPECT_EQ(st("DELETE FROM t WHERE a = 1;"), st("DELETE FROM t WHERE a = 1"));
    EXPECT_EQ(st("SELECT * FROM a JOIN b AS y ON a.x = y.x"),
              "(SELECT (*) (FROM a) (JOIN b y (= a.x y.x)))");
}

TEST(ParserStatements, CaseAndWhitespaceInsensitive) {
    EXPECT_EQ(st("  select * from T where X is not null"),
              "(SELECT (*) (FROM T) (WHERE (IS NOT NULL X)))");
    EXPECT_EQ(st("\n\tSELECT\n*\nFROM\tt\n"), "(SELECT (*) (FROM t))");
}

TEST(ParserStatements, IsNullAndBetweenInWhere) {
    EXPECT_EQ(st("SELECT * FROM t WHERE a IS NULL"), "(SELECT (*) (FROM t) (WHERE (IS NULL a)))");
    EXPECT_EQ(st("SELECT * FROM t WHERE a BETWEEN 1 AND 10"),
              "(SELECT (*) (FROM t) (WHERE (BETWEEN a 1 10)))");
}

// ---- B2: izrazi ----

TEST(ParserExpressions, PrecedenceAndAssociativity) {
    const std::vector<Case> cases = {
        {"a OR b AND c", "(OR a (AND b c))"},
        {"a AND b OR c", "(OR (AND a b) c)"},
        {"(a OR b) AND c", "(AND (OR a b) c)"},
        {"a AND b AND c", "(AND (AND a b) c)"},
        {"a OR b OR c", "(OR (OR a b) c)"},
        {"((a))", "a"},
        {"NOT a = 1 AND b = 2", "(AND (NOT (= a 1)) (= b 2))"},
        {"NOT NOT a", "(NOT (NOT a))"},
        {"NOT (a BETWEEN 1 AND 10)", "(NOT (BETWEEN a 1 10))"},
        {"a IS NULL OR b IS NOT NULL", "(OR (IS NULL a) (IS NOT NULL b))"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.sql);
        EXPECT_EQ(ex(c.sql), c.expected);
    }
}

TEST(ParserExpressions, Between) {
    const std::vector<Case> cases = {
        {"a BETWEEN 1 AND 10", "(BETWEEN a 1 10)"},
        {"a NOT BETWEEN 1 AND 10", "(NOT BETWEEN a 1 10)"},
        {"a BETWEEN 1 AND 10 AND b = 2", "(AND (BETWEEN a 1 10) (= b 2))"},
        {"a BETWEEN 1 AND 10 OR b BETWEEN 2 AND 3", "(OR (BETWEEN a 1 10) (BETWEEN b 2 3))"},
        {"x = 1 AND a BETWEEN b AND c", "(AND (= x 1) (BETWEEN a b c))"},
        {"a BETWEEN (1) AND (10)", "(BETWEEN a 1 10)"},
        {"a BETWEEN 1 AND 2 AND 3", "(AND (BETWEEN a 1 2) 3)"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.sql);
        EXPECT_EQ(ex(c.sql), c.expected);
    }
}

TEST(ParserExpressions, ComparisonsAndOperands) {
    const std::vector<Case> cases = {
        {"id = 1000", "(= id 1000)"},
        {"age <> 30", "(<> age 30)"},
        {"a < 1", "(< a 1)"},
        {"a <= 1", "(<= a 1)"},
        {"a > 1", "(> a 1)"},
        {"a >= 1", "(>= a 1)"},
        {"u.name = 'Ada'", "(= u.name 'Ada')"},
        {"'it''s' = n", "(= 'it''s' n)"},
        {"a = NULL", "(= a NULL)"},
        {"a = TRUE", "(= a TRUE)"},
        {"a = FALSE", "(= a FALSE)"},
        {"1 = 1", "(= 1 1)"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.sql);
        EXPECT_EQ(ex(c.sql), c.expected);
    }
}

TEST(ParserExpressions, UnarySign) {
    EXPECT_EQ(ex("a > -1"), "(> a -1)");
    EXPECT_EQ(ex("a = +5"), "(= a 5)");
    EXPECT_EQ(ex("a = - 5"), "(= a -5)");
    EXPECT_EQ(ex("a = -9223372036854775807"), "(= a -9223372036854775807)");
    expectParseExpr("a = -9223372036854775808", 6,
                    "integer literal out of range: 9223372036854775808");
}

// ---- B3: parse greške ----

TEST(ParserErrors, ConfirmedTexts) {
    expectParseStmt("SELET * FROM t", 1, "unexpected identifier 'SELET'");
    expectParseExpr("a = b = c", 7, "unexpected '='");
    expectParseExpr("a IS TRUE", 6, "expected NULL, found keyword TRUE");
    expectParseExpr("a BETWEEN b = 1 AND 2", 13, "expected AND, found '='");
    expectParseExpr("", 1, "expected expression, found end of input");
    expectParseStmt("CREATE TABLE order (a INTEGER)", 14,
                    "expected table name, found reserved word ORDER");
    expectParseStmt("SELECT * FROM t AS order", 20, "expected alias, found reserved word ORDER");
    expectParseStmt("CREATE INDEX i ON t (a)", 24, "expected USING, found end of input");
    expectParseStmt("CREATE INDEX i ON t (a) USING gist", 31,
                    "expected HASH or BTREE, found identifier 'gist'");
    expectParseStmt("ALTER TABLE t ADD d INTEGER", 19, "expected COLUMN, found identifier 'd'");
    expectParseStmt("ALTER TABLE t", 14, "expected ADD, found end of input");
}

TEST(ParserErrors, MoreTexts) {
    // Stupci su izbrojani ručno iz ulaza.
    expectParseStmt("INSERT INTO t VALUES (1 2)", 25,
                    "expected ',' or ')', found integer literal 2");
    expectParseStmt("SELECT FROM t", 8, "expected column name or '*', found keyword FROM");
    expectParseStmt("SELECT * FROM t INNER u", 23, "expected JOIN, found identifier 'u'");
    expectParseStmt("UPDATE t SET t.a = 1", 15, "expected '=', found '.'");
    expectParseStmt("CREATE TABLE t ()", 17, "expected column name, found ')'");
    expectParseStmt("SELECT * FROM t;;", 17, "unexpected ';'");
    expectParseStmt("CREATE TABLE t (a INTEGER NULL)", 27,
                    "expected ',' or ')', found keyword NULL");
    expectParseStmt("SELECT a FROM", 14, "expected table name, found end of input");
}

// Korak 7.8: iza zareza u projekciji `*` nije dopušten, pa poruka ne smije spominjati `*` kao
// opciju.
TEST(ParserErrors, ProjectionItemAfterCommaExpectsOnlyColumn) {
    expectParseStmt("SELECT a, * FROM t", 11, "expected column name, found '*'");
    expectParseStmt("SELECT a, FROM t", 11, "expected column name, found keyword FROM");
    expectParseStmt("SELECT * , a FROM t", 10, "expected FROM, found ','");
    expectUnsupportedStmt("SELECT a, t.* FROM t", 13, "qualified *");
    expectUnsupportedStmt("SELECT a, b, 1 FROM t", 14, "expressions in select list");
    expectUnsupportedStmt("SELECT a, order FROM t", 11, "ORDER BY");
    EXPECT_EQ(st("SELECT a, b FROM t"), "(SELECT (a b) (FROM t))");
}

// Regresija: poruke za prvu stavku projekcije se nisu smjele promijeniti.
TEST(ParserErrors, ProjectionFirstItemMessagesUnchanged) {
    expectParseStmt("SELECT FROM t", 8, "expected column name or '*', found keyword FROM");
    expectUnsupportedStmt("SELECT u.* FROM users u", 10, "qualified *");
    EXPECT_EQ(st("SELECT * FROM t"), "(SELECT (*) (FROM t))");
}

// Korak 7.8: ograničenja i rubni slučajevi iz docs/GRAMATIKA.md.
TEST(ParserErrors, DocumentedEdgeCases) {
    expectParseExpr("a IS NULL IS NULL", 11, "unexpected keyword IS");
    expectParseExpr("x.y.z = 1", 4, "unexpected '.'");
    // `--` je komentar, pa iza `=` nema izraza.
    expectParseExpr("a = --5", 8, "expected expression, found end of input");
    expectUnsupportedExpr("a = - -5", 5, "arithmetic");
    expectUnsupportedExpr("a BETWEEN 1 + 2 AND 3", 13, "arithmetic");
    expectParseStmt("DROP t", 6, "expected TABLE, found identifier 't'");
    expectParseStmt("SELECT * FROM f(1)", 16, "unexpected '('");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER, CONSTRAINT c)", 28, "constraints");
}

TEST(ParserSyntaxOnly, ExpressionsAcceptedInValuesAndSet) {
    EXPECT_EQ(st("UPDATE t SET a = b = 1"), "(UPDATE t (SET (a (= b 1))))");
    EXPECT_EQ(st("INSERT INTO t VALUES (a = 1)"), "(INSERT t (VALUES ((= a 1))))");
}

TEST(ParserErrors, PositionOnLaterLine) {
    expectStmtError("SELECT *\nFROM t\nWHERE a >", ErrorKind::Parse,
                    perr(3, 10, "expected expression, found end of input"), SourcePos{3, 10});
}

TEST(ParserErrors, EmptyTokenStreamIsInternal) {
    expectError([] { Parser p{std::vector<Token>{}}; }, ErrorKind::Internal,
                "internal error: parser: token stream must end with Eof", std::nullopt);
}

TEST(ParserErrors, TokenStreamWithoutEofIsInternal) {
    Token t;
    t.kind = TokenKind::Identifier;
    t.text = "a";
    EXPECT_THROW((Parser{std::vector<Token>{t}}), InternalError);
}

// ---- B4: unsupported ----

TEST(ParserUnsupported, ConfirmedPositions) {
    expectUnsupportedStmt("SELECT * FROM t GROUP BY a", 17, "GROUP BY");
    expectUnsupportedStmt("SELECT DISTINCT a FROM t", 8, "DISTINCT");
    expectUnsupportedStmt("SELECT * FROM a LEFT JOIN b ON a.x = b.x", 17, "outer join");
    expectUnsupportedExpr("a NOT IN (1, 2)", 7, "IN");
    expectUnsupportedStmt("SELECT a + 1 FROM t", 10, "arithmetic");
    expectUnsupportedStmt("SELECT * FROM t WHERE a = b - 1", 29, "arithmetic");
    expectUnsupportedExpr("- b", 1, "arithmetic");
    expectUnsupportedStmt("SELECT COUNT(*) FROM t", 8, "aggregate functions");
    expectUnsupportedStmt("SELECT lower(a) FROM t", 8, "functions");
    expectUnsupportedStmt("SELECT * FROM (SELECT * FROM t) x", 15, "subqueries");
    expectUnsupportedStmt("SELECT * FROM a, b", 16, "comma joins (use JOIN ... ON)");
    expectUnsupportedStmt("SELECT * FROM t JOIN u ON a = 1, v", 32,
                          "comma joins (use JOIN ... ON)");
    expectUnsupportedStmt("SELECT u.* FROM users u", 10, "qualified *");
    expectUnsupportedStmt("SELECT a x FROM t", 10, "column aliases");
    expectUnsupportedStmt("CREATE TABLE t (a VARCHAR(10))", 26, "type parameters");
    expectUnsupportedStmt("CREATE INDEX i ON t (a, b) USING HASH", 23, "multi-column indexes");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER NOT NULL)", 27, "constraints");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER, PRIMARY KEY (a))", 28, "PRIMARY KEY");
    expectUnsupportedStmt("CREATE TABLE IF NOT EXISTS t (a INTEGER)", 14,
                          "CREATE TABLE IF NOT EXISTS");
    expectUnsupportedStmt("DROP INDEX i", 6, "DROP INDEX");
    expectUnsupportedStmt("ALTER TABLE t DROP COLUMN a", 15, "ALTER TABLE other than ADD COLUMN");
    expectUnsupportedStmt("ALTER TABLE t RENAME TO u", 15, "ALTER TABLE other than ADD COLUMN");
    expectUnsupportedStmt("CREATE VIEW v AS SELECT * FROM t", 8, "views");
    expectUnsupportedStmt("BEGIN", 1, "transactions");
}

TEST(ParserUnsupported, ReservedWordAsNameVersusConstruct) {
    // Ime tablice: pokušaj imena, dakle parse greška.
    expectParseStmt("CREATE TABLE order (a INTEGER)", 14,
                    "expected table name, found reserved word ORDER");
    // Početak definicije stupca: konstrukcija, dakle unsupported.
    expectUnsupportedStmt("CREATE TABLE t (order INTEGER)", 17, "ORDER BY");
}

TEST(ParserUnsupported, RemainingKeywordTable) {
    expectUnsupportedStmt("SELECT * FROM t HAVING a", 17, "HAVING");
    expectUnsupportedStmt("SELECT * FROM t ORDER BY a", 17, "ORDER BY");
    expectUnsupportedStmt("SELECT * FROM t LIMIT 1", 17, "LIMIT");
    expectUnsupportedStmt("SELECT * FROM t OFFSET 1", 17, "OFFSET");
    expectUnsupportedStmt("SELECT * FROM a CROSS JOIN b", 17, "CROSS JOIN");
    expectUnsupportedStmt("SELECT * FROM a NATURAL JOIN b", 17, "NATURAL JOIN");
    expectUnsupportedStmt("SELECT * FROM t UNION SELECT * FROM u", 17, "UNION");
    expectUnsupportedStmt("SELECT * FROM t INTERSECT SELECT * FROM u", 17, "INTERSECT");
    expectUnsupportedStmt("SELECT * FROM t EXCEPT SELECT * FROM u", 17, "EXCEPT");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER UNIQUE)", 27, "UNIQUE");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER, FOREIGN KEY (a) REFERENCES u(b))", 28,
                          "FOREIGN KEY");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER REFERENCES u(b))", 27, "FOREIGN KEY");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER CHECK (a > 0))", 27, "CHECK");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER, CONSTRAINT c PRIMARY KEY (a))", 28,
                          "constraints");
    expectUnsupportedStmt("CREATE TABLE t (a INTEGER DEFAULT 1)", 27, "DEFAULT");
    expectUnsupportedStmt("SELECT * FROM t WHERE a LIKE 'x'", 25, "LIKE");
    expectUnsupportedStmt("SELECT * FROM t WHERE CASE WHEN a THEN b END", 23, "CASE");
    expectUnsupportedStmt("COMMIT", 1, "transactions");
    expectUnsupportedStmt("ROLLBACK", 1, "transactions");
    expectUnsupportedExpr("a != 1", 3, "operator != (use <>)");
    expectUnsupportedStmt("SELECT * FROM a JOIN b USING (x)", 24, "JOIN ... USING (use ON)");
    expectUnsupportedStmt("SELECT 1 FROM t", 8, "expressions in select list");
    expectUnsupportedStmt("SELECT * FROM t WHERE a = (SELECT b FROM u)", 27, "subqueries");
    expectUnsupportedStmt("SELECT * FROM t WHERE EXISTS (SELECT b FROM u)", 23, "subqueries");
    expectUnsupportedStmt("INSERT INTO t SELECT * FROM u", 15, "subqueries");
    expectUnsupportedExpr("a * 2 = 4", 3, "arithmetic");
    expectUnsupportedExpr("a / 2 = 1", 3, "arithmetic");
    expectUnsupportedStmt("UPDATE t SET a = a + 1", 20, "arithmetic");
    expectUnsupportedStmt("INSERT INTO t VALUES (1 + 2)", 25, "arithmetic");
}

TEST(ParserUnsupported, DecimalLiteralFromTokenizer) {
    for (const std::string sql : {"1.5", "a = 1.5"}) {
        SCOPED_TRACE(sql);
        try {
            (void)parseExpression(sql);
            ADD_FAILURE() << "očekivana iznimka";
        } catch (const LusqlError& e) {
            EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
            EXPECT_NE(std::string{e.what()}.find("decimal literals"), std::string::npos)
                << e.what();
        }
    }
    try {
        (void)parseStatement("SELECT * FROM t WHERE a = 1.5");
        ADD_FAILURE() << "očekivana iznimka";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
        EXPECT_NE(std::string{e.what()}.find("decimal literals"), std::string::npos) << e.what();
    }
}

// ---- B5: parser zna samo sintaksu ----

TEST(ParserSyntaxOnly, SemanticallyBadInputParses) {
    EXPECT_EQ(st("CREATE TABLE t (a FOO)"), "(CREATE TABLE t (a FOO))");
    EXPECT_NO_THROW((void)parseStatement("SELECT * FROM nope WHERE age > 'hi'"));
    EXPECT_NO_THROW((void)parseStatement("CREATE TABLE t (a INTEGER, a INTEGER)"));
    EXPECT_EQ(st("CREATE TABLE t (a INTEGER, a INTEGER)"),
              "(CREATE TABLE t (a INTEGER) (a INTEGER))");
    EXPECT_EQ(st("INSERT INTO t VALUES (a)"), "(INSERT t (VALUES (a)))");
    EXPECT_EQ(st("SELECT count, min, max FROM t"), "(SELECT (count min max) (FROM t))");
    EXPECT_EQ(ex("count > 1"), "(> count 1)");
}

TEST(ParserSyntaxOnly, Section14Fixture) {
    EXPECT_EQ(st("CREATE TABLE users  (id INTEGER, name TEXT, age INTEGER, city_id INTEGER);"),
              "(CREATE TABLE users (id INTEGER) (name TEXT) (age INTEGER) (city_id INTEGER))");
    EXPECT_EQ(st("CREATE TABLE cities (id INTEGER, name TEXT);"),
              "(CREATE TABLE cities (id INTEGER) (name TEXT))");
    EXPECT_EQ(st("CREATE TABLE orders (id INTEGER, user_id INTEGER, total INTEGER);"),
              "(CREATE TABLE orders (id INTEGER) (user_id INTEGER) (total INTEGER))");
    EXPECT_EQ(st("INSERT INTO users  VALUES (1,'Ada',30,10),(2,'Ben',NULL,10),(3,'Cy',40,20),"
                 "(1000,'Zoe',30,NULL);"),
              "(INSERT users (VALUES (1 'Ada' 30 10) (2 'Ben' NULL 10) (3 'Cy' 40 20) "
              "(1000 'Zoe' 30 NULL)))");
    EXPECT_EQ(st("INSERT INTO cities VALUES (10,'Zagreb'),(20,'Split'),(30,'Rijeka');"),
              "(INSERT cities (VALUES (10 'Zagreb') (20 'Split') (30 'Rijeka')))");
    EXPECT_EQ(st("INSERT INTO orders VALUES (1,1,50),(2,1,20),(3,3,99),(4,1000,5);"),
              "(INSERT orders (VALUES (1 1 50) (2 1 20) (3 3 99) (4 1000 5)))");
}

TEST(ParserSyntaxOnly, Section14Queries) {
    const std::vector<Case> cases = {
        {"SELECT name, age FROM users WHERE age > 30",
         "(SELECT (name age) (FROM users) (WHERE (> age 30)))"},
        {"SELECT name FROM users WHERE age = 30",
         "(SELECT (name) (FROM users) (WHERE (= age 30)))"},
        {"SELECT name FROM users WHERE age <> 30",
         "(SELECT (name) (FROM users) (WHERE (<> age 30)))"},
        {"SELECT name FROM users WHERE age IS NULL",
         "(SELECT (name) (FROM users) (WHERE (IS NULL age)))"},
        {"SELECT * FROM users WHERE id = 999", "(SELECT (*) (FROM users) (WHERE (= id 999)))"},
        {"SELECT u.name, c.name FROM users u JOIN cities c ON u.city_id = c.id",
         "(SELECT (u.name c.name) (FROM users u) (JOIN cities c (= u.city_id c.id)))"},
        {"SELECT u.name, c.name, o.total FROM users u JOIN cities c ON u.city_id = c.id "
         "JOIN orders o ON o.user_id = u.id",
         "(SELECT (u.name c.name o.total) (FROM users u) (JOIN cities c (= u.city_id c.id)) "
         "(JOIN orders o (= o.user_id u.id)))"},
        // semantički "ambiguous column", ali parser ga mora prihvatiti
        {"SELECT name FROM users JOIN cities ON users.city_id = cities.id",
         "(SELECT (name) (FROM users) (JOIN cities (= users.city_id cities.id)))"},
        {"SELECT * FROM users WHERE age >= 30", "(SELECT (*) (FROM users) (WHERE (>= age 30)))"},
        {"SELECT * FROM users WHERE id = 1000", "(SELECT (*) (FROM users) (WHERE (= id 1000)))"},
        {"SELECT * FROM users WHERE name = 'Ada'",
         "(SELECT (*) (FROM users) (WHERE (= name 'Ada')))"},
        {"UPDATE users SET age = 'x' WHERE id = 1",
         "(UPDATE users (SET (age 'x')) (WHERE (= id 1)))"},
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.sql);
        EXPECT_EQ(st(c.sql), c.expected);
    }
}

// ---- B6: granica dubine ----

constexpr const char* kDeep = "expression nested too deeply";

TEST(ParserDepth, OrChainOfLeaves) {
    EXPECT_NO_THROW((void)parseExpression(chain(200, "a", " OR ")));
    expectParseExpr(chain(201, "a", " OR "), 998, kDeep);
}

TEST(ParserDepth, OrChainOfComparisons) {
    EXPECT_NO_THROW((void)parseExpression(chain(199, "a = 1", " OR ")));
    expectParseExpr(chain(200, "a = 1", " OR "), 1789, kDeep);
}

TEST(ParserDepth, MaximumNotLeftmostChild) {
    // AND-lanac visine 151 lijevo od OR-a; desna strana je plića
    const std::string sql = chain(150, "a = 1", " AND ") + " OR " + chain(150, "b", " AND ");
    const ast::ExprPtr e = parseExpression(sql);
    const std::string s = ast::toString(*e);
    EXPECT_EQ(s.rfind("(OR (AND (AND ", 0), 0u) << s.substr(0, 40);
}

TEST(ParserDepth, NotChains) {
    EXPECT_NO_THROW((void)parseExpression(repeat(199, "NOT ") + "a"));
    expectParseExpr(repeat(200, "NOT ") + "a", 1, kDeep);
    EXPECT_NO_THROW((void)parseExpression(repeat(198, "NOT ") + "a = 1"));
    expectParseExpr(repeat(199, "NOT ") + "a = 1", 1, kDeep);
}

TEST(ParserDepth, Parentheses) {
    const std::string ok = repeat(200, "(") + "a" + repeat(200, ")");
    EXPECT_EQ(ex(ok), "a");
    expectParseExpr(repeat(201, "(") + "a" + repeat(201, ")"), 201, kDeep);
}

TEST(ParserDepth, ParenthesesAroundOrChain) {
    const std::string ok = repeat(150, "(") + chain(60, "a", " OR ") + repeat(150, ")");
    EXPECT_NO_THROW((void)parseExpression(ok));
    const std::string bad = repeat(150, "(") + chain(201, "a", " OR ") + repeat(150, ")");
    expectParseExpr(bad, 1148, kDeep);
}

TEST(ParserDepth, HugeInputsFailCleanlyInsteadOfOverflowingStack) {
    expectParseExpr(chain(50000, "a", " OR "), 998, kDeep);
    expectParseExpr(repeat(100000, "("), 201, kDeep);
    expectParseExpr(repeat(100000, "NOT ") + "a", 801, kDeep);
}

TEST(ParserDepth, AppliesInStatementsToo) {
    const std::string sql = "SELECT * FROM t WHERE " + chain(201, "a", " OR ");
    // "SELECT * FROM t WHERE " ima 22 znaka, pa je stupac pomaknut za 22
    expectParseStmt(sql, 998 + 22, kDeep);
}

// ---- B7: origin ----

TEST(ParserOrigin, PositionIsShiftedByOrigin) {
    expectError([] { (void)parseStatement("SELECT *\nFROM t\nWHERE a = 1 +\n 2", {5, 3}); },
                ErrorKind::Unsupported, uerr(7, 13, "arithmetic"), SourcePos{7, 13});
}

} // namespace
} // namespace lusql
