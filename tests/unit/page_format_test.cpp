// Testovi formata stranice (korak 11a.2): header, SlottedPage, validate, checksum.
#include "storage/page_format.h"

#include "lusql/error.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace lusql {
namespace {

using namespace page;

constexpr TableId kTable = 7;
constexpr std::uint32_t kPage = 3;

std::vector<std::uint8_t> bytes(std::size_t len, std::uint8_t fill) {
    return std::vector<std::uint8_t>(len, fill);
}

// Stranica s tri zapisa: A(10 x 0xA1), B(20 x 0xB2), C(30 x 0xC3).
struct Fixture {
    PageBuffer buf{};
    Fixture() {
        SlottedPage::init(PageBytes(buf), kPage);
        SlottedPage sp{PageBytes(buf)};
        sp.insert(bytes(10, 0xA1), kLive);
        sp.insert(bytes(20, 0xB2), kLive);
        sp.insert(bytes(30, 0xC3), kLive);
    }
    SlottedPage sp() { return SlottedPage(PageBytes(buf)); }
};

void expectCorrupt(const PageBuffer& buf, const std::string& needle) {
    try {
        SlottedPage(PageBytes(const_cast<PageBuffer&>(buf))).validate(kTable, kPage);
        FAIL() << "validate nije bacio; očekivano: " << needle;
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
        EXPECT_NE(std::string(e.what()).find(needle), std::string::npos) << e.what();
    }
}

// ---- konstante i helperi ----

TEST(PageFormat, Constants) {
    EXPECT_EQ(kPageSize, 4096u);
    EXPECT_EQ(kHeaderSize, 16u);
    EXPECT_EQ(kSlotSize, 6u);
    EXPECT_EQ(kMinAlloc, 6u);
    EXPECT_EQ(kMaxRecord, 4074u);
    EXPECT_EQ(kTypeMeta, 1);
    EXPECT_EQ(kTypeData, 2);
    EXPECT_EQ(kLive, 0);
    EXPECT_EQ(kDeleted, 1);
    EXPECT_EQ(kForwarded, 2);
    EXPECT_EQ(kMoved, 4);
}

TEST(PageFormat, AllocSize) {
    EXPECT_EQ(allocSize(0), 0u);
    EXPECT_EQ(allocSize(1), 6u);
    EXPECT_EQ(allocSize(5), 6u);
    EXPECT_EQ(allocSize(6), 6u);
    EXPECT_EQ(allocSize(7), 7u);
    EXPECT_EQ(allocSize(4074), 4074u);
}

TEST(PageFormat, LittleEndianLoadStore) {
    std::vector<std::uint8_t> b(16, 0);
    store16(b, 0, 0x1234);
    EXPECT_EQ(b[0], 0x34);
    EXPECT_EQ(b[1], 0x12);
    store32(b, 2, 0xA1B2C3D4u);
    EXPECT_EQ(b[2], 0xD4);
    EXPECT_EQ(b[5], 0xA1);
    store64(b, 6, 0x0102030405060708ull);
    EXPECT_EQ(b[6], 0x08);
    EXPECT_EQ(b[13], 0x01);
    EXPECT_EQ(load16(b, 0), 0x1234);
    EXPECT_EQ(load32(b, 2), 0xA1B2C3D4u);
    EXPECT_EQ(load64(b, 6), 0x0102030405060708ull);
}

// ---- točan bajtni izgled ----

TEST(PageFormat, EmptyDataPageHeaderBytes) {
    PageBuffer buf{};
    buf.fill(0xFF); // init mora nulirati
    SlottedPage::init(PageBytes(buf), 7);
    EXPECT_EQ(load32(buf, 0), 7u);
    EXPECT_EQ(buf[4], 2);
    EXPECT_EQ(buf[5], 0);
    EXPECT_EQ(load16(buf, 6), 0);
    EXPECT_EQ(load16(buf, 8), 4096);
    EXPECT_EQ(load16(buf, 10), 0);
    EXPECT_EQ(load32(buf, 12), 0u);
    for (std::size_t i = 16; i < kPageSize; ++i)
        ASSERT_EQ(buf[i], 0) << i;
}

TEST(PageFormat, OneRecordExactByteLayout) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), 7);
    SlottedPage sp{PageBytes(buf)};
    std::vector<std::uint8_t> rec = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    EXPECT_EQ(sp.insert(rec, kLive), 0);

    EXPECT_EQ(load32(buf, 0), 7u);        // page_id
    EXPECT_EQ(buf[4], 2);                 // page_type
    EXPECT_EQ(buf[5], 0);                 // rezervirano
    EXPECT_EQ(load16(buf, 6), 1);         // slot_count
    EXPECT_EQ(load16(buf, 8), 4096 - 10); // free_space_ptr
    EXPECT_EQ(load16(buf, 10), 0);        // frag_bytes
    EXPECT_EQ(load32(buf, 12), 0u);       // checksum još nije upisan
    // slot 0 na offsetu 16
    EXPECT_EQ(load16(buf, 16), 4086); // offset
    EXPECT_EQ(load16(buf, 18), 10);   // length
    EXPECT_EQ(buf[20], kLive);        // flags
    EXPECT_EQ(buf[21], 0);            // rezervirano
    // zapis na kraju stranice
    for (std::size_t i = 0; i < 10; ++i)
        EXPECT_EQ(buf[4086 + i], rec[i]);
    // sve ostalo nule
    for (std::size_t i = 22; i < 4086; ++i)
        ASSERT_EQ(buf[i], 0) << i;
}

