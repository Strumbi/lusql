// Engine::storageStats() (korak 11b.4): in-memory bez poola, pomaknuti Engine, preslikavanje svih
// 7 polja iz podvaljenog storagea, idempotentnost i nepromjenjivost podataka.

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <utility>

#include "engine_test_util.h"
#include "stats_storage.h"

using namespace lusql;
using namespace lusql::testutil;

namespace {

TEST(EngineStorageStats, InMemoryHasNoPool) {
    Engine e = Engine::inMemory();
    const StorageStats s = e.storageStats();
    EXPECT_FALSE(s.pool.has_value());
    EXPECT_EQ(s, StorageStats{});
}

TEST(EngineStorageStats, MovedFromEngineDoesNotThrowAndHasNoPool) {
    Engine a(std::make_unique<StatsStorage>(knownPoolStats()));
    Engine b = std::move(a);
    EXPECT_NO_THROW({
        const StorageStats s = a.storageStats(); // NOLINT(bugprone-use-after-move)
        EXPECT_FALSE(s.pool.has_value());
    });
    ASSERT_TRUE(b.storageStats().pool.has_value());
}

TEST(EngineStorageStats, AllSevenFieldsAreMapped) {
    Engine e(std::make_unique<StatsStorage>(knownPoolStats()));
    const StorageStats s = e.storageStats();
    ASSERT_TRUE(s.pool.has_value());
    EXPECT_EQ(s.pool->capacity, 8u);
    EXPECT_EQ(s.pool->resident, 3u);
    EXPECT_EQ(s.pool->maxResident, 5u);
    EXPECT_EQ(s.pool->dirty, 1u);
    EXPECT_EQ(s.pool->hits, 10u);
    EXPECT_EQ(s.pool->misses, 4u);
    EXPECT_EQ(s.pool->evictions, 2u);
}

TEST(EngineStorageStats, FieldsAreNotSwappedWithDistinctValues) {
    // Sva polja različita (i veća od 32 bita za brojače), da zamjena susjednih polja ne prođe.
    PoolStats p;
    p.capacity = 11;
    p.resident = 22;
    p.maxResident = 33;
    p.dirty = 44;
    p.hits = (std::uint64_t{1} << 40) + 55;
    p.misses = (std::uint64_t{1} << 41) + 66;
    p.evictions = (std::uint64_t{1} << 42) + 77;
    Engine e(std::make_unique<StatsStorage>(p));
    const StorageStats s = e.storageStats();
    ASSERT_TRUE(s.pool.has_value());
    EXPECT_EQ(s.pool->capacity, p.capacity);
    EXPECT_EQ(s.pool->resident, p.resident);
    EXPECT_EQ(s.pool->maxResident, p.maxResident);
    EXPECT_EQ(s.pool->dirty, p.dirty);
    EXPECT_EQ(s.pool->hits, p.hits);
    EXPECT_EQ(s.pool->misses, p.misses);
    EXPECT_EQ(s.pool->evictions, p.evictions);
}

TEST(EngineStorageStats, StorageWithoutPoolStatsGivesNullopt) {
    Engine e(std::make_unique<StatsStorage>(std::nullopt));
    EXPECT_FALSE(e.storageStats().pool.has_value());
}

TEST(EngineStorageStats, TwoCallsInARowAreEqual) {
    Engine e(std::make_unique<StatsStorage>(knownPoolStats()));
    EXPECT_EQ(e.storageStats(), e.storageStats());
}

TEST(EngineStorageStats, DoesNotChangeTablesNorContents) {
    Engine e = makeFixtureEngine();
    const auto tablesBefore = e.tables();
    const Result before = e.execute("SELECT * FROM users ORDER BY id");
    (void)e.storageStats();
    (void)e.storageStats();
    EXPECT_EQ(e.tables(), tablesBefore);
    EXPECT_EQ(e.execute("SELECT * FROM users ORDER BY id"), before);
}

} // namespace
