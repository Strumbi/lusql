// Testovi PoolPageSource-a (korak 11b.5): TableHeap nad pravim Pagerom i pravim BufferPoolom.
// Jezgra: scan tablice 10x veće od poola ne smije prijeći kapacitet i drži najviše jedan pin.
#include "storage/pool_page_source.h"

#include "lusql/error.h"
#include "storage/buffer_pool.h"
#include "storage/db_dir.h"
#include "storage/pager.h"
#include "storage/table_heap.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace lusql {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

constexpr TableId kT = 7;
constexpr TableId kProbe = 99; // pomoćna tablica za mjerenje pinova
constexpr std::size_t kCap = 8;

// Zapis od `len` bajtova; prva 4 bajta kodiraju indeks retka.
Bytes row(std::uint32_t idx, std::size_t len = 1000) {
    Bytes b(len, static_cast<std::uint8_t>(idx * 7 + 3));
    for (int i = 0; i < 4; ++i)
        b[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(idx >> (8 * i));
    return b;
}

std::uint32_t idxOf(const Bytes& b) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v |= static_cast<std::uint32_t>(b[static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

template <class F> ErrorKind errorKindOf(F&& fn) {
    try {
        fn();
    } catch (const LusqlError& e) {
        return e.kind();
    }
    ADD_FAILURE() << "očekivana iznimka";
    return ErrorKind::Parse;
}

class PoolPageSourceTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        dir_ = fs::temp_directory_path() /
               ("lusql_pps_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(dir_);
        fs::create_directories(dir_);
        pager_ = std::make_unique<Pager>(dir_);
        pool_ = std::make_unique<BufferPool>(*pager_, kCap);
        src_ = std::make_unique<PoolPageSource>(*pool_, *pager_, kT);
        heap_ = std::make_unique<TableHeap>(*src_, kT);
    }
    void TearDown() override {
        heap_.reset();
        src_.reset();
        pool_.reset();
        pager_.reset();
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    RID insert(const Bytes& r) {
        auto p = heap_->prepareInsert(r);
        const RID rid = p.rid;
        p.apply();
        return rid;
    }
    void update(RID rid, const Bytes& r) {
        auto p = heap_->prepareUpdate(rid, r);
        p.apply();
    }

    // 1000 B po retku = 4 retka po stranici.
    std::vector<RID> fill(std::uint32_t n) {
        std::vector<RID> rids;
        for (std::uint32_t i = 0; i < n; ++i)
            rids.push_back(insert(row(i)));
        return rids;
    }

    std::vector<std::uint32_t> scanIdx() {
        std::vector<std::uint32_t> out;
        auto c = heap_->scan();
        while (auto r = c.next())
            out.push_back(idxOf(r->second));
        return out;
    }

    // Broj pinanih frameova koje drži netko drugi: pokušava pinirati nove stranice pomoćne
    // tablice dok pool ne baci "exhausted"; kapacitet - uspjeh = pinovi.
    std::size_t pinnedFrames() { return pinnedIn(*pool_); }
    static std::size_t pinnedIn(BufferPool& pool) {
        std::vector<PageHandle> held;
        for (std::uint32_t i = 0; i < kCap + 1; ++i) {
            try {
                held.push_back(pool.create(PageKey{kProbe, i}));
            } catch (const LusqlError&) {
                break;
            }
        }
        const std::size_t free = held.size();
        held.clear();
        pool.discard(kProbe);
        return kCap - std::min(free, kCap);
    }

    fs::path dir_;
    std::unique_ptr<Pager> pager_;
    std::unique_ptr<BufferPool> pool_;
    std::unique_ptr<PoolPageSource> src_;
    std::unique_ptr<TableHeap> heap_;
};

// Dekorator koji nakon svakog fetch-a mjeri koliko je pinova u poolu (uključujući novi).
class PinTrackingSource final : public PageSource {
  public:
    PinTrackingSource(PoolPageSource& inner, BufferPool& pool) : inner_(inner), pool_(pool) {}
    std::uint32_t pageCount() override { return inner_.pageCount(); }
    PageHandle fetch(std::uint32_t id) override {
        PageHandle h = inner_.fetch(id);
        maxPins = std::max(maxPins, pinnedNow());
        return h;
    }
    PageHandle append() override { return inner_.append(); }
    void write(std::uint32_t id) override { inner_.write(id); }

    std::size_t maxPins = 0;

  private:
    std::size_t pinnedNow() {
        std::vector<PageHandle> held;
        for (std::uint32_t i = 0; i < kCap + 1; ++i) {
            try {
                held.push_back(pool_.create(PageKey{kProbe, i}));
            } catch (const LusqlError&) {
                break;
            }
        }
        const std::size_t free = held.size();
        held.clear();
        pool_.discard(kProbe);
        return kCap - std::min(free, kCap);
    }

    PoolPageSource& inner_;
    BufferPool& pool_;
};

// ---- rad s podacima većima od memorije ----

TEST_F(PoolPageSourceTest, FullScanOfTenTimesLargerTableReturnsAllRowsInOrderWithinPoolLimit) {
    constexpr std::uint32_t kRows = 440; // 110 data stranica, 10x+ više nego što pool drži
    fill(kRows);
    ASSERT_GE(src_->pageCount(), 100u + 1u);
    ASSERT_GE(src_->pageCount(), 10 * kCap);

    std::vector<std::uint32_t> got;
    ASSERT_NO_THROW(got = scanIdx());
    ASSERT_EQ(got.size(), kRows);
    for (std::uint32_t i = 0; i < kRows; ++i)
        ASSERT_EQ(got[i], i) << "pozicija " << i;

    const PoolStats s = pool_->stats();
    EXPECT_LE(s.maxResident, kCap);
    EXPECT_EQ(s.maxResident, kCap) << "pool se morao napuniti, inače test ne dokazuje ništa";
    EXPECT_LE(s.resident, kCap);
    EXPECT_GT(s.evictions, 100u) << "podaci moraju prolaziti kroz izbacivanje";
}

TEST_F(PoolPageSourceTest, ScanRidsAreAscendingAndMatchInsertRids) {
    const auto rids = fill(200);
    auto c = heap_->scan();
    std::size_t i = 0;
    while (auto r = c.next()) {
        ASSERT_LT(i, rids.size());
        EXPECT_EQ(r->first, rids[i]);
        ++i;
    }
    EXPECT_EQ(i, rids.size());
}

TEST_F(PoolPageSourceTest, DataSurvivesEvictionRoundTripThroughDisk) {
    fill(160);
    // Pool je sada pun nekih posljednjih stranica; sve ostalo je izbačeno na disk.
    EXPECT_GT(pager_->pageCount(kT), 0u);
    EXPECT_EQ(heap_->liveRows(), 160u);
    EXPECT_EQ(idxOf(heap_->get(RID{1, 0})), 0u);
    EXPECT_EQ(idxOf(heap_->get(RID{20, 3})), 19u * 4 + 3);
}

// ---- invarijanta pinova ----

TEST_F(PoolPageSourceTest, ScanHoldsAtMostOnePinBetweenNextCalls) {
    fill(200);
    ASSERT_EQ(pinnedFrames(), 0u);
    auto c = heap_->scan();
    std::size_t n = 0;
    while (auto r = c.next()) {
        ++n;
        ASSERT_LE(pinnedFrames(), 1u) << "nakon next() " << n;
    }
    EXPECT_EQ(n, 200u);
    EXPECT_EQ(pinnedFrames(), 0u) << "iscrpljen kursor ne drži pin";
}

TEST_F(PoolPageSourceTest, ScanWithoutForwardsNeverHoldsMoreThanOnePinEvenDuringFetch) {
    fill(200);
    PinTrackingSource tracking(*src_, *pool_);
    TableHeap heap(tracking, kT);
    auto c = heap.scan();
    std::size_t n = 0;
    while (c.next())
        ++n;
    EXPECT_EQ(n, 200u);
    EXPECT_EQ(tracking.maxPins, 1u);
}

TEST_F(PoolPageSourceTest, FollowingForwardPointerHoldsTransientlyTwoPinsButNeverMore) {
    const auto rids = fill(200);
    for (std::size_t i : {5u, 60u, 120u, 199u})
        update(rids[i], row(static_cast<std::uint32_t>(i), 3000)); // ne stane, forward
    ASSERT_EQ(pinnedFrames(), 0u);

    PinTrackingSource tracking(*src_, *pool_);
    TableHeap heap(tracking, kT);
    auto c = heap.scan();
    std::size_t n = 0;
    while (c.next()) {
        ++n;
        ASSERT_LE(pinnedFrames(), 1u) << "između poziva next() " << n;
    }
    EXPECT_EQ(n, 200u);
    EXPECT_EQ(tracking.maxPins, 2u) << "home + cilj forwarda, nikad tri";
    EXPECT_EQ(pinnedFrames(), 0u);
}

// ---- forwardani redci ----

TEST_F(PoolPageSourceTest, ScanOverForwardedRowsReturnsEveryRowExactlyOnce) {
    constexpr std::uint32_t kRows = 240;
    const auto rids = fill(kRows);
    std::vector<std::uint32_t> migrated;
    for (std::uint32_t i = 0; i < kRows; i += 13) {
        update(rids[i], row(i, 3000));
        migrated.push_back(i);
    }
    // Jedan redak raste dvaput (novi cilj zamjenjuje stari).
    update(rids[13], row(13, 3500));

    const auto got = scanIdx();
    ASSERT_EQ(got.size(), kRows);
    for (std::uint32_t i = 0; i < kRows; ++i)
        ASSERT_EQ(got[i], i) << "pozicija " << i;

    auto c = heap_->scan();
    while (auto r = c.next()) {
        const auto i = idxOf(r->second);
        const bool m = std::find(migrated.begin(), migrated.end(), i) != migrated.end();
        EXPECT_EQ(r->second.size(), i == 13 ? 3500u : (m ? 3000u : 1000u)) << "redak " << i;
    }
    EXPECT_LE(pool_->stats().maxResident, kCap);
    EXPECT_EQ(heap_->liveRows(), kRows);
}

TEST_F(PoolPageSourceTest, ScanAfterRemovalsSkipsDeletedRows) {
    const auto rids = fill(120);
    for (std::uint32_t i = 0; i < 120; i += 3) {
        auto p = heap_->prepareRemove(rids[i]);
        p.apply();
    }
    const auto got = scanIdx();
    ASSERT_EQ(got.size(), 80u);
    for (auto v : got)
        EXPECT_NE(v % 3, 0u);
}

// ---- ponovna otvorivost i kursori ----

TEST_F(PoolPageSourceTest, TwoConsecutiveScansGiveIdenticalResults) {
    fill(150);
    const auto a = scanIdx();
    const auto b = scanIdx();
    EXPECT_EQ(a.size(), 150u);
    EXPECT_EQ(a, b);
}

TEST_F(PoolPageSourceTest, TwoInterleavedCursorsEachSeeEveryRow) {
    fill(160);
    auto c1 = heap_->scan();
    auto c2 = heap_->scan();
    std::vector<std::uint32_t> a, b;
    bool more = true;
    while (more) {
        more = false;
        if (auto r = c1.next()) {
            a.push_back(idxOf(r->second));
            more = true;
        }
        // c2 ide dvostruko brže pa su kursori na različitim stranicama.
        for (int k = 0; k < 2; ++k)
            if (auto r = c2.next()) {
                b.push_back(idxOf(r->second));
                more = true;
            }
        ASSERT_LE(pinnedFrames(), 2u);
    }
    ASSERT_EQ(a.size(), 160u);
    ASSERT_EQ(b.size(), 160u);
    for (std::uint32_t i = 0; i < 160; ++i) {
        EXPECT_EQ(a[i], i);
        EXPECT_EQ(b[i], i);
    }
    EXPECT_LE(pool_->stats().maxResident, kCap);
}

TEST_F(PoolPageSourceTest, NestedLoopStyleRescanOfInnerSideForEveryOuterRow) {
    fill(60); // 15 stranica
    auto outer = heap_->scan();
    std::size_t pairs = 0;
    while (auto o = outer.next()) {
        auto inner = heap_->scan();
        while (inner.next())
            ++pairs;
    }
    EXPECT_EQ(pairs, 60u * 60u);
    EXPECT_LE(pool_->stats().maxResident, kCap);
    EXPECT_EQ(pinnedFrames(), 0u);
}

// ---- append ----

TEST_F(PoolPageSourceTest, AppendGrowsPageCountImmediatelyAndFetchWorksBeforeFlush) {
    ASSERT_EQ(src_->pageCount(), 0u);
    {
        PageHandle h = src_->append();
        EXPECT_EQ(h.pageId(), 0u);
        EXPECT_EQ(src_->pageCount(), 1u);
        h.data()[100] = 0xAB;
        h.markDirty();
    }
    EXPECT_EQ(pager_->pageCount(kT), 0u) << "stranica još nije na disku";
    PageHandle again = src_->fetch(0);
    EXPECT_EQ(again.data()[100], 0xAB);
}

TEST_F(PoolPageSourceTest, ConsecutiveAppendsGetDistinctIncreasingPageIds) {
    std::vector<std::uint32_t> ids;
    for (int i = 0; i < 20; ++i) {
        PageHandle h = src_->append();
        h.markDirty();
        ids.push_back(h.pageId());
        EXPECT_EQ(src_->pageCount(), ids.size());
    }
    for (std::uint32_t i = 0; i < ids.size(); ++i)
        EXPECT_EQ(ids[i], i);
    // Većina je izbačena na disk; i dalje čitljive i bez duplikata.
    EXPECT_NO_THROW(src_->fetch(0).release());
    EXPECT_NO_THROW(src_->fetch(19).release());
}

TEST_F(PoolPageSourceTest, AppendWhoseCreateThrowsLeavesNoGapInNumbering) {
    {
        PageHandle first = src_->append();
        first.markDirty();
    }
    ASSERT_EQ(src_->pageCount(), 1u);
    // Svih 8 frameova pinano stranicama druge tablice -> create mora baciti.
    std::vector<PageHandle> hog;
    for (std::uint32_t i = 0; i < kCap; ++i)
        hog.push_back(pool_->create(PageKey{kProbe, i}));
    EXPECT_EQ(errorKindOf([&] { src_->append(); }), ErrorKind::Internal);
    EXPECT_EQ(src_->pageCount(), 1u) << "neuspjeli append ne smije povećati brojač";

    hog.clear();
    pool_->discard(kProbe);
    PageHandle next = src_->append();
    EXPECT_EQ(next.pageId(), 1u) << "bez rupe u numeraciji";
    EXPECT_EQ(src_->pageCount(), 2u);
}

// ---- trajnost brojača ----

TEST_F(PoolPageSourceTest, PageCountAfterFlushAndSyncMatchesPagerInFreshPoolAndSource) {
    for (int i = 0; i < 13; ++i) {
        PageHandle h = src_->append();
        h.markDirty();
    }
    ASSERT_EQ(src_->pageCount(), 13u);
    pool_->flush(kT);
    pager_->sync(kT);
    ASSERT_EQ(pager_->pageCount(kT), 13u);

    BufferPool pool2(*pager_, kCap);
    PoolPageSource src2(pool2, *pager_, kT);
    EXPECT_EQ(src2.pageCount(), pager_->pageCount(kT));
    EXPECT_EQ(src2.pageCount(), 13u);
    // I sljedeći append nastavlja numeraciju.
    PageHandle h = src2.append();
    EXPECT_EQ(h.pageId(), 13u);
}

TEST_F(PoolPageSourceTest, TableDataSurvivesReopenWithNewPagerPoolAndSource) {
    fill(100);
    pool_->flush(kT);
    pager_->sync(kT);
    heap_.reset();
    src_.reset();
    pool_.reset();
    pager_.reset();

    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    PoolPageSource src(pool, pager, kT);
    TableHeap heap(src, kT);
    EXPECT_EQ(heap.liveRows(), 100u);
    auto c = heap.scan();
    std::uint32_t i = 0;
    while (auto r = c.next())
        EXPECT_EQ(idxOf(r->second), i++);
    EXPECT_EQ(i, 100u);
    EXPECT_LE(pool.stats().maxResident, kCap);
}

TEST_F(PoolPageSourceTest, EmptyTableHasZeroPagesAndEmptyScan) {
    EXPECT_EQ(src_->pageCount(), 0u);
    EXPECT_TRUE(scanIdx().empty());
    EXPECT_EQ(heap_->liveRows(), 0u);
}

// ---- granice ----

TEST_F(PoolPageSourceTest, FetchOfPageCountThrowsInternal) {
    EXPECT_EQ(errorKindOf([&] { src_->fetch(src_->pageCount()); }), ErrorKind::Internal);
    fill(8);
    const auto n = src_->pageCount();
    EXPECT_EQ(errorKindOf([&] { src_->fetch(n); }), ErrorKind::Internal);
    EXPECT_EQ(errorKindOf([&] { src_->fetch(n + 100); }), ErrorKind::Internal);
    EXPECT_NO_THROW(src_->fetch(n - 1).release());
    EXPECT_EQ(pinnedFrames(), 0u);
}

TEST_F(PoolPageSourceTest, WriteIsNoOpAndDoesNotTouchCounters) {
    fill(8);
    const PoolStats before = pool_->stats();
    src_->write(1);
    src_->write(1);
    const PoolStats after = pool_->stats();
    EXPECT_EQ(after.hits, before.hits);
    EXPECT_EQ(after.misses, before.misses);
    EXPECT_EQ(after.dirty, before.dirty);
    EXPECT_EQ(after.evictions, before.evictions);
}

// ---- bez curenja pinova ----

TEST_F(PoolPageSourceTest, NoPinLeaksAfterCompletedScan) {
    fill(100);
    (void)scanIdx();
    EXPECT_EQ(pinnedFrames(), 0u);
}

TEST_F(PoolPageSourceTest, NoPinLeaksAfterCursorDestroyedMidScan) {
    fill(100);
    {
        auto c = heap_->scan();
        for (int i = 0; i < 30; ++i)
            ASSERT_TRUE(c.next().has_value());
        EXPECT_EQ(pinnedFrames(), 1u);
    }
    EXPECT_EQ(pinnedFrames(), 0u);
}

TEST_F(PoolPageSourceTest, NoPinLeaksAfterCloseMidScan) {
    fill(100);
    auto c = heap_->scan();
    for (int i = 0; i < 30; ++i)
        ASSERT_TRUE(c.next().has_value());
    c.close();
    EXPECT_EQ(pinnedFrames(), 0u);
    EXPECT_FALSE(c.next().has_value());
}

TEST_F(PoolPageSourceTest, NoPinLeaksAfterExceptionMidScan) {
    fill(100); // 25 data stranica
    pool_->flush(kT);
    pager_->sync(kT);
    pool_->discard(kT);
    {
        // Pokvari bajt u stranici 10 -> checksum greška pri čitanju.
        std::fstream f(dir_ / dbdir::tableFileName(kT),
                       std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(f.good());
        f.seekp(10 * 4096 + 200);
        char c = 0;
        f.seekg(10 * 4096 + 200);
        f.get(c);
        f.seekp(10 * 4096 + 200);
        f.put(static_cast<char>(c ^ 0x5A));
    }
    std::size_t n = 0;
    {
        auto c = heap_->scan();
        EXPECT_EQ(errorKindOf([&] {
                      while (c.next())
                          ++n;
                  }),
                  ErrorKind::Corrupt);
        EXPECT_LE(pinnedFrames(), 1u);
    }
    EXPECT_GT(n, 0u);
    EXPECT_LT(n, 100u);
    EXPECT_EQ(pinnedFrames(), 0u);
}

TEST_F(PoolPageSourceTest, PoolStaysUsableAfterFailedFetchOfFullPool) {
    fill(40);
    std::vector<PageHandle> hog;
    for (std::uint32_t i = 1; i <= kCap; ++i)
        hog.push_back(src_->fetch(i));
    EXPECT_EQ(errorKindOf([&] { src_->fetch(kCap + 1); }), ErrorKind::Internal);
    hog.clear();
    EXPECT_NO_THROW(src_->fetch(kCap + 1).release());
    EXPECT_EQ(pinnedFrames(), 0u);
    EXPECT_EQ(scanIdx().size(), 40u);
}

} // namespace
} // namespace lusql
