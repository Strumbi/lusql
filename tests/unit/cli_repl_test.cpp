// CLI REPL i script mode (koraci 10.4 i 10.5): meta-naredbe, višeredni unos, EOF, .exit, prompti,
// greške koje ne ruše petlju, istovjetnost script moda i REPL-a, .plan iz §14.

#include <gtest/gtest.h>

#include <sstream>
#include <string>

#include "cli/format.h"
#include "cli/repl.h"
#include "engine_test_util.h"
#include "stats_storage.h"

using namespace lusql;
using namespace lusql::cli;
using namespace lusql::testutil;

namespace {

std::string repl(Engine& e, const std::string& input, bool prompts = false) {
    std::istringstream in(input);
    std::ostringstream out;
    runRepl(e, in, out, prompts);
    return out.str();
}

// Izlaz REPL-a bez bannera.
std::string replBody(Engine& e, const std::string& input) {
    std::string all = repl(e, input);
    std::string banner = bannerText();
    EXPECT_EQ(all.rfind(banner, 0), 0u) << "izlaz mora poceti bannerom";
    return all.substr(banner.size());
}

Engine fixtureEngine() {
    Engine e = Engine::inMemory();
    for (const char* sql : kFixtureSql) {
        Result r = e.execute(sql);
        EXPECT_FALSE(std::holds_alternative<Error>(r)) << sql;
    }
    return e;
}

TEST(CliRepl, BannerAlwaysPrintedAndMentionsHelpAndExit) {
    Engine e = Engine::inMemory();
    std::string out = repl(e, "");
    EXPECT_EQ(out, bannerText());
    EXPECT_NE(bannerText().find(".help"), std::string::npos);
    EXPECT_NE(bannerText().find(".exit"), std::string::npos);
    EXPECT_EQ(bannerText().back(), '\n');
}

TEST(CliRepl, HelpListsAllMetaCommands) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".help\n"), helpText());
    for (const char* c : {".help", ".tables", ".schema", ".plan", ".exit"}) {
        EXPECT_NE(helpText().find(c), std::string::npos) << c;
    }
}

// Doslovna usporedba: helpText() sam sebe ne smije potvrđivati (inače se .help tiho mijenja).
TEST(CliRepl, HelpTextIsLockedVerbatim) {
    const std::string expected = "Commands:\n"
                                 "  .help             show this help\n"
                                 "  .tables           list tables\n"
                                 "  .schema <table>   show columns, types and indexes of a table\n"
                                 "  .plan <sql>       show the execution plan of a statement\n"
                                 "  .stats            show buffer pool statistics\n"
                                 "  .exit             quit\n"
                                 "SQL statements end with ';' and may span several lines.\n";
    EXPECT_EQ(helpText(), expected);
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".help\n"), expected);
}

// Korak 11b.4: .stats.
TEST(CliRepl, StatsInMemoryHasNoPool) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".stats\n"), "stats: in-memory storage (no buffer pool)\n");
    EXPECT_EQ(replBody(e, "  .stats  \n"), "stats: in-memory storage (no buffer pool)\n");
}

TEST(CliRepl, StatsWithPoolPrintsFourLines) {
    Engine e(std::make_unique<StatsStorage>(knownPoolStats()));
    EXPECT_EQ(replBody(e, ".stats\n"), "buffer pool: 8 pages, resident 3, max resident 5\n"
                                       "hits: 10\n"
                                       "misses: 4\n"
                                       "evictions: 2\n");
}

TEST(CliRepl, StatsWithPoolIsRepeatableAndLeavesDataAlone) {
    Engine e(std::make_unique<StatsStorage>(knownPoolStats()));
    const std::string once = replBody(e, ".stats\n");
    EXPECT_EQ(replBody(e, ".stats\n.stats\n"), once + once);
    EXPECT_EQ(replBody(e, ".tables\n"), "(no tables)\n");
}

TEST(CliRepl, StatsRejectsArguments) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".stats x\n"), "error: usage: .stats\n");
    Engine p(std::make_unique<StatsStorage>(knownPoolStats()));
    EXPECT_EQ(replBody(p, ".stats x y\n"), "error: usage: .stats\n");
}