TEST(PageFormat, MetaPageLayout) {
    PageBuffer buf{};
    buf.fill(0xEE);
    initMeta(PageBytes(buf), 0, 9);
    EXPECT_EQ(load32(buf, 0), 0u);
    EXPECT_EQ(buf[4], kTypeMeta);
    EXPECT_EQ(std::string(buf.begin() + 16, buf.begin() + 24), "LUSQLTBL");
    EXPECT_EQ(load16(buf, 24), 1);
    EXPECT_EQ(load16(buf, 26), 4096);
    EXPECT_EQ(load32(buf, 28), 9u);
    EXPECT_EQ(load64(buf, 32), 0u);
    for (std::size_t i = 40; i < kPageSize; ++i)
        ASSERT_EQ(buf[i], 0) << i;
    EXPECT_TRUE(metaValid(buf, 9));
    EXPECT_FALSE(metaValid(buf, 8)); // tuđi table_id
    setMetaLiveRows(PageBytes(buf), 123456789012ull);
    EXPECT_EQ(metaLiveRows(buf), 123456789012ull);
    EXPECT_EQ(load64(buf, 32), 123456789012ull);
}

TEST(PageFormat, MetaValidRejectsEachBadField) {
    auto fresh = [] {
        PageBuffer b{};
        initMeta(PageBytes(b), 0, 9);
        return b;
    };
    {
        auto b = fresh();
        b[16] = 'X';
        EXPECT_FALSE(metaValid(b, 9)); // magic
    }
    {
        auto b = fresh();
        store16(b, 24, 2);
        EXPECT_FALSE(metaValid(b, 9)); // verzija
    }
    {
        auto b = fresh();
        store16(b, 26, 8192);
        EXPECT_FALSE(metaValid(b, 9)); // veličina stranice
    }
    {
        auto b = fresh();
        b[4] = kTypeData;
        EXPECT_FALSE(metaValid(b, 9)); // tip
    }
    {
        auto b = fresh();
        store32(b, 0, 1);
        EXPECT_FALSE(metaValid(b, 9)); // page_id != 0
    }
    PageBuffer zeros{};
    EXPECT_FALSE(metaValid(zeros, 9));
}

