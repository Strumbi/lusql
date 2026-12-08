// Testovi sučelja StorageEngine / RowIterator (korak 4.1) preko minimalnog faka.
#include "index/index.h"
#include "lusql/error.h"
#include "storage/storage_engine.h"

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace lusql {
namespace {

static_assert(std::is_abstract_v<StorageEngine>);
static_assert(std::is_abstract_v<RowIterator>);
static_assert(std::has_virtual_destructor_v<StorageEngine>);
static_assert(std::has_virtual_destructor_v<RowIterator>);

// Iterator nad kopijom redova (dovoljno za provjeru sučelja).
class FakeIterator final : public RowIterator {
  public:
    explicit FakeIterator(std::vector<ScanItem> items) : items_(std::move(items)) {}
    std::optional<ScanItem> next() override {
        if (pos_ >= items_.size()) {
            return std::nullopt;
        }
        return items_[pos_++];
    }

  private:
    std::vector<ScanItem> items_;
    std::size_t pos_ = 0;
};

// Fake s jednom tablicom; bez provjera, samo oblik ugovora.
class FakeStorage final : public StorageEngine {
  public:
    explicit FakeStorage(bool* destroyed) : destroyed_(destroyed) {}
    ~FakeStorage() override { *destroyed_ = true; }

    void createTable(TableId, std::vector<Type>) override {}
    void dropTable(TableId) override { rows_.clear(); }
    void addColumn(TableId, Type) override {}
    RID insert(TableId, const Row& row) override {
        rows_.push_back(row);
        return RID{0, static_cast<std::uint16_t>(rows_.size() - 1)};
    }
    Row get(TableId, RID rid) override { return rows_.at(rid.slot); }
    void update(TableId, RID rid, const Row& row) override { rows_.at(rid.slot) = row; }
    void remove(TableId, RID) override {}
    // Najjednostavnije: remove je no-op, pa su svi spremljeni redovi živi.
    std::size_t rowCount(TableId) override { return rows_.size(); }
    std::unique_ptr<RowIterator> scan(TableId) override {
        std::vector<ScanItem> items;
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            items.emplace_back(RID{0, static_cast<std::uint16_t>(i)}, rows_[i]);
        }
        return std::make_unique<FakeIterator>(std::move(items));
    }

    void createIndex(TableId, std::string, std::size_t, IndexKind) override {}
    void dropIndex(TableId, std::string_view) override {}
    const Index& index(TableId, std::string_view) override { throw errors::internal("fake"); }

  private:
    bool* destroyed_;
    std::vector<Row> rows_;
};

TEST(StorageEngineIface, IsAbstractWithVirtualDtor) {
    static_assert(std::is_abstract_v<StorageEngine> && std::is_abstract_v<RowIterator>);
    static_assert(std::has_virtual_destructor_v<StorageEngine> &&
                  std::has_virtual_destructor_v<RowIterator>);
    SUCCEED();
}

TEST(StorageEngineIface, NotCopyable) {
    static_assert(!std::is_copy_constructible_v<StorageEngine>);
    static_assert(!std::is_copy_assignable_v<StorageEngine>);
    static_assert(!std::is_move_constructible_v<StorageEngine>);
    static_assert(!std::is_move_assignable_v<StorageEngine>);
    static_assert(!std::is_copy_constructible_v<RowIterator>);
    static_assert(!std::is_copy_assignable_v<RowIterator>);
    static_assert(!std::is_move_constructible_v<RowIterator>);
    static_assert(!std::is_move_assignable_v<RowIterator>);
    SUCCEED();
}

TEST(StorageEngineIface, FakeUsableThroughBasePointer) {
    bool destroyed = false;
    {
        std::unique_ptr<StorageEngine> s = std::make_unique<FakeStorage>(&destroyed);
        s->createTable(1, {Type::Integer, Type::Text});
        const Row r1{makeInt(1), makeText("a")};
        const Row r2{makeInt(2), kNull};
        const RID a = s->insert(1, r1);
        const RID b = s->insert(1, r2);
        EXPECT_NE(a, b);
        EXPECT_EQ(s->get(1, a), r1);
        EXPECT_EQ(s->get(1, b), r2);

        auto it = s->scan(1);
        auto i1 = it->next();
        ASSERT_TRUE(i1.has_value());
        EXPECT_EQ(i1->first, a);
        EXPECT_EQ(i1->second, r1);
        auto i2 = it->next();
        ASSERT_TRUE(i2.has_value());
        EXPECT_EQ(i2->first, b);
        EXPECT_FALSE(it->next().has_value());
        it.reset();
        EXPECT_FALSE(destroyed);
    }
    EXPECT_TRUE(destroyed);
}

TEST(RowIteratorIface, EmptyIteratorReturnsNullopt) {
    bool destroyed = false;
    FakeStorage s(&destroyed);
    s.createTable(1, {Type::Integer});
    std::unique_ptr<RowIterator> it = s.scan(1);
    EXPECT_EQ(it->next(), std::nullopt);
    EXPECT_EQ(it->next(), std::nullopt);
    EXPECT_EQ(it->next(), std::nullopt);
}

} // namespace
} // namespace lusql