TEST(CliRepl, StatementResultsAreFormatted) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "CREATE TABLE t (a INTEGER, b TEXT);\n"
                          "INSERT INTO t VALUES (1,'x');\n"
                          "INSERT INTO t VALUES (2,'y'),(3,NULL);\n"
                          "SELECT * FROM t;\n"
                          "DELETE FROM t WHERE a = 99;\n"),
              "OK\n"
              "1 row affected\n"
              "2 rows affected\n"
              "a | b\n"
              "--+-----\n"
              "1 | x\n"
              "2 | y\n"
              "3 | NULL\n"
              "(3 rows)\n"
              "0 rows affected\n");
}

TEST(CliRepl, MultiLineStatementIsJoinedUntilSemicolon) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "CREATE TABLE t\n(a INTEGER,\n  b TEXT)\n;\nSELECT\n a\nFROM t;\n"),
              "OK\na\n-\n(0 rows)\n");
}

TEST(CliRepl, SeveralStatementsOnOneLine) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "CREATE TABLE t (a INTEGER); INSERT INTO t VALUES (5);\n"),
              "OK\n1 row affected\n");
}

TEST(CliRepl, ErrorDoesNotStopTheLoop) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "SELET 1;\nSELECT * FROM nope;\nCREATE TABLE t (a INTEGER);\n"),
              "error: parse error at line 1, column 1: unexpected identifier 'SELET'\n"
              "error: no such table: nope\n"
              "OK\n");
}

TEST(CliRepl, ErrorPositionInMultiLineStatementIsRelativeToTheStatement) {
    Engine e = Engine::inMemory();
    std::string out = replBody(e, "SELECT *\n  FROM;\n");
    EXPECT_NE(out.find("line 2, column 7"), std::string::npos) << out;
}

TEST(CliRepl, EmptyLinesAndCommentsAreIgnored) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "\n   \n-- komentar\nCREATE TABLE t (a INTEGER); -- rep\n\n"), "OK\n");
}

TEST(CliRepl, EofInTheMiddleOfStatementExecutesTheRest) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "CREATE TABLE t (a INTEGER);\nINSERT INTO t VALUES (1)"),
              "OK\n1 row affected\n");
    RowSet expected;
    expected.columns = {{"a", Type::Integer}};
    expected.rows = {{Value{std::int64_t{1}}}};
    EXPECT_EQ(e.execute("SELECT * FROM t"), Result{expected});
}

TEST(CliRepl, EofWithoutTrailingNewlineAfterMetaCommand) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".tables"), "(no tables)\n");
}

TEST(CliRepl, ExitStopsImmediatelyAndIgnoresTheRest) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".exit\nCREATE TABLE t (a INTEGER);\n"), "");
    EXPECT_TRUE(e.tables().empty());
    EXPECT_EQ(replBody(e, "CREATE TABLE t (a INTEGER);\n.exit\nCREATE TABLE u (a INTEGER);\n"),
              "OK\n");
    EXPECT_EQ(e.tables(), std::vector<std::string>{"t"});
}

TEST(CliRepl, MetaCommandOnlyRecognizedWhenBufferIsEmpty) {
    Engine e = Engine::inMemory();
    // ".tables" usred naredbe je dio naredbe (parse greška), a ne meta-naredba.
    std::string out = replBody(e, "SELECT *\n.tables\nFROM t;\n");
    EXPECT_NE(out.find("error:"), std::string::npos) << out;
    EXPECT_EQ(out.find("(no tables)"), std::string::npos) << out;
}

TEST(CliRepl, MetaCommandWithLeadingSpacesIsRecognized) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "   .tables\n"), "(no tables)\n");
}

TEST(CliRepl, TablesListsOnePerLineSorted) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".tables\n"), "cities\norders\nusers\n");
}

TEST(CliRepl, TablesEmpty) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".tables\n"), "(no tables)\n");
}

