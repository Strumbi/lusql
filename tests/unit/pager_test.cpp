// Testovi Pagera (korak 11b.1): stranični I/O po (table, page_id) nad pravim datotekama.
#include "storage/pager.h"

#include "lusql/error.h"
#include "storage/db_dir.h"

#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

namespace lusql {
namespace {

namespace fs = std::filesystem;

constexpr TableId kT = 7;

// Stranica s page_id u headeru (bajtovi 0..3) i determinističkim uzorkom u tijelu.
page::PageBuffer makePage(std::uint32_t page_id, std::uint8_t seed = 1) {
    page::PageBuffer p{};
    for (std::size_t i = 16; i < p.size(); ++i)
        p[i] = static_cast<std::uint8_t>((i * 31 + seed) & 0xff);
    page::store32(p, 0, page_id);
    return p;
}

class PagerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        dir_ = fs::temp_directory_path() /
               ("lusql_pager_" + std::to_string(::getpid()) + "_" + info->name());
        fs::remove_all(dir_);
        fs::create_directories(dir_);
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    fs::path file(TableId t = kT) const { return dir_ / dbdir::tableFileName(t); }

    // Poruka CorruptError-a iz fn-a; prazno ako ništa nije bačeno.
    template <class F> std::string corruptMessage(F&& fn) {
        try {
            fn();
        } catch (const CorruptError& e) {
            return e.what();
        }
        return {};
    }

    fs::path dir_;
};

TEST_F(PagerTest, WriteThenReadRoundTrip) {
    Pager pager(dir_);
    auto in = makePage(0);
    pager.write(kT, 0, in);
    page::PageBuffer out{};
    pager.read(kT, 0, out);
    EXPECT_EQ(in, out); // write žigosa checksum u predani buffer, pa su identični
}

TEST_F(PagerTest, WriteStampsChecksumIntoCallerBuffer) {
    Pager pager(dir_);
    auto in = makePage(0);
    EXPECT_FALSE(page::verifyChecksum(in));
    pager.write(kT, 0, in);
    EXPECT_TRUE(page::verifyChecksum(in));
}

TEST_F(PagerTest, MultiplePagesKeepTheirOwnContent) {
    Pager pager(dir_);
    for (std::uint32_t i = 0; i < 5; ++i) {
        auto p = makePage(i, static_cast<std::uint8_t>(i + 10));
        pager.write(kT, i, p);
    }
    EXPECT_EQ(pager.pageCount(kT), 5u);
    for (std::uint32_t i = 0; i < 5; ++i) {
        page::PageBuffer out{};
        pager.read(kT, i, out);
        auto expect = makePage(i, static_cast<std::uint8_t>(i + 10));
        page::stampChecksum(expect);
        EXPECT_EQ(out, expect) << "page " << i;
    }
}

TEST_F(PagerTest, OverwriteReplacesContent) {
    Pager pager(dir_);
    auto a = makePage(0, 1);
    pager.write(kT, 0, a);
    auto b = makePage(0, 2);
    pager.write(kT, 0, b);
    page::PageBuffer out{};
    pager.read(kT, 0, out);
    EXPECT_EQ(out, b);
    EXPECT_EQ(pager.pageCount(kT), 1u);
}

TEST_F(PagerTest, TablesAreSeparateFiles) {
    Pager pager(dir_);
    auto a = makePage(0, 1);
    auto b = makePage(0, 2);
    pager.write(1, 0, a);
    pager.write(2, 0, b);
    EXPECT_TRUE(fs::exists(file(1)));
    EXPECT_TRUE(fs::exists(file(2)));
    page::PageBuffer out{};
    pager.read(2, 0, out);
    EXPECT_EQ(out, b);
}

TEST_F(PagerTest, PageCountIsZeroForMissingFile) {
    Pager pager(dir_);
    EXPECT_EQ(pager.pageCount(kT), 0u);
    EXPECT_FALSE(fs::exists(file())); // upit ne stvara datoteku
}

TEST_F(PagerTest, PageCountIsOneAfterWritingPageZero) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    EXPECT_EQ(pager.pageCount(kT), 1u);
    EXPECT_EQ(fs::file_size(file()), page::kPageSize);
}

TEST_F(PagerTest, PageCountPicksUpExistingFileFromNewPager) {
    {
        Pager w(dir_);
        auto p0 = makePage(0);
        auto p1 = makePage(1);
        w.write(kT, 0, p0);
        w.write(kT, 1, p1);
    }
    Pager r(dir_);
    EXPECT_EQ(r.pageCount(kT), 2u);
    page::PageBuffer out{};
    r.read(kT, 1, out);
    EXPECT_EQ(page::load32(out, 0), 1u);
}

TEST_F(PagerTest, BitFlipInPageIsBadChecksum) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    {
        std::fstream f(file(), std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(100);
        char c = 0;
        f.seekg(100);
        f.get(c);
        f.seekp(100);
        f.put(static_cast<char>(c ^ 0x01));
    }
    page::PageBuffer out{};
    const auto msg = corruptMessage([&] { pager.read(kT, 0, out); });
    EXPECT_NE(msg.find("table 7 page 0: bad checksum"), std::string::npos) << msg;
}

TEST_F(PagerTest, BitFlipThrowsCorruptErrorType) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    {
        std::fstream f(file(), std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(4000);
        f.put('\x5a');
    }
    page::PageBuffer out{};
    EXPECT_THROW(pager.read(kT, 0, out), CorruptError);
}

