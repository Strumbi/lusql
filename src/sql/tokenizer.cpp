#include "sql/tokenizer.h"

#include <charconv>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>

#include "sql/keywords.h"

namespace lusql {

namespace {

bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool isHighByte(char c) noexcept {
    return static_cast<unsigned char>(c) >= 0x80;
}

bool isIdentStart(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || isHighByte(c);
}

bool isIdentPart(char c) noexcept {
    return isIdentStart(c) || isDigit(c);
}

bool isPrintableAscii(char c) noexcept {
    return c >= 0x21 && c <= 0x7e;
}

// "'@'" za ispisive ASCII znakove, inače "0x00" (hex, dvije znamenke).
std::string describeChar(char c) {
    if (isPrintableAscii(c)) {
        return std::string{'\'', c, '\''};
    }
    constexpr char kHex[] = "0123456789abcdef";
    const auto b = static_cast<unsigned char>(c);
    return std::string{'0', 'x', kHex[b >> 4], kHex[b & 0x0f]};
}

Token makeToken(TokenKind kind, std::string text, SourcePos pos, Value value = kNull) {
    return Token{kind, std::move(text), std::move(value), pos};
}

} // namespace

Tokenizer::Tokenizer(std::string_view sql) noexcept : src_(sql) {}

char Tokenizer::peek(std::size_t ahead) const noexcept {
    const std::size_t j = i_ + ahead;
    return j < src_.size() ? src_[j] : '\0';
}

void Tokenizer::advance() noexcept {
    if (atEnd()) {
        return;
    }
    if (src_[i_] == '\n') {
        ++pos_.line;
        pos_.column = 1;
    } else if (src_[i_] != '\r') {
        ++pos_.column;
    }
    ++i_;
}

void Tokenizer::skipWhitespaceAndComments() {
    while (!atEnd()) {
        const char c = peek();
        if (isSpace(c)) {
            advance();
        } else if (c == '-' && i_ + 1 < src_.size() && peek(1) == '-') {
            // Komentar do kraja retka; sam newline nije dio komentara.
            while (!atEnd() && peek() != '\n') {
                advance();
            }
        } else if (c == '/' && i_ + 1 < src_.size() && peek(1) == '*') {
            throw errors::parse(pos_, "block comments are not supported");
        } else {
            return;
        }
    }
}

Token Tokenizer::next() {
    skipWhitespaceAndComments();
    if (atEnd()) {
        return makeToken(TokenKind::Eof, "", pos_);
    }
    const char c = peek();
    if (isIdentStart(c)) {
        return lexIdentOrKeyword();
    }
    if (isDigit(c)) {
        return lexNumber();
    }
    if (c == '\'') {
        return lexString();
    }
    return lexOperator();
}

Token Tokenizer::lexIdentOrKeyword() {
    const SourcePos start = pos_;
    const std::size_t begin = i_;
    while (!atEnd() && isIdentPart(peek())) {
        advance();
    }
    std::string text{src_.substr(begin, i_ - begin)};
    const KeywordEntry* kw = findKeyword(text);
    if (kw == nullptr) {
        return makeToken(TokenKind::Identifier, std::move(text), start);
    }
    Value value = kNull;
    if (kw->kind == TokenKind::KwTrue) {
        value = makeBool(true);
    } else if (kw->kind == TokenKind::KwFalse) {
        value = makeBool(false);
    }
    return makeToken(kw->kind, std::move(text), start, std::move(value));
}

Token Tokenizer::lexNumber() {
    const SourcePos start = pos_;
    const std::size_t begin = i_;
    while (!atEnd() && isDigit(peek())) {
        advance();
    }
    if (!atEnd() && isIdentPart(peek())) {
        while (!atEnd() && isIdentPart(peek())) {
            advance();
        }
        throw errors::parse(start, "invalid number literal: " +
                                       std::string{src_.substr(begin, i_ - begin)});
    }
    if (!atEnd() && peek() == '.' && i_ + 1 < src_.size() && isDigit(peek(1))) {
        throw errors::unsupported("decimal literals", start);
    }
    const std::string_view digits = src_.substr(begin, i_ - begin);
    std::int64_t value = 0;
    const auto [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (ec == std::errc::result_out_of_range) {
        throw errors::parse(start, "integer literal out of range: " + std::string{digits});
    }
    if (ec != std::errc{} || ptr != digits.data() + digits.size()) {
        throw errors::internal("tokenizer: from_chars failed on digit sequence");
    }
    return makeToken(TokenKind::Integer, std::string{digits}, start, makeInt(value));
}

Token Tokenizer::lexString() {
    const SourcePos start = pos_;
    const std::size_t begin = i_;
    advance(); // otvarajući '
    std::string value;
    while (true) {
        if (atEnd()) {
            throw errors::parse(start, "unterminated string literal");
        }
        const char c = peek();
        if (c == '\'') {
            if (i_ + 1 < src_.size() && peek(1) == '\'') {
                value.push_back('\'');
                advance();
                advance();
                continue;
            }
            advance(); // zatvarajući '
            break;
        }
        value.push_back(c);
        advance();
    }
    return makeToken(TokenKind::String, std::string{src_.substr(begin, i_ - begin)}, start,
                     makeText(std::move(value)));
}

Token Tokenizer::lexOperator() {
    const SourcePos start = pos_;
    const char c = peek();
    const bool hasNext = i_ + 1 < src_.size();
    const char n = peek(1);

    auto two = [&](TokenKind kind) {
        std::string text{src_.substr(i_, 2)};
        advance();
        advance();
        return makeToken(kind, std::move(text), start);
    };
    auto one = [&](TokenKind kind) {
        std::string text(1, c);
        advance();
        return makeToken(kind, std::move(text), start);
    };

    switch (c) {
    case '<':
        if (hasNext && n == '>') {
            return two(TokenKind::NotEq);
        }
        if (hasNext && n == '=') {
            return two(TokenKind::LtEq);
        }
        return one(TokenKind::Lt);
    case '>':
        if (hasNext && n == '=') {
            return two(TokenKind::GtEq);
        }
        return one(TokenKind::Gt);
    case '!':
        if (hasNext && n == '=') {
            return two(TokenKind::BangEq);
        }
        break;
    case '=':
        return one(TokenKind::Eq);
    case '+':
        return one(TokenKind::Plus);
    case '-':
        return one(TokenKind::Minus);
    case '/':
        return one(TokenKind::Slash);
    case '(':
        return one(TokenKind::LParen);
    case ')':
        return one(TokenKind::RParen);
    case ',':
        return one(TokenKind::Comma);
    case ';':
        return one(TokenKind::Semicolon);
    case '.':
        return one(TokenKind::Dot);
    case '*':
        return one(TokenKind::Star);
    default:
        break;
    }
    throw errors::parse(start, "unexpected character " + describeChar(c));
}

std::vector<Token> tokenize(std::string_view sql) {
    Tokenizer tokenizer(sql);
    std::vector<Token> tokens;
    while (true) {
        tokens.push_back(tokenizer.next());
        if (tokens.back().kind == TokenKind::Eof) {
            return tokens;
        }
    }
}

} // namespace lusql
