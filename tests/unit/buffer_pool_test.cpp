// Testovi BufferPoola (korak 11b.2): pin/unpin, LRU izbacivanje, prljave stranice, greške I/O-a.
// Većina testova ide nad lažnim PageIO-om (brojači poziva); integracija nad pravim Pagerom.
#include "storage/buffer_pool.h"

#include "lusql/error.h"
#include "page_io_fake.h"
#include "storage/db_dir.h"
#include "storage/pager.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace lusql {
namespace {

namespace fs = std::filesystem;
using testing::FakePageIO;

constexpr TableId kT = 1;
constexpr std::size_t kCap = 8;

PageKey K(std::uint32_t page, TableId table = kT) {
    return PageKey{table, page};
}

template <class F> std::string errorMessage(F&& fn) {
    try {
        fn();
    } catch (const LusqlError& e) {
        return e.what();
    }
    return {};
}

bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

// Fixture: lažni disk sa stranicama 0..39 tablice 1 (bajt-uzorak = page + 1).
class BufferPoolTest : public ::testing::Test {
  protected:
    void SetUp() override {
        for (std::uint32_t i = 0; i < 40; ++i)
            io_.seed(K(i), static_cast<std::uint8_t>(i + 1));
    }

    // Fetch + odmah otpusti pin.
    void touch(std::uint32_t page, TableId table = kT) { pool_.fetch(K(page, table)).release(); }

    FakePageIO io_;
    BufferPool pool_{io_, kCap};
};

TEST(BufferPoolCapacity, SevenIsRejected) {
    FakePageIO io;
    const auto msg = errorMessage([&] { BufferPool p(io, 7); });
    EXPECT_TRUE(contains(msg, "storage: buffer pool capacity must be at least 8 pages")) << msg;
}

TEST(BufferPoolCapacity, ZeroIsRejected) {
    FakePageIO io;
    EXPECT_THROW(BufferPool(io, 0), InternalError);
}

TEST(BufferPoolCapacity, EightIsAccepted) {
    FakePageIO io;
    BufferPool p(io, 8);
    EXPECT_EQ(p.capacity(), 8u);
    EXPECT_EQ(BufferPool::kMinCapacity, 8u);
}

TEST(BufferPoolCapacity, LargerCapacityIsReported) {
    FakePageIO io;
    BufferPool p(io, 64);
    EXPECT_EQ(p.capacity(), 64u);
}

TEST_F(BufferPoolTest, FetchReadsContentFromDisk) {
    auto h = pool_.fetch(K(3));
    ASSERT_TRUE(h.valid());
    EXPECT_EQ(h.pageId(), 3u);
    EXPECT_EQ(h.data()[0], 4);
    EXPECT_EQ(h.data()[4095], 4);
    EXPECT_EQ(io_.reads(K(3)), 1);
}

TEST_F(BufferPoolTest, HitDoesNotCallRead) {
    touch(3);
    touch(3);
    touch(3);
    EXPECT_EQ(io_.reads(K(3)), 1);
    EXPECT_EQ(io_.total_reads, 1);
}

TEST_F(BufferPoolTest, HitWhilePinnedSharesTheSameFrame) {
    auto a = pool_.fetch(K(3));
    auto b = pool_.fetch(K(3));
    EXPECT_EQ(io_.reads(K(3)), 1);
    EXPECT_EQ(a.data().data(), b.data().data());
}

TEST_F(BufferPoolTest, SamePageInDifferentTablesAreDifferentFrames) {
    io_.seed(K(0, 2), 0x77);
    auto a = pool_.fetch(K(0, 1));
    auto b = pool_.fetch(K(0, 2));
    EXPECT_EQ(a.data()[0], 1);
    EXPECT_EQ(b.data()[0], 0x77);
    EXPECT_NE(a.data().data(), b.data().data());
}

TEST_F(BufferPoolTest, EvictsLeastRecentlyUsedUnpinnedPage) {
    for (std::uint32_t i = 0; i < 8; ++i)
        touch(i);
    EXPECT_EQ(io_.total_reads, 8);
    touch(8); // pool pun: žrtva je najstarija, stranica 0
    EXPECT_EQ(io_.total_reads, 9);
    for (std::uint32_t i = 1; i <= 8; ++i)
        touch(i); // sve rezidentne: nijedan read
    EXPECT_EQ(io_.total_reads, 9);
    touch(0); // izbačena: ponovno čitanje
    EXPECT_EQ(io_.reads(K(0)), 2);
    EXPECT_EQ(io_.total_reads, 10);
}

TEST_F(BufferPoolTest, RefetchRefreshesRecency) {
    for (std::uint32_t i = 0; i < 8; ++i)
        touch(i);
    touch(0); // 0 postaje najnovija; najstarija je sada 1
    touch(8); // izbacuje 1, ne 0
    EXPECT_EQ(io_.reads(K(0)), 1);
    touch(0);
    EXPECT_EQ(io_.reads(K(0)), 1); // i dalje rezidentna
    touch(1);
    EXPECT_EQ(io_.reads(K(1)), 2); // izbačena
}

TEST_F(BufferPoolTest, UnpinOrderDefinesLruOrderNotFetchOrder) {
    // Frame koji je dulje bio pinan je "mlađi" po trenutku otpuštanja.
    auto h0 = pool_.fetch(K(0));
    for (std::uint32_t i = 1; i < 8; ++i)
        touch(i);
    h0.release(); // 0 je sad najnovija otpuštena
    touch(8);     // izbacuje 1
    EXPECT_EQ(io_.reads(K(1)), 1);
    touch(0);
    EXPECT_EQ(io_.reads(K(0)), 1) << "0 je trebala ostati rezidentna";
    touch(1);
    EXPECT_EQ(io_.reads(K(1)), 2);
}

TEST_F(BufferPoolTest, PinnedPageIsNeverEvicted) {
    auto pinned = pool_.fetch(K(0));
    for (std::uint32_t i = 1; i < 30; ++i)
        touch(i); // puno više od kapaciteta
    EXPECT_EQ(io_.reads(K(0)), 1);
    EXPECT_EQ(pinned.data()[0], 1);
    auto again = pool_.fetch(K(0));
    EXPECT_EQ(io_.reads(K(0)), 1);
    EXPECT_EQ(again.data().data(), pinned.data().data());
}

TEST_F(BufferPoolTest, PageWithTwoPinsStaysUntilBothReleased) {
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0));
    a.release();
    for (std::uint32_t i = 1; i < 20; ++i)
        touch(i);
    EXPECT_EQ(io_.reads(K(0)), 1); // b još drži pin
    b.release();
    for (std::uint32_t i = 20; i < 30; ++i)
        touch(i);
    touch(0);
    EXPECT_EQ(io_.reads(K(0)), 2); // sada je bila izbačena
}

