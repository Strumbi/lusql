// Testovi rollback journala (korak 11c.2): bajtni format, discard/abandon, replay (redoslijed
// PAGE -> FILE_SIZE, idempotentnost, odrezan rep, loš checksum, korupcija) nad pravim datotekama.
#include "storage/journal.h"

#include "lusql/error.h"
#include "storage/db_dir.h"
#include "storage/pager.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace lusql {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

constexpr TableId kT = 7;
constexpr std::size_t kPage = page::kPageSize;
constexpr std::size_t kHdr = 16;
constexpr std::size_t kFileSizeRec = 24;
constexpr std::size_t kPageRec = 4120;

// Neovisna implementacija formata (little-endian, FNV-1a 64), da test ne ovisi o kodu koji testira.
std::uint64_t fnv(const std::uint8_t* p, std::size_t n) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

void put(Bytes& b, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i)
        b.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xff));
}

Bytes header(std::uint16_t version = 1, std::uint16_t pageSize = 4096) {
    Bytes b{'L', 'U', 'S', 'Q', 'L', 'J', 'N', 'L'};
    put(b, version, 2);
    put(b, pageSize, 2);
    put(b, 0, 4);
    return b;
}

// Zapis s ispravnim checksumom; payload_len se može zadati odvojeno od stvarnog payloada.
Bytes record(std::uint8_t type, TableId table, std::uint32_t value, const Bytes& payload,
             std::uint32_t declaredLen) {
    Bytes b;
    b.push_back(type);
    put(b, 0, 3);
    put(b, table, 4);
    put(b, value, 4);
    put(b, declaredLen, 4);
    b.insert(b.end(), payload.begin(), payload.end());
    put(b, fnv(b.data(), b.size()), 8);
    return b;
}

Bytes fileSizeRec(TableId t, std::uint32_t pages) {
    return record(1, t, pages, {}, 0);
}

Bytes pageRec(TableId t, std::uint32_t id, const page::PageBuffer& p) {
    return record(2, t, id, Bytes(p.begin(), p.end()), static_cast<std::uint32_t>(kPage));
}

Bytes concat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts)
        out.insert(out.end(), p.begin(), p.end());
    return out;
}

