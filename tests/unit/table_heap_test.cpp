// Testovi TableHeap-a nad VectorPageSource (koraci 11a.4 i 11a.5): RID
// stabilnost, forward, redoslijed scana, granica veličine reda, property test
// naspram modela.
#include "storage/table_heap.h"

#include "lusql/error.h"
#include "page_source_fake.h"
#include "storage/page_format.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace lusql {
namespace {

using testing::VectorPageSource;
using Bytes = std::vector<std::uint8_t>;

constexpr TableId kT = 7;

Bytes rec(std::size_t len, std::uint8_t fill) {
    return Bytes(len, fill);
}

// Zapis s prepoznatljivim sadržajem: prvi bajt = tag, ostalo = tag + indeks.
Bytes tagged(std::size_t len, std::uint8_t tag) {
    Bytes b(len);
    for (std::size_t i = 0; i < len; ++i)
        b[i] = static_cast<std::uint8_t>(tag + i);
    return b;
}

struct Heap {
    VectorPageSource src;
    TableHeap heap{src, kT};

    RID insert(const Bytes& r) {
        auto p = heap.prepareInsert(r);
        const RID rid = p.rid;
        p.apply();
        return rid;
    }
    void update(RID rid, const Bytes& r) {
        auto p = heap.prepareUpdate(rid, r);
        p.apply();
    }
    void remove(RID rid) {
        auto p = heap.prepareRemove(rid);
        p.apply();
    }
    page::Slot slot(std::uint32_t pg, std::size_t s) {
        return page::SlottedPage(page::PageBytes(src.raw(pg))).slot(s);
    }
    std::size_t slotCount(std::uint32_t pg) {
        return page::SlottedPage(page::PageBytes(src.raw(pg))).slotCount();
    }
    void validateAll() {
        ASSERT_TRUE(page::metaValid(src.raw(0), kT));
        for (std::uint32_t p = 1; p < src.pageCount(); ++p)
            ASSERT_NO_THROW(page::SlottedPage(page::PageBytes(src.raw(p))).validate(kT, p))
                << "stranica " << p;
    }
    std::vector<std::pair<RID, Bytes>> scanAll() {
        std::vector<std::pair<RID, Bytes>> out;
        auto c = heap.scan();
        while (auto r = c.next())
            out.push_back(std::move(*r));
        return out;
    }
    // Četiri zapisa od 1000 B pune stranicu 1 (slobodno ostaje 56 B).
    void fillPageOne() {
        for (std::uint8_t i = 0; i < 4; ++i)
            ASSERT_EQ(insert(tagged(1000, static_cast<std::uint8_t>(i * 10))), (RID{1, i}));
    }
};

void expectError(const std::function<void()>& fn, ErrorKind kind, const std::string& needle) {
    try {
        fn();
        FAIL() << "očekivana iznimka s '" << needle << "'";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), kind) << e.what();
        EXPECT_NE(std::string(e.what()).find(needle), std::string::npos) << e.what();
    }
}

// ---- osnove ----

TEST(TableHeap, EmptyTableHasNoPagesAndNoRows) {
    Heap h;
    EXPECT_EQ(h.heap.liveRows(), 0u);
    EXPECT_EQ(h.src.pageCount(), 0u);
    auto c = h.heap.scan();
    EXPECT_EQ(c.next(), std::nullopt);
    EXPECT_EQ(h.src.pageCount(), 0u); // čitanje ne stvara stranice
}

TEST(TableHeap, FirstInsertCreatesMetaAndDataPageAndRidsStartAtPageOne) {
    Heap h;
    const RID r0 = h.insert(rec(10, 1));
    EXPECT_EQ(r0, (RID{1, 0}));
    EXPECT_EQ(h.src.pageCount(), 2u);
    EXPECT_TRUE(page::metaValid(h.src.raw(0), kT));
    EXPECT_EQ(h.heap.liveRows(), 1u);
    EXPECT_EQ(h.insert(rec(10, 2)), (RID{1, 1}));
    EXPECT_EQ(h.heap.liveRows(), 2u);
    EXPECT_EQ(page::metaLiveRows(h.src.raw(0)), 2u);
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeap, PreparedInsertKnowsRidBeforeApply) {
    Heap h;
    h.insert(rec(10, 1));
    auto p = h.heap.prepareInsert(rec(10, 2));
    EXPECT_EQ(p.rid, (RID{1, 1}));
    EXPECT_EQ(h.heap.liveRows(), 1u); // još ništa nije primijenjeno
    p.apply();
    EXPECT_EQ(p.rid, (RID{1, 1}));
    EXPECT_EQ(h.heap.get(RID{1, 1}), rec(10, 2));
}