// ---- punjenje, tombstone, kompakcija ----

TEST(SlottedPage, FillsFromEndTowardsStart) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), 1);
    SlottedPage sp{PageBytes(buf)};
    std::size_t n = 0;
    while (sp.canInsert(100)) {
        const auto idx = sp.insert(bytes(100, static_cast<std::uint8_t>(n + 1)), kLive);
        EXPECT_EQ(idx, n);
        EXPECT_EQ(sp.slot(n).offset, 4096 - 100 * (n + 1));
        ++n;
    }
    // (4096-16) / (100+6) = 38.49
    EXPECT_EQ(n, 38u);
    EXPECT_EQ(sp.slotCount(), 38);
    EXPECT_EQ(sp.freePtr(), 4096 - 3800);
    EXPECT_EQ(sp.freeSpace(), 4080u - 38 * 106);
    EXPECT_NO_THROW(sp.validate(1, 1));
    for (std::size_t i = 0; i < n; ++i) {
        const auto r = sp.record(i);
        ASSERT_EQ(r.size(), 100u);
        EXPECT_EQ(r[0], i + 1);
    }
    // točna granica: preostalo 52 = alloc + 6
    EXPECT_TRUE(sp.canInsert(46));
    EXPECT_FALSE(sp.canInsert(47));
}

TEST(SlottedPage, MaxRecordFitsExactlyAndOneMoreDoesNot) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), 1);
    SlottedPage sp{PageBytes(buf)};
    EXPECT_FALSE(sp.canInsert(kMaxRecord + 1));
    ASSERT_TRUE(sp.canInsert(kMaxRecord));
    sp.insert(bytes(kMaxRecord, 0x5A), kLive);
    EXPECT_EQ(sp.freeSpace(), 0u);
    EXPECT_EQ(sp.freePtr(), kHeaderSize + kSlotSize);
    EXPECT_NO_THROW(sp.validate(1, 1));
    EXPECT_FALSE(sp.canInsert(1));
}

TEST(SlottedPage, TinyRecordOccupiesMinAlloc) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), 1);
    SlottedPage sp{PageBytes(buf)};
    sp.insert(bytes(2, 0x11), kLive);
    EXPECT_EQ(sp.freePtr(), 4096 - 6);
    EXPECT_EQ(sp.slot(0).length, 2);
    EXPECT_EQ(sp.record(0).size(), 2u);
    EXPECT_EQ(buf[4090 + 2], 0); // dopuna alokacije je nula
    EXPECT_NO_THROW(sp.validate(1, 1));
}

TEST(SlottedPage, MarkDeletedKeepsSlotCountAndMakesTombstone) {
    Fixture f;
    auto sp = f.sp();
    sp.markDeleted(1);
    EXPECT_EQ(sp.slotCount(), 3);
    const Slot s = sp.slot(1);
    EXPECT_EQ(s.offset, 0);
    EXPECT_EQ(s.length, 0);
    EXPECT_EQ(s.flags, kDeleted);
    EXPECT_EQ(sp.fragBytes(), 20);
    // ostali slotovi netaknuti
    EXPECT_EQ(sp.slot(0).length, 10);
    EXPECT_EQ(sp.slot(2).length, 30);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
    // novi insert dobiva NOVI slot, tombstone se ne reciklira
    EXPECT_EQ(sp.insert(bytes(5, 1), kLive), 3);
    EXPECT_EQ(sp.slot(1).flags, kDeleted);
}

