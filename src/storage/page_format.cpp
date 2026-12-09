#include "storage/page_format.h"

#include "lusql/error.h"

#include <algorithm>
#include <string>
#include <vector>

namespace lusql::page {

namespace {

// Offseti zajedničkog headera.
constexpr std::size_t kOffPageId = 0;
constexpr std::size_t kOffType = 4;
constexpr std::size_t kOffSlotCount = 6;
constexpr std::size_t kOffFreePtr = 8;
constexpr std::size_t kOffFrag = 10;
constexpr std::size_t kOffChecksum = 12;

// Offseti meta stranice.
constexpr std::size_t kOffMagic = 16;
constexpr std::size_t kOffVersion = 24;
constexpr std::size_t kOffPageSize = 26;
constexpr std::size_t kOffTableId = 28;
constexpr std::size_t kOffLiveRows = 32;

constexpr char kMagic[8] = {'L', 'U', 'S', 'Q', 'L', 'T', 'B', 'L'};

std::size_t slotOff(std::size_t i) noexcept {
    return kHeaderSize + kSlotSize * i;
}

bool flagsValid(std::uint8_t f) noexcept {
    return f == kLive || f == kDeleted || f == kForwarded || f == kMoved;
}

} // namespace

std::uint16_t load16(std::span<const std::uint8_t> b, std::size_t off) noexcept {
    return static_cast<std::uint16_t>(b[off] | (b[off + 1] << 8));
}

std::uint32_t load32(std::span<const std::uint8_t> b, std::size_t off) noexcept {
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i)
        v |= static_cast<std::uint32_t>(b[off + i]) << (8 * i);
    return v;
}

std::uint64_t load64(std::span<const std::uint8_t> b, std::size_t off) noexcept {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8; ++i)
        v |= static_cast<std::uint64_t>(b[off + i]) << (8 * i);
    return v;
}

void store16(std::span<std::uint8_t> b, std::size_t off, std::uint16_t v) noexcept {
    b[off] = static_cast<std::uint8_t>(v & 0xFF);
    b[off + 1] = static_cast<std::uint8_t>(v >> 8);
}