TEST(TableHeap, PrepareWithoutApplyChangesNoExistingBytes) {
    Heap h;
    h.fillPageOne();
    const auto before = h.src.snapshot();
    {
        auto pi = h.heap.prepareInsert(rec(1000, 9)); // ide na novu stranicu
        auto pu = h.heap.prepareUpdate(RID{1, 0}, rec(3000, 9));
        auto pr = h.heap.prepareRemove(RID{1, 1});
    }
    const auto after = h.src.snapshot();
    ASSERT_GE(after.size(), before.size());
    for (std::size_t i = 0; i < before.size(); ++i)
        EXPECT_EQ(after[i], before[i]) << "stranica " << i;
    EXPECT_EQ(h.heap.liveRows(), 4u);
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeap, PrepareAnnouncesPagesToBeWrittenBeforeApply) {
    Heap h;
    h.fillPageOne();
    h.src.clearAnnounced();
    {
        auto p = h.heap.prepareRemove(RID{1, 2});
        const auto& a = h.src.announced();
        EXPECT_NE(std::find(a.begin(), a.end(), 0u), a.end());
        EXPECT_NE(std::find(a.begin(), a.end(), 1u), a.end());
    }
    h.src.clearAnnounced();
    {
        auto p = h.heap.prepareInsert(rec(5, 1));
        const auto& a = h.src.announced();
        EXPECT_NE(std::find(a.begin(), a.end(), 0u), a.end()); // meta (live_rows)
    }
}

TEST(TableHeap, InsertMovesToNewPageWhenLastIsFull) {
    Heap h;
    h.fillPageOne();
    EXPECT_EQ(h.insert(rec(1000, 5)), (RID{2, 0}));
    EXPECT_EQ(h.src.pageCount(), 3u);
    EXPECT_EQ(h.heap.get(RID{1, 3}), tagged(1000, 30));
    EXPECT_EQ(h.heap.get(RID{2, 0}), rec(1000, 5));
    h.validateAll();
}

TEST(TableHeap, GetReturnsExactContentIncludingTinyRecords) {
    Heap h;
    const RID a = h.insert(Bytes{0xAB});
    const RID b = h.insert(tagged(300, 7));
    EXPECT_EQ(h.heap.get(a), Bytes{0xAB});
    EXPECT_EQ(h.heap.get(b), tagged(300, 7));
}

// ---- update: tri puta, isti RID ----

TEST(TableHeap, UpdateInPlaceKeepsRid) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 1}, tagged(400, 99)); // manji
    EXPECT_EQ(h.heap.get(RID{1, 1}), tagged(400, 99));
    h.update(RID{1, 1}, tagged(400, 11)); // jednak
    EXPECT_EQ(h.heap.get(RID{1, 1}), tagged(400, 11));
    EXPECT_EQ(h.slot(1, 1).flags, page::kLive);
    EXPECT_EQ(h.src.pageCount(), 2u);
    EXPECT_EQ(h.heap.liveRows(), 4u);
    h.validateAll();
}

TEST(TableHeap, UpdateNeedingCompactionStaysOnPageWithSameRid) {
    Heap h;
    h.fillPageOne();
    h.remove(RID{1, 1}); // 1000 B ide u frag
    h.update(RID{1, 0}, tagged(1500, 42));
    EXPECT_EQ(h.heap.get(RID{1, 0}), tagged(1500, 42));
    EXPECT_EQ(h.slot(1, 0).flags, page::kLive);
    EXPECT_EQ(h.src.pageCount(), 2u); // nema nove stranice
    EXPECT_EQ(h.heap.get(RID{1, 2}), tagged(1000, 20));
    EXPECT_EQ(h.heap.get(RID{1, 3}), tagged(1000, 30));
    EXPECT_EQ(h.heap.liveRows(), 3u);
    h.validateAll();
}

