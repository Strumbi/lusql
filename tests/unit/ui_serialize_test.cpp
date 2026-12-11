// Korak 12.2: serijalizacija rezultata u JSON (src/ui/serialize.h). Točni izlazni stringovi.
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "lusql/engine.h"
#include "lusql/result.h"
#include "ui/json.h"
#include "ui/serialize.h"

namespace {

using namespace lusql;
using namespace lusql::ui;

std::string resultJson(const Result& r, std::size_t maxRows = kMaxResultRows) {
    JsonWriter w;
    writeResult(w, r, maxRows);
    return std::move(w).take();
}

TEST(UiSerialize, MaxRowsConstant) {
    EXPECT_EQ(kMaxResultRows, 10000u);
}

TEST(UiSerialize, RowSetWithNullDoubleBoolean) {
    RowSet rs;
    rs.columns = {
        {"a", Type::Integer}, {"b", Type::Text}, {"c", Type::Double}, {"d", Type::Boolean}};
    rs.rows.push_back({makeInt(1), kNull, makeDouble(2.0), makeBool(true)});
    EXPECT_EQ(resultJson(rs),
              R"({"type":"rows","columns":[{"name":"a","type":"INTEGER"},)"
              R"({"name":"b","type":"TEXT"},{"name":"c","type":"DOUBLE"},)"
              R"({"name":"d","type":"BOOLEAN"}],)"
              R"("rows":[["1",null,"2.0","TRUE"]],"rowCount":1,"truncated":false})");
}

TEST(UiSerialize, EmptyRowSet) {
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    EXPECT_EQ(resultJson(rs), R"({"type":"rows","columns":[{"name":"x","type":"INTEGER"}],)"
                              R"("rows":[],"rowCount":0,"truncated":false})");
}

TEST(UiSerialize, Int64MaxIsStringNotJsonNumber) {
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    rs.rows.push_back({makeInt(std::numeric_limits<std::int64_t>::max())});
    rs.rows.push_back({makeInt(std::numeric_limits<std::int64_t>::min())});
    const std::string j = resultJson(rs);
    EXPECT_NE(j.find(R"(["9223372036854775807"])"), std::string::npos) << j;
    EXPECT_NE(j.find(R"(["-9223372036854775808"])"), std::string::npos) << j;
}

TEST(UiSerialize, TextIsEscaped) {
    RowSet rs;
    rs.columns = {{"t", Type::Text}};
    rs.rows.push_back({makeText("a\"b\\c\nd")});
    EXPECT_NE(resultJson(rs).find(R"(["a\"b\\c\nd"])"), std::string::npos);
}

TEST(UiSerialize, TruncationKeepsTotalRowCount) {
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    rs.rows = {{makeInt(1)}, {makeInt(2)}, {makeInt(3)}};
    EXPECT_EQ(resultJson(rs, 2), R"({"type":"rows","columns":[{"name":"x","type":"INTEGER"}],)"
                                 R"("rows":[["1"],["2"]],"rowCount":3,"truncated":true})");
}

TEST(UiSerialize, ExactlyMaxRowsIsNotTruncated) {
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    rs.rows = {{makeInt(1)}, {makeInt(2)}};
    const std::string j = resultJson(rs, 2);
    EXPECT_NE(j.find(R"("rowCount":2,"truncated":false)"), std::string::npos) << j;
}

TEST(UiSerialize, ZeroMaxRowsTruncatesEverything) {
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    rs.rows = {{makeInt(1)}};
    EXPECT_EQ(resultJson(rs, 0), R"({"type":"rows","columns":[{"name":"x","type":"INTEGER"}],)"
                                 R"("rows":[],"rowCount":1,"truncated":true})");
}

TEST(UiSerialize, AffectedOkError) {
    EXPECT_EQ(resultJson(Affected{3}), R"({"type":"affected","count":3})");
    EXPECT_EQ(resultJson(Affected{0}), R"({"type":"affected","count":0})");
    EXPECT_EQ(resultJson(Ok{}), R"({"type":"ok"})");

    Error withPos{ErrorKind::Parse, "bad token", SourcePos{3, 7}};
    EXPECT_EQ(resultJson(withPos),
              R"({"type":"error","error":{"kind":"parse","message":"bad token",)"
              R"("pos":{"line":3,"column":7}}})");
    Error noPos{ErrorKind::UnknownTable, "unknown table: t", std::nullopt};
    EXPECT_EQ(resultJson(noPos), R"({"type":"error","error":{"kind":"unknown_table",)"
                                 R"("message":"unknown table: t","pos":null}})");
}

TEST(UiSerialize, WriteErrorStandalone) {
    JsonWriter w;
    writeError(w, Error{ErrorKind::ValueCount, "m", std::nullopt});
    EXPECT_EQ(std::move(w).take(), R"({"kind":"value_count","message":"m","pos":null})");
}

TEST(UiSerialize, ExecuteResponse) {
    std::vector<StatementText> stmts(2);
    stmts[0].text = "CREATE TABLE t (a INTEGER)";
    stmts[0].start = SourcePos{1, 1};
    stmts[1].text = "SELECT 1";
    stmts[1].start = SourcePos{2, 5};
    std::vector<Result> results{Ok{}, Affected{1}};
    EXPECT_EQ(executeResponseJson(stmts, results),
              R"j({"results":[{"sql":"CREATE TABLE t (a INTEGER)","start":{"line":1,"column":1},)j"
              R"("result":{"type":"ok"}},{"sql":"SELECT 1","start":{"line":2,"column":5},)"
              R"("result":{"type":"affected","count":1}}]})");
}

TEST(UiSerialize, ExecuteResponseEmpty) {
    EXPECT_EQ(executeResponseJson({}, {}), R"({"results":[]})");
}

TEST(UiSerialize, ExecuteResponsePassesMaxRows) {
    std::vector<StatementText> stmts(1);
    stmts[0].text = "q";
    stmts[0].start = SourcePos{1, 1};
    RowSet rs;
    rs.columns = {{"x", Type::Integer}};
    rs.rows = {{makeInt(1)}, {makeInt(2)}};
    const std::string j = executeResponseJson(stmts, {rs}, 1);
    EXPECT_NE(j.find(R"("rows":[["1"]],"rowCount":2,"truncated":true)"), std::string::npos) << j;
}

TEST(UiSerialize, StatsNullopt) {
    EXPECT_EQ(statsJson(StorageStats{}), R"({"pool":null})");
}

TEST(UiSerialize, StatsFullPoolKeyOrder) {
    StorageStats s;
    s.pool = PoolStatsView{16, 5, 9, 2, 100, 7, 3};
    EXPECT_EQ(statsJson(s), R"({"pool":{"capacity":16,"resident":5,"maxResident":9,"dirty":2,)"
                            R"("hits":100,"misses":7,"evictions":3}})");
}

TEST(UiSerialize, StatsLargeCounters) {
    StorageStats s;
    s.pool = PoolStatsView{1, 1, 1, 0, 18446744073709551615ULL, 0, 0};
    EXPECT_NE(statsJson(s).find(R"("hits":18446744073709551615)"), std::string::npos);
}

TEST(UiSerialize, PlanOk) {
    EXPECT_EQ(planJson(std::string("Scan users\n")), R"({"type":"plan","plan":"Scan users\n"})");
}

TEST(UiSerialize, PlanError) {
    EXPECT_EQ(planJson(Error{ErrorKind::Unsupported, "unsupported: plan for INSERT", std::nullopt}),
              R"({"type":"error","error":{"kind":"unsupported",)"
              R"("message":"unsupported: plan for INSERT","pos":null}})");
}

TEST(UiSerialize, TableInfo) {
    TableInfo t;
    t.name = "Users";
    t.columns = {{"id", Type::Integer}, {"name", Type::Text}};
    t.indexes = {{"ix_id", "id", "HASH"}, {"ix_n", "name", "BTREE"}};
    EXPECT_EQ(tableInfoJson(t), R"({"name":"Users","columns":[{"name":"id","type":"INTEGER"},)"
                                R"({"name":"name","type":"TEXT"}],"indexes":[)"
                                R"({"name":"ix_id","column":"id","kind":"HASH"},)"
                                R"({"name":"ix_n","column":"name","kind":"BTREE"}]})");
}

TEST(UiSerialize, TableInfoWithoutIndexes) {
    TableInfo t;
    t.name = "t";
    t.columns = {{"a", Type::Boolean}, {"b", Type::Double}};
    EXPECT_EQ(tableInfoJson(t), R"({"name":"t","columns":[{"name":"a","type":"BOOLEAN"},)"
                                R"({"name":"b","type":"DOUBLE"}],"indexes":[]})");
}

TEST(UiSerialize, TableList) {
    EXPECT_EQ(tableListJson({}), R"({"tables":[]})");
    EXPECT_EQ(tableListJson({"a", "B\"c"}), R"({"tables":["a","B\"c"]})");
}

TEST(UiSerialize, RequestError) {
    EXPECT_EQ(requestErrorJson("request", "bad"),
              R"({"error":{"kind":"request","message":"bad","pos":null}})");
    EXPECT_EQ(requestErrorJson("internal", "q\"x"),
              R"({"error":{"kind":"internal","message":"q\"x","pos":null}})");
}

} // namespace
