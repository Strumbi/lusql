#include "sql/token.h"

namespace lusql {

std::string_view tokenKindName(TokenKind k) noexcept {
    switch (k) {
    case TokenKind::Eof:
        return "end of input";
    case TokenKind::Identifier:
        return "identifier";
    case TokenKind::Integer:
        return "integer literal";
    case TokenKind::String:
        return "string literal";
    case TokenKind::KwSelect:
        return "SELECT";
    case TokenKind::KwFrom:
        return "FROM";
    case TokenKind::KwWhere:
        return "WHERE";
    case TokenKind::KwInsert:
        return "INSERT";
    case TokenKind::KwInto:
        return "INTO";
    case TokenKind::KwValues:
        return "VALUES";
    case TokenKind::KwUpdate:
        return "UPDATE";
    case TokenKind::KwSet:
        return "SET";
    case TokenKind::KwDelete:
        return "DELETE";
    case TokenKind::KwCreate:
        return "CREATE";
    case TokenKind::KwTable:
        return "TABLE";
    case TokenKind::KwDrop:
        return "DROP";
    case TokenKind::KwAlter:
        return "ALTER";
    case TokenKind::KwAdd:
        return "ADD";
    case TokenKind::KwColumn:
        return "COLUMN";
    case TokenKind::KwIndex:
        return "INDEX";
    case TokenKind::KwOn:
        return "ON";
    case TokenKind::KwUsing:
        return "USING";
    case TokenKind::KwIf:
        return "IF";
    case TokenKind::KwExists:
        return "EXISTS";
    case TokenKind::KwJoin:
        return "JOIN";
    case TokenKind::KwInner:
        return "INNER";
    case TokenKind::KwAs:
        return "AS";
    case TokenKind::KwAnd:
        return "AND";
    case TokenKind::KwOr:
        return "OR";
    case TokenKind::KwNot:
        return "NOT";
    case TokenKind::KwIs:
        return "IS";
    case TokenKind::KwBetween:
        return "BETWEEN";
    case TokenKind::KwNull:
        return "NULL";
    case TokenKind::KwTrue:
        return "TRUE";
    case TokenKind::KwFalse:
        return "FALSE";
    case TokenKind::ReservedUnsupported:
        return "reserved word";
    case TokenKind::Eq:
        return "=";
    case TokenKind::NotEq:
        return "<>";
    case TokenKind::BangEq:
        return "!=";
    case TokenKind::Lt:
        return "<";
    case TokenKind::LtEq:
        return "<=";
    case TokenKind::Gt:
        return ">";
    case TokenKind::GtEq:
        return ">=";
    case TokenKind::Plus:
        return "+";
    case TokenKind::Minus:
        return "-";
    case TokenKind::Slash:
        return "/";
    case TokenKind::LParen:
        return "(";
    case TokenKind::RParen:
        return ")";
    case TokenKind::Comma:
        return ",";
    case TokenKind::Semicolon:
        return ";";
    case TokenKind::Dot:
        return ".";
    case TokenKind::Star:
        return "*";
    }
    return "unknown token";
}

} // namespace lusql