TEST_F(BufferPoolTest, DirtyVictimIsWrittenExactlyOnceBeforeEviction) {
    {
        auto h = pool_.fetch(K(0));
        h.data()[100] = 0xEE;
        h.markDirty();
    }
    for (std::uint32_t i = 1; i < 8; ++i)
        touch(i);
    EXPECT_EQ(io_.total_writes, 0); // ništa se ne zapisuje prije izbacivanja
    touch(8);                       // izbacuje 0
    EXPECT_EQ(io_.writes(K(0)), 1);
    EXPECT_EQ(io_.diskPage(K(0))[100], 0xEE);
    // Ponovno učitana, sada čista: daljnja izbacivanja je ne zapisuju.
    touch(0);
    for (std::uint32_t i = 9; i < 25; ++i)
        touch(i);
    EXPECT_EQ(io_.writes(K(0)), 1);
}

TEST_F(BufferPoolTest, CleanVictimsAreNeverWritten) {
    for (std::uint32_t i = 0; i < 30; ++i)
        touch(i);
    EXPECT_EQ(io_.total_writes, 0);
}

TEST_F(BufferPoolTest, DirtyBitSurvivesMultipleHits) {
    {
        auto h = pool_.fetch(K(0));
        h.markDirty();
    }
    touch(0);
    touch(0);
    for (std::uint32_t i = 1; i < 9; ++i)
        touch(i);
    EXPECT_EQ(io_.writes(K(0)), 1);
}

TEST_F(BufferPoolTest, MarkDirtyWithoutModificationStillWrites) {
    {
        auto h = pool_.fetch(K(2));
        h.markDirty();
    }
    pool_.flush(kT);
    EXPECT_EQ(io_.writes(K(2)), 1);
}

TEST_F(BufferPoolTest, AllFramesPinnedThenNinthFetchThrowsAndRecovers) {
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 0; i < 8; ++i)
        pins.push_back(pool_.fetch(K(i)));
    const auto msg = errorMessage([&] { pool_.fetch(K(8)); });
    EXPECT_TRUE(contains(msg, "storage: buffer pool exhausted: all 8 pages pinned")) << msg;
    EXPECT_EQ(io_.reads(K(8)), 0);
    // Stanje je konzistentno: pinane stranice su i dalje hit.
    for (std::uint32_t i = 0; i < 8; ++i) {
        EXPECT_NO_THROW(pool_.fetch(K(i)).release());
        EXPECT_EQ(io_.reads(K(i)), 1);
    }
    EXPECT_THROW(pool_.fetch(K(8)), InternalError); // i dalje iscrpljen

    pins.pop_back(); // otpušta stranicu 7
    auto h = pool_.fetch(K(8));
    EXPECT_EQ(h.data()[0], 9);
    EXPECT_EQ(io_.reads(K(8)), 1);
    EXPECT_EQ(io_.reads(K(7)), 1);
    EXPECT_THROW(touch(7), InternalError); // 7 je izbačena, a sve ostalo pinano -> iscrpljen
}

TEST_F(BufferPoolTest, ExhaustedPoolThrowsWithoutWritingDirtyPages) {
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 0; i < 8; ++i) {
        pins.push_back(pool_.create(K(100 + i)));
    }
    EXPECT_THROW(pool_.fetch(K(0)), InternalError);
    EXPECT_EQ(io_.total_writes, 0);
    EXPECT_EQ(io_.total_reads, 0);
}

TEST_F(BufferPoolTest, FailingWriteDuringEvictionThrowsAndVictimStaysDirtyAndResident) {
    {
        auto h = pool_.create(K(100)); // nova stranica, prljava, nikad pročitana
        h.data()[10] = 0x42;
    }
    for (std::uint32_t i = 1; i < 8; ++i)
        touch(i); // pool pun, 100 je najstarija
    io_.fail_write.insert(K(100));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_EQ(io_.writes(K(100)), 1);
    EXPECT_EQ(io_.reads(K(8)), 0);

    // Žrtva je i dalje prljava: sljedeći pokušaj ponovno pokušava zapis.
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_EQ(io_.writes(K(100)), 2);

    // Kad disk "proradi", izbacivanje uspijeva i podaci su zapisani.
    io_.fail_write.clear();
    EXPECT_NO_THROW(pool_.fetch(K(8)).release());
    EXPECT_EQ(io_.writes(K(100)), 3);
    ASSERT_TRUE(io_.onDisk(K(100)));
    EXPECT_EQ(io_.diskPage(K(100))[10], 0x42);
}

TEST_F(BufferPoolTest, FailingWriteDuringEvictionKeepsVictimResidentWithItsContent) {
    {
        auto h = pool_.create(K(100));
        h.data()[10] = 0x42;
    }
    for (std::uint32_t i = 1; i < 8; ++i)
        touch(i);
    io_.fail_write.insert(K(100));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);

    // Hit: nema read-a, sadržaj je netaknut (nije izgubljen ni nuliran).
    auto h = pool_.fetch(K(100));
    EXPECT_EQ(io_.reads(K(100)), 0);
    EXPECT_EQ(h.data()[10], 0x42);
    h.release();
    // I dalje se može normalno raditi s ostalim stranicama koje su rezidentne.
    EXPECT_NO_THROW(pool_.fetch(K(1)).release());
    EXPECT_EQ(io_.reads(K(1)), 1);
}

TEST_F(BufferPoolTest, FailingReadReturnsFrameAndLeavesPoolUsable) {
    for (std::uint32_t i = 0; i < 8; ++i)
        touch(i);
    io_.fail_read.insert(K(8));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError); // izbacila je 0, read je pao
    EXPECT_EQ(io_.reads(K(8)), 1);

    // Ključ 8 nije u mapi: sljedeći fetch ponovno čita (nije lažni hit).
    io_.fail_read.clear();
    {
        auto h = pool_.fetch(K(8));
        EXPECT_EQ(io_.reads(K(8)), 2);
        EXPECT_EQ(h.data()[0], 9);
    }
    // Nijedan frame nije procurio: svih 8 frameova se može istodobno pinati.
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 10; i < 18; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(pins.size(), 8u);
}

