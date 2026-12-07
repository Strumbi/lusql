#include "storage/in_memory_storage.h"

#include "index/btree_index.h"
#include "index/hash_index.h"
#include "index/value_key.h"
#include "lusql/error.h"

#include <cstddef>
#include <string>
#include <string_view>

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

std::unique_ptr<Index> makeIndex(IndexKind k, Type t) {
    switch (k) {
    case IndexKind::Hash:
        return std::make_unique<HashIndex>(t);
    case IndexKind::BTree:
        return std::make_unique<BTreeIndex>(t);
    }
    throw errors::internal("storage: unknown index kind");
}

// Ključ spremljenog retka; kratki red (nakon ADD COLUMN) daje NULL bez kopiranja retka.
const Value& keyAt(const Row& stored, std::size_t col) {
    static const Value kNullValue{kNull};
    return col < stored.size() ? stored[col] : kNullValue;
}

[[noreturn]] void unknownIndex(std::string_view name, TableId id) {
    throw errors::internal("storage: unknown index " + std::string(name) + " in table " +
                           std::to_string(id));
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
    Slot s{false, row}; // kopija može baciti dok još ništa nije promijenjeno
    const RID rid = ridFromIndex(t.slots.size());
    t.slots.push_back(std::move(s));
    // Oporavak (npr. bad_alloc) ne alocira: remove(k, rid) briše upravo par koji je maločas ubačen.
    // Ugniježđeni try osigurava da se pop_back izvrši bez obzira na ishod oporavka.
    std::size_t done = 0;
    try {
        for (; done < t.indexes.size(); ++done) {
            IndexEntry& e = t.indexes[done];
            e.index->insert(row[e.column], rid);
        }
    } catch (...) {
        try {
            while (done > 0) {
                --done;
                IndexEntry& e = t.indexes[done];
                e.index->remove(row[e.column], rid);
            }
        } catch (...) {
            // Ne bi se smjelo dogoditi (remove ubačenog para ne alocira); pop_back se ipak
            // izvršava.
        }
        t.slots.pop_back();
        throw;
    }
    ++t.liveRows;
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
    Slot& slot = t.slots[i];
    Row newRow = row; // kopija prije ikakve izmjene
    // Dvofazni update s jakom garancijom; oporavak ne alocira po konstrukciji.
    // Indeks se dira samo kad su ključevi različiti (inače bi RID bio dvaput pod istim ključem).
    // Zato je između faza 1 i 2 RID privremeno pod OBA ključa, što je dopušteno.
    auto changes = [&](const IndexEntry& e) {
        const Value& oldK = keyAt(slot.row, e.column);
        const Value& newK = newRow[e.column];
        const bool oldOk = isIndexable(oldK);
        const bool newOk = isIndexable(newK);
        return !((!oldOk && !newOk) || (oldOk && newOk && keyEquals(oldK, newK)));
    };
    // Faza 1 (alocira): insert novih ključeva. Pri kvaru se samo maknu upravo ubačeni parovi
    // (remove ubačenog para ne alocira), a stari ključevi nisu dotaknuti.
    std::vector<std::size_t> inserted;
    inserted.reserve(t.indexes.size());
    try {
        for (std::size_t k = 0; k < t.indexes.size(); ++k) {
            IndexEntry& e = t.indexes[k];
            if (!changes(e))
                continue;
            const Value& newK = newRow[e.column];
            if (isIndexable(newK))
                e.index->insert(newK, rid);
            inserted.push_back(k);
        }
    } catch (...) {
        for (std::size_t j = inserted.size(); j > 0; --j) {
            IndexEntry& e = t.indexes[inserted[j - 1]];
            const Value& newK = newRow[e.column];
            if (isIndexable(newK))
                e.index->remove(newK, rid);
        }
        throw;
    }
    // Faza 2 (ne alocira): remove starih ključeva. Par (oldK, rid) postoji jer su indeksi
    // sinkronizirani sa slotom, pa remove ne baca.
    for (std::size_t k : inserted) {
        IndexEntry& e = t.indexes[k];
        const Value& oldK = keyAt(slot.row, e.column);
        if (isIndexable(oldK))
            e.index->remove(oldK, rid);
    }
    slot.row = std::move(newRow);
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
    // Index::remove za postojeći par ne alocira i ne baca (indeksi su sinkronizirani sa slotom),
    // pa ovdje nema djelomične izmjene; tombstone se postavlja tek nakon svih remove-ova.
    for (IndexEntry& e : t.indexes)
        e.index->remove(keyAt(slot.row, e.column), rid);
    slot.deleted = true;
    slot.row = Row{};
    --t.liveRows;
}

// Varijanta: održavani brojač (O(1)) umjesto prebrojavanja slotova (O(n)), jer planer poziva
// rowCount po upitu. update ga ne dira (RID ostaje isti, red ostaje živ); dropTable briše
// cijeli Table pa brojač nestaje s njim.
std::size_t InMemoryStorage::rowCount(TableId id) {
    return tableOrThrow(id).liveRows;
}

InMemoryStorage::IndexEntry* InMemoryStorage::findIndex(Table& t, std::string_view name) noexcept {
    for (IndexEntry& e : t.indexes) {
        if (e.name == name)
            return &e;
    }
    return nullptr;
}

void InMemoryStorage::createIndex(TableId id, std::string name, std::size_t column,
                                  IndexKind kind) {
    Table& t = tableOrThrow(id);
    if (findIndex(t, name)) {
        throw errors::internal("storage: index " + name + " already exists in table " +
                               std::to_string(id));
    }
    if (column >= t.types.size()) {
        throw errors::internal("storage: column " + std::to_string(column) +
                               " out of range in table " + std::to_string(id));
    }
    auto idx = makeIndex(kind, t.types[column]);
    for (std::size_t i = 0; i < t.slots.size(); ++i) {
        const Slot& slot = t.slots[i];
        if (!slot.deleted)
            idx->insert(keyAt(slot.row, column), ridFromIndex(i));
    }
    t.indexes.push_back(IndexEntry{std::move(name), column, std::move(idx)});
}

void InMemoryStorage::dropIndex(TableId id, std::string_view name) {
    Table& t = tableOrThrow(id);
    IndexEntry* e = findIndex(t, name);
    if (!e)
        unknownIndex(name, id);
    t.indexes.erase(t.indexes.begin() + (e - t.indexes.data()));
}

const Index& InMemoryStorage::index(TableId id, std::string_view name) {
    Table& t = tableOrThrow(id);
    IndexEntry* e = findIndex(t, name);
    if (!e)
        unknownIndex(name, id);
    return *e->index;
}

std::unique_ptr<RowIterator> InMemoryStorage::scan(TableId id) {
    Table& t = tableOrThrow(id);
    return std::make_unique<Iterator>(*this, id, t.generation);
}

} // namespace lusql
