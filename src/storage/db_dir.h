// Direktorij baze (§9, korak 11a.1). Sadrži:
//   catalog.bin   catalog (atomarna zamjena preko catalog.tmp, korak 11c.1)
//   catalog.tmp   privremena datoteka pri zamjeni catalogu
//   <id>.tbl      jedna datoteka po tablici (id desetično, bez vodećih nula)
//   journal       rollback journal tekuće naredbe (privremeno)
//   lock          rezervirano za flock (korak 11c.5); u 11a se ne koristi
#pragma once

#include "catalog/schema.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lusql::dbdir {

inline constexpr std::string_view kCatalogFile = "catalog.bin";
inline constexpr std::string_view kCatalogTmpFile = "catalog.tmp";
inline constexpr std::string_view kJournalFile = "journal";
inline constexpr std::string_view kLockFile = "lock";
inline constexpr std::string_view kTableSuffix = ".tbl";

// Stvara direktorij (i roditelje) ako ne postoji. Baca internal ako putanja postoji, a nije
// direktorij, ili ako stvaranje ne uspije. Vraća istu putanju.
std::filesystem::path openOrCreate(const std::filesystem::path& dir);

// "<id>.tbl"
std::string tableFileName(TableId id);

// Samo kanonski oblik: desetične znamenke bez vodeće nule, id u [1, 2^32-1], točno sufiks ".tbl".
// Sve ostalo ("0.tbl", "01.tbl", "x.tbl", "1.tbl.tmp", "4294967296.tbl") daje nullopt.
std::optional<TableId> tableIdFromFileName(std::string_view name);

// Id-evi svih datoteka tablica u direktoriju, uzlazno. Ostale datoteke se ignoriraju.
std::vector<TableId> listTableFiles(const std::filesystem::path& dir);

// Cijeli sadržaj datoteke; nullopt ako ne postoji. Ostale I/O greške su internal.
std::optional<std::vector<std::uint8_t>> readFile(const std::filesystem::path& path);

// fsync nad direktorijem (da stvaranje/preimenovanje datoteke preživi pad). Baca internal.
void syncDir(const std::filesystem::path& dir);

} // namespace lusql::dbdir