TEST_F(BufferPoolTest, FailingReadOnEmptyPoolDoesNotLeakFrames) {
    io_.fail_read.insert(K(0));
    for (int i = 0; i < 20; ++i)
        EXPECT_THROW(pool_.fetch(K(0)), InternalError);
    io_.fail_read.clear();
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 0; i < 8; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(pins.size(), 8u);
}

TEST_F(BufferPoolTest, CorruptReadErrorIsPropagatedAsIs) {
    // Stranica koje nema na lažnom disku: fake baca corrupt.
    EXPECT_THROW(pool_.fetch(K(500)), CorruptError);
    EXPECT_NO_THROW(pool_.fetch(K(1)).release());
}

TEST_F(BufferPoolTest, CreateDoesNotReadAndGivesZeroedDirtyPage) {
    {
        auto h = pool_.create(K(0)); // na "disku" je stranica ispunjena bajtom 1
        EXPECT_EQ(io_.reads(K(0)), 0);
        const auto d = h.data();
        EXPECT_TRUE(std::all_of(d.begin(), d.end(), [](std::uint8_t b) { return b == 0; }));
    }
    EXPECT_EQ(io_.total_writes, 0);
    pool_.flush(kT); // prljava bez ikakvog markDirty
    EXPECT_EQ(io_.writes(K(0)), 1);
    const auto& disk = io_.diskPage(K(0));
    EXPECT_TRUE(std::all_of(disk.begin(), disk.end(), [](std::uint8_t b) { return b == 0; }));
}

TEST_F(BufferPoolTest, CreateOnResidentPageZeroesItAndMarksDirty) {
    {
        auto h = pool_.fetch(K(0));
        EXPECT_EQ(h.data()[5], 1);
    }
    {
        auto h = pool_.create(K(0));
        EXPECT_EQ(h.data()[5], 0);
    }
    EXPECT_EQ(io_.reads(K(0)), 1);
    pool_.flush(kT);
    EXPECT_EQ(io_.writes(K(0)), 1);
}

TEST_F(BufferPoolTest, CreatedPageIsWrittenOnEviction) {
    {
        auto h = pool_.create(K(200));
        h.data()[7] = 0x33;
    }
    for (std::uint32_t i = 0; i < 8; ++i)
        touch(i);
    EXPECT_EQ(io_.writes(K(200)), 1);
    EXPECT_EQ(io_.diskPage(K(200))[7], 0x33);
}

TEST_F(BufferPoolTest, FlushWritesOnlyDirtyPagesOfThatTable) {
    io_.seed(K(0, 2), 0x20);
    io_.seed(K(1, 2), 0x21);
    pool_.create(K(1, 1)).release();
    pool_.create(K(2, 1)).release();
    touch(5, 1); // čista, tablica 1
    pool_.create(K(0, 2)).release();
    pool_.fetch(K(1, 2)).markDirty();

    pool_.flush(1);
    EXPECT_EQ(io_.writes(K(1, 1)), 1);
    EXPECT_EQ(io_.writes(K(2, 1)), 1);
    EXPECT_EQ(io_.writes(K(5, 1)), 0);
    EXPECT_EQ(io_.writes(K(0, 2)), 0);
    EXPECT_EQ(io_.writes(K(1, 2)), 0);
    EXPECT_EQ(io_.total_writes, 2);

    pool_.flush(1); // sada su čiste
    EXPECT_EQ(io_.total_writes, 2);

    pool_.flush(2);
    EXPECT_EQ(io_.writes(K(0, 2)), 1);
    EXPECT_EQ(io_.writes(K(1, 2)), 1);
    EXPECT_EQ(io_.total_writes, 4);
}

TEST_F(BufferPoolTest, FlushIncludesPinnedPagesAndKeepsThemResident) {
    auto h = pool_.create(K(0));
    h.data()[3] = 9;
    pool_.flush(kT);
    EXPECT_EQ(io_.writes(K(0)), 1);
    EXPECT_EQ(io_.diskPage(K(0))[3], 9);
    EXPECT_TRUE(h.valid());
    EXPECT_EQ(h.data()[3], 9);
    EXPECT_NO_THROW(pool_.fetch(K(0)).release());
    EXPECT_EQ(io_.reads(K(0)), 0);
}

TEST_F(BufferPoolTest, FlushedPageIsCleanAndNotWrittenAgainOnEviction) {
    pool_.create(K(0)).release();
    pool_.flush(kT);
    for (std::uint32_t i = 1; i < 20; ++i)
        touch(i);
    EXPECT_EQ(io_.writes(K(0)), 1);
}

TEST_F(BufferPoolTest, FlushFailureKeepsPageDirty) {
    pool_.create(K(0)).release();
    io_.fail_write.insert(K(0));
    EXPECT_THROW(pool_.flush(kT), InternalError);
    io_.fail_write.clear();
    pool_.flush(kT);
    EXPECT_EQ(io_.writes(K(0)), 2);
    EXPECT_TRUE(io_.onDisk(K(0)));
}

TEST_F(BufferPoolTest, DiscardWritesNothingAndRefetchReadsDisk) {
    {
        auto h = pool_.fetch(K(0));
        h.data()[0] = 0x99;
        h.markDirty();
    }
    pool_.discard(kT);
    EXPECT_EQ(io_.total_writes, 0);
    auto h = pool_.fetch(K(0));
    EXPECT_EQ(io_.reads(K(0)), 2);
    EXPECT_EQ(h.data()[0], 1); // izvorni sadržaj s diska
}

TEST_F(BufferPoolTest, DiscardOnlyAffectsThatTable) {
    io_.seed(K(0, 2), 0x20);
    touch(0, 1);
    touch(0, 2);
    pool_.discard(1);
    touch(0, 2);
    EXPECT_EQ(io_.reads(K(0, 2)), 1); // tablica 2 je i dalje rezidentna
    touch(0, 1);
    EXPECT_EQ(io_.reads(K(0, 1)), 2);
}