Bytes readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void writeAll(const fs::path& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

page::PageBuffer makePage(std::uint32_t page_id, std::uint8_t seed) {
    page::PageBuffer p{};
    for (std::size_t i = 16; i < p.size(); ++i)
        p[i] = static_cast<std::uint8_t>((i * 31 + seed) & 0xff);
    page::store32(p, 0, page_id);
    page::stampChecksum(p);
    return p;
}

class JournalTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        dir_ = fs::temp_directory_path() /
               ("lusql_journal_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(dir_);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    fs::path jpath() const { return dir_ / dbdir::kJournalFile; }
    fs::path tbl(TableId t = kT) const { return dir_ / dbdir::tableFileName(t); }

    // Tablica s n stranica (seed), s vraćenim originalima.
    std::vector<page::PageBuffer> makeTable(std::uint32_t n, std::uint8_t seed, TableId t = kT) {
        Pager pager(dir_);
        std::vector<page::PageBuffer> out;
        for (std::uint32_t i = 0; i < n; ++i) {
            auto p = makePage(i, seed);
            pager.write(t, i, p);
            out.push_back(p);
        }
        pager.sync(t);
        return out;
    }

    // Prepiše stranice 0..n-1 novim sadržajem (simulira izmjene naredbe).
    void overwritePages(std::uint32_t n, std::uint8_t seed, TableId t = kT) {
        Pager pager(dir_);
        for (std::uint32_t i = 0; i < n; ++i) {
            auto p = makePage(i, seed);
            pager.write(t, i, p);
        }
        pager.sync(t);
    }

    page::PageBuffer readPage(std::uint32_t id, TableId t = kT) {
        Pager pager(dir_);
        page::PageBuffer p{};
        pager.read(t, id, p);
        return p;
    }

    std::uint64_t tblSize(TableId t = kT) const { return fs::file_size(tbl(t)); }

    void replay() {
        Pager pager(dir_);
        Journal::replay(dir_, pager);
    }

    std::string corruptMessage() {
        try {
            replay();
        } catch (const CorruptError& e) {
            return e.what();
        }
        return {};
    }

    fs::path dir_;
};

// ---- bajtni format ----

TEST_F(JournalTest, ConstructorTouchesNothingOnDisk) {
    Journal j(dir_);
    EXPECT_FALSE(j.active());
    EXPECT_FALSE(fs::exists(jpath()));
    j.syncIfDirty(); // bez zapisa: no-op
    j.discard();     // bez aktivnog journala: no-op
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, FileSizeRecordBytesAreExact) {
    {
        Journal j(dir_);
        j.recordFileSize(kT, 3);
        EXPECT_TRUE(j.active());
        j.syncIfDirty();
        j.abandon();
    }
    const Bytes b = readAll(jpath());
    ASSERT_EQ(b.size(), kHdr + kFileSizeRec);

    // Header doslovno.
    const Bytes expectedHeader{'L',  'U',  'S',  'Q',  'L',  'J',  'N',  'L',
                               0x01, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00};
    EXPECT_EQ(Bytes(b.begin(), b.begin() + kHdr), expectedHeader);

    // Zapis: type 1, 3 nule, table, value, payload_len 0, checksum.
    const Bytes expectedRec{0x01, 0, 0, 0, 0x07, 0, 0, 0, 0x03, 0, 0, 0, 0, 0, 0, 0};
    EXPECT_EQ(Bytes(b.begin() + kHdr, b.begin() + kHdr + 16), expectedRec);
    EXPECT_EQ(b, concat({header(), fileSizeRec(kT, 3)}));
}

TEST_F(JournalTest, PageRecordBytesAreExact) {
    const auto orig = makePage(5, 3);
    {
        Journal j(dir_);
        j.recordPage(kT, 5, orig);
        j.syncIfDirty();
        j.abandon();
    }
    const Bytes b = readAll(jpath());
    ASSERT_EQ(b.size(), kHdr + kPageRec);
    EXPECT_EQ(b[kHdr], 0x02);
    EXPECT_EQ(b[kHdr + 1], 0);
    EXPECT_EQ(b[kHdr + 2], 0);
    EXPECT_EQ(b[kHdr + 3], 0);
    // payload_len = 4096 = 0x00001000 little-endian.
    EXPECT_EQ(b[kHdr + 12], 0x00);
    EXPECT_EQ(b[kHdr + 13], 0x10);
    EXPECT_EQ(b[kHdr + 14], 0x00);
    EXPECT_EQ(b[kHdr + 15], 0x00);
    EXPECT_TRUE(std::equal(orig.begin(), orig.end(), b.begin() + kHdr + 16));
    EXPECT_EQ(b, concat({header(), pageRec(kT, 5, orig)}));
}

TEST_F(JournalTest, RecordsAreAppendedInOrderAfterSingleHeader) {
    const auto p0 = makePage(0, 1);
    const auto p1 = makePage(1, 2);
    {
        Journal j(dir_);
        j.recordFileSize(kT, 2);
        j.recordPage(kT, 0, p0);
        j.recordPage(kT, 1, p1);
        j.recordFileSize(9, 0);
        j.syncIfDirty();
        j.abandon();
    }
    EXPECT_EQ(readAll(jpath()), concat({header(), fileSizeRec(kT, 2), pageRec(kT, 0, p0),
                                        pageRec(kT, 1, p1), fileSizeRec(9, 0)}));
}

TEST_F(JournalTest, DiscardDeletesFileAndJournalIsReusable) {
    Journal j(dir_);
    j.recordFileSize(kT, 2);
    j.syncIfDirty();
    ASSERT_TRUE(fs::exists(jpath()));
    j.discard();
    EXPECT_FALSE(j.active());
    EXPECT_FALSE(fs::exists(jpath()));
    j.discard(); // drugi put: no-op

    // Ponovna uporaba: nova datoteka, novi header, bez ostataka starih zapisa.
    j.recordFileSize(kT, 5);
    EXPECT_TRUE(j.active());
    j.syncIfDirty();
    j.abandon();
    EXPECT_EQ(readAll(jpath()), concat({header(), fileSizeRec(kT, 5)}));
}

TEST_F(JournalTest, AbandonKeepsFileAndDeactivates) {
    Journal j(dir_);
    j.recordFileSize(kT, 2);
    j.syncIfDirty();
    j.abandon();
    EXPECT_FALSE(j.active());
    EXPECT_TRUE(fs::exists(jpath()));
    j.abandon(); // idempotentno
    EXPECT_TRUE(fs::exists(jpath()));
}

TEST_F(JournalTest, DestructorDoesNotDeleteJournal) {
    {
        Journal j(dir_);
        j.recordFileSize(kT, 2);
        j.syncIfDirty();
    }
    EXPECT_TRUE(fs::exists(jpath())); // trajnost ne ovisi o destruktorima
}

// ---- replay: osnovno ----

TEST_F(JournalTest, ReplayWithoutJournalIsNoOp) {
    const auto orig = makeTable(2, 1);
    const Bytes before = readAll(tbl());
    EXPECT_NO_THROW(replay());
    EXPECT_EQ(readAll(tbl()), before);
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, ReplayRestoresOriginalPagesAndTruncatesToFileSize) {
    const auto orig = makeTable(3, 1);
    {
        Journal j(dir_);
        j.recordFileSize(kT, 3);
        j.recordPage(kT, 0, orig[0]);
        j.recordPage(kT, 2, orig[2]);
        j.syncIfDirty();
        j.abandon();
    }
    // Naredba: izmijenila stranice 0 i 2 i dodala 3 i 4.
    {
        Pager pager(dir_);
        for (std::uint32_t i : {0u, 2u, 3u, 4u}) {
            auto p = makePage(i, 9);
            pager.write(kT, i, p);
        }
        pager.sync(kT);
    }
    ASSERT_EQ(tblSize(), 5 * kPage);

    replay();

    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(tblSize(), 3 * kPage);
    EXPECT_EQ(readPage(0), orig[0]);
    EXPECT_EQ(readPage(1), orig[1]); // nije journalirana, nije mijenjana
    EXPECT_EQ(readPage(2), orig[2]);
}

TEST_F(JournalTest, ReplayAppliesPagesBeforeFileSizeTruncate) {
    // Zapis PAGE s page_id == FILE_SIZE (točno na granici rezanja). Pravi pisac takav zapis ne
    // stvara (nove stranice nemaju original), ali je to jedini slučaj u kojem se razlikuju
    // redoslijedi: PAGE pa truncate daje 2 stranice, truncate pa PAGE bi dao 3 (stranica 2 bi
    // "preživjela" rezanje).
    makeTable(4, 1);
    const auto boundary = makePage(2, 5);
    {
        Journal j(dir_);
        j.recordFileSize(kT, 2);
        j.recordPage(kT, 2, boundary);
        j.syncIfDirty();
        j.abandon();
    }
    replay();
    EXPECT_EQ(tblSize(), 2 * kPage);
}

TEST_F(JournalTest, ReplayOrderIsIndependentOfRecordOrderInFile) {
    // FILE_SIZE ispred PAGE u datoteci: replay ipak najprije primjenjuje sve PAGE.
    const auto orig = makeTable(3, 1);
    overwritePages(3, 9);
    const auto boundary = makePage(3, 5);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 3), pageRec(kT, 1, orig[1]),
                              pageRec(kT, 3, boundary)}));
    replay();
    EXPECT_EQ(tblSize(), 3 * kPage);
    EXPECT_EQ(readPage(1), orig[1]);
}

