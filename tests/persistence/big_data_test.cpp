// Podaci veći od memorije (§15, korak 11c.6): buffer pool od 16 stranica (64 KiB) i tablica koja
// na disku zauzima barem 50 puta toliko. Upiti, izmjene, brisanja i spajanja moraju davati
// ispravne rezultate, a pool nikad ne smije prijeći limit (maxResident <= 16), i nakon ponovnog
// otvaranja baze. evictions > 0 dokazuje da je pool stvarno bio pod pritiskom.
//
// Cijeli put ide kroz Engine::execute (parser -> executor -> PersistentStorage -> fsync). Ništa
// se ne gasi radi brzine.
#include "../unit/storage_factory.h"
#include "lusql/engine.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace lusql {
namespace {

namespace fs = std::filesystem;
using testutil::TempDir;

constexpr std::size_t kPool = 16;
constexpr std::int64_t kRows = 20000;
constexpr std::int64_t kGroups = 97;
constexpr std::size_t kPad = 170;

std::uint64_t tableBytes(const fs::path& dir) {
    std::uint64_t total = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() == ".tbl")
            total += static_cast<std::uint64_t>(e.file_size());
    }
    return total;
}

// Po vrijednosti: argument je obično privremeni Result iz e.execute(...).
RowSet rowsOf(const Result& r) {
    const auto* rs = std::get_if<RowSet>(&r);
    if (rs == nullptr) {
        ADD_FAILURE() << "očekivan RowSet";
        return {};
    }
    return *rs;
}

std::size_t affected(const Result& r) {
    const auto* a = std::get_if<Affected>(&r);
    if (a == nullptr) {
        ADD_FAILURE() << "očekivan Affected";
        return 0;
    }
    return static_cast<std::size_t>(a->count);
}

void expectOk(const Result& r, const std::string& what) {
    ASSERT_FALSE(std::holds_alternative<Error>(r)) << what << ": " << std::get<Error>(r).message;
}

class BigData : public ::testing::Test {
  protected:
    TempDir dir_; // prvi član: uništava se zadnji

    Engine open() {
        PersistentOptions opts;
        opts.poolPages = kPool;
        return Engine::persistent(dir_.path().string(), opts);
    }

    // Pool nikad ne prelazi limit; capacity je točno 16.
    static void expectPoolWithinLimit(Engine& e, const char* when) {
        const StorageStats st = e.storageStats();
        ASSERT_TRUE(st.pool.has_value()) << when;
        EXPECT_EQ(st.pool->capacity, kPool) << when;
        EXPECT_LE(st.pool->resident, kPool) << when;
        EXPECT_LE(st.pool->maxResident, kPool) << when;
    }

    static std::vector<std::int64_t> idsOf(const RowSet& rs) {
        std::vector<std::int64_t> out;
        for (const Row& r : rs.rows)
            out.push_back(std::get<std::int64_t>(r[0]));
        std::sort(out.begin(), out.end());
        return out;
    }
};