TEST_F(BufferPoolTest, DiscardFreesUnpinnedFramesImmediately) {
    for (std::uint32_t i = 0; i < 8; ++i)
        touch(i);
    pool_.discard(kT);
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 10; i < 18; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(pins.size(), 8u);
    EXPECT_EQ(io_.total_writes, 0);
}

TEST_F(BufferPoolTest, DiscardWithPinnedHandleFreesFrameOnlyOnUnpin) {
    auto held = pool_.fetch(K(0));
    held.data()[0] = 0x55;
    held.markDirty();
    pool_.discard(kT);

    // Frame je još zauzet: 7 novih + pinani = 8 -> deveti baca.
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 10; i < 17; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_THROW(pool_.fetch(K(17)), InternalError);

    held.release();
    EXPECT_NO_THROW(pins.push_back(pool_.fetch(K(17)))); // frame se oslobodio pri unpinu
    EXPECT_EQ(io_.total_writes, 0);                      // ni prljavi odbačeni frame nije zapisan
}

TEST_F(BufferPoolTest, RefetchAfterDiscardWhilePinnedReadsFreshCopyFromDisk) {
    auto held = pool_.fetch(K(0));
    held.data()[0] = 0x55;
    held.markDirty();
    pool_.discard(kT);
    auto fresh = pool_.fetch(K(0));
    EXPECT_EQ(io_.reads(K(0)), 2);
    EXPECT_EQ(fresh.data()[0], 1);
    EXPECT_NE(fresh.data().data(), held.data().data());
    held.release();
    // Stara kopija se ne smije vratiti u mapu ni zapisati.
    EXPECT_EQ(fresh.data()[0], 1);
    fresh.release();
    pool_.flush(kT);
    EXPECT_EQ(io_.total_writes, 0);
    touch(0);
    EXPECT_EQ(io_.reads(K(0)), 2); // svježa kopija je rezidentna
}

// markDirty() NAKON discard() na pinanom handleu ponovno diže dirty uz discarded == true;
// stats() i flush() to moraju ignorirati (uvjet !f.discarded).
TEST_F(BufferPoolTest, MarkDirtyAfterDiscardOnPinnedHandleIsNotCountedInStatsDirty) {
    auto held = pool_.fetch(K(0));
    pool_.discard(kT);
    held.markDirty();
    EXPECT_EQ(pool_.stats().dirty, 0u);
    EXPECT_EQ(pool_.stats().resident, 1u); // frame je još zauzet do unpina
}

TEST_F(BufferPoolTest, MarkDirtyAfterDiscardOnPinnedHandleIsNeverFlushed) {
    auto held = pool_.fetch(K(0));
    held.data()[0] = 0x77;
    pool_.discard(kT);
    held.markDirty();
    pool_.flush(kT);
    EXPECT_EQ(io_.writes(K(0)), 0);
    EXPECT_EQ(io_.total_writes, 0);
    EXPECT_EQ(io_.diskPage(K(0))[0], 1); // disk je nepromijenjen
}

TEST_F(BufferPoolTest, MarkDirtyAfterDiscardWritesNothingOnUnpinAndFreesFrameThen) {
    auto held = pool_.fetch(K(0));
    pool_.discard(kT);
    held.markDirty();
    pool_.flush(kT);
    EXPECT_EQ(pool_.stats().resident, 1u);
    held.release();
    EXPECT_EQ(io_.total_writes, 0);
    EXPECT_EQ(pool_.stats().resident, 0u);
    EXPECT_EQ(pool_.stats().dirty, 0u);
    pool_.flush(kT);
    EXPECT_EQ(io_.total_writes, 0);
    // Frame je slobodan: pool se može puniti do kapaciteta bez izbacivanja i zapisa.
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 10; i < 10 + kCap; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(io_.total_writes, 0);
}

TEST_F(BufferPoolTest, PageHandleIsMoveOnly) {
    static_assert(!std::is_copy_constructible_v<PageHandle>);
    static_assert(!std::is_copy_assignable_v<PageHandle>);
    static_assert(std::is_nothrow_move_constructible_v<PageHandle>);
    static_assert(std::is_nothrow_move_assignable_v<PageHandle>);
    SUCCEED();
}

TEST_F(BufferPoolTest, MoveConstructTransfersPin) {
    std::vector<PageHandle> others;
    for (std::uint32_t i = 1; i < 8; ++i)
        others.push_back(pool_.fetch(K(i)));
    auto a = pool_.fetch(K(0));
    PageHandle b(std::move(a));
    EXPECT_FALSE(a.valid()); // NOLINT(bugprone-use-after-move)
    EXPECT_TRUE(b.valid());
    EXPECT_EQ(b.data()[0], 1);
    a.release();                                    // izvorni handle ne drži pin: release je no-op
    EXPECT_THROW(pool_.fetch(K(8)), InternalError); // pin je i dalje u b
    b.release();
    EXPECT_NO_THROW(pool_.fetch(K(8)).release());
}

TEST_F(BufferPoolTest, MoveAssignReleasesTargetsOldPinAndTransfers) {
    std::vector<PageHandle> others;
    for (std::uint32_t i = 2; i < 8; ++i)
        others.push_back(pool_.fetch(K(i)));
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(1));
    // 8 pinova; b = std::move(a) otpušta pin stranice 1.
    b = std::move(a);
    EXPECT_FALSE(a.valid()); // NOLINT(bugprone-use-after-move)
    EXPECT_EQ(b.pageId(), 0u);
    EXPECT_NO_THROW(pool_.fetch(K(8)).release()); // stranica 1 je postala izbacivom
    EXPECT_EQ(io_.reads(K(1)), 1);
}

TEST_F(BufferPoolTest, SelfMoveAssignKeepsPin) {
    std::vector<PageHandle> others;
    for (std::uint32_t i = 1; i < 8; ++i)
        others.push_back(pool_.fetch(K(i)));
    auto a = pool_.fetch(K(0));
    PageHandle& ref = a;
    a = std::move(ref);
    EXPECT_TRUE(a.valid());
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
}