TEST(CliRepl, SchemaShowsColumnsAndIndexes) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".schema users\n"), "TABLE users\n"
                                              "  id INTEGER\n"
                                              "  name TEXT\n"
                                              "  age INTEGER\n"
                                              "  city_id INTEGER\n"
                                              "INDEX idx_users_id HASH ON users (id)\n"
                                              "INDEX idx_users_age BTREE ON users (age)\n");
    EXPECT_EQ(replBody(e, ".schema cities\n"), "TABLE cities\n  id INTEGER\n  name TEXT\n");
}

TEST(CliRepl, SchemaIsCaseInsensitiveOnTableName) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".schema USERS\n").rfind("TABLE users\n", 0), 0u);
}

TEST(CliRepl, SchemaUnknownTable) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".schema nope\n"), "error: no such table: nope\n");
}

TEST(CliRepl, SchemaWrongArgumentCount) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".schema\n"), "error: usage: .schema <table>\n");
    EXPECT_EQ(replBody(e, ".schema users cities\n"), "error: usage: .schema <table>\n");
}

// §14: .plan redci iz tablice (meta-naredbe, ne rade u script modu).
TEST(CliRepl, PlanUsesIndexScanOnHashIndex_Section14) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan SELECT * FROM users WHERE id = 1000\n"),
              "IndexScan(users, idx_users_id, id = 1000)\n");
}

TEST(CliRepl, PlanUsesSeqScanWithoutIndex_Section14) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan SELECT * FROM users WHERE name = 'Ada'\n"),
              "SeqScan(users) + Filter\n");
}

TEST(CliRepl, PlanAcceptsTrailingSemicolonAndDoesNotExecute) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan SELECT * FROM users WHERE id = 1000;\n"),
              "IndexScan(users, idx_users_id, id = 1000)\n");
    EXPECT_EQ(replBody(e, ".plan DELETE FROM users WHERE id = 1\n").find("error"),
              std::string::npos);
    // .plan DELETE ne smije obrisati red.
    auto r = e.execute("SELECT * FROM users WHERE id = 1");
    ASSERT_TRUE(std::holds_alternative<RowSet>(r));
    EXPECT_EQ(std::get<RowSet>(r).rows.size(), 1u);
}

TEST(CliRepl, PlanWithoutArgumentIsUsageError) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan\n"), "error: usage: .plan <sql>\n");
    EXPECT_EQ(replBody(e, ".plan   \n"), "error: usage: .plan <sql>\n");
}

TEST(CliRepl, PlanOfInvalidSqlShowsErrorAndContinues) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan SELECT * FROM nope\n.tables\n"),
              "error: no such table: nope\ncities\norders\nusers\n");
}

TEST(CliRepl, PlanOfInsertIsUnsupportedError) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan INSERT INTO cities VALUES (40,'X')\n"),
              "error: unsupported: plan for INSERT\n");
}

TEST(CliRepl, PlanWithSeveralStatementsIsRejected) {
    Engine e = fixtureEngine();
    EXPECT_EQ(replBody(e, ".plan SELECT * FROM users; SELECT * FROM cities\n"),
              "error: .plan takes a single statement\n");
}

TEST(CliRepl, UnknownMetaCommand) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".foo\n"), "error: unknown command: .foo (try .help)\n");
    EXPECT_EQ(replBody(e, ".foo bar baz\n"), "error: unknown command: .foo (try .help)\n");
    // Meta-naredbe razlikuju velika i mala slova: .TABLES nije .tables.
    EXPECT_EQ(replBody(e, ".TABLES\n"), "error: unknown command: .TABLES (try .help)\n");
}

TEST(CliRepl, UnknownMetaCommandDoesNotStopTheLoop) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, ".foo\nCREATE TABLE t (a INTEGER);\n"),
              "error: unknown command: .foo (try .help)\nOK\n");
}

TEST(CliRepl, CrlfLineEndingsAreAccepted) {
    Engine e = Engine::inMemory();
    EXPECT_EQ(replBody(e, "CREATE TABLE t (a INTEGER);\r\n.tables\r\n"), "OK\nt\n");
}

