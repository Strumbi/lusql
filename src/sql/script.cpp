#include "sql/script.h"

#include <cstddef>

#include "sql/tokenizer.h"

namespace lusql {

namespace {

// Kursor po ulazu; pozicija se pomiče isključivo kroz advancePos.
class Cursor {
  public:
    Cursor(std::string_view src, SourcePos origin) noexcept : src_(src), pos_(origin) {}

    bool atEnd() const noexcept { return i_ >= src_.size(); }
    char peek() const noexcept { return src_[i_]; }
    bool startsComment() const noexcept {
        return i_ + 1 < src_.size() && src_[i_] == '-' && src_[i_ + 1] == '-';
    }
    std::size_t index() const noexcept { return i_; }
    SourcePos pos() const noexcept { return pos_; }

    void advance() noexcept {
        advancePos(pos_, src_[i_]);
        ++i_;
    }

    // Preskače '--' komentar do kraja retka (newline ostaje).
    void skipComment() noexcept {
        while (!atEnd() && peek() != '\n') {
            advance();
        }
    }

    // Preskače string literal od otvarajućeg navodnika; '' je escape.
    // Nezatvoren string troši ostatak ulaza.
    void skipString() noexcept {
        advance(); // otvarajući '
        while (!atEnd()) {
            const char c = peek();
            advance();
            if (c == '\'') {
                if (!atEnd() && peek() == '\'') {
                    advance(); // escape ''
                } else {
                    return;
                }
            }
        }
    }

  private:
    std::string_view src_;
    std::size_t i_ = 0;
    SourcePos pos_;
};

} // namespace

std::vector<ScriptStatement> parseScript(std::string_view sql, SourcePos origin) {
    std::vector<ScriptStatement> out;
    Cursor cur(sql, origin);

    while (!cur.atEnd()) {
        // Preskoči razmake, komentare i prazne naredbe.
        if (isSqlSpace(cur.peek()) || cur.peek() == ';') {
            cur.advance();
            continue;
        }
        if (cur.startsComment()) {
            cur.skipComment();
            continue;
        }

        const std::size_t begin = cur.index();
        const SourcePos start = cur.pos();
        bool terminated = false;
        std::size_t end = sql.size();

        while (!cur.atEnd()) {
            const char c = cur.peek();
            if (c == ';') {
                end = cur.index();
                cur.advance();
                terminated = true;
                break;
            }
            if (c == '\'') {
                cur.skipString();
            } else if (cur.startsComment()) {
                cur.skipComment();
            } else {
                cur.advance();
            }
        }

        while (end > begin && isSqlSpace(sql[end - 1])) {
            --end;
        }
        // Prvi bajt nije razmak, pa je tekst uvijek neprazan.
        out.push_back(
            ScriptStatement{std::string(sql.substr(begin, end - begin)), start, terminated});
    }
    return out;
}

} // namespace lusql