TEST(SlottedPage, CompactKeepsIndexesPacksInSlotOrderAndZeroesGap) {
    Fixture f;
    auto sp = f.sp();
    sp.markDeleted(1);
    // Zaostali "smeće" bajt u praznini mora nestati.
    f.buf[200] = 0x77;
    sp.compact();
    EXPECT_EQ(sp.slotCount(), 3);
    EXPECT_EQ(sp.fragBytes(), 0);
    // Pakiranje u redoslijedu slotova: slot 0 uz kraj stranice, pa slot 2.
    EXPECT_EQ(sp.slot(0).offset, 4096 - 10);
    EXPECT_EQ(sp.slot(2).offset, 4096 - 10 - 30);
    EXPECT_EQ(sp.freePtr(), 4096 - 40);
    EXPECT_EQ(sp.slot(1).flags, kDeleted);
    EXPECT_EQ(sp.slot(1).offset, 0);
    const auto a = sp.record(0);
    const auto c = sp.record(2);
    EXPECT_TRUE(std::all_of(a.begin(), a.end(), [](auto x) { return x == 0xA1; }));
    EXPECT_TRUE(std::all_of(c.begin(), c.end(), [](auto x) { return x == 0xC3; }));
    // praznina [kraj slotova, free_ptr) je sve nula
    for (std::size_t i = kHeaderSize + 3 * kSlotSize; i < sp.freePtr(); ++i)
        ASSERT_EQ(f.buf[i], 0) << i;
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, CompactIsDeterministicRegardlessOfHistory) {
    // Dvije različite povijesti koje vode do istog logičkog sadržaja daju iste bajtove.
    Fixture a;
    {
        auto sp = a.sp();
        sp.markDeleted(0);
        sp.compact();
    }
    PageBuffer b{};
    SlottedPage::init(PageBytes(b), kPage);
    SlottedPage sb{PageBytes(b)};
    sb.insert(bytes(10, 0xA1), kLive);
    sb.insert(bytes(20, 0xB2), kLive);
    sb.insert(bytes(30, 0xC3), kLive);
    sb.markDeleted(0);
    sb.compact();
    EXPECT_EQ(a.buf, b);
}

TEST(SlottedPage, CompactOnPageWithoutFragmentationIsNoOp) {
    Fixture f;
    const PageBuffer before = f.buf;
    f.sp().compact();
    EXPECT_EQ(f.buf, before);
}

// ---- update ----

TEST(SlottedPage, UpdateShrinkInPlaceAddsFrag) {
    Fixture f;
    auto sp = f.sp();
    const auto off = sp.slot(1).offset;
    ASSERT_TRUE(sp.canUpdate(1, 12));
    sp.update(1, bytes(12, 0xDD));
    EXPECT_EQ(sp.slot(1).offset, off);
    EXPECT_EQ(sp.slot(1).length, 12);
    EXPECT_EQ(sp.fragBytes(), 8);
    EXPECT_EQ(sp.slotCount(), 3);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, UpdateShrinkBelowMinAllocCountsAlloc) {
    Fixture f;
    auto sp = f.sp();
    sp.update(0, bytes(3, 0xEE)); // alloc 10 -> 6
    EXPECT_EQ(sp.slot(0).length, 3);
    EXPECT_EQ(sp.fragBytes(), 4);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, UpdateGrowWithoutCompactionUsesFreeSpace) {
    Fixture f;
    auto sp = f.sp();
    sp.update(0, bytes(50, 0xEE));
    EXPECT_EQ(sp.slot(0).length, 50);
    EXPECT_EQ(sp.slotCount(), 3);
    EXPECT_EQ(sp.fragBytes(), 10); // stari zapis je frag
    const auto r = sp.record(0);
    EXPECT_TRUE(std::all_of(r.begin(), r.end(), [](auto x) { return x == 0xEE; }));
    EXPECT_EQ(sp.record(1)[0], 0xB2);
    EXPECT_EQ(sp.record(2)[0], 0xC3);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, UpdateGrowThatNeedsCompactionKeepsEverythingElse) {
    // Napuni stranicu, obriši srednje zapise, pa uvećaj prvi preko praznine koja je u fragu.
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), kPage);
    SlottedPage sp{PageBytes(buf)};
    for (int i = 0; i < 38; ++i)
        sp.insert(bytes(100, static_cast<std::uint8_t>(i + 1)), kLive);
    for (int i = 10; i < 20; ++i)
        sp.markDeleted(static_cast<std::size_t>(i));
    EXPECT_EQ(sp.fragBytes(), 1000);
    EXPECT_FALSE(sp.canInsert(200)); // slobodni prostor je samo 52
    ASSERT_TRUE(sp.canUpdate(0, 300));
    sp.update(0, bytes(300, 0x99));
    EXPECT_EQ(sp.slotCount(), 38);
    EXPECT_EQ(sp.slot(0).length, 300);
    EXPECT_EQ(sp.record(0)[299], 0x99);
    for (int i = 1; i < 38; ++i) {
        if (i >= 10 && i < 20) {
            EXPECT_EQ(sp.slot(static_cast<std::size_t>(i)).flags, kDeleted);
            continue;
        }
        const auto r = sp.record(static_cast<std::size_t>(i));
        ASSERT_EQ(r.size(), 100u);
        EXPECT_EQ(r[0], i + 1) << i;
    }
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, CanUpdateBoundaries) {
    Fixture f;
    auto sp = f.sp();
    EXPECT_FALSE(sp.canUpdate(0, 0));
    EXPECT_FALSE(sp.canUpdate(0, kMaxRecord + 1));
    // slobodno = 4080 - 3*6 - 60 = 4002; zapis 0 ima alloc 10, pa maksimum je 4012
    EXPECT_TRUE(sp.canUpdate(0, 4012));
    EXPECT_FALSE(sp.canUpdate(0, 4013));
}

