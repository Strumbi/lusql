// Retci jedne tablice preko stranica (§9, koraci 11a.4 i 11a.5).
//
// Raspored: stranica 0 je meta (live_rows), stranice 1.. su data stranice.
// Prazna tablica (pageCount() == 0) nema ni meta stranicu; prvi insert je
// stvara.
//
// RID = (page_id >= 1, slot) i dodjeljuje se samo home slotovima. Insert ide
// samo na zadnju stranicu (ili novu), pa je redoslijed RID-ova jednak
// redoslijedu umetanja, kao u InMemoryStorage. Update koji ne stane seli zapis
// na zadnju/novu stranicu (slot kMoved), a home slot postaje kForwarded.
// Najviše jedan skok: ponovni rast proslijeđenog reda ide prvo na ciljni slot,
// a ako ne stane, novi cilj zamjenjuje stari (stari postaje kDeleted).
//
// TableHeap radi s bajtovima zapisa (ne zna tipove, datoteke, journal ni
// indekse). Izmjene su dvofazne: prepare* radi sve što smije baciti (pinovi,
// provjere, PageSource::write) i ne mijenja bajtove stranica;
// Prepared*::apply() je noexcept i samo piše po već pinanim stranicama.
// Prepared* objekt drži pinove do uništenja.
#pragma once

#include "catalog/schema.h"
#include "common/rid.h"
#include "storage/page_handle.h"
#include "storage/page_source.h"

#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace lusql {

// Baca errors::unsupported("row too large: N bytes, page limit is 4074 bytes")
// ako je size > page::kMaxRecord. Ograničenje vrijedi samo za trajnu pohranu
// (11a.5).
void checkRecordSize(std::size_t size);

class TableHeap {
  public:
    TableHeap(PageSource& source, TableId id) : src_(&source), id_(id) {}

    struct PreparedInsert {
        RID rid;
        PageHandle page;
        PageHandle meta;
        std::vector<std::uint8_t> rec;
        void apply() noexcept;
    };

    struct PreparedUpdate {
        enum class Kind : std::uint8_t {
            InPlace,      // page: stranica sa slotom `slot` (home ili cilj forwarda)
            MoveFromHome, // page = home, dest = nova stranica
            Relocate,     // page = home, dest = nova stranica, old_target = stari cilj
        };
        Kind kind = Kind::InPlace;
        RID rid;
        std::uint16_t slot = 0;
        PageHandle page;
        PageHandle dest;
        PageHandle old_target;
        std::uint16_t old_target_slot = 0;
        std::vector<std::uint8_t> rec;
        void apply() noexcept;
    };

    struct PreparedRemove {
        RID rid;
        PageHandle page;
        PageHandle target; // valjan samo ako je red bio proslijeđen
        PageHandle meta;
        std::uint16_t target_slot = 0;
        void apply() noexcept;
    };

    // Baca unsupported (prevelik zapis) prije bilo kakvog dodira stranice.
    PreparedInsert prepareInsert(std::span<const std::uint8_t> rec);
    // Dodatno baca internal "storage: rid (p,s) out of range/is deleted in table
    // N".
    PreparedUpdate prepareUpdate(RID rid, std::span<const std::uint8_t> rec);
    PreparedRemove prepareRemove(RID rid);

    // Kopija zapisa (slijedi najviše jedan forward). Baca internal za RID izvan
    // raspona ili tombstone (i za MOVED slot), corrupt za loše bajtove.
    std::vector<std::uint8_t> get(RID rid);

    // live_rows iz meta stranice; 0 za praznu tablicu.
    std::uint64_t liveRows();

    // Lijeni prolaz po živim redovima uzlazno po RID-u. Drži najviše jednu pinanu
    // stranicu (plus kratkotrajno ciljnu stranicu forwarda). Tablica se ne smije
    // mijenjati dok traje.
    class Cursor {
      public:
        Cursor(PageSource& source, TableId id) : src_(&source), id_(id) {}
        std::optional<std::pair<RID, std::vector<std::uint8_t>>> next();
        // Oslobađa pin; nakon toga next() vraća nullopt.
        void close() noexcept;

      private:
        PageSource* src_;
        TableId id_;
        std::uint32_t page_ = 1;
        std::uint16_t slot_ = 0;
        bool closed_ = false;
        PageHandle cur_;
    };

    Cursor scan() { return Cursor(*src_, id_); }

  private:
    PageSource* src_;
    TableId id_;
};

} // namespace lusql