TEST_F(JournalTest, FileSizeZeroDeletesTableFile) {
    const auto orig = makeTable(2, 1);
    {
        Journal j(dir_);
        j.recordFileSize(kT, 0); // tablica nije postojala na početku naredbe
        j.syncIfDirty();
        j.abandon();
    }
    ASSERT_TRUE(fs::exists(tbl()));
    replay();
    EXPECT_FALSE(fs::exists(tbl()));
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, FileSizeZeroWithPageRecordsStillDeletesFile) {
    const auto orig = makeTable(2, 1);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 0), pageRec(kT, 0, orig[0])}));
    replay();
    EXPECT_FALSE(fs::exists(tbl()));
}

TEST_F(JournalTest, FirstFileSizeRecordPerTableWins) {
    makeTable(5, 1);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 2), fileSizeRec(kT, 4)}));
    replay();
    EXPECT_EQ(tblSize(), 2 * kPage);

    fs::remove(tbl());
    makeTable(5, 1);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 3), fileSizeRec(kT, 1)}));
    replay();
    EXPECT_EQ(tblSize(), 3 * kPage);

    // Prvi je 0: datoteka se briše, kasniji veći ne vraća ništa.
    fs::remove(tbl());
    makeTable(5, 1);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 0), fileSizeRec(kT, 4)}));
    replay();
    EXPECT_FALSE(fs::exists(tbl()));
}