// ---- forward ----

TEST(SlottedPage, SetForwardBecomesSixByteForwarded) {
    Fixture f;
    auto sp = f.sp();
    const auto off = sp.slot(1).offset;
    sp.setForward(1, 0x01020304u, 0x0506);
    const Slot s = sp.slot(1);
    EXPECT_EQ(s.flags, kForwarded);
    EXPECT_EQ(s.length, 6);
    EXPECT_EQ(s.offset, off);
    EXPECT_EQ(sp.fragBytes(), 14); // 20 - 6
    const auto t = sp.forwardTarget(1);
    EXPECT_EQ(t.first, 0x01020304u);
    EXPECT_EQ(t.second, 0x0506);
    EXPECT_EQ(load32(f.buf, off), 0x01020304u);
    EXPECT_EQ(load16(f.buf, off + 4), 0x0506);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, SetForwardOnMovedKeepsFlagRulesValid) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), kPage);
    SlottedPage sp{PageBytes(buf)};
    sp.insert(bytes(40, 1), kMoved);
    EXPECT_EQ(sp.slot(0).flags, kMoved);
    sp.setForward(0, 9, 1);
    EXPECT_EQ(sp.slot(0).flags, kForwarded);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

TEST(SlottedPage, MarkDeletedOnForwardedFreesSixBytes) {
    Fixture f;
    auto sp = f.sp();
    sp.setForward(1, 9, 1);
    sp.markDeleted(1);
    EXPECT_EQ(sp.fragBytes(), 20);
    EXPECT_EQ(sp.slot(1).flags, kDeleted);
    EXPECT_NO_THROW(sp.validate(kTable, kPage));
}

// ---- validate ----

TEST(SlottedPageValidate, AcceptsEmptyAndFixture) {
    PageBuffer buf{};
    SlottedPage::init(PageBytes(buf), kPage);
    EXPECT_NO_THROW(SlottedPage(PageBytes(buf)).validate(kTable, kPage));
    Fixture f;
    EXPECT_NO_THROW(f.sp().validate(kTable, kPage));
}

TEST(SlottedPageValidate, RejectsWrongPageId) {
    Fixture f;
    store32(f.buf, 0, 4);
    expectCorrupt(f.buf, "page_id");
}

