// InMemoryStorage (zahtjevi §7): tablica = vektor slotova; RID = indeks slota (odluka D7:
// page = i >> 16, slot = i & 0xFFFF). Brisanje postavlja tombstone, slotovi se nikad ne
// pomiču ni ne koriste ponovno.
#pragma once

#include "storage/storage_engine.h"

#include <cstdint>
#include <unordered_map>

namespace lusql {

class InMemoryStorage final : public StorageEngine {
  public:
    InMemoryStorage() = default;

    void createTable(TableId id, std::vector<Type> columnTypes) override;
    void dropTable(TableId id) override;
    void addColumn(TableId id, Type type) override;
    RID insert(TableId id, const Row& row) override;
    Row get(TableId id, RID rid) override;
    void update(TableId id, RID rid, const Row& row) override;
    void remove(TableId id, RID rid) override;
    std::unique_ptr<RowIterator> scan(TableId id) override;

    bool hasTable(TableId id) const noexcept;

  private:
    struct Slot {
        bool deleted = false;
        Row row;
    };
    struct Table {
        std::uint64_t generation =
            0; // jedinstven po createTable; iterator ga koristi za detekciju dropa
        std::vector<Type> types;
        std::vector<Slot> slots;
    };

    class Iterator; // definiran u .cpp; ugniježđen pa ima pristup privatnom stanju

    Table& tableOrThrow(TableId id);

    std::unordered_map<TableId, Table> tables_;
    std::uint64_t nextGeneration_ = 1;
};

} // namespace lusql