TEST(TableHeap, UpdateThatDoesNotFitForwardsAndKeepsRid) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77));
    EXPECT_EQ(h.heap.get(RID{1, 0}), tagged(3000, 77)); // isti RID
    const page::Slot home = h.slot(1, 0);
    EXPECT_EQ(home.flags, page::kForwarded);
    EXPECT_EQ(home.length, 6);
    ASSERT_EQ(h.src.pageCount(), 3u);
    const page::Slot target = h.slot(2, 0);
    EXPECT_EQ(target.flags, page::kMoved);
    EXPECT_EQ(target.length, 3000);
    const auto fwd = page::SlottedPage(page::PageBytes(h.src.raw(1))).forwardTarget(0);
    EXPECT_EQ(fwd.first, 2u);
    EXPECT_EQ(fwd.second, 0);
    EXPECT_EQ(h.heap.liveRows(), 4u); // red je i dalje jedan
    EXPECT_EQ(h.src.totalPins(), 0);
    h.validateAll();
}

TEST(TableHeap, SecondGrowthOfForwardedRowNeverChainsAndOldTargetIsDeleted) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77)); // cilj: (2,0)
    const RID other = h.insert(rec(1000, 55));
    EXPECT_EQ(other, (RID{2, 1}));         // ide na zadnju stranicu, uz MOVED zapis
    h.update(RID{1, 0}, tagged(3500, 88)); // ne stane na stranicu 2 -> novi cilj (3,0)

    EXPECT_EQ(h.heap.get(RID{1, 0}), tagged(3500, 88));
    EXPECT_EQ(h.slot(1, 0).flags, page::kForwarded);
    const auto fwd = page::SlottedPage(page::PageBytes(h.src.raw(1))).forwardTarget(0);
    EXPECT_EQ(fwd.first, 3u);
    EXPECT_EQ(fwd.second, 0);
    EXPECT_EQ(h.slot(3, 0).flags,
              page::kMoved);                       // cilj je MOVED, a ne FORWARDED: nema lanca
    EXPECT_EQ(h.slot(2, 0).flags, page::kDeleted); // stari cilj je tombstone
    EXPECT_EQ(h.slot(2, 0).length, 0);
    EXPECT_EQ(h.heap.get(other), rec(1000, 55)); // susjed netaknut
    EXPECT_EQ(h.heap.liveRows(), 5u);

    // Točno jedan FORWARDED i jedan MOVED slot u cijeloj tablici.
    int forwarded = 0, moved = 0;
    for (std::uint32_t p = 1; p < h.src.pageCount(); ++p)
        for (std::size_t s = 0; s < h.slotCount(p); ++s) {
            forwarded += h.slot(p, s).flags == page::kForwarded;
            moved += h.slot(p, s).flags == page::kMoved;
        }
    EXPECT_EQ(forwarded, 1);
    EXPECT_EQ(moved, 1);

    // Treći rast stane na mjestu na cilju (3,0): pointer se ne mijenja.
    h.update(RID{1, 0}, tagged(4000, 66));
    EXPECT_EQ(h.heap.get(RID{1, 0}), tagged(4000, 66));
    EXPECT_EQ(page::SlottedPage(page::PageBytes(h.src.raw(1))).forwardTarget(0).first, 3u);
    // Smanjenje također na mjestu.
    h.update(RID{1, 0}, rec(10, 3));
    EXPECT_EQ(h.heap.get(RID{1, 0}), rec(10, 3));
    EXPECT_EQ(h.slot(1, 0).flags, page::kForwarded);
    h.validateAll();
}

TEST(TableHeap, RemoveForwardedRowDeletesBothSlotsAndDecrementsLiveRowsOnce) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77));
    ASSERT_EQ(h.heap.liveRows(), 4u);
    h.remove(RID{1, 0});
    EXPECT_EQ(h.slot(1, 0).flags, page::kDeleted);
    EXPECT_EQ(h.slot(1, 0).length, 0);
    EXPECT_EQ(h.slot(2, 0).flags, page::kDeleted);
    EXPECT_EQ(h.slot(2, 0).length, 0);
    EXPECT_EQ(h.heap.liveRows(), 3u);
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Internal,
                "storage: rid (1,0) is deleted in table 7");
    for (const auto& [rid, bytes] : h.scanAll())
        EXPECT_NE(rid, (RID{1, 0}));
    EXPECT_EQ(h.scanAll().size(), 3u);
    h.validateAll();
}