TEST_F(JournalTest, FileSizeRecordsAreIndependentPerTable) {
    makeTable(5, 1, 1);
    makeTable(5, 1, 2);
    writeAll(jpath(), concat({header(), fileSizeRec(1, 2), fileSizeRec(2, 4)}));
    replay();
    EXPECT_EQ(tblSize(1), 2 * kPage);
    EXPECT_EQ(tblSize(2), 4 * kPage);
}

TEST_F(JournalTest, PageRecordForMissingTableFileIsSkipped) {
    const auto p = makePage(0, 1);
    writeAll(jpath(), concat({header(), pageRec(9, 0, p), fileSizeRec(9, 2)}));
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(tbl(9))); // nije stvorena iz zraka
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, FileSizeNeverGrowsFile) {
    makeTable(2, 1);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 5)}));
    replay();
    EXPECT_EQ(tblSize(), 2 * kPage);
}

// ---- idempotentnost ----

TEST_F(JournalTest, ReplayTwiceOnSameJournalGivesSameResult) {
    const auto orig = makeTable(3, 1);
    const Bytes jbytes =
        concat({header(), fileSizeRec(kT, 3), pageRec(kT, 0, orig[0]), pageRec(kT, 2, orig[2])});
    writeAll(jpath(), jbytes);
    overwritePages(5, 9);

    replay();
    const Bytes afterFirst = readAll(tbl());
    EXPECT_FALSE(fs::exists(jpath()));

    // Isti journal ponovno (pad usred oporavka prije brisanja journala) nad već vraćenim stanjem.
    writeAll(jpath(), jbytes);
    replay();
    EXPECT_EQ(readAll(tbl()), afterFirst);
    EXPECT_FALSE(fs::exists(jpath()));

    // I nad ponovno "pokvarenom" datotekom daje isto stanje.
    writeAll(jpath(), jbytes);
    overwritePages(5, 9);
    replay();
    EXPECT_EQ(readAll(tbl()), afterFirst);
}

// ---- odrezan rep, header, checksum ----

TEST_F(JournalTest, TruncatedTailAppliesCompleteRecordsOnly) {
    const auto orig = makeTable(4, 1);
    overwritePages(4, 9);
    const Bytes full =
        concat({header(), fileSizeRec(kT, 4), pageRec(kT, 0, orig[0]), pageRec(kT, 1, orig[1]),
                pageRec(kT, 2, orig[2]), pageRec(kT, 3, orig[3])});
    Bytes cut(full.begin(), full.end() - 100);
    writeAll(jpath(), cut);

    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(readPage(0), orig[0]);
    EXPECT_EQ(readPage(1), orig[1]);
    EXPECT_EQ(readPage(2), orig[2]);
    EXPECT_EQ(readPage(3), makePage(3, 9)); // zadnji zapis je odrezan, pa nije primijenjen
}

TEST_F(JournalTest, EveryTruncationPointIsAccepted) {
    const auto orig = makeTable(3, 1);
    const Bytes full = concat({header(), fileSizeRec(kT, 3), pageRec(kT, 0, orig[0]),
                               pageRec(kT, 1, orig[1]), pageRec(kT, 2, orig[2])});
    // Kraj svakog zapisa.
    const std::size_t end0 = kHdr + kFileSizeRec;
    const std::size_t end1 = end0 + kPageRec;
    const std::size_t end2 = end1 + kPageRec;
    const std::size_t end3 = end2 + kPageRec;
    ASSERT_EQ(full.size(), end3);

    std::vector<std::size_t> cuts;
    for (std::size_t c = 0; c <= end0 + 30; ++c)
        cuts.push_back(c);
    for (std::size_t c = end0; c < end3; c += 211)
        cuts.push_back(c);
    for (std::size_t e : {end1, end2, end3}) {
        for (std::size_t d : {0u, 1u, 7u, 8u, 9u, 16u}) {
            if (e >= d)
                cuts.push_back(e - d);
        }
    }

    for (std::size_t c : cuts) {
        SCOPED_TRACE("cut=" + std::to_string(c));
        fs::remove(tbl());
        makeTable(3, 1);
        overwritePages(3, 9);
        // Prošireno naredbom.
        {
            Pager pager(dir_);
            auto p = makePage(3, 9);
            pager.write(kT, 3, p);
        }
        writeAll(jpath(), Bytes(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(c)));

        ASSERT_NO_THROW(replay());
        EXPECT_FALSE(fs::exists(jpath()));

        const bool sizeApplied = c >= end0;
        EXPECT_EQ(tblSize(), (sizeApplied ? 3u : 4u) * kPage);
        EXPECT_EQ(readPage(0) == orig[0], c >= end1);
        EXPECT_EQ(readPage(1) == orig[1], c >= end2);
        EXPECT_EQ(readPage(2) == orig[2], c >= end3);
    }
}

