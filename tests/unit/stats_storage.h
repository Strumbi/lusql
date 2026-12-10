// Podvaljeni StorageEngine za testove statistike poola (korak 11b.4): delegira sve
// InMemoryStorageu, a poolStats() vraća zadane vrijednosti. Tako se put Engine::storageStats() i
// REPL-ovog .stats provjerava prije nego PersistentStorage (11c) postoji.
#pragma once

#include "storage/in_memory_storage.h"
#include "storage/pool_stats.h"
#include "storage/storage_engine.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lusql::testutil {

class StatsStorage final : public StorageEngine {
  public:
    explicit StatsStorage(std::optional<PoolStats> stats) : stats_(stats) {}

    void createTable(TableId id, std::vector<Type> types) override {
        inner_.createTable(id, std::move(types));
    }
    void dropTable(TableId id) override { inner_.dropTable(id); }
    void addColumn(TableId id, Type type) override { inner_.addColumn(id, type); }
    RID insert(TableId id, const Row& row) override { return inner_.insert(id, row); }
    Row get(TableId id, RID rid) override { return inner_.get(id, rid); }
    void update(TableId id, RID rid, const Row& row) override { inner_.update(id, rid, row); }
    void remove(TableId id, RID rid) override { inner_.remove(id, rid); }
    std::unique_ptr<RowIterator> scan(TableId id) override { return inner_.scan(id); }
    std::size_t rowCount(TableId id) override { return inner_.rowCount(id); }
    void createIndex(TableId id, std::string name, std::size_t column, IndexKind kind) override {
        inner_.createIndex(id, std::move(name), column, kind);
    }
    void dropIndex(TableId id, std::string_view name) override { inner_.dropIndex(id, name); }
    const Index& index(TableId id, std::string_view name) override {
        return inner_.index(id, name);
    }

    std::optional<PoolStats> poolStats() const override { return stats_; }

  private:
    InMemoryStorage inner_;
    std::optional<PoolStats> stats_;
};

inline PoolStats knownPoolStats() {
    PoolStats s;
    s.capacity = 8;
    s.resident = 3;
    s.maxResident = 5;
    s.dirty = 1;
    s.hits = 10;
    s.misses = 4;
    s.evictions = 2;
    return s;
}

} // namespace lusql::testutil