TEST(TableHeap, RemoveDeletedRowAgainThrowsAndChangesNothing) {
    Heap h;
    h.fillPageOne();
    h.remove(RID{1, 2});
    const auto before = h.src.snapshot();
    expectError([&] { h.heap.prepareRemove(RID{1, 2}); }, ErrorKind::Internal,
                "storage: rid (1,2) is deleted in table 7");
    expectError([&] { h.heap.prepareUpdate(RID{1, 2}, rec(5, 1)); }, ErrorKind::Internal,
                "storage: rid (1,2) is deleted in table 7");
    EXPECT_EQ(h.src.snapshot(), before);
    EXPECT_EQ(h.heap.liveRows(), 3u);
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeap, RidsAreStableAfterDeletingFromTheMiddle) {
    Heap h;
    std::vector<RID> rids;
    for (std::uint8_t i = 0; i < 10; ++i)
        rids.push_back(h.insert(tagged(50, i)));
    h.remove(rids[4]);
    h.remove(rids[5]);
    for (std::size_t i = 0; i < 10; ++i) {
        if (i == 4 || i == 5) {
            EXPECT_THROW(h.heap.get(rids[i]), LusqlError);
            continue;
        }
        EXPECT_EQ(h.heap.get(rids[i]), tagged(50, static_cast<std::uint8_t>(i)));
    }
    // Novi red ne reciklira RID obrisanog.
    const RID n = h.insert(tagged(50, 99));
    EXPECT_EQ(n, (RID{1, 10}));
    const auto all = h.scanAll();
    ASSERT_EQ(all.size(), 9u);
    for (const auto& [rid, bytes] : all) {
        EXPECT_NE(rid, rids[4]);
        EXPECT_NE(rid, rids[5]);
    }
}

// ---- greške RID-a ----

TEST(TableHeap, GetOnMovedSlotIsDeleted) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77));
    ASSERT_EQ(h.slot(2, 0).flags, page::kMoved);
    expectError([&] { h.heap.get(RID{2, 0}); }, ErrorKind::Internal,
                "storage: rid (2,0) is deleted in table 7");
    expectError([&] { h.heap.prepareRemove(RID{2, 0}); }, ErrorKind::Internal,
                "storage: rid (2,0) is deleted in table 7");
    expectError([&] { h.heap.prepareUpdate(RID{2, 0}, rec(5, 1)); }, ErrorKind::Internal,
                "storage: rid (2,0) is deleted in table 7");
}

TEST(TableHeap, OutOfRangeRids) {
    Heap h;
    h.fillPageOne();
    // stranica 0 (meta), stranica >= pageCount, slot >= slot_count
    expectError([&] { h.heap.get(RID{0, 0}); }, ErrorKind::Internal,
                "storage: rid (0,0) out of range in table 7");
    expectError([&] { h.heap.get(RID{2, 0}); }, ErrorKind::Internal,
                "storage: rid (2,0) out of range in table 7");
    expectError([&] { h.heap.get(RID{1000, 3}); }, ErrorKind::Internal,
                "storage: rid (1000,3) out of range in table 7");
    expectError([&] { h.heap.get(RID{1, 4}); }, ErrorKind::Internal,
                "storage: rid (1,4) out of range in table 7");
    expectError([&] { h.heap.prepareUpdate(RID{1, 4}, rec(1, 1)); }, ErrorKind::Internal,
                "storage: rid (1,4) out of range in table 7");
    expectError([&] { h.heap.prepareRemove(RID{0, 0}); }, ErrorKind::Internal,
                "storage: rid (0,0) out of range in table 7");
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeap, GetOnEmptyTableIsOutOfRange) {
    Heap h;
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Internal,
                "storage: rid (1,0) out of range in table 7");
    EXPECT_EQ(h.src.pageCount(), 0u);
}

TEST(TableHeap, BrokenForwardPointerIsCorruptAndLeaksNoPin) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77));
    const auto off = h.slot(1, 0).offset;
    page::store32(h.src.raw(1), off, 99); // pointer na nepostojeću stranicu
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Corrupt, "bad record");
    page::store32(h.src.raw(1), off, 0); // pointer na meta stranicu
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Corrupt, "bad record");
    page::store32(h.src.raw(1), off, 1); // pointer na stranicu bez MOVED slota
    page::store16(h.src.raw(1), off + 4, 1);
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Corrupt, "bad record");
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeap, WrongPageTypeIsCorrupt) {
    Heap h;
    h.fillPageOne();
    h.src.raw(1)[4] = page::kTypeMeta;
    expectError([&] { h.heap.get(RID{1, 0}); }, ErrorKind::Corrupt, "table 7 page 1");
    EXPECT_EQ(h.src.totalPins(), 0);
}