TEST_F(BigData, FiftyTimesLargerThanPoolGivesCorrectResultsAndNeverExceedsLimit) {
    std::vector<std::int64_t> grp(static_cast<std::size_t>(kRows)); // model: grp po id-u
    std::vector<bool> live(static_cast<std::size_t>(kRows), true);
    {
        Engine e = open();
        expectOk(e.execute("CREATE TABLE big (id INTEGER, grp INTEGER, txt TEXT)"), "create big");
        expectOk(e.execute("CREATE TABLE small (grp INTEGER, label TEXT)"), "create small");
        std::string sm = "INSERT INTO small VALUES ";
        for (std::int64_t g = 0; g < kGroups; ++g)
            sm += std::string(g ? "," : "") + "(" + std::to_string(g) + ",'g" + std::to_string(g) +
                  "')";
        expectOk(e.execute(sm), "insert small");

        // Indeksi prije punjenja: svaki insert ih održava.
        expectOk(e.execute("CREATE INDEX big_id ON big(id) USING BTREE"), "idx id");
        expectOk(e.execute("CREATE INDEX big_grp ON big(grp) USING HASH"), "idx grp");

        for (std::int64_t base = 0; base < kRows; base += 100) {
            std::string sql = "INSERT INTO big VALUES ";
            for (std::int64_t i = base; i < base + 100; ++i) {
                grp[static_cast<std::size_t>(i)] = i % kGroups;
                sql += std::string(i > base ? "," : "") + "(" + std::to_string(i) + "," +
                       std::to_string(i % kGroups) + ",'" + std::string(kPad, 'a') + "')";
            }
            const Result r = e.execute(sql);
            ASSERT_EQ(affected(r), 100u) << "base " << base;
        }
        expectPoolWithinLimit(e, "after load");

        // Podaci su stvarno >= 50x veći od poola (64 KiB).
        const std::uint64_t bytes = tableBytes(dir_.path());
        EXPECT_GE(bytes, std::uint64_t{50} * kPool * 4096) << "tablice na disku: " << bytes;

        // Cijeli scan: točan broj redaka i zbroj id-eva.
        {
            const RowSet& rs = rowsOf(e.execute("SELECT id FROM big"));
            ASSERT_EQ(rs.rows.size(), static_cast<std::size_t>(kRows));
            std::int64_t sum = 0;
            for (const Row& r : rs.rows)
                sum += std::get<std::int64_t>(r[0]);
            EXPECT_EQ(sum, kRows * (kRows - 1) / 2);
        }
        expectPoolWithinLimit(e, "after full scan");

        // Točkasti upit preko BTREE indeksa i raspon.
        EXPECT_EQ(idsOf(rowsOf(e.execute("SELECT id FROM big WHERE id = 12345"))),
                  (std::vector<std::int64_t>{12345}));
        EXPECT_EQ(idsOf(rowsOf(e.execute("SELECT id FROM big WHERE id >= 19990"))).size(), 10u);
        EXPECT_TRUE(rowsOf(e.execute("SELECT id FROM big WHERE id = 20000")).rows.empty());

        // Indeks naspram scana (OR sprječava korištenje indeksa): iste skupine.
        for (std::int64_t g : {0, 1, 50, 96}) {
            const std::string gs = std::to_string(g);
            const auto viaIndex = idsOf(rowsOf(e.execute("SELECT id FROM big WHERE grp = " + gs)));
            const auto viaScan = idsOf(
                rowsOf(e.execute("SELECT id FROM big WHERE grp = " + gs + " OR grp = " + gs)));
            EXPECT_EQ(viaIndex, viaScan) << "grp " << g;
            std::size_t expected = 0;
            for (std::int64_t i = 0; i < kRows; ++i)
                expected += grp[static_cast<std::size_t>(i)] == g;
            EXPECT_EQ(viaIndex.size(), expected) << "grp " << g;
        }
        expectPoolWithinLimit(e, "after index vs scan");

        // UPDATE: prvih 5000 redaka u grupu 0 (mijenja ključ hash indeksa).
        EXPECT_EQ(affected(e.execute("UPDATE big SET grp = 0 WHERE id < 5000")), 5000u);
        for (std::int64_t i = 0; i < 5000; ++i)
            grp[static_cast<std::size_t>(i)] = 0;
        // DELETE: svaki redak iz grupe 1.
        std::size_t del = 0;
        for (std::int64_t i = 0; i < kRows; ++i) {
            if (grp[static_cast<std::size_t>(i)] == 1) {
                live[static_cast<std::size_t>(i)] = false;
                ++del;
            }
        }
        EXPECT_EQ(affected(e.execute("DELETE FROM big WHERE grp = 1")), del);
        expectPoolWithinLimit(e, "after update+delete");

        std::size_t liveCount = 0;
        for (bool b : live)
            liveCount += b;
        EXPECT_EQ(rowsOf(e.execute("SELECT id FROM big")).rows.size(), liveCount);
        // grupa 0 preko indeksa i preko scana
        {
            std::size_t g0 = 0;
            for (std::int64_t i = 0; i < kRows; ++i)
                g0 += live[static_cast<std::size_t>(i)] && grp[static_cast<std::size_t>(i)] == 0;
            EXPECT_EQ(idsOf(rowsOf(e.execute("SELECT id FROM big WHERE grp = 0"))).size(), g0);
            EXPECT_EQ(
                idsOf(rowsOf(e.execute("SELECT id FROM big WHERE grp = 0 OR grp = 0"))).size(), g0);
        }
        // obrisana grupa se ne vraća ni preko indeksa ni preko scana
        EXPECT_TRUE(rowsOf(e.execute("SELECT id FROM big WHERE grp = 1")).rows.empty());
        EXPECT_TRUE(rowsOf(e.execute("SELECT id FROM big WHERE grp = 1 OR grp = 1")).rows.empty());

        // JOIN velike tablice s malom: svaki živi redak ima točno jedan par.
        {
            const RowSet& rs =
                rowsOf(e.execute("SELECT b.id, s.label FROM big b JOIN small s ON b.grp = s.grp"));
            EXPECT_EQ(rs.rows.size(), liveCount);
        }
        expectPoolWithinLimit(e, "after join");

        // Pool je stvarno bio pod pritiskom.
        const StorageStats st = e.storageStats();
        ASSERT_TRUE(st.pool.has_value());
        EXPECT_GT(st.pool->evictions, 0u);
        EXPECT_EQ(st.pool->maxResident, kPool); // punjenje je popunilo pool do limita, ne preko
    }

    // Ponovno otvaranje: isti podaci, indeksi se grade skeniranjem uz isti mali pool.
    {
        Engine e = open();
        std::size_t liveCount = 0;
        for (bool b : live)
            liveCount += b;
        EXPECT_EQ(rowsOf(e.execute("SELECT id FROM big")).rows.size(), liveCount);
        EXPECT_EQ(idsOf(rowsOf(e.execute("SELECT id FROM big WHERE id = 12345"))),
                  (std::vector<std::int64_t>{12345}));
        EXPECT_TRUE(rowsOf(e.execute("SELECT id FROM big WHERE grp = 1")).rows.empty());
        expectPoolWithinLimit(e, "after reopen");
    }
}

} // namespace
} // namespace lusql
