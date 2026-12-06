#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace lusql {

// Pozicija u izvornom SQL tekstu, 1-based. Token (faza 6) koristi isti tip.
struct SourcePos {
    std::uint32_t line = 1;
    std::uint32_t column = 1;

    friend bool operator==(const SourcePos&, const SourcePos&) = default;
};

// Vrsta greške (§12). Svaka vrsta ima zasebnu poruku.
enum class ErrorKind : std::uint8_t {
    Parse,
    Unsupported,
    UnknownTable,
    UnknownColumn,
    AmbiguousColumn,
    TableExists,
    DuplicateColumn,
    UnknownType,
    TypeMismatch,
    ValueCount,
    IndexExists,
    DuplicateAlias,
    Corrupt,
    Internal,
};

// Strojno ime vrste: "parse", "unsupported", "unknown_table", "unknown_column",
// "ambiguous_column", "table_exists", "duplicate_column", "unknown_type",
// "type_mismatch", "value_count", "index_exists", "duplicate_alias", "corrupt", "internal".
std::string_view errorKindName(ErrorKind k) noexcept;

// Bazna iznimka enginea. what() je gotova poruka bez prefiksa "error: "
// (dodaje ga formatter). Pozicija ulazi u tekst kod parse greške i kod unsupported
// greške sa zadanom pozicijom; kod ostalih vrsta, ako je zadana, dostupna je samo kroz pos().
class LusqlError : public std::runtime_error {
  public:
    LusqlError(ErrorKind k, std::string message, std::optional<SourcePos> pos = std::nullopt);

    ErrorKind kind() const noexcept { return kind_; }
    const std::optional<SourcePos>& pos() const noexcept { return pos_; }

  private:
    ErrorKind kind_;
    std::optional<SourcePos> pos_;
};

// "parse error at line L, column C: <detail>"; pozicija je obavezna.
class ParseError : public LusqlError {
  public:
    ParseError(SourcePos pos, std::string_view detail);
};

// Greške analyzera i cataloga (imena, tipovi, broj vrijednosti).
class SemanticError : public LusqlError {
  public:
    using LusqlError::LusqlError;
};

// "database corrupt: <detail>"; oštećeni ili neispravni podaci na disku
// (catalog, stranice, journal). Nije kršenje invarijante enginea, nego loš ulaz,
// pa nije InternalError. Detalj nosi prefiks izvora, npr. "catalog: bad magic".
class CorruptError : public LusqlError {
  public:
    explicit CorruptError(std::string_view detail);
};

// "internal error: <detail>"; kršenje invarijante enginea.
class InternalError : public LusqlError {
  public:
    explicit InternalError(std::string_view detail);
};

// Jedino mjesto gdje nastaju tekstovi poruka iz §12.
namespace errors {

ParseError parse(SourcePos pos, std::string_view detail);
// Bez pozicije: "unsupported: <feature>".
// S pozicijom: "unsupported at line L, column C: <feature>" (isti oblik kao ParseError).
LusqlError unsupported(std::string_view feature, std::optional<SourcePos> pos = std::nullopt);
SemanticError noSuchTable(std::string_view name);
SemanticError noSuchColumn(std::string_view name); // kvalificirano kako je napisano: "u.foo"
SemanticError ambiguousColumn(std::string_view name);
SemanticError tableExists(std::string_view name);
SemanticError duplicateColumn(std::string_view name);
SemanticError unknownType(std::string_view name); // izvorni oblik kako je napisan
SemanticError typeMismatch(std::string_view detail);
SemanticError indexExists(std::string_view name);
// "duplicate table alias: x"; dvije tablice u FROM/JOIN s istim kvalifikatorom (alias ili ime).
SemanticError duplicateAlias(std::string_view name);
SemanticError valueCount(std::size_t expected, std::size_t got);
CorruptError corrupt(std::string_view detail);
InternalError internal(std::string_view detail);

} // namespace errors

} // namespace lusql
