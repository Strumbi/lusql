#pragma once

// Minimalni JSON writer za web konzolu (korak 12.1). Čist: samo standardna biblioteka.
// Izlaz je kompaktan (bez razmaka), a ključevi idu redoslijedom poziva, pa je deterministički.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lusql::ui {

// Dodaje JSON string literal (s navodnicima) u `out`. Neispravan UTF-8 postaje U+FFFD po bajtu
// koji ne započinje ispravan niz, pa je izlaz uvijek valjan JSON.
void appendJsonString(std::string& out, std::string_view s);

class JsonWriter {
  public:
    JsonWriter& beginObject();
    JsonWriter& endObject();
    JsonWriter& beginArray();
    JsonWriter& endArray();
    JsonWriter& key(std::string_view k);
    JsonWriter& string(std::string_view s);
    JsonWriter& number(std::int64_t v);
    JsonWriter& number(std::uint64_t v);
    JsonWriter& boolean(bool v);
    JsonWriter& null();
    // Vraća gotov dokument.
    std::string take() &&;

  private:
    void beforeValue();

    std::string out_;
    // Za svaki otvoreni kontejner: je li već ima element (treba zarez).
    std::vector<bool> hasItem_;
    bool afterKey_ = false;
};

} // namespace lusql::ui
