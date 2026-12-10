// Kodiranje retka u bajtove zapisa (§9, korak 11a.3).
//
//   u16 col_count | null bitmapa ceil(col_count/8) B (bit i, LSB-first, 1 = NULL) | vrijednosti
//   Vrijednosti redom za stupce koji nisu NULL: Integer i64 (8 B), Double bit-točno (8 B),
//   Boolean u8 0/1, Text u32 duljina + bajtovi. Sve little-endian.
//
// col_count je broj spremljenih vrijednosti: red zapisan prije ADD COLUMN ima manje stupaca od
// sheme i dekodira se kakav jest (storage ga dopunjava NULL-ovima), pa se ne prepisuje.
#pragma once

#include "lusql/type.h"
#include "lusql/value.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace lusql {

// Veličina kodiranog retka. Baca internal ako red ima više od 65535 vrijednosti ili više
// vrijednosti od tipova, odnosno ako tip vrijednosti ne odgovara tipu stupca.
std::size_t encodedSize(const Row& row, std::span<const Type> types);

// Kodira red; duljina rezultata == encodedSize(row, types).
std::vector<std::uint8_t> encodeRow(const Row& row, std::span<const Type> types);

// Dekodira zapis prema tipovima stupaca. Vraća nullopt za loše bajtove (skraćen zapis,
// col_count > types.size(), bool različit od 0/1, višak bajtova); pozivatelj baca
// errors::corrupt s kontekstom (tablica, RID). Red može biti kraći od types.size().
std::optional<Row> decodeRow(std::span<const std::uint8_t> bytes, std::span<const Type> types);

} // namespace lusql