TEST(SlottedPageValidate, RejectsWrongPageType) {
    Fixture f;
    f.buf[4] = kTypeMeta;
    expectCorrupt(f.buf, "bad header");
}

TEST(SlottedPageValidate, RejectsOverlappingRecords) {
    Fixture f;
    // slot 1 pomaknut tako da zadire u zapis slota 2
    Slot s1 = f.sp().slot(1);
    store16(f.buf, 16 + 6 * 1, static_cast<std::uint16_t>(s1.offset + 5));
    expectCorrupt(f.buf, "bad slot");
}

TEST(SlottedPageValidate, RejectsRecordOutsidePage) {
    Fixture f;
    store16(f.buf, 16, 4090); // offset 4090 + alloc 10 > 4096
    expectCorrupt(f.buf, "bad slot 0");
}

TEST(SlottedPageValidate, RejectsRecordBelowFreePtr) {
    Fixture f;
    store16(f.buf, 16, 100); // zapis u prostoru koji je deklariran slobodnim
    expectCorrupt(f.buf, "bad slot 0");
}

TEST(SlottedPageValidate, RejectsInvalidFlags) {
    for (std::uint8_t bad : {3, 5, 6, 8, 0x80, 0xFF}) {
        Fixture f;
        f.buf[16 + 4] = bad;
        expectCorrupt(f.buf, "bad slot 0");
    }
}

TEST(SlottedPageValidate, RejectsDeletedWithNonZeroLength) {
    Fixture f;
    f.sp().markDeleted(1);
    store16(f.buf, 16 + 6 * 1 + 2, 5);
    expectCorrupt(f.buf, "bad slot 1");
}

TEST(SlottedPageValidate, RejectsForwardedWithWrongLength) {
    Fixture f;
    f.sp().setForward(1, 9, 1);
    store16(f.buf, 16 + 6 * 1 + 2, 7);
    expectCorrupt(f.buf, "bad slot 1");
}

TEST(SlottedPageValidate, RejectsLiveWithZeroLength) {
    Fixture f;
    store16(f.buf, 16 + 6 * 1 + 2, 0);
    expectCorrupt(f.buf, "bad slot 1");
}

TEST(SlottedPageValidate, RejectsFragBytesThatDoNotAddUp) {
    // Σalloc + frag_bytes == 4096 - free_space_ptr
    Fixture f;
    ASSERT_EQ(f.sp().fragBytes(), 0);
    store16(f.buf, 10, 1);
    expectCorrupt(f.buf, "bad header");

    Fixture g;
    g.sp().markDeleted(1);
    ASSERT_EQ(g.sp().fragBytes(), 20);
    store16(g.buf, 10, 19);
    expectCorrupt(g.buf, "bad header");
    store16(g.buf, 10, 21);
    expectCorrupt(g.buf, "bad header");
    store16(g.buf, 10, 20);
    EXPECT_NO_THROW(g.sp().validate(kTable, kPage));
}

TEST(SlottedPageValidate, RejectsFreePtrInconsistentWithRecords) {
    Fixture f;
    store16(f.buf, 8, 4096 - 59); // zapisi zauzimaju 60, pa zapis C viri ispod free_ptr
    expectCorrupt(f.buf, "bad slot 2");
    store16(f.buf, 8, 4096 - 61);
    expectCorrupt(f.buf, "bad header");
}

TEST(SlottedPageValidate, RejectsSlotArrayOutsidePage) {
    Fixture f;
    store16(f.buf, 6, 0xFFFF);
    expectCorrupt(f.buf, "bad header");
}

TEST(SlottedPageValidate, RejectsFreePtrAboveEndOrInsideSlotArray) {
    Fixture f;
    store16(f.buf, 8, 4097);
    expectCorrupt(f.buf, "bad header");
    store16(f.buf, 8, 20); // unutar niza slotova (16 + 18 = 34)
    expectCorrupt(f.buf, "bad header");
}

// ---- checksum ----