TEST_F(JournalTest, TruncatedOrMissingHeaderJustDeletesJournal) {
    makeTable(2, 1);
    const Bytes before = readAll(tbl());

    writeAll(jpath(), Bytes{}); // prazna datoteka
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));

    writeAll(jpath(), Bytes{'L', 'U', 'S', 'Q', 'L', 'J'}); // odrezan header
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));

    const Bytes h = header();
    writeAll(jpath(), Bytes(h.begin(), h.begin() + 15)); // 15 od 16 bajtova
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));

    EXPECT_EQ(readAll(tbl()), before);
}

TEST_F(JournalTest, BadMagicJustDeletesJournal) {
    makeTable(2, 1);
    Bytes h = header();
    h[0] = 'X';
    writeAll(jpath(), concat({h, fileSizeRec(kT, 1)}));
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(tblSize(), 2 * kPage); // sadržaj journala nije primijenjen
}

TEST_F(JournalTest, BadChecksumIsEndOfReadingNotCorruption) {
    const auto orig = makeTable(4, 1);
    overwritePages(4, 9);
    Bytes full = concat({header(), fileSizeRec(kT, 4), pageRec(kT, 0, orig[0]),
                         pageRec(kT, 1, orig[1]), pageRec(kT, 2, orig[2])});
    // Okreni bajt u payloadu trećeg zapisa (PAGE 1).
    const std::size_t rec1Start = kHdr + kFileSizeRec + kPageRec;
    full[rec1Start + 16 + 10] ^= 0xff;
    writeAll(jpath(), full);

    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(jpath()));
    EXPECT_EQ(readPage(0), orig[0]);        // prije lošeg zapisa: primijenjen
    EXPECT_EQ(readPage(1), makePage(1, 9)); // loš zapis
    EXPECT_EQ(readPage(2), makePage(2, 9)); // iza lošeg zapisa: ne čita se dalje
    EXPECT_EQ(tblSize(), 4 * kPage);
}

TEST_F(JournalTest, BadChecksumInFirstRecordAppliesNothing) {
    makeTable(3, 1);
    Bytes full = concat({header(), fileSizeRec(kT, 1)});
    full.back() ^= 0x01; // zadnji bajt checksuma
    writeAll(jpath(), full);
    EXPECT_NO_THROW(replay());
    EXPECT_EQ(tblSize(), 3 * kPage);
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, GarbageRecordHeaderWithHugeLengthIsEndOfReading) {
    makeTable(3, 1);
    Bytes full = concat({header(), fileSizeRec(kT, 2)});
    Bytes junk;
    junk.push_back(2);
    put(junk, 0, 3);
    put(junk, kT, 4);
    put(junk, 0, 4);
    put(junk, 0xffffffffULL, 4); // payload_len veći od ostatka datoteke
    full.insert(full.end(), junk.begin(), junk.end());
    writeAll(jpath(), full);
    EXPECT_NO_THROW(replay());
    EXPECT_EQ(tblSize(), 2 * kPage);
}

// ---- korupcija ----

TEST_F(JournalTest, UnsupportedVersionIsCorruptAndJournalStays) {
    makeTable(2, 1);
    writeAll(jpath(), concat({header(2, 4096), fileSizeRec(kT, 1)}));
    const std::string msg = corruptMessage();
    EXPECT_NE(msg.find("journal: unsupported version"), std::string::npos) << msg;
    EXPECT_TRUE(fs::exists(jpath())); // korumpiran journal ostaje za dijagnostiku
    EXPECT_EQ(tblSize(), 2 * kPage);
}

TEST_F(JournalTest, UnsupportedPageSizeIsCorrupt) {
    makeTable(2, 1);
    writeAll(jpath(), concat({header(1, 8192), fileSizeRec(kT, 1)}));
    const std::string msg = corruptMessage();
    EXPECT_NE(msg.find("journal: unsupported page size"), std::string::npos) << msg;
    EXPECT_TRUE(fs::exists(jpath()));
    EXPECT_EQ(tblSize(), 2 * kPage);
}

