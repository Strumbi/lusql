#include "lusql/error.h"

#include <utility>

namespace lusql {

namespace {

std::string withPrefix(std::string_view prefix, std::string_view detail) {
    std::string out;
    out.reserve(prefix.size() + detail.size());
    out.append(prefix);
    out.append(detail);
    return out;
}

// "<head> at line L, column C: <detail>"; jedino mjesto gdje se pozicija upisuje u tekst
// (parse greška i unsupported sa zadanom pozicijom).
std::string positionedMessage(std::string_view head, SourcePos pos, std::string_view detail) {
    std::string out(head);
    out += " at line ";
    out += std::to_string(pos.line);
    out += ", column ";
    out += std::to_string(pos.column);
    out += ": ";
    out.append(detail);
    return out;
}

} // namespace

std::string_view errorKindName(ErrorKind k) noexcept {
    switch (k) {
    case ErrorKind::Parse:
        return "parse";
    case ErrorKind::Unsupported:
        return "unsupported";
    case ErrorKind::UnknownTable:
        return "unknown_table";
    case ErrorKind::UnknownColumn:
        return "unknown_column";
    case ErrorKind::AmbiguousColumn:
        return "ambiguous_column";
    case ErrorKind::TableExists:
        return "table_exists";
    case ErrorKind::DuplicateColumn:
        return "duplicate_column";
    case ErrorKind::UnknownType:
        return "unknown_type";
    case ErrorKind::TypeMismatch:
        return "type_mismatch";
    case ErrorKind::ValueCount:
        return "value_count";
    case ErrorKind::IndexExists:
        return "index_exists";
    case ErrorKind::DuplicateAlias:
        return "duplicate_alias";
    case ErrorKind::Corrupt:
        return "corrupt";
    case ErrorKind::Internal:
        return "internal";
    }
    return "internal"; // nedostižno za valjane enum vrijednosti
}

LusqlError::LusqlError(ErrorKind k, std::string message, std::optional<SourcePos> pos)
    : std::runtime_error(std::move(message)), kind_(k), pos_(pos) {}

ParseError::ParseError(SourcePos pos, std::string_view detail)
    : LusqlError(ErrorKind::Parse, positionedMessage("parse error", pos, detail), pos) {}

CorruptError::CorruptError(std::string_view detail)
    : LusqlError(ErrorKind::Corrupt, withPrefix("database corrupt: ", detail)) {}

InternalError::InternalError(std::string_view detail)
    : LusqlError(ErrorKind::Internal, withPrefix("internal error: ", detail)) {}

namespace errors {

ParseError parse(SourcePos pos, std::string_view detail) {
    return ParseError(pos, detail);
}

LusqlError unsupported(std::string_view feature, std::optional<SourcePos> pos) {
    std::string msg = pos ? positionedMessage("unsupported", *pos, feature)
                          : withPrefix("unsupported: ", feature);
    return LusqlError(ErrorKind::Unsupported, std::move(msg), pos);
}

SemanticError noSuchTable(std::string_view name) {
    return SemanticError(ErrorKind::UnknownTable, withPrefix("no such table: ", name));
}

SemanticError noSuchColumn(std::string_view name) {
    return SemanticError(ErrorKind::UnknownColumn, withPrefix("no such column: ", name));
}

SemanticError ambiguousColumn(std::string_view name) {
    return SemanticError(ErrorKind::AmbiguousColumn, withPrefix("ambiguous column: ", name));
}

SemanticError tableExists(std::string_view name) {
    return SemanticError(ErrorKind::TableExists, withPrefix("table already exists: ", name));
}

SemanticError duplicateColumn(std::string_view name) {
    return SemanticError(ErrorKind::DuplicateColumn, withPrefix("duplicate column: ", name));
}

SemanticError unknownType(std::string_view name) {
    return SemanticError(ErrorKind::UnknownType, withPrefix("unknown type: ", name));
}

SemanticError typeMismatch(std::string_view detail) {
    return SemanticError(ErrorKind::TypeMismatch, withPrefix("type mismatch: ", detail));
}

SemanticError indexExists(std::string_view name) {
    return SemanticError(ErrorKind::IndexExists, withPrefix("index already exists: ", name));
}

SemanticError duplicateAlias(std::string_view name) {
    return SemanticError(ErrorKind::DuplicateAlias, withPrefix("duplicate table alias: ", name));
}

SemanticError valueCount(std::size_t expected, std::size_t got) {
    std::string msg = "wrong number of values: expected ";
    msg += std::to_string(expected);
    msg += ", got ";
    msg += std::to_string(got);
    return SemanticError(ErrorKind::ValueCount, std::move(msg));
}

CorruptError corrupt(std::string_view detail) {
    return CorruptError(detail);
}

InternalError internal(std::string_view detail) {
    return InternalError(detail);
}

} // namespace errors

} // namespace lusql
