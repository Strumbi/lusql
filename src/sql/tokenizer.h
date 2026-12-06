#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "lusql/error.h"
#include "sql/token.h"

namespace lusql {

// Ručno pisani leksički analizator (§3). Pozicije su 1-based, a stupac se broji
// u bajtovima (tab i svaki bajt >= 0x80 vrijede po jedan stupac).
class Tokenizer {
  public:
    // sql mora živjeti dulje od Tokenizera.
    explicit Tokenizer(std::string_view sql) noexcept;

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

// Cijeli ulaz u tokene; zadnji element je uvijek Eof.
std::vector<Token> tokenize(std::string_view sql);

} // namespace lusql