void store32(std::span<std::uint8_t> b, std::size_t off, std::uint32_t v) noexcept {
    for (std::size_t i = 0; i < 4; ++i)
        b[off + i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}

void store64(std::span<std::uint8_t> b, std::size_t off, std::uint64_t v) noexcept {
    for (std::size_t i = 0; i < 8; ++i)
        b[off + i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
}

std::uint32_t computeChecksum(ConstPageBytes p) noexcept {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < kPageSize; ++i) {
        const bool in_field = i >= kOffChecksum && i < kOffChecksum + 4;
        h ^= in_field ? 0u : p[i];
        h *= 16777619u;
    }
    return h;
}

void stampChecksum(PageBytes p) noexcept {
    store32(p, kOffChecksum, computeChecksum(p));
}

bool verifyChecksum(ConstPageBytes p) noexcept {
    return load32(p, kOffChecksum) == computeChecksum(p);
}

// ---- Meta stranica ----

void initMeta(PageBytes p, std::uint32_t page_id, TableId table_id) noexcept {
    std::fill(p.begin(), p.end(), std::uint8_t{0});
    store32(p, kOffPageId, page_id);
    p[kOffType] = kTypeMeta;
    store16(p, kOffFreePtr, static_cast<std::uint16_t>(kPageSize));
    for (std::size_t i = 0; i < sizeof kMagic; ++i)
        p[kOffMagic + i] = static_cast<std::uint8_t>(kMagic[i]);
    store16(p, kOffVersion, kFormatVersion);
    store16(p, kOffPageSize, static_cast<std::uint16_t>(kPageSize));
    store32(p, kOffTableId, table_id);
}

bool metaValid(ConstPageBytes p, TableId table_id) noexcept {
    if (p[kOffType] != kTypeMeta || load32(p, kOffPageId) != 0)
        return false;
    for (std::size_t i = 0; i < sizeof kMagic; ++i) {
        if (p[kOffMagic + i] != static_cast<std::uint8_t>(kMagic[i]))
            return false;
    }
    return load16(p, kOffVersion) == kFormatVersion && load16(p, kOffPageSize) == kPageSize &&
           load32(p, kOffTableId) == table_id;
}

std::uint64_t metaLiveRows(ConstPageBytes p) noexcept {
    return load64(p, kOffLiveRows);
}

void setMetaLiveRows(PageBytes p, std::uint64_t n) noexcept {
    store64(p, kOffLiveRows, n);
}

// ---- SlottedPage ----

void SlottedPage::init(PageBytes p, std::uint32_t page_id) noexcept {
    std::fill(p.begin(), p.end(), std::uint8_t{0});
    store32(p, kOffPageId, page_id);
    p[kOffType] = kTypeData;
    store16(p, kOffFreePtr, static_cast<std::uint16_t>(kPageSize));
}

std::uint32_t SlottedPage::pageId() const noexcept {
    return load32(b_, kOffPageId);
}
std::uint8_t SlottedPage::pageType() const noexcept {
    return b_[kOffType];
}
std::uint16_t SlottedPage::slotCount() const noexcept {
    return load16(b_, kOffSlotCount);
}
std::uint16_t SlottedPage::freePtr() const noexcept {
    return load16(b_, kOffFreePtr);
}
std::uint16_t SlottedPage::fragBytes() const noexcept {
    return load16(b_, kOffFrag);
}

void SlottedPage::setSlotCount(std::uint16_t v) noexcept {
    store16(b_, kOffSlotCount, v);
}
void SlottedPage::setFreePtr(std::uint16_t v) noexcept {
    store16(b_, kOffFreePtr, v);
}
void SlottedPage::setFrag(std::uint16_t v) noexcept {
    store16(b_, kOffFrag, v);
}

void SlottedPage::zero(std::size_t off, std::size_t len) noexcept {
    std::fill_n(b_.begin() + static_cast<std::ptrdiff_t>(off), len, std::uint8_t{0});
}

std::size_t SlottedPage::freeSpace() const noexcept {
    const std::size_t end = slotOff(slotCount());
    const std::size_t fp = freePtr();
    return fp > end ? fp - end : 0;
}

Slot SlottedPage::slot(std::size_t i) const noexcept {
    const std::size_t o = slotOff(i);
    return Slot{load16(b_, o), load16(b_, o + 2), b_[o + 4]};
}

void SlottedPage::setSlot(std::size_t i, Slot s) noexcept {
    const std::size_t o = slotOff(i);
    store16(b_, o, s.offset);
    store16(b_, o + 2, s.length);
    b_[o + 4] = s.flags;
    b_[o + 5] = 0;
}

std::span<const std::uint8_t> SlottedPage::record(std::size_t i) const noexcept {
    const Slot s = slot(i);
    return std::span<const std::uint8_t>(b_).subspan(s.offset, s.length);
}

std::pair<std::uint32_t, std::uint16_t> SlottedPage::forwardTarget(std::size_t i) const noexcept {
    const Slot s = slot(i);
    return {load32(b_, s.offset), load16(b_, s.offset + 4)};
}

bool SlottedPage::canInsert(std::size_t len) const noexcept {
    return len <= kMaxRecord && freeSpace() >= allocSize(len) + kSlotSize;
}

std::uint16_t SlottedPage::insert(std::span<const std::uint8_t> rec, std::uint8_t flags) noexcept {
    const std::size_t alloc = allocSize(rec.size());
    const std::size_t off = freePtr() - alloc;
    std::copy(rec.begin(), rec.end(), b_.begin() + static_cast<std::ptrdiff_t>(off));
    zero(off + rec.size(), alloc - rec.size());
    const std::uint16_t idx = slotCount();
    setFreePtr(static_cast<std::uint16_t>(off));
    setSlotCount(static_cast<std::uint16_t>(idx + 1));
    setSlot(idx,
            Slot{static_cast<std::uint16_t>(off), static_cast<std::uint16_t>(rec.size()), flags});
    return idx;
}

bool SlottedPage::canUpdate(std::size_t i, std::size_t len) const noexcept {
    if (len == 0 || len > kMaxRecord)
        return false;
    const std::size_t old_alloc = allocSize(slot(i).length);
    const std::size_t new_alloc = allocSize(len);
    return new_alloc <= old_alloc || freeSpace() + fragBytes() + old_alloc >= new_alloc;
}

void SlottedPage::update(std::size_t i, std::span<const std::uint8_t> rec) noexcept {
    Slot s = slot(i);
    const std::size_t old_alloc = allocSize(s.length);
    const std::size_t new_alloc = allocSize(rec.size());
    if (new_alloc <= old_alloc) {
        std::copy(rec.begin(), rec.end(), b_.begin() + static_cast<std::ptrdiff_t>(s.offset));
        zero(s.offset + rec.size(), old_alloc - rec.size());
        setFrag(static_cast<std::uint16_t>(fragBytes() + (old_alloc - new_alloc)));
        s.length = static_cast<std::uint16_t>(rec.size());
        setSlot(i, s);
        return;
    }
    // Stari zapis postaje frag, pa se (po potrebi uz kompakciju) novi smješta od kraja.
    zero(s.offset, old_alloc);
    setFrag(static_cast<std::uint16_t>(fragBytes() + old_alloc));
    s.length = 0;
    s.offset = 0;
    setSlot(i, s);
    if (freeSpace() < new_alloc)
        compact();
    const std::size_t off = freePtr() - new_alloc;
    std::copy(rec.begin(), rec.end(), b_.begin() + static_cast<std::ptrdiff_t>(off));
    zero(off + rec.size(), new_alloc - rec.size());
    setFreePtr(static_cast<std::uint16_t>(off));
    s.offset = static_cast<std::uint16_t>(off);
    s.length = static_cast<std::uint16_t>(rec.size());
    setSlot(i, s);
}

void SlottedPage::setForward(std::size_t i, std::uint32_t page, std::uint16_t slot_idx) noexcept {
    Slot s = slot(i);
    const std::size_t old_alloc = allocSize(s.length);
    zero(s.offset, old_alloc);
    store32(b_, s.offset, page);
    store16(b_, s.offset + 4, slot_idx);
    setFrag(static_cast<std::uint16_t>(fragBytes() + (old_alloc - kMinAlloc)));
    s.length = static_cast<std::uint16_t>(kMinAlloc);
    s.flags = kForwarded;
    setSlot(i, s);
}

void SlottedPage::markDeleted(std::size_t i) noexcept {
    Slot s = slot(i);
    const std::size_t old_alloc = allocSize(s.length);
    zero(s.offset, old_alloc);
    setFrag(static_cast<std::uint16_t>(fragBytes() + old_alloc));
    setSlot(i, Slot{0, 0, kDeleted});
}

void SlottedPage::compact() noexcept {
    PageBuffer old;
    std::copy(b_.begin(), b_.end(), old.begin());
    std::size_t ptr = kPageSize;
    const std::size_t n = slotCount();
    for (std::size_t i = 0; i < n; ++i) {
        Slot s = slot(i);
        if (s.length == 0)
            continue;
        const std::size_t a = allocSize(s.length);
        ptr -= a;
        std::copy_n(old.begin() + s.offset, a, b_.begin() + static_cast<std::ptrdiff_t>(ptr));
        s.offset = static_cast<std::uint16_t>(ptr);
        setSlot(i, s);
    }
    const std::size_t end = slotOff(n);
    zero(end, ptr - end);
    setFreePtr(static_cast<std::uint16_t>(ptr));
    setFrag(0);
}

void SlottedPage::validate(TableId table, std::uint32_t page) const {
    const std::string where = "table " + std::to_string(table) + " page " + std::to_string(page);
    if (pageType() != kTypeData)
        throw errors::corrupt(where + ": bad header");
    if (pageId() != page)
        throw errors::corrupt(where + ": page_id mismatch");
    const std::size_t n = slotCount();
    const std::size_t fp = freePtr();
    if (slotOff(n) > kPageSize || fp > kPageSize || fp < slotOff(n))
        throw errors::corrupt(where + ": bad header");

    struct Range {
        std::size_t begin, end;
    };
    std::vector<Range> ranges;
    std::size_t total = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const Slot s = slot(i);
        const std::string bad = where + ": bad slot " + std::to_string(i);
        if (!flagsValid(s.flags))
            throw errors::corrupt(bad);
        if (s.flags == kDeleted) {
            if (s.length != 0)
                throw errors::corrupt(bad);
            continue;
        }
        if (s.length == 0 || (s.flags == kForwarded && s.length != kMinAlloc))
            throw errors::corrupt(bad);
        const std::size_t a = allocSize(s.length);
        if (s.offset < fp || static_cast<std::size_t>(s.offset) + a > kPageSize)
            throw errors::corrupt(bad);
        ranges.push_back({s.offset, s.offset + a});
        total += a;
    }
    std::sort(ranges.begin(), ranges.end(),
              [](const Range& x, const Range& y) { return x.begin < y.begin; });
    for (std::size_t i = 1; i < ranges.size(); ++i) {
        if (ranges[i].begin < ranges[i - 1].end)
            throw errors::corrupt(where + ": bad slot (overlapping records)");
    }
    if (total + fragBytes() != kPageSize - fp)
        throw errors::corrupt(where + ": bad header");
}

} // namespace lusql::page