// ---- redoslijed scana ----

TEST(TableHeap, ScanOrderEqualsInsertionOrderAscendingByRid) {
    Heap h;
    std::vector<RID> rids;
    std::vector<Bytes> content;
    for (int i = 0; i < 200; ++i) {
        const std::size_t len = 20 + static_cast<std::size_t>((i * 37) % 700);
        content.push_back(tagged(len, static_cast<std::uint8_t>(i)));
        rids.push_back(h.insert(content.back()));
        if (i > 0) {
            EXPECT_LT(rids[static_cast<std::size_t>(i) - 1], rids.back());
        }
    }
    const auto all = h.scanAll();
    ASSERT_EQ(all.size(), 200u);
    for (std::size_t i = 0; i < all.size(); ++i) {
        EXPECT_EQ(all[i].first, rids[i]) << i;
        EXPECT_EQ(all[i].second, content[i]) << i;
    }
}

TEST(TableHeap, ScanOrderSurvivesForwardsAndRemovals) {
    Heap h;
    std::vector<RID> rids;
    std::vector<Bytes> content;
    for (int i = 0; i < 60; ++i) {
        content.push_back(tagged(100 + static_cast<std::size_t>(i), static_cast<std::uint8_t>(i)));
        rids.push_back(h.insert(content.back()));
    }
    // Rast nekoliko redaka (neki završe forwardani), brisanje drugih.
    for (std::size_t i : {0u, 7u, 13u, 14u, 30u, 59u}) {
        content[i] = tagged(2500, static_cast<std::uint8_t>(i + 100));
        h.update(rids[i], content[i]);
    }
    std::vector<bool> gone(60, false);
    for (std::size_t i : {3u, 14u, 20u, 21u, 40u}) {
        h.remove(rids[i]);
        gone[i] = true;
    }
    const auto all = h.scanAll();
    std::size_t k = 0;
    for (std::size_t i = 0; i < 60; ++i) {
        if (gone[i])
            continue;
        ASSERT_LT(k, all.size());
        EXPECT_EQ(all[k].first, rids[i]) << i;
        EXPECT_EQ(all[k].second, content[i]) << i;
        ++k;
    }
    EXPECT_EQ(k, all.size()); // bez duplikata i viška (MOVED se ne vraća)
    for (std::size_t i = 1; i < all.size(); ++i)
        EXPECT_LT(all[i - 1].first, all[i].first);
    EXPECT_EQ(h.heap.liveRows(), 55u);
    h.validateAll();
}

// ---- Cursor i pinovi ----

TEST(TableHeapCursor, HoldsAtMostOnePinBetweenNextCalls) {
    Heap h;
    std::vector<RID> rids;
    for (int i = 0; i < 120; ++i)
        rids.push_back(h.insert(tagged(200, static_cast<std::uint8_t>(i))));
    for (std::size_t i : {0u, 40u, 80u, 119u})
        h.update(rids[i], tagged(3000, static_cast<std::uint8_t>(i))); // forwardani
    ASSERT_GE(h.src.pageCount(), 5u);
    ASSERT_EQ(h.src.totalPins(), 0);
    h.src.resetMaxPins();

    auto c = h.heap.scan();
    std::size_t n = 0;
    while (auto r = c.next()) {
        ++n;
        EXPECT_LE(h.src.totalPins(), 1) << "nakon next() " << n;
    }
    EXPECT_EQ(n, 120u);
    EXPECT_LE(h.src.maxPins(), 2);   // jedna stranica + kratkotrajno cilj forwarda
    EXPECT_EQ(h.src.totalPins(), 0); // iscrpljen cursor ne drži pin
}