TEST_F(BufferPoolTest, ReleaseIsIdempotent) {
    std::vector<PageHandle> others;
    for (std::uint32_t i = 1; i < 8; ++i)
        others.push_back(pool_.fetch(K(i)));
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0)); // dva pina na istom frameu
    a.release();
    a.release();
    a.release();
    EXPECT_THROW(pool_.fetch(K(8)), InternalError); // b još drži pin
    b.release();
    EXPECT_NO_THROW(pool_.fetch(K(8)).release());
}

TEST_F(BufferPoolTest, DefaultHandleIsInvalidAndHarmless) {
    PageHandle h;
    EXPECT_FALSE(h.valid());
    h.markDirty();
    h.release();
    SUCCEED();
}

TEST_F(BufferPoolTest, HandleDestructorReleasesPinWhenExceptionUnwinds) {
    EXPECT_THROW(
        [&] {
            auto h = pool_.fetch(K(0));
            throw std::runtime_error("boom");
        }(),
        std::runtime_error);
    // Da je pin procurio, osam istodobnih pinova stranica 1..8 ne bi bilo moguće.
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 1; i <= 8; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(pins.size(), 8u);
}

TEST_F(BufferPoolTest, HandleDestructorReleasesPinOnScopeExit) {
    {
        auto h = pool_.fetch(K(0));
    }
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 1; i <= 8; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_EQ(pins.size(), 8u);
}

// --- invarijanta: broj stranica u memoriji nikad > capacity (korak 11b.3) -------------------
// Asserti u poolu postoje samo u Debugu, pa se invarijanta ovdje provjerava izravno
// (EXPECT_LE), i u Releaseu.

TEST(BufferPoolResident, EmptyPoolHasNothingResident) {
    FakePageIO io;
    BufferPool p(io, 12);
    EXPECT_EQ(p.capacity(), 12u);
    EXPECT_EQ(p.resident(), 0u);
    EXPECT_EQ(p.maxResident(), 0u);
}

TEST_F(BufferPoolTest, FillingToCapacityMakesAllFramesResident) {
    for (std::uint32_t i = 0; i < kCap; ++i) {
        touch(i);
        EXPECT_EQ(pool_.resident(), i + 1u);
    }
    EXPECT_EQ(pool_.resident(), pool_.capacity());
    EXPECT_EQ(pool_.maxResident(), pool_.capacity());
}

TEST_F(BufferPoolTest, HitDoesNotIncreaseResident) {
    touch(0);
    touch(0);
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0));
    EXPECT_EQ(pool_.resident(), 1u);
    EXPECT_EQ(pool_.maxResident(), 1u);
}

TEST_F(BufferPoolTest, ResidentStaysAtCapacityWhenFetchingBeyondIt) {
    for (std::uint32_t i = 0; i < 40; ++i) {
        touch(i);
        EXPECT_LE(pool_.resident(), pool_.capacity()) << i;
        if (i + 1 >= kCap) {
            EXPECT_EQ(pool_.resident(), pool_.capacity()) << i;
        }
    }
    EXPECT_EQ(pool_.maxResident(), pool_.capacity());
    EXPECT_LE(pool_.maxResident(), pool_.capacity());
}

TEST_F(BufferPoolTest, DiscardOfUnpinnedFramesDecreasesResident) {
    for (std::uint32_t i = 0; i < 5; ++i)
        touch(i);
    ASSERT_EQ(pool_.resident(), 5u);
    pool_.discard(kT);
    EXPECT_EQ(pool_.resident(), 0u);
    EXPECT_EQ(pool_.maxResident(), 5u); // maksimum se ne smanjuje
}

TEST_F(BufferPoolTest, DiscardOnlyDecreasesResidentByThatTablesFrames) {
    io_.seed(K(0, 2), 0x20);
    touch(0, 1);
    touch(1, 1);
    touch(0, 2);
    ASSERT_EQ(pool_.resident(), 3u);
    pool_.discard(1);
    EXPECT_EQ(pool_.resident(), 1u);
}

TEST_F(BufferPoolTest, DiscardOfPinnedFrameDecreasesResidentOnlyOnLastUnpin) {
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0)); // dva pina na istom frameu
    touch(1);
    ASSERT_EQ(pool_.resident(), 2u); // po frameu, ne po pinu
    pool_.discard(kT);
    EXPECT_EQ(pool_.resident(), 1u); // 1 je odmah oslobođena, 0 je pinana
    a.release();
    EXPECT_EQ(pool_.resident(), 1u); // b još drži pin
    b.release();
    EXPECT_EQ(pool_.resident(), 0u); // tek sada
}

TEST_F(BufferPoolTest, TwoPinsOnSameFrameCountAsOneResident) {
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0));
    EXPECT_EQ(pool_.resident(), 1u);
    a.release();
    EXPECT_EQ(pool_.resident(), 1u);
    b.release();
    EXPECT_EQ(pool_.resident(), 1u); // nepinana, ali i dalje rezidentna
}

TEST_F(BufferPoolTest, FailingReadOnEmptyPoolDoesNotLeaveResidentRaised) {
    io_.fail_read.insert(K(0));
    for (int i = 0; i < 5; ++i) {
        EXPECT_THROW(pool_.fetch(K(0)), InternalError);
        EXPECT_EQ(pool_.resident(), 0u);
    }
    io_.fail_read.clear();
    EXPECT_NO_THROW(pool_.fetch(K(0)).release());
    EXPECT_EQ(pool_.resident(), 1u);
}

TEST_F(BufferPoolTest, FailingReadOnFullPoolDoesNotRaiseResidentAndPoolStaysUsable) {
    for (std::uint32_t i = 0; i < kCap; ++i)
        touch(i);
    ASSERT_EQ(pool_.resident(), kCap);
    io_.fail_read.insert(K(8));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_LE(pool_.resident(), kCap);
    EXPECT_EQ(pool_.resident(), kCap - 1); // žrtva je izbačena, a nova stranica nije ušla
    io_.fail_read.clear();
    EXPECT_NO_THROW(pool_.fetch(K(8)).release());
    EXPECT_EQ(pool_.resident(), kCap);
    EXPECT_LE(pool_.maxResident(), pool_.capacity());
}

