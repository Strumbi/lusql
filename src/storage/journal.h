// Rollback journal po naredbi (§9, korak 11c.2). Datoteka `journal` u direktoriju baze.
//
// Format (little-endian, bajt po bajt):
//   Header (16 B): "LUSQLJNL" (8) | version u16 = 1 | page_size u16 = 4096 | rezervirano u32 = 0
//   Zapis: type u8 | 3 B nule | table_id u32 | value u32 | payload_len u32 | payload
//          | checksum u64 = fnv1a64(16 B zaglavlja zapisa + payload)
//     type 1 FILE_SIZE: value = broj stranica datoteke na POČETKU naredbe (0 = nije postojala),
//                       payload_len = 0
//     type 2 PAGE:      value = page_id, payload_len = 4096, payload = ORIGINALNA stranica
//
// fsync je lijen: syncIfDirty() se zove neposredno prije prvog pwritea u bilo koju .tbl datoteku.
// Jamstvo je isto kao "append + fsync po zapisu" (nijedna .tbl se ne dira prije nego što su svi
// dotadašnji zapisi na disku), ali veliki INSERT radi jedan fsync umjesto jednog po stranici.
#pragma once

#include "catalog/schema.h"
#include "storage/page_format.h"

#include <cstdint>
#include <filesystem>

namespace lusql {

class Pager;

class Journal {
  public:
    // dir mora postojati. Ne dira disk dok se ne upiše prvi zapis.
    explicit Journal(std::filesystem::path dir);
    ~Journal(); // zatvara deskriptor; NE briše datoteku (trajnost ne ovisi o destruktorima)
    Journal(const Journal&) = delete;
    Journal& operator=(const Journal&) = delete;

    // Dopisuje FILE_SIZE zapis (stvara journal s headerom ako ne postoji). `pages` je veličina
    // datoteke tablice na početku naredbe, 0 ako ne postoji.
    void recordFileSize(TableId table, std::uint32_t pages);

    // Dopisuje PAGE zapis s originalnom stranicom.
    void recordPage(TableId table, std::uint32_t page_id, page::ConstPageBytes original);

    // Ako ima zapisa koji još nisu na disku: fsync journala (i fsync direktorija ako je journal
    // upravo stvoren). Idempotentno; bez zapisa je no-op.
    void syncIfDirty();

    // Journal ima otvorenu datoteku (barem jedan zapis u ovoj naredbi).
    bool active() const noexcept { return fd_ >= 0; }

    // Commit: zatvara i briše journal te sinkronizira direktorij. Bez aktivnog journala je no-op.
    void discard();

    // Zatvara deskriptor, a datoteku ostavlja na disku (rollback: replay je čita po putanji, a
    // nakon neuspjelog rollbacka sljedeće otvaranje baze oporavlja iz nje). Ne baca.
    void abandon() noexcept;

    // Oporavak pri pokretanju (nakon catalog, prije prvog čitanja stranica). Nema journala = no-op.
    // Vraća originalne stranice, vraća veličine datoteka, fsync, briše journal. Idempotentan.
    static void replay(const std::filesystem::path& dir, Pager& pager);

  private:
    void append(std::uint8_t type, TableId table, std::uint32_t value, const std::uint8_t* payload,
                std::uint32_t len);
    void openNew();

    std::filesystem::path dir_;
    int fd_ = -1;
    std::uint64_t offset_ = 0;
    bool dirty_ = false;     // postoje zapisi bez fsync-a
    bool dir_dirty_ = false; // journal je stvoren, direktorij treba fsync
};

} // namespace lusql
