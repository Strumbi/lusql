#include "ui/serialize.h"

#include <algorithm>
#include <cstdint>
#include <variant>

namespace lusql::ui {

namespace {

void writePos(JsonWriter& w, const SourcePos& p) {
    w.beginObject()
        .key("line")
        .number(static_cast<std::uint64_t>(p.line))
        .key("column")
        .number(static_cast<std::uint64_t>(p.column))
        .endObject();
}

void writeColumns(JsonWriter& w, const std::vector<ResultColumn>& cols) {
    w.beginArray();
    for (const ResultColumn& c : cols)
        w.beginObject().key("name").string(c.name).key("type").string(typeName(c.type)).endObject();
    w.endArray();
}

} // namespace

void writeError(JsonWriter& w, const Error& e) {
    w.beginObject()
        .key("kind")
        .string(errorKindName(e.kind))
        .key("message")
        .string(e.message)
        .key("pos");
    if (e.pos)
        writePos(w, *e.pos);
    else
        w.null();
    w.endObject();
}

void writeResult(JsonWriter& w, const Result& r, std::size_t maxRows) {
    w.beginObject();
    if (const auto* rs = std::get_if<RowSet>(&r)) {
        const std::size_t shown = std::min(rs->rows.size(), maxRows);
        w.key("type").string("rows").key("columns");
        writeColumns(w, rs->columns);
        w.key("rows").beginArray();
        for (std::size_t i = 0; i < shown; ++i) {
            w.beginArray();
            for (const Value& v : rs->rows[i]) {
                if (isNull(v))
                    w.null();
                else
                    w.string(toString(v));
            }
            w.endArray();
        }
        w.endArray()
            .key("rowCount")
            .number(static_cast<std::uint64_t>(rs->rows.size()))
            .key("truncated")
            .boolean(shown < rs->rows.size());
    } else if (const auto* a = std::get_if<Affected>(&r)) {
        w.key("type").string("affected").key("count").number(static_cast<std::uint64_t>(a->count));
    } else if (std::holds_alternative<Ok>(r)) {
        w.key("type").string("ok");
    } else {
        w.key("type").string("error").key("error");
        writeError(w, std::get<Error>(r));
    }
    w.endObject();
}

std::string executeResponseJson(const std::vector<StatementText>& stmts,
                                const std::vector<Result>& results, std::size_t maxRows) {
    JsonWriter w;
    w.beginObject().key("results").beginArray();
    const std::size_t n = std::min(stmts.size(), results.size());
    for (std::size_t i = 0; i < n; ++i) {
        w.beginObject().key("sql").string(stmts[i].text).key("start");
        writePos(w, stmts[i].start);
        w.key("result");
        writeResult(w, results[i], maxRows);
        w.endObject();
    }
    w.endArray().endObject();
    return std::move(w).take();
}

std::string tableInfoJson(const TableInfo& t) {
    JsonWriter w;
    w.beginObject().key("name").string(t.name).key("columns").beginArray();
    for (const ColumnInfo& c : t.columns)
        w.beginObject().key("name").string(c.name).key("type").string(typeName(c.type)).endObject();
    w.endArray().key("indexes").beginArray();
    for (const IndexInfo& i : t.indexes)
        w.beginObject()
            .key("name")
            .string(i.name)
            .key("column")
            .string(i.column)
            .key("kind")
            .string(i.kind)
            .endObject();
    w.endArray().endObject();
    return std::move(w).take();
}

std::string tableListJson(const std::vector<std::string>& names) {
    JsonWriter w;
    w.beginObject().key("tables").beginArray();
    for (const std::string& n : names)
        w.string(n);
    w.endArray().endObject();
    return std::move(w).take();
}

std::string statsJson(const StorageStats& s) {
    JsonWriter w;
    w.beginObject().key("pool");
    if (s.pool) {
        const PoolStatsView& p = *s.pool;
        w.beginObject()
            .key("capacity")
            .number(static_cast<std::uint64_t>(p.capacity))
            .key("resident")
            .number(static_cast<std::uint64_t>(p.resident))
            .key("maxResident")
            .number(static_cast<std::uint64_t>(p.maxResident))
            .key("dirty")
            .number(static_cast<std::uint64_t>(p.dirty))
            .key("hits")
            .number(p.hits)
            .key("misses")
            .number(p.misses)
            .key("evictions")
            .number(p.evictions)
            .endObject();
    } else {
        w.null();
    }
    w.endObject();
    return std::move(w).take();
}

std::string planJson(const OrError<std::string>& plan) {
    JsonWriter w;
    w.beginObject();
    if (const auto* text = std::get_if<std::string>(&plan)) {
        w.key("type").string("plan").key("plan").string(*text);
    } else {
        w.key("type").string("error").key("error");
        writeError(w, std::get<Error>(plan));
    }
    w.endObject();
    return std::move(w).take();
}

std::string requestErrorJson(std::string_view kind, std::string_view message) {
    JsonWriter w;
    w.beginObject()
        .key("error")
        .beginObject()
        .key("kind")
        .string(kind)
        .key("message")
        .string(message)
        .key("pos")
        .null()
        .endObject()
        .endObject();
    return std::move(w).take();
}

} // namespace lusql::ui