TEST_F(BufferPoolTest, FailingVictimWriteKeepsVictimResident) {
    pool_.create(K(100)).release(); // prljava, najstarija
    for (std::uint32_t i = 1; i < kCap; ++i)
        touch(i);
    ASSERT_EQ(pool_.resident(), kCap);
    io_.fail_write.insert(K(100));
    for (int i = 0; i < 3; ++i) {
        EXPECT_THROW(pool_.fetch(K(8)), InternalError);
        EXPECT_EQ(pool_.resident(), kCap); // žrtva je ostala rezidentna
    }
    io_.fail_write.clear();
    EXPECT_NO_THROW(pool_.fetch(K(8)).release());
    EXPECT_EQ(pool_.resident(), kCap);
    EXPECT_EQ(pool_.maxResident(), kCap);
}

TEST_F(BufferPoolTest, CreateRaisesResidentAndKeepsInvariant) {
    for (std::uint32_t i = 0; i < kCap; ++i) {
        pool_.create(K(100 + i)).release();
        EXPECT_EQ(pool_.resident(), i + 1u);
    }
    for (std::uint32_t i = 0; i < 20; ++i) {
        pool_.create(K(200 + i)).release(); // izbacuje prljave žrtve
        EXPECT_EQ(pool_.resident(), pool_.capacity());
    }
    EXPECT_LE(pool_.maxResident(), pool_.capacity());
}

TEST_F(BufferPoolTest, CreateOnResidentPageDoesNotRaiseResident) {
    touch(0);
    pool_.create(K(0)).release();
    EXPECT_EQ(pool_.resident(), 1u);
}

TEST_F(BufferPoolTest, ExhaustedPoolKeepsResidentAtCapacity) {
    std::vector<PageHandle> pins;
    for (std::uint32_t i = 0; i < kCap; ++i)
        pins.push_back(pool_.fetch(K(i)));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_EQ(pool_.resident(), kCap);
    EXPECT_EQ(pool_.maxResident(), kCap);
}

TEST(BufferPoolProperty, ResidentNeverExceedsCapacityOverRandomOperations) {
    constexpr std::size_t kPoolCap = 16;
    constexpr std::uint32_t kPages = 200;
    constexpr int kOps = 20000;
    constexpr std::size_t kMaxHeld = 4;

    FakePageIO io;
    for (std::uint32_t i = 0; i < kPages; ++i)
        io.seed(K(i), static_cast<std::uint8_t>(i + 1));
    BufferPool pool(io, kPoolCap);

    // Vlastiti LCG: izlaz je identičan na svim platformama (std::distribution nije).
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    auto next = [&state]() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(state >> 33);
    };

    std::vector<PageHandle> held;
    std::size_t maxSeen = 0;
    int fetches = 0, creates = 0, unpins = 0, dirties = 0, discards = 0;

    for (int op = 0; op < kOps; ++op) {
        const std::uint32_t r = next() % 100;
        const std::uint32_t page = next() % kPages;
        if (r < 40) { // fetch
            if (held.size() < kMaxHeld)
                held.push_back(pool.fetch(K(page)));
            else
                pool.fetch(K(page)).release();
            ++fetches;
        } else if (r < 55) { // create
            if (held.size() < kMaxHeld)
                held.push_back(pool.create(K(page)));
            else
                pool.create(K(page)).release();
            ++creates;
        } else if (r < 80) { // unpin
            if (!held.empty()) {
                const std::size_t i = next() % held.size();
                held[i].release();
                held.erase(held.begin() + static_cast<std::ptrdiff_t>(i));
                ++unpins;
            }
        } else if (r < 97) { // markDirty
            if (!held.empty()) {
                held[next() % held.size()].markDirty();
                ++dirties;
            }
        } else { // povremeni discard
            pool.discard(kT);
            ++discards;
        }
        ASSERT_LE(pool.resident(), pool.capacity()) << "op " << op;
        ASSERT_LE(pool.maxResident(), pool.capacity()) << "op " << op;
        maxSeen = std::max(maxSeen, pool.resident());
    }
    held.clear();
    EXPECT_LE(pool.resident(), pool.capacity());
    EXPECT_LE(pool.maxResident(), pool.capacity());
    EXPECT_EQ(pool.maxResident(), maxSeen); // maxResident prati stvarni vrhunac
    EXPECT_EQ(pool.maxResident(), pool.capacity()) << "test mora doista napuniti pool";
    // Svi operacijski tipovi su stvarno izvršeni.
    EXPECT_GT(fetches, 0);
    EXPECT_GT(creates, 0);
    EXPECT_GT(unpins, 0);
    EXPECT_GT(dirties, 0);
    EXPECT_GT(discards, 0);

    pool.discard(kT);
    EXPECT_EQ(pool.resident(), 0u);
}

// --- integracija s pravim Pagerom ---------------------------------------------------------

class BufferPoolPagerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        dir_ = fs::temp_directory_path() /
               ("lusql_pool_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(dir_);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    static std::uint8_t pattern(std::uint32_t page, std::size_t i) {
        return static_cast<std::uint8_t>((page * 131 + i * 7 + 3) & 0xff);
    }
    static void fill(PageHandle& h, std::uint32_t page) {
        auto d = h.data();
        page::store32(d, 0, page);
        for (std::size_t i = 16; i < d.size(); ++i)
            d[i] = pattern(page, i);
    }
    static void expectContent(PageHandle& h, std::uint32_t page) {
        auto d = h.data();
        ASSERT_EQ(page::load32(d, 0), page);
        for (std::size_t i = 16; i < d.size(); ++i)
            ASSERT_EQ(d[i], pattern(page, i)) << "page " << page << " byte " << i;
    }

    fs::path dir_;
};

TEST_F(BufferPoolPagerTest, MorePagesThanPoolHoldsSurviveEvictionAndRefetch) {
    constexpr std::uint32_t kPages = 40; // 5x kapacitet
    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    for (std::uint32_t i = 0; i < kPages; ++i) {
        auto h = pool.create(K(i));
        fill(h, i);
    }
    // Poredak dohvata je obrnut, pa svaka stranica prolazi kroz izbacivanje.
    for (std::uint32_t i = kPages; i-- > 0;) {
        auto h = pool.fetch(K(i));
        expectContent(h, i);
    }
    pool.flush(kT);
    pager.sync(kT);
    EXPECT_EQ(pager.pageCount(kT), kPages);
}