TEST_F(JournalTest, VersionAndPageSizeErrorsHaveCorruptKind) {
    makeTable(1, 1);
    writeAll(jpath(), header(9, 4096));
    try {
        replay();
        FAIL() << "očekivan CorruptError";
    } catch (const LusqlError& e) {
        EXPECT_EQ(e.kind(), ErrorKind::Corrupt);
    }
}

TEST_F(JournalTest, ValidChecksumButUnknownTypeIsBadRecord) {
    const auto orig = makeTable(3, 1);
    overwritePages(3, 9);
    // Prije lošeg zapisa je valjan PAGE: ništa se ne smije primijeniti (provjera prije primjene).
    writeAll(jpath(), concat({header(), pageRec(kT, 0, orig[0]), record(3, kT, 0, {}, 0)}));
    const std::string msg = corruptMessage();
    EXPECT_NE(msg.find("journal: bad record"), std::string::npos) << msg;
    EXPECT_TRUE(fs::exists(jpath()));
    EXPECT_EQ(readPage(0), makePage(0, 9));
}

TEST_F(JournalTest, ValidChecksumButTypeZeroIsBadRecord) {
    makeTable(1, 1);
    writeAll(jpath(), concat({header(), record(0, kT, 0, {}, 0)}));
    EXPECT_NE(corruptMessage().find("journal: bad record"), std::string::npos);
}

TEST_F(JournalTest, FileSizeWithPayloadIsBadRecord) {
    makeTable(2, 1);
    writeAll(jpath(), concat({header(), record(1, kT, 1, Bytes{1, 2, 3, 4}, 4)}));
    EXPECT_NE(corruptMessage().find("journal: bad record"), std::string::npos);
    EXPECT_EQ(tblSize(), 2 * kPage);
}

TEST_F(JournalTest, PageWithWrongPayloadLengthIsBadRecord) {
    makeTable(2, 1);
    writeAll(jpath(), concat({header(), record(2, kT, 0, Bytes(10, 0xab), 10)}));
    EXPECT_NE(corruptMessage().find("journal: bad record"), std::string::npos);

    // Duža od stranice: također neispravno.
    writeAll(jpath(), concat({header(), record(2, kT, 0, Bytes(kPage + 8, 0xab),
                                               static_cast<std::uint32_t>(kPage + 8))}));
    EXPECT_NE(corruptMessage().find("journal: bad record"), std::string::npos);

    // Prazan payload za PAGE.
    writeAll(jpath(), concat({header(), record(2, kT, 0, {}, 0)}));
    EXPECT_NE(corruptMessage().find("journal: bad record"), std::string::npos);
}

// ---- djelomična zadnja stranica .tbl ----

TEST_F(JournalTest, ReplayRepairsPartialLastTablePage) {
    const auto orig = makeTable(1, 1);
    // Pad usred proširenja: iza jedne cijele stranice stoji 100 bajtova.
    {
        std::ofstream f(tbl(), std::ios::binary | std::ios::app);
        const Bytes junk(100, 0xcd);
        f.write(reinterpret_cast<const char*>(junk.data()),
                static_cast<std::streamsize>(junk.size()));
    }
    ASSERT_EQ(tblSize(), kPage + 100);
    {
        Pager pager(dir_);
        auto p = makePage(0, 9);
        pager.write(kT, 0, p);
    }
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 1), pageRec(kT, 0, orig[0])}));

    EXPECT_NO_THROW(replay());
    EXPECT_EQ(tblSize(), kPage);
    EXPECT_EQ(readPage(0), orig[0]);
    EXPECT_FALSE(fs::exists(jpath()));
}

TEST_F(JournalTest, ReplayRepairsPartialPageWhenOnlyFileSizeIsJournaled) {
    makeTable(2, 1);
    {
        std::ofstream f(tbl(), std::ios::binary | std::ios::app);
        const Bytes junk(100, 0xcd);
        f.write(reinterpret_cast<const char*>(junk.data()),
                static_cast<std::streamsize>(junk.size()));
    }
    ASSERT_EQ(tblSize(), 2 * kPage + 100);
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 2)}));
    EXPECT_NO_THROW(replay());
    EXPECT_EQ(tblSize(), 2 * kPage);
}

TEST_F(JournalTest, ReplayDeletesPartialFileWhenTableDidNotExist) {
    writeAll(tbl(), Bytes(kPage + 100, 0xee));
    writeAll(jpath(), concat({header(), fileSizeRec(kT, 0)}));
    EXPECT_NO_THROW(replay());
    EXPECT_FALSE(fs::exists(tbl()));
}

} // namespace
} // namespace lusql
