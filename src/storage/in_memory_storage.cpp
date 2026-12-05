#include "storage/in_memory_storage.h"

#include "lusql/error.h"

#include <cstddef>
#include <string>

namespace lusql {

namespace {

// RID nosi 32-bitni page i 16-bitni slot, ukupno 48 bita.
constexpr std::size_t kMaxSlots = std::size_t{1} << 48;

RID ridFromIndex(std::size_t i) {
    return RID{static_cast<std::uint32_t>(i >> 16), static_cast<std::uint16_t>(i & 0xFFFF)};
}

std::size_t indexFromRid(RID r) {
    return (static_cast<std::size_t>(r.page) << 16) | r.slot;
}

std::string ridText(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}

[[noreturn]] void unknownTable(TableId id) {
    throw errors::internal("storage: unknown table id " + std::to_string(id));
}

void checkRow(const std::vector<Type>& types, TableId id, const Row& row) {
    if (row.size() != types.size()) {
        throw errors::internal("storage: row has " + std::to_string(row.size()) +
                               " values, table " + std::to_string(id) + " has " +
                               std::to_string(types.size()) + " columns");
    }
    for (std::size_t i = 0; i < row.size(); ++i) {
        if (isNull(row[i]))
            continue;
        if (typeOf(row[i]) != types[i]) {
            throw errors::internal("storage: type mismatch at column " + std::to_string(i));
        }
    }
}

Row padded(const Row& row, std::size_t width) {
    Row out = row;
    if (out.size() < width)
        out.resize(width, kNull);
    return out;
}

} // namespace

// Lijeni iterator. Ne drži pokazivače u vector; svaki next() iznova pronalazi tablicu.
// Drop + ponovni createTable s istim id-om: generacija se razlikuje, pa next() baca
// "dropped during scan" (definirano ponašanje, bez UB-a).
class InMemoryStorage::Iterator final : public RowIterator {
  public:
    Iterator(InMemoryStorage& s, TableId id, std::uint64_t gen) : s_(s), id_(id), gen_(gen) {}

    std::optional<ScanItem> next() override {
        if (done_)
            return std::nullopt;
        auto it = s_.tables_.find(id_);
        if (it == s_.tables_.end() || it->second.generation != gen_) {
            throw errors::internal("storage: table " + std::to_string(id_) +
                                   " dropped during scan");
        }
        Table& t = it->second;
        while (pos_ < t.slots.size()) {
            const std::size_t i = pos_++;
            const Slot& slot = t.slots[i];
            if (slot.deleted)
                continue;
            return ScanItem{ridFromIndex(i), padded(slot.row, t.types.size())};
        }
        done_ = true;
        return std::nullopt;
    }

  private:
    InMemoryStorage& s_;
    TableId id_;
    std::uint64_t gen_;
    std::size_t pos_ = 0;
    bool done_ = false;
};

InMemoryStorage::Table& InMemoryStorage::tableOrThrow(TableId id) {
    auto it = tables_.find(id);
    if (it == tables_.end())
        unknownTable(id);
    return it->second;
}

bool InMemoryStorage::hasTable(TableId id) const noexcept {
    return tables_.find(id) != tables_.end();
}

void InMemoryStorage::createTable(TableId id, std::vector<Type> columnTypes) {
    if (id == kInvalidTableId)
        throw errors::internal("storage: invalid table id 0");
    if (tables_.contains(id)) {
        throw errors::internal("storage: table id " + std::to_string(id) + " already exists");
    }
    if (columnTypes.empty()) {
        throw errors::internal("storage: table " + std::to_string(id) + " has no columns");
    }
    Table t;
    t.generation = nextGeneration_;
    t.types = std::move(columnTypes);
    tables_.emplace(id, std::move(t));
    ++nextGeneration_;
}

void InMemoryStorage::dropTable(TableId id) {
    tableOrThrow(id);
    tables_.erase(id);
}

void InMemoryStorage::addColumn(TableId id, Type type) {
    tableOrThrow(id).types.push_back(type);
}

RID InMemoryStorage::insert(TableId id, const Row& row) {
    Table& t = tableOrThrow(id);
    checkRow(t.types, id, row);
    if (t.slots.size() >= kMaxSlots) {
        throw errors::internal("storage: table " + std::to_string(id) + " is full (rid capacity)");
    }
    const RID rid = ridFromIndex(t.slots.size());
    t.slots.push_back(Slot{false, row});
    return rid;
}

Row InMemoryStorage::get(TableId id, RID rid) {
    Table& t = tableOrThrow(id);
    const std::size_t i = indexFromRid(rid);
    if (i >= t.slots.size()) {
        throw errors::internal("storage: rid " + ridText(rid) + " out of range in table " +
                               std::to_string(id));
    }
    const Slot& slot = t.slots[i];
    if (slot.deleted) {
        throw errors::internal("storage: rid " + ridText(rid) + " is deleted in table " +
                               std::to_string(id));
    }
    return padded(slot.row, t.types.size());
}

void InMemoryStorage::update(TableId id, RID rid, const Row& row) {
    Table& t = tableOrThrow(id);
    const std::size_t i = indexFromRid(rid);
    if (i >= t.slots.size()) {
        throw errors::internal("storage: rid " + ridText(rid) + " out of range in table " +
                               std::to_string(id));
    }
    if (t.slots[i].deleted) {
        throw errors::internal("storage: rid " + ridText(rid) + " is deleted in table " +
                               std::to_string(id));
    }
    checkRow(t.types, id, row);
    t.slots[i].row = row;
}

void InMemoryStorage::remove(TableId id, RID rid) {
    Table& t = tableOrThrow(id);
    const std::size_t i = indexFromRid(rid);
    if (i >= t.slots.size()) {
        throw errors::internal("storage: rid " + ridText(rid) + " out of range in table " +
                               std::to_string(id));
    }
    Slot& slot = t.slots[i];
    if (slot.deleted) {
        throw errors::internal("storage: rid " + ridText(rid) + " is deleted in table " +
                               std::to_string(id));
    }
    slot.deleted = true;
    slot.row = Row{};
}

std::unique_ptr<RowIterator> InMemoryStorage::scan(TableId id) {
    Table& t = tableOrThrow(id);
    return std::make_unique<Iterator>(*this, id, t.generation);
}

} // namespace lusql