TEST(CliRepl, PromptsOnlyWhenRequested) {
    Engine e = Engine::inMemory();
    std::string quiet = repl(e, "CREATE TABLE t (a INTEGER);\n");
    EXPECT_EQ(quiet.find("lusql> "), std::string::npos);
    EXPECT_EQ(quiet.find("...> "), std::string::npos);

    Engine e2 = Engine::inMemory();
    std::string withPrompts = repl(e2, "CREATE TABLE t\n(a INTEGER);\n", true);
    EXPECT_NE(withPrompts.find("lusql> "), std::string::npos);
    EXPECT_NE(withPrompts.find("   ...> "), std::string::npos);
}

// --- script mode ---

TEST(CliScript, ExecutesEveryStatementAndPrintsResults) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    int failed = runScript(
        e, "CREATE TABLE t (a INTEGER);\nINSERT INTO t VALUES (1);\nSELECT * FROM t;\n", out);
    EXPECT_EQ(failed, 0);
    EXPECT_EQ(out.str(), "OK\n1 row affected\na\n-\n1\n(1 row)\n");
}

TEST(CliScript, LastStatementWithoutSemicolonIsExecuted) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    EXPECT_EQ(runScript(e, "CREATE TABLE t (a INTEGER); INSERT INTO t VALUES (1)", out), 0);
    EXPECT_EQ(out.str(), "OK\n1 row affected\n");
}

TEST(CliScript, ErrorsDoNotStopTheScriptAndAreCounted) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    int failed = runScript(
        e, "SELECT * FROM nope;\nCREATE TABLE t (a INTEGER);\nSELET;\nSELECT * FROM t;\n", out);
    EXPECT_EQ(failed, 2);
    EXPECT_EQ(out.str(), "error: no such table: nope\n"
                         "OK\n"
                         "error: parse error at line 3, column 1: unexpected identifier 'SELET'\n"
                         "a\n-\n(0 rows)\n");
}

TEST(CliScript, EmptyAndCommentOnlyScriptPrintsNothing) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    EXPECT_EQ(runScript(e, "", out), 0);
    EXPECT_EQ(runScript(e, "-- samo komentar\n\n   ;  \n", out), 0);
    EXPECT_EQ(out.str(), "");
}

TEST(CliScript, ErrorPositionsAreAbsoluteInTheFile) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    runScript(e, "CREATE TABLE t (a INTEGER);\n\n-- c\nSELECT *\n  FROM;\n", out);
    EXPECT_NE(out.str().find("line 5, column 7"), std::string::npos) << out.str();
}

TEST(CliScript, DoesNotKnowMetaCommands) {
    Engine e = Engine::inMemory();
    std::ostringstream out;
    EXPECT_EQ(runScript(e, ".tables\n", out), 1);
    EXPECT_NE(out.str().find("error: parse error"), std::string::npos) << out.str();
}

TEST(CliScript, StatsIsNotAMetaCommandInScriptMode) {
    Engine e(std::make_unique<StatsStorage>(knownPoolStats()));
    std::ostringstream out;
    EXPECT_EQ(runScript(e, ".stats\n", out), 1);
    EXPECT_NE(out.str().find("error: parse error"), std::string::npos) << out.str();
    EXPECT_EQ(out.str().find("buffer pool"), std::string::npos) << out.str();
}

TEST(CliScript, SameOutputAsReplForTheSameStatements) {
    const std::string sql = "CREATE TABLE t (a INTEGER, b TEXT);\n"
                            "INSERT INTO t VALUES (1,'x'),(2,NULL);\n"
                            "SELECT * FROM t WHERE a <> 1;\n"
                            "SELECT * FROM nope;\n"
                            "UPDATE t SET a = 'x';\n";
    Engine a = Engine::inMemory();
    std::ostringstream scriptOut;
    runScript(a, sql, scriptOut);
    Engine b = Engine::inMemory();
    EXPECT_EQ(replBody(b, sql), scriptOut.str());
}

TEST(CliScript, IsDeterministic) {
    const std::string sql =
        "CREATE TABLE t (a INTEGER);\nINSERT INTO t VALUES (3),(1),(2);\nSELECT * FROM t;\n";
    Engine a = Engine::inMemory();
    Engine b = Engine::inMemory();
    std::ostringstream oa, ob;
    runScript(a, sql, oa);
    runScript(b, sql, ob);
    EXPECT_EQ(oa.str(), ob.str());
}

} // namespace