TEST(TableHeapCursor, DestroyedCursorReleasesPin) {
    Heap h;
    for (int i = 0; i < 10; ++i)
        h.insert(rec(20, 1));
    {
        auto c = h.heap.scan();
        ASSERT_TRUE(c.next().has_value());
        EXPECT_EQ(h.src.totalPins(), 1);
    }
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeapCursor, CloseReleasesPinAndStopsIteration) {
    Heap h;
    for (int i = 0; i < 10; ++i)
        h.insert(rec(20, 1));
    auto c = h.heap.scan();
    ASSERT_TRUE(c.next().has_value());
    EXPECT_EQ(h.src.totalPins(), 1);
    c.close();
    EXPECT_EQ(h.src.totalPins(), 0);
    EXPECT_EQ(c.next(), std::nullopt);
    c.close(); // idempotentno
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(TableHeapCursor, ThrowingNextLeaksNoPin) {
    Heap h;
    for (int i = 0; i < 10; ++i)
        h.insert(rec(20, 1));
    h.src.raw(1)[4] = page::kTypeMeta; // pokvarena stranica
    {
        auto c = h.heap.scan();
        EXPECT_THROW(c.next(), LusqlError);
    }
    EXPECT_EQ(h.src.totalPins(), 0);
}

// ---- 11a.5: granica veličine ----

constexpr const char* kTooLarge =
    "unsupported: row too large: 4075 bytes, page limit is 4074 bytes";

void expectTooLarge(const std::function<void()>& fn) {
    try {
        fn();
        FAIL() << "očekivana iznimka unsupported";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Unsupported);
        EXPECT_STREQ(e.what(), kTooLarge);
    }
}

TEST(RecordSize, CheckRecordSizeBoundary) {
    EXPECT_NO_THROW(checkRecordSize(0));
    EXPECT_NO_THROW(checkRecordSize(4074));
    EXPECT_THROW(checkRecordSize(4075), LusqlError);
}

TEST(RecordSize, Exactly4074BytesIsAcceptedOnEmptyTable) {
    Heap h;
    RID rid{};
    ASSERT_NO_THROW(rid = h.insert(tagged(4074, 3)));
    EXPECT_EQ(rid, (RID{1, 0}));
    EXPECT_EQ(h.heap.get(rid), tagged(4074, 3));
    h.validateAll();
}

TEST(RecordSize, InsertOf4075IsUnsupportedWithExactText) {
    Heap h;
    expectTooLarge([&] { h.heap.prepareInsert(tagged(4075, 1)); });
}

TEST(RecordSize, UpdateOf4075IsUnsupportedWithExactText) {
    Heap h;
    h.fillPageOne();
    expectTooLarge([&] { h.heap.prepareUpdate(RID{1, 1}, tagged(4075, 1)); });
}

TEST(RecordSize, FailedInsertOnEmptyTableTouchesNothing) {
    Heap h;
    expectTooLarge([&] { h.heap.prepareInsert(tagged(4075, 1)); });
    EXPECT_EQ(h.src.pageCount(), 0u);
    EXPECT_TRUE(h.src.announced().empty());
    EXPECT_EQ(h.src.dirtyMarks(), 0);
    EXPECT_EQ(h.src.totalPins(), 0);
    EXPECT_EQ(h.src.maxPins(), 0);
}

TEST(RecordSize, FailedInsertLeavesPagesByteIdentical) {
    Heap h;
    for (int i = 0; i < 12; ++i)
        h.insert(tagged(1000, static_cast<std::uint8_t>(i)));
    ASSERT_GE(h.src.pageCount(), 3u);
    const auto before = h.src.snapshot();
    h.src.clearAnnounced();
    const int dirty = h.src.dirtyMarks();

    expectTooLarge([&] { h.heap.prepareInsert(tagged(4075, 1)); });

    const auto after = h.src.snapshot();
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t p = 0; p < before.size(); ++p)
        EXPECT_EQ(after[p], before[p]) << "stranica " << p;
    EXPECT_TRUE(h.src.announced().empty());
    EXPECT_EQ(h.src.dirtyMarks(), dirty);
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(RecordSize, FailedInsertOnFullLastPageDoesNotAppendPage) {
    Heap h;
    h.fillPageOne();
    ASSERT_EQ(h.src.pageCount(), 2u);
    expectTooLarge([&] { h.heap.prepareInsert(tagged(4075, 1)); });
    EXPECT_EQ(h.src.pageCount(), 2u);
    EXPECT_EQ(h.src.totalPins(), 0);
}