// Neovisna FNV-1a-32 (offset basis 0x811c9dc5, prime 0x01000193) nad proizvoljnim bajtovima.
std::uint32_t fnv1a32(const std::uint8_t* data, std::size_t n) {
    std::uint32_t h = 0x811c9dc5u;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 0x01000193u;
    }
    return h;
}

std::uint32_t fnv1a32(const std::string& s) {
    return fnv1a32(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
}

std::uint32_t referenceFnv(const PageBuffer& p) {
    std::uint32_t h = 0x811c9dc5u;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const std::uint8_t b = (i >= 12 && i < 16) ? 0 : p[i];
        h ^= b;
        h *= 0x01000193u;
    }
    return h;
}

// Sidro: objavljeni FNV-1a-32 vektori. computeChecksum prima samo cijelu stranicu, pa se
// ovdje usidruje pomoćna reimplementacija, koju zatim koriste testovi nad stranicom.
TEST(PageChecksum, ReferenceImplementationMatchesPublishedFnv1a32Vectors) {
    EXPECT_EQ(fnv1a32(""), 0x811c9dc5u);
    EXPECT_EQ(fnv1a32("a"), 0xe40c292cu);
    EXPECT_EQ(fnv1a32("foobar"), 0xbf9cf968u);
}

// Stranica kojoj su svi bajtovi osim prvih n nule: referenceFnv mora biti isti bajt-niz FNV
// kao opća fnv1a32 nad cijelom stranicom s nulama na 12..15 (veže stranični oblik na vektore).
TEST(PageChecksum, PageReferenceEqualsGenericFnvOverZeroedPage) {
    Fixture f;
    PageBuffer z = f.buf;
    for (std::size_t i = 12; i < 16; ++i)
        z[i] = 0;
    EXPECT_EQ(referenceFnv(f.buf), fnv1a32(z.data(), z.size()));
    EXPECT_EQ(computeChecksum(f.buf), fnv1a32(z.data(), z.size()));
}

TEST(PageChecksum, MatchesFnv1a32WithChecksumFieldZeroed) {
    Fixture f;
    EXPECT_EQ(computeChecksum(f.buf), referenceFnv(f.buf));
    stampChecksum(PageBytes(f.buf));
    EXPECT_EQ(load32(f.buf, 12), referenceFnv(f.buf)); // i dalje računato s poljem = 0
}

TEST(PageChecksum, StampThenVerifyPasses) {
    Fixture f;
    stampChecksum(PageBytes(f.buf));
    EXPECT_TRUE(verifyChecksum(f.buf));
    // idempotentno
    const PageBuffer copy = f.buf;
    stampChecksum(PageBytes(f.buf));
    EXPECT_EQ(f.buf, copy);
}

TEST(PageChecksum, EveryFlippedByteIsDetectedInSample) {
    Fixture f;
    stampChecksum(PageBytes(f.buf));
    for (std::size_t i : {0u, 4u, 6u, 12u, 15u, 16u, 21u, 100u, 4000u, 4095u}) {
        PageBuffer c = f.buf;
        c[i] ^= 0x01;
        EXPECT_FALSE(verifyChecksum(c)) << "bajt " << i;
    }
}

TEST(PageChecksum, ZeroPageFails) {
    PageBuffer zeros{};
    EXPECT_FALSE(verifyChecksum(zeros));
}

TEST(PageChecksum, MetaPageRoundTrip) {
    PageBuffer m{};
    initMeta(PageBytes(m), 0, 5);
    stampChecksum(PageBytes(m));
    EXPECT_TRUE(verifyChecksum(m));
    setMetaLiveRows(PageBytes(m), 1); // izmjena bez novog stampa
    EXPECT_FALSE(verifyChecksum(m));
    stampChecksum(PageBytes(m));
    EXPECT_TRUE(verifyChecksum(m));
}

} // namespace
} // namespace lusql