TEST_F(BufferPoolPagerTest, ModifiedPagesRoundTripThroughEvictionAndDisk) {
    constexpr std::uint32_t kPages = 24;
    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    for (std::uint32_t i = 0; i < kPages; ++i) {
        auto h = pool.create(K(i));
        fill(h, i);
    }
    // Promijeni jedan bajt u svakoj drugoj stranici (fetch -> izmjena -> markDirty).
    for (std::uint32_t i = 0; i < kPages; i += 2) {
        auto h = pool.fetch(K(i));
        h.data()[2000] = 0xAB;
        h.markDirty();
    }
    for (std::uint32_t i = 0; i < kPages; ++i) {
        auto h = pool.fetch(K(i));
        if (i % 2 == 0) {
            EXPECT_EQ(h.data()[2000], 0xAB) << i;
            h.data()[2000] = pattern(i, 2000); // vrati radi usporedbe cijele stranice
        }
        expectContent(h, i);
    }
}

TEST_F(BufferPoolPagerTest, FlushedDataIsReadableByFreshPagerAndPool) {
    constexpr std::uint32_t kPages = 20;
    {
        Pager pager(dir_);
        BufferPool pool(pager, kCap);
        for (std::uint32_t i = 0; i < kPages; ++i) {
            auto h = pool.create(K(i));
            fill(h, i);
        }
        pool.flush(kT);
        pager.sync(kT);
    }
    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    ASSERT_EQ(pager.pageCount(kT), kPages);
    for (std::uint32_t i = 0; i < kPages; ++i) {
        auto h = pool.fetch(K(i));
        expectContent(h, i);
    }
}

TEST_F(BufferPoolPagerTest, DiscardedDirtyPageIsNotPersisted) {
    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    {
        auto h = pool.create(K(0));
        fill(h, 0);
    }
    pool.flush(kT);
    {
        auto h = pool.fetch(K(0));
        h.data()[500] = static_cast<std::uint8_t>(pattern(0, 500) ^ 0xFF);
        h.markDirty();
    }
    pool.discard(kT);
    auto h = pool.fetch(K(0));
    expectContent(h, 0);
}

TEST_F(BufferPoolPagerTest, PagerCorruptionSurfacesThroughFetchAndPoolStaysUsable) {
    Pager pager(dir_);
    BufferPool pool(pager, kCap);
    for (std::uint32_t i = 0; i < 3; ++i) {
        auto h = pool.create(K(i));
        fill(h, i);
    }
    pool.flush(kT);
    pool.discard(kT);
    // Stranica iza kraja datoteke -> corrupt; pool ostaje upotrebljiv.
    EXPECT_THROW(pool.fetch(K(3)), CorruptError);
    auto h = pool.fetch(K(1));
    expectContent(h, 1);
}

// ---- Korak 11b.4: brojači hits / misses / evictions i stats() ----

static_assert(noexcept(std::declval<const BufferPool&>().hits()));
static_assert(noexcept(std::declval<const BufferPool&>().misses()));
static_assert(noexcept(std::declval<const BufferPool&>().evictions()));
static_assert(noexcept(std::declval<const BufferPool&>().stats()));

TEST_F(BufferPoolTest, CountersStartAtZero) {
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.misses(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
    const PoolStats s = pool_.stats();
    EXPECT_EQ(s.capacity, kCap);
    EXPECT_EQ(s.resident, 0u);
    EXPECT_EQ(s.maxResident, 0u);
    EXPECT_EQ(s.dirty, 0u);
    EXPECT_EQ(s.hits, 0u);
    EXPECT_EQ(s.misses, 0u);
    EXPECT_EQ(s.evictions, 0u);
}

TEST_F(BufferPoolTest, FirstFetchIsMissSecondIsHit) {
    touch(0);
    EXPECT_EQ(pool_.misses(), 1u);
    EXPECT_EQ(pool_.hits(), 0u);
    touch(0);
    EXPECT_EQ(pool_.misses(), 1u);
    EXPECT_EQ(pool_.hits(), 1u);
    EXPECT_EQ(io_.reads(K(0)), 1);
    EXPECT_EQ(pool_.evictions(), 0u);
}

TEST_F(BufferPoolTest, HitOnPinnedPageIsCounted) {
    auto a = pool_.fetch(K(0));
    auto b = pool_.fetch(K(0));
    EXPECT_EQ(pool_.misses(), 1u);
    EXPECT_EQ(pool_.hits(), 1u);
}

TEST_F(BufferPoolTest, FillingThePoolIsMissesWithoutEvictions) {
    for (std::uint32_t i = 0; i < kCap; ++i)
        touch(i);
    EXPECT_EQ(pool_.misses(), kCap);
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
}

TEST_F(BufferPoolTest, CleanVictimIsCountedAsEviction) {
    for (std::uint32_t i = 0; i < kCap; ++i)
        touch(i);
    touch(8); // izbacuje stranicu 0
    EXPECT_EQ(pool_.evictions(), 1u);
    EXPECT_EQ(pool_.misses(), kCap + 1);
    EXPECT_EQ(io_.total_writes, 0);
    touch(0); // 0 je izbacena: opet miss, izbacuje 1
    EXPECT_EQ(pool_.evictions(), 2u);
    EXPECT_EQ(pool_.misses(), kCap + 2);
    EXPECT_EQ(pool_.hits(), 0u);
}

TEST_F(BufferPoolTest, DirtyVictimIsCountedAsEvictionAfterSuccessfulWrite) {
    for (std::uint32_t i = 0; i < kCap; ++i) {
        auto h = pool_.fetch(K(i));
        h.markDirty();
    }
    EXPECT_EQ(pool_.stats().dirty, kCap);
    touch(8);
    EXPECT_EQ(pool_.evictions(), 1u);
    EXPECT_EQ(io_.writes(K(0)), 1);
    EXPECT_EQ(pool_.stats().dirty, kCap - 1);
}

TEST_F(BufferPoolTest, CreateCountsNeitherHitNorMiss) {
    {
        auto h = pool_.create(K(50));
    }
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.misses(), 0u);
    {
        auto h = pool_.create(K(50)); // vec rezidentna stranica
    }
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.misses(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
}

TEST_F(BufferPoolTest, CreateThatEvictsCountsTheEviction) {
    for (std::uint32_t i = 0; i < kCap; ++i)
        touch(i);
    {
        auto h = pool_.create(K(50));
    }
    EXPECT_EQ(pool_.evictions(), 1u);
    EXPECT_EQ(pool_.misses(), kCap); // create nije dodao miss
    EXPECT_EQ(pool_.hits(), 0u);
}

TEST_F(BufferPoolTest, FailedReadCountsNeitherHitNorMiss) {
    io_.fail_read.insert(K(20));
    EXPECT_THROW(pool_.fetch(K(20)), InternalError);
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.misses(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
    EXPECT_EQ(pool_.resident(), 0u);
}

TEST_F(BufferPoolTest, FailedReadAfterVictimWasEvictedKeepsTheEviction) {
    for (std::uint32_t i = 0; i < kCap; ++i)
        touch(i);
    io_.fail_read.insert(K(20));
    EXPECT_THROW(pool_.fetch(K(20)), InternalError);
    // Žrtva je stvarno izbačena prije neuspjelog čitanja; miss se ne broji.
    EXPECT_EQ(pool_.evictions(), 1u);
    EXPECT_EQ(pool_.misses(), kCap);
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.resident(), kCap - 1);
}

TEST_F(BufferPoolTest, FailedVictimWriteIsNotAnEviction) {
    for (std::uint32_t i = 0; i < kCap; ++i) {
        auto h = pool_.fetch(K(i));
        if (i == 0)
            h.markDirty();
    }
    io_.fail_write.insert(K(0)); // 0 je najstarija i prljava
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_EQ(pool_.evictions(), 0u);
    EXPECT_EQ(pool_.misses(), kCap);
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.resident(), kCap);
    EXPECT_EQ(pool_.stats().dirty, 1u);
}

