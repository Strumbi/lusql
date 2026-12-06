#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "lusql/error.h"
#include "sql/token.h"

namespace lusql {

// JEDINO pravilo brojanja redaka i stupaca u projektu (dijele ga Tokenizer i parseScript):
// pomiče p preko jednog bajta c. '\n' prelazi u novi redak (stupac 1), '\r' ne pomiče
// ništa (pa je "\r\n" jedan prijelaz), a svaki drugi bajt (i tab, i bajt >= 0x80) je
// jedan stupac.
constexpr void advancePos(SourcePos& p, char c) noexcept {
    if (c == '\n') {
        ++p.line;
        p.column = 1;
    } else if (c != '\r') {
        ++p.column;
    }
}

// JEDINO pravilo o tome što je razmak (dijele ga Tokenizer i parseScript).
constexpr bool isSqlSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

// Ručno pisani leksički analizator (§3). Pozicije su 1-based, a stupac se broji
// u bajtovima (tab i svaki bajt >= 0x80 vrijede po jedan stupac).
class Tokenizer {
  public:
    // sql mora živjeti dulje od Tokenizera. origin je pozicija prvog bajta sql-a u
    // izvornom tekstu (zadano {1,1}); npr. za naredbu izrezanu iz skripte.
    explicit Tokenizer(std::string_view sql, SourcePos origin = {}) noexcept;

    // Sljedeći token. Baca ParseError (i LusqlError Unsupported za decimalne literale).
    // Nakon Eof stalno vraća Eof.
    Token next();

    // Trenutna pozicija (početak sljedećeg još nepročitanog bajta).
    SourcePos pos() const noexcept { return pos_; }

  private:
    std::string_view src_;
    std::size_t i_ = 0;
    SourcePos pos_{};

    bool atEnd() const noexcept { return i_ >= src_.size(); }
    // '\0' iza kraja; za kraj ulaza provjeravati atEnd(), ne '\0'.
    char peek(std::size_t ahead = 0) const noexcept;
    // Jedino mjesto koje mijenja pos_.
    void advance() noexcept;

    void skipWhitespaceAndComments();
    Token lexIdentOrKeyword();
    Token lexNumber();
    Token lexString();
    Token lexOperator();
};

// Cijeli ulaz u tokene; zadnji element je uvijek Eof. origin kao kod Tokenizera.
std::vector<Token> tokenize(std::string_view sql, SourcePos origin = {});

} // namespace lusql
