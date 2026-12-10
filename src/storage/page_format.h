// Format stranice trajne pohrane, verzija 1 (§9, korak 11a.2). Nema I/O.
//
// Sve je little-endian i kodira se bajt po bajt (nema reinterpret_casta na strukture).
//
// Zajednički header (16 B, svaka stranica):
//   0 page_id u32 | 4 page_type u8 (1 meta, 2 data) | 5 rezervirano u8=0 | 6 slot_count u16
//   8 free_space_ptr u16 (početak područja zapisa, prazna stranica 4096) | 10 frag_bytes u16
//   12 checksum u32 (FNV-1a-32 cijele stranice, polje checksum računato kao 0)
//
// Meta stranica 0: 16 magic "LUSQLTBL" (8 B) | 24 format_version u16=1 | 26 page_size u16=4096
//   28 table_id u32 | 32 live_rows u64 | ostalo nule.
//
// Data stranica: slot i je na 16 + 6*i: offset u16, length u16, flags u8, rezervirano u8=0.
//   Zapisi rastu od kraja stranice prema početku. Zapis zauzima max(length, 6) bajtova
//   (alokacija), da forward pointer (6 B) uvijek stane na mjesto starog zapisa.
//   slot_count nikad ne pada; tombstone ima length 0 i offset 0.
#pragma once

#include "catalog/schema.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace lusql::page {

inline constexpr std::size_t kPageSize = 4096;
inline constexpr std::size_t kHeaderSize = 16;
inline constexpr std::size_t kSlotSize = 6;
inline constexpr std::size_t kMinAlloc = 6;
// Najveći zapis koji stane na praznu data stranicu (jedan slot).
inline constexpr std::size_t kMaxRecord = kPageSize - kHeaderSize - kSlotSize; // 4074

inline constexpr std::uint8_t kTypeMeta = 1;
inline constexpr std::uint8_t kTypeData = 2;

// Zastavice slota. Dopuštene su samo točno ove četiri vrijednosti.
inline constexpr std::uint8_t kLive = 0;
inline constexpr std::uint8_t kDeleted = 1;
inline constexpr std::uint8_t kForwarded = 2; // home slot; payload je pointer (page u32, slot u16)
inline constexpr std::uint8_t kMoved = 4;     // cilj forwarda; nosi zapis, nije adresa reda

inline constexpr std::uint16_t kFormatVersion = 1;

using PageBytes = std::span<std::uint8_t, kPageSize>;
using ConstPageBytes = std::span<const std::uint8_t, kPageSize>;
using PageBuffer = std::array<std::uint8_t, kPageSize>;

// Little-endian pomoćnici; offset + širina mora stati u span (preduvjet).
std::uint16_t load16(std::span<const std::uint8_t> b, std::size_t off) noexcept;
std::uint32_t load32(std::span<const std::uint8_t> b, std::size_t off) noexcept;
std::uint64_t load64(std::span<const std::uint8_t> b, std::size_t off) noexcept;
void store16(std::span<std::uint8_t> b, std::size_t off, std::uint16_t v) noexcept;
void store32(std::span<std::uint8_t> b, std::size_t off, std::uint32_t v) noexcept;
void store64(std::span<std::uint8_t> b, std::size_t off, std::uint64_t v) noexcept;

// FNV-1a-32 preko cijele stranice, s poljem checksum (bajtovi 12..15) računatim kao 0.
std::uint32_t computeChecksum(ConstPageBytes p) noexcept;
// Upisuje checksum u header (poziva ga Pager::write, 11b.1).
void stampChecksum(PageBytes p) noexcept;
// Provjerava upisani checksum (poziva ga Pager::read). Stranica od samih nula ne prolazi.
bool verifyChecksum(ConstPageBytes p) noexcept;

// Alokacija zapisa duljine len: 0 za tombstone, inače max(len, 6).
constexpr std::size_t allocSize(std::size_t len) noexcept {
    return len == 0 ? 0 : (len < kMinAlloc ? kMinAlloc : len);
}

// ---- Meta stranica ----
void initMeta(PageBytes p, std::uint32_t page_id, TableId table_id) noexcept;
// Magic, verzija, veličina stranice, page_type, page_id == 0 i table_id.
bool metaValid(ConstPageBytes p, TableId table_id) noexcept;
std::uint64_t metaLiveRows(ConstPageBytes p) noexcept;
void setMetaLiveRows(PageBytes p, std::uint64_t n) noexcept;

struct Slot {
    std::uint16_t offset = 0;
    std::uint16_t length = 0;
    std::uint8_t flags = kLive;
};

// Pogled nad bajtovima jedne data stranice. Mutatori su noexcept i imaju preduvjet
// (canInsert / canUpdate / valjan slot); provjere radi pozivatelj (TableHeap) prije apply faze.
class SlottedPage {
  public:
    explicit SlottedPage(PageBytes bytes) noexcept : b_(bytes) {}

    // Nulira stranicu i upisuje header prazne data stranice.
    static void init(PageBytes p, std::uint32_t page_id) noexcept;

    std::uint32_t pageId() const noexcept;
    std::uint8_t pageType() const noexcept;
    std::uint16_t slotCount() const noexcept;
    std::uint16_t freePtr() const noexcept;
    std::uint16_t fragBytes() const noexcept;

    // Neprekinuti slobodni prostor između niza slotova i područja zapisa.
    std::size_t freeSpace() const noexcept;

    // Preduvjet: i < slotCount().
    Slot slot(std::size_t i) const noexcept;
    // Bajtovi zapisa (offset, length). Preduvjet: slot valjan i length > 0.
    std::span<const std::uint8_t> record(std::size_t i) const noexcept;
    // Cilj forwarda. Preduvjet: slot je kForwarded.
    std::pair<std::uint32_t, std::uint16_t> forwardTarget(std::size_t i) const noexcept;

    bool canInsert(std::size_t len) const noexcept;
    // Dodaje novi slot na kraj niza i vraća njegov indeks. Preduvjet: canInsert(rec.size()).
    std::uint16_t insert(std::span<const std::uint8_t> rec, std::uint8_t flags) noexcept;

    // Može li se zapis slota zamijeniti zapisom duljine len na istoj stranici
    // (na mjestu, ili uz kompakciju). Zastavica slota se čuva.
    bool canUpdate(std::size_t i, std::size_t len) const noexcept;
    // Preduvjet: canUpdate(i, rec.size()). Indeks slota se ne mijenja.
    void update(std::size_t i, std::span<const std::uint8_t> rec) noexcept;

    // Slot postaje kForwarded s pointerom (page, slot). Preduvjet: slot je Live ili Moved.
    void setForward(std::size_t i, std::uint32_t page, std::uint16_t slot) noexcept;
    // Tombstone: length 0, prostor ide u frag_bytes. slot_count se ne smanjuje.
    void markDeleted(std::size_t i) noexcept;

    // Pakira zapise uz kraj stranice. Ne mijenja indekse slotova.
    void compact() noexcept;

    // Provjera granica i preklapanja slotova, zastavica i zbroja prostora; baca
    // corrupt("table N page P: bad slot S") odnosno "...: bad header".
    void validate(TableId table, std::uint32_t page) const;

  private:
    void setSlot(std::size_t i, Slot s) noexcept;
    void setSlotCount(std::uint16_t v) noexcept;
    void setFreePtr(std::uint16_t v) noexcept;
    void setFrag(std::uint16_t v) noexcept;
    void zero(std::size_t off, std::size_t len) noexcept;

    PageBytes b_;
};

} // namespace lusql::page