TEST(RecordSize, FailedUpdateLeavesPagesByteIdentical) {
    Heap h;
    h.fillPageOne();
    h.update(RID{1, 0}, tagged(3000, 77)); // (1,0) je sada proslijeđen
    ASSERT_EQ(h.slot(1, 0).flags, page::kForwarded);

    for (RID rid : {RID{1, 1} /* običan red */, RID{1, 0} /* proslijeđen */}) {
        const auto before = h.src.snapshot();
        h.src.clearAnnounced();
        const int dirty = h.src.dirtyMarks();

        expectTooLarge([&] { h.heap.prepareUpdate(rid, tagged(4075, 1)); });

        const auto after = h.src.snapshot();
        ASSERT_EQ(after.size(), before.size());
        for (std::size_t p = 0; p < before.size(); ++p)
            EXPECT_EQ(after[p], before[p]) << "stranica " << p;
        EXPECT_TRUE(h.src.announced().empty());
        EXPECT_EQ(h.src.dirtyMarks(), dirty);
        EXPECT_EQ(h.src.totalPins(), 0);
    }
    EXPECT_EQ(h.heap.get(RID{1, 0}), tagged(3000, 77));
    EXPECT_EQ(h.heap.get(RID{1, 1}), tagged(1000, 10));
}

TEST(RecordSize, UpdateToExactly4074MovesRowAndKeepsRid) {
    Heap h;
    h.fillPageOne();
    ASSERT_EQ(h.src.pageCount(), 2u);
    h.update(RID{1, 2}, tagged(4074, 5));
    EXPECT_EQ(h.src.pageCount(), 3u); // red je preseljen na novu stranicu
    EXPECT_EQ(h.heap.get(RID{1, 2}), tagged(4074, 5));
    EXPECT_EQ(h.slot(1, 2).flags, page::kForwarded);
    h.validateAll();
}

// ---- property test ----

TEST(TableHeapProperty, RandomOpsMatchModelAndKeepPagesValid) {
    Heap h;
    std::mt19937 rng(20260101);
    std::map<RID, Bytes> model;
    std::vector<RID> live;
    RID lastInserted{0, 0};

    auto randomRecord = [&]() {
        const unsigned k = rng() % 100;
        std::size_t len;
        if (k < 80)
            len = 1 + rng() % 150;
        else if (k < 97)
            len = 150 + rng() % 1350;
        else
            len = 1500 + rng() % (4074 - 1500 + 1);
        Bytes b(len);
        for (auto& x : b)
            x = static_cast<std::uint8_t>(rng());
        return b;
    };

    auto checkAll = [&](int op) {
        SCOPED_TRACE("nakon operacije " + std::to_string(op));
        h.validateAll();
        ASSERT_EQ(h.heap.liveRows(), model.size());
        h.src.resetMaxPins();
        auto c = h.heap.scan();
        auto it = model.begin();
        while (auto r = c.next()) {
            ASSERT_NE(it, model.end());
            ASSERT_EQ(r->first, it->first);
            ASSERT_EQ(r->second, it->second);
            ASSERT_LE(h.src.totalPins(), 1);
            ++it;
        }
        ASSERT_EQ(it, model.end());
        ASSERT_LE(h.src.maxPins(), 2);
        ASSERT_EQ(h.src.totalPins(), 0);
    };

    constexpr int kOps = 6000;
    for (int op = 0; op < kOps; ++op) {
        const unsigned choice = rng() % 100;
        if (live.empty() || choice < 40) {
            const Bytes b = randomRecord();
            auto p = h.heap.prepareInsert(b);
            const RID rid = p.rid;
            p.apply();
            ASSERT_LT(lastInserted, rid) << "RID-ovi umetanja moraju rasti";
            lastInserted = rid;
            model[rid] = b;
            live.push_back(rid);
        } else if (choice < 75) {
            const std::size_t i = rng() % live.size();
            const Bytes b = randomRecord();
            auto p = h.heap.prepareUpdate(live[i], b);
            p.apply();
            model[live[i]] = b;
        } else {
            const std::size_t i = rng() % live.size();
            const RID rid = live[i];
            auto p = h.heap.prepareRemove(rid);
            p.apply();
            model.erase(rid);
            live[i] = live.back();
            live.pop_back();
            ASSERT_THROW(h.heap.get(rid), LusqlError);
        }
        ASSERT_EQ(h.src.totalPins(), 0) << "operacija " << op;
        if (!live.empty()) {
            const RID probe = live[rng() % live.size()];
            ASSERT_EQ(h.heap.get(probe), model.at(probe));
        }
        if (op % 400 == 399) {
            ASSERT_NO_FATAL_FAILURE(checkAll(op));
        }
    }
    ASSERT_NO_FATAL_FAILURE(checkAll(kOps));
    EXPECT_GT(model.size(), 100u); // test je doista nešto radio
    EXPECT_GT(h.src.pageCount(), 10u);
}

} // namespace
} // namespace lusql