TEST_F(BufferPoolTest, ExhaustedPoolThrowsWithoutTouchingCounters) {
    std::vector<PageHandle> held;
    for (std::uint32_t i = 0; i < kCap; ++i)
        held.push_back(pool_.fetch(K(i)));
    EXPECT_THROW(pool_.fetch(K(8)), InternalError);
    EXPECT_EQ(pool_.misses(), kCap);
    EXPECT_EQ(pool_.hits(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
}

TEST_F(BufferPoolTest, DiscardIsNotAnEviction) {
    touch(0);
    touch(1);
    pool_.discard(kT);
    EXPECT_EQ(pool_.evictions(), 0u);
    EXPECT_EQ(pool_.resident(), 0u);
    EXPECT_EQ(pool_.misses(), 2u);
}

TEST_F(BufferPoolTest, DeferredDiscardOfPinnedPageIsNotAnEviction) {
    {
        auto h = pool_.fetch(K(0));
        h.markDirty();
        pool_.discard(kT);
        // Frame je odbačen, ali još pinan: ne smije se brojati kao dirty.
        const PoolStats s = pool_.stats();
        EXPECT_EQ(s.resident, 1u);
        EXPECT_EQ(s.dirty, 0u);
        EXPECT_EQ(s.evictions, 0u);
    } // unpin oslobađa frame
    EXPECT_EQ(pool_.resident(), 0u);
    EXPECT_EQ(pool_.evictions(), 0u);
    EXPECT_EQ(pool_.stats().dirty, 0u);
    EXPECT_EQ(io_.total_writes, 0);
}

TEST_F(BufferPoolTest, DirtyTracksMarkDirtyFlushAndCreate) {
    {
        auto a = pool_.fetch(K(0));
        auto b = pool_.fetch(K(1));
        auto c = pool_.create(K(50));
        b.markDirty();
        EXPECT_EQ(pool_.stats().dirty, 2u); // b i create (create je prljav)
    }
    pool_.flush(kT);
    EXPECT_EQ(pool_.stats().dirty, 0u);
    EXPECT_EQ(pool_.stats().resident, 3u);
}

TEST_F(BufferPoolTest, StatsAreConsistentWithAccessors) {
    for (std::uint32_t i = 0; i < 12; ++i)
        touch(i);
    touch(11);
    touch(5); // rezidentne su 4..11, pa je i ovo hit
    const PoolStats s = pool_.stats();
    EXPECT_EQ(s.capacity, pool_.capacity());
    EXPECT_EQ(s.resident, pool_.resident());
    EXPECT_EQ(s.maxResident, pool_.maxResident());
    EXPECT_EQ(s.hits, pool_.hits());
    EXPECT_EQ(s.misses, pool_.misses());
    EXPECT_EQ(s.evictions, pool_.evictions());
    EXPECT_EQ(s.capacity, kCap);
    EXPECT_EQ(s.maxResident, kCap);
    EXPECT_LE(s.resident, s.capacity);
    EXPECT_LE(s.maxResident, s.capacity);
    EXPECT_EQ(s.hits, 2u); // touch(11) i touch(5)
    EXPECT_EQ(s.misses, 12u);
    EXPECT_EQ(s.evictions, 4u);
}

// hits + misses == broj USPJEŠNIH fetch poziva, kroz mješoviti niz (uključujući neuspjele).
TEST_F(BufferPoolTest, HitsPlusMissesEqualsSuccessfulFetches) {
    io_.fail_read.insert(K(30));
    io_.fail_read.insert(K(31));
    std::uint64_t ok = 0;
    std::uint32_t x = 12345; // deterministički LCG
    for (int i = 0; i < 400; ++i) {
        x = x * 1664525u + 1013904223u;
        const std::uint32_t page = (x >> 16) % 34; // 0..33, uključuje 30 i 31
        try {
            auto h = pool_.fetch(K(page));
            ++ok;
            if ((x & 3u) == 0)
                h.markDirty();
        } catch (const LusqlError&) {
        }
        if (i % 50 == 49) {
            {
                auto c = pool_.create(K(100 + static_cast<std::uint32_t>(i)));
            } // ne ulazi u zbroj
            pool_.flush(kT);
            pool_.discard(100); // druga tablica bez stranica: no-op
        }
        ASSERT_EQ(pool_.hits() + pool_.misses(), ok) << "iteracija " << i;
        ASSERT_LE(pool_.resident(), kCap);
        ASSERT_LE(pool_.maxResident(), kCap);
    }
    EXPECT_GT(pool_.hits(), 0u);
    EXPECT_GT(pool_.misses(), 0u);
    EXPECT_GT(pool_.evictions(), 0u);
    EXPECT_GE(pool_.misses(), pool_.evictions());
}

} // namespace
} // namespace lusql
