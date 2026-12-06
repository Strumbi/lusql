#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "lusql/error.h" // SourcePos
#include "lusql/value.h"

namespace lusql {

// Vrsta leksičkog tokena (§3). Redoslijed ključnih riječi je bitan: isKeyword()
// koristi raspon KwSelect..KwFalse.
enum class TokenKind : std::uint8_t {
    Eof,
    Identifier,
    Integer,
    String,
    // podržane ključne riječi (§4)
    KwSelect,
    KwFrom,
    KwWhere,
    KwInsert,
    KwInto,
    KwValues,
    KwUpdate,
    KwSet,
    KwDelete,
    KwCreate,
    KwTable,
    KwDrop,
    KwAlter,
    KwAdd,
    KwColumn,
    KwIndex,
    KwOn,
    KwUsing,
    KwIf,
    KwExists,
    KwJoin,
    KwInner,
    KwAs,
    KwAnd,
    KwOr,
    KwNot,
    KwIs,
    KwBetween,
    KwNull,
    KwTrue,
    KwFalse,
    // rezervirana riječ izvan opsega (GROUP, ORDER, ...); grešku baca parser
    ReservedUnsupported,
    // operatori usporedbe: =  <>  !=  <  <=  >  >=
    Eq,
    NotEq,
    BangEq,
    Lt,
    LtEq,
    Gt,
    GtEq,
    // + - / postoje samo da bi parser javio "unsupported: arithmetic"
    Plus,
    Minus,
    Slash,
    // interpunkcija
    LParen,
    RParen,
    Comma,
    Semicolon,
    Dot,
    Star,
};

struct Token {
    TokenKind kind = TokenKind::Eof;
    // Izvorni leksem točno kako je napisan ("SeLeCt", "'it''s'", "Users").
    std::string text;
    // Integer → int64, String → tekst bez navodnika i escapea, KwTrue/KwFalse → bool; inače NULL.
    Value value;
    // Pozicija prvog bajta tokena, 1-based. Kod Eof: odmah iza zadnjeg bajta.
    SourcePos pos;
};

// Ime vrste za poruke: "SELECT", "<>", "identifier", "integer literal",
// "string literal", "end of input", "reserved word".
std::string_view tokenKindName(TokenKind k) noexcept;

constexpr bool isKeyword(TokenKind k) noexcept {
    return k >= TokenKind::KwSelect && k <= TokenKind::KwFalse;
}

} // namespace lusql
