#pragma once

// Serijalizacija rezultata enginea u JSON za web konzolu (korak 12.2). Čisto: samo JsonWriter
// i javni API (lusql/). Ćelija je `null` za SQL NULL, inače JSON string iz lusql::toString().

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "lusql/engine.h"
#include "lusql/result.h"
#include "ui/json.h"

namespace lusql::ui {

// Najviše toliko redaka ide u odgovor; rowCount je uvijek ukupan broj.
inline constexpr std::size_t kMaxResultRows = 10000;

// {"kind":"...","message":"...","pos":{"line":L,"column":C}} ili "pos":null.
void writeError(JsonWriter& w, const Error& e);

// {"type":"rows"|"affected"|"ok"|"error", ...}
void writeResult(JsonWriter& w, const Result& r, std::size_t maxRows = kMaxResultRows);

// {"results":[{"sql","start":{line,column},"result":{...}}, ...]}; stmts i results su paralelni.
std::string executeResponseJson(const std::vector<StatementText>& stmts,
                                const std::vector<Result>& results,
                                std::size_t maxRows = kMaxResultRows);

std::string tableInfoJson(const TableInfo& t);
std::string tableListJson(const std::vector<std::string>& names);
std::string statsJson(const StorageStats& s);

// {"type":"plan","plan":"..."} ili {"type":"error","error":{...}}.
std::string planJson(const OrError<std::string>& plan);

// {"error":{"kind":...,"message":...,"pos":null}}
std::string requestErrorJson(std::string_view kind, std::string_view message);

} // namespace lusql::ui