TEST_F(PagerTest, PageStoredUnderOtherPageIdIsMismatch) {
    Pager pager(dir_);
    auto p0 = makePage(0);
    auto p1 = makePage(1);
    pager.write(kT, 0, p0);
    pager.write(kT, 1, p1);
    // Ručno prepiši bajtove stranice 0 (s valjanim checksumom) preko stranice 1.
    {
        std::fstream f(file(), std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(static_cast<std::streamoff>(page::kPageSize));
        f.write(reinterpret_cast<const char*>(p0.data()), static_cast<std::streamsize>(p0.size()));
    }
    page::PageBuffer out{};
    const auto msg = corruptMessage([&] { pager.read(kT, 1, out); });
    EXPECT_NE(msg.find("table 7 page 1: page_id mismatch"), std::string::npos) << msg;
    // Stranica 0 je i dalje ispravna.
    EXPECT_NO_THROW(pager.read(kT, 0, out));
}

TEST_F(PagerTest, FileSizeNotMultipleOfPageSizeIsCorrupt) {
    {
        std::ofstream f(file(), std::ios::binary);
        f << std::string(page::kPageSize + 1, 'x');
    }
    Pager pager(dir_);
    const auto msg = corruptMessage([&] { (void)pager.pageCount(kT); });
    EXPECT_NE(msg.find("table 7: file size not a multiple of page size"), std::string::npos) << msg;
}

TEST_F(PagerTest, ReadBeyondEndOfFileIsCorrupt) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    page::PageBuffer out{};
    const auto msg = corruptMessage([&] { pager.read(kT, 1, out); });
    EXPECT_NE(msg.find("table 7 page 1: page beyond end of file"), std::string::npos) << msg;
}

TEST_F(PagerTest, ReadFromMissingFileIsBeyondEnd) {
    Pager pager(dir_);
    page::PageBuffer out{};
    const auto msg = corruptMessage([&] { pager.read(kT, 0, out); });
    EXPECT_NE(msg.find("table 7 page 0: page beyond end of file"), std::string::npos) << msg;
}

TEST_F(PagerTest, ReadOfPartialLastPageIsBeyondEndOrSizeCorrupt) {
    // Datoteka od 1.5 stranice: pageCount je corrupt, a read druge stranice ne smije uspjeti.
    {
        std::ofstream f(file(), std::ios::binary);
        f << std::string(page::kPageSize + page::kPageSize / 2, 'x');
    }
    Pager pager(dir_);
    page::PageBuffer out{};
    EXPECT_THROW(pager.read(kT, 1, out), CorruptError);
}

TEST_F(PagerTest, AllZeroPageInFileHoleFailsRead) {
    Pager pager(dir_);
    auto p = makePage(2);
    pager.write(kT, 2, p); // stranice 0 i 1 su rupa od nula
    EXPECT_EQ(pager.pageCount(kT), 3u);
    page::PageBuffer out{};
    for (std::uint32_t hole : {0u, 1u}) {
        const auto msg = corruptMessage([&] { pager.read(kT, hole, out); });
        EXPECT_NE(msg.find("page " + std::to_string(hole) + ": bad checksum"), std::string::npos)
            << msg;
    }
    EXPECT_NO_THROW(pager.read(kT, 2, out));
}

TEST_F(PagerTest, TruncateShrinksPageCount) {
    Pager pager(dir_);
    for (std::uint32_t i = 0; i < 3; ++i) {
        auto p = makePage(i);
        pager.write(kT, i, p);
    }
    pager.truncate(kT, 1);
    EXPECT_EQ(pager.pageCount(kT), 1u);
    EXPECT_EQ(fs::file_size(file()), page::kPageSize);
    page::PageBuffer out{};
    EXPECT_NO_THROW(pager.read(kT, 0, out));
    EXPECT_THROW(pager.read(kT, 1, out), CorruptError);
}

TEST_F(PagerTest, TruncateToZeroRemovesFile) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    ASSERT_TRUE(fs::exists(file()));
    pager.truncate(kT, 0);
    EXPECT_FALSE(fs::exists(file()));
    EXPECT_EQ(pager.pageCount(kT), 0u);
}

TEST_F(PagerTest, TruncateOfMissingFileIsNoOp) {
    Pager pager(dir_);
    EXPECT_NO_THROW(pager.truncate(kT, 1));
    EXPECT_FALSE(fs::exists(file()));
}

TEST_F(PagerTest, RemoveDeletesFileAndAllowsRecreate) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    pager.remove(kT);
    EXPECT_FALSE(fs::exists(file()));
    EXPECT_EQ(pager.pageCount(kT), 0u);
    auto q = makePage(0, 9);
    pager.write(kT, 0, q);
    EXPECT_TRUE(fs::exists(file()));
    page::PageBuffer out{};
    pager.read(kT, 0, out);
    EXPECT_EQ(out, q);
}

TEST_F(PagerTest, RemoveOfMissingFileIsNotAnError) {
    Pager pager(dir_);
    EXPECT_NO_THROW(pager.remove(kT));
    EXPECT_NO_THROW(pager.remove(kT)); // i drugi put
}

TEST_F(PagerTest, SyncAfterWriteSucceeds) {
    Pager pager(dir_);
    auto p = makePage(0);
    pager.write(kT, 0, p);
    EXPECT_NO_THROW(pager.sync(kT));
    EXPECT_NO_THROW(pager.sync(kT)); // ponovljeni sync (dir više nije prljav)
}

TEST_F(PagerTest, SyncOfUnknownTableIsHarmless) {
    Pager pager(dir_);
    EXPECT_NO_THROW(pager.sync(kT));
}

TEST_F(PagerTest, DataSurvivesPagerRecreationAfterSync) {
    auto p = makePage(0, 5);
    {
        Pager pager(dir_);
        pager.write(kT, 0, p);
        pager.sync(kT);
    }
    Pager again(dir_);
    page::PageBuffer out{};
    again.read(kT, 0, out);
    EXPECT_EQ(out, p);
}

} // namespace
} // namespace lusql
