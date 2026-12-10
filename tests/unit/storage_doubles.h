#pragma once

// Dvojnici storagea za testove faze 9c.
//
// CountingStorage je dekorator nad InMemoryStorage koji presreće SVIH 12 virtualnih metoda
// StorageEngine i RowIterator::next. Sve metode sučelja su čisto virtualne: ako netko doda
// metodu, ovaj dvojnik se neće kompajlirati (namjerno; ne zaobilazi se praznim tijelima).
// Uz brojače vodi uređeni dnevnik (metoda, rid).
//
// FailingStorage je isti dekorator koji na n-tom pozivu jedne metode baca
// errors::internal("injected"), i to samo jednom.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "lusql/error.h"
#include "storage/in_memory_storage.h"

namespace lusql::testutil {

enum class Op : std::size_t {
    Scan,
    Get,
    Index,
    RowCount,
    Next,              // RowIterator::next
    IteratorDestroyed, // destruktor omotanog RowIteratora (scan je prestao živjeti)
    Insert,
    Update,
    Remove,
    CreateTable,
    DropTable,
    AddColumn,
    CreateIndex,
    DropIndex,
    kCount
};

inline bool isRead(Op o) {
    switch (o) {
    case Op::Scan:
    case Op::Get:
    case Op::Index:
    case Op::RowCount:
    case Op::Next:
    case Op::IteratorDestroyed: // kraj životnog ciklusa čitanja, ne pisanje
        return true;
    case Op::Insert:
    case Op::Update:
    case Op::Remove:
    case Op::CreateTable:
    case Op::DropTable:
    case Op::AddColumn:
    case Op::CreateIndex:
    case Op::DropIndex:
    case Op::kCount:
        return false;
    }
    return false;
}

struct Event {
    Op op;
    std::optional<RID> rid;
};

class CountingStorage : public StorageEngine {
  public:
    // Zadano: dekorator nad InMemoryStorage.
    CountingStorage()
        : own_(std::make_unique<InMemoryStorage>()), inner_(*own_),
          memory_(static_cast<InMemoryStorage*>(own_.get())) {}

    // Korak 11c.6: dekorator nad bilo kojim storageom (npr. PersistentStorage iz
    // storage_factory.h), da se testovi atomarnosti DML-a vrte nad oba storagea. inner() tada nije
    // dostupan (baca), a testovi koriste storage().
    explicit CountingStorage(std::unique_ptr<StorageEngine> inner)
        : own_(std::move(inner)), inner_(*own_) {}

    // --- StorageEngine (svih 12 brojanih metoda) ---
    void createTable(TableId id, std::vector<Type> types) override {
        hit(Op::CreateTable);
        inner_.createTable(id, std::move(types));
    }
    void dropTable(TableId id) override {
        hit(Op::DropTable);
        inner_.dropTable(id);
    }
    void addColumn(TableId id, Type type) override {
        hit(Op::AddColumn);
        inner_.addColumn(id, type);
    }
    RID insert(TableId id, const Row& row) override {
        hit(Op::Insert);
        RID r = inner_.insert(id, row);
        log_.back().rid = r;
        return r;
    }
    Row get(TableId id, RID rid) override {
        hit(Op::Get, rid);
        return inner_.get(id, rid);
    }
    void update(TableId id, RID rid, const Row& row) override {
        hit(Op::Update, rid);
        inner_.update(id, rid, row);
    }
    void remove(TableId id, RID rid) override {
        hit(Op::Remove, rid);
        inner_.remove(id, rid);
    }
    std::unique_ptr<RowIterator> scan(TableId id) override {
        hit(Op::Scan);
        return std::make_unique<CountingIterator>(*this, inner_.scan(id));
    }
    std::size_t rowCount(TableId id) override {
        hit(Op::RowCount);
        return inner_.rowCount(id);
    }
    void createIndex(TableId id, std::string name, std::size_t column, IndexKind kind) override {
        hit(Op::CreateIndex);
        inner_.createIndex(id, std::move(name), column, kind);
    }
    void dropIndex(TableId id, std::string_view name) override {
        hit(Op::DropIndex);
        inner_.dropIndex(id, name);
    }
    const Index& index(TableId id, std::string_view name) override {
        hit(Op::Index);
        return inner_.index(id, name);
    }

    // --- Uvid ---
    std::size_t count(Op o) const { return counts_[static_cast<std::size_t>(o)]; }
    std::size_t reads() const {
        std::size_t n = 0;
        for (std::size_t i = 0; i < counts_.size(); ++i) {
            if (isRead(static_cast<Op>(i))) {
                n += counts_[i];
            }
        }
        return n;
    }
    std::size_t writes() const {
        std::size_t n = 0;
        for (std::size_t i = 0; i < counts_.size(); ++i) {
            if (!isRead(static_cast<Op>(i))) {
                n += counts_[i];
            }
        }
        return n;
    }
    std::size_t total() const { return reads() + writes(); }
    const std::vector<Event>& log() const { return log_; }
    void resetCounters() {
        counts_.fill(0);
        log_.clear();
    }
    // Granice naredbe i katalog se samo prosljeđuju (ne broje se i ne bacaju), da dekorator nad
    // PersistentStorageom ne proguta commit točku.
    std::optional<PoolStats> poolStats() const override { return inner_.poolStats(); }
    void beginStatement() override { inner_.beginStatement(); }
    void commitStatement() override { inner_.commitStatement(); }
    void rollbackStatement() noexcept override { inner_.rollbackStatement(); }
    void persistCatalog(const std::vector<std::uint8_t>& bytes) override {
        inner_.persistCatalog(bytes);
    }

    // Samo kad je dekorator nad InMemoryStorage (zadani konstruktor); inače baca.
    InMemoryStorage& inner() {
        if (memory_ == nullptr) {
            throw std::logic_error(
                "CountingStorage::inner(): inner storage is not InMemoryStorage");
        }
        return *memory_;
    }
    // Omotani storage bez obzira na vrstu.
    StorageEngine& storage() { return inner_; }

    // Dokaz validate-then-apply: nijedno pisanje ne prethodi zadnjem čitanju.
    // Vraća true ako su u dnevniku sva čitanja prije prvog pisanja.
    bool allReadsPrecedeWrites() const {
        std::size_t lastRead = 0;
        std::size_t firstWrite = log_.size();
        bool anyRead = false;
        for (std::size_t i = 0; i < log_.size(); ++i) {
            if (isRead(log_[i].op)) {
                lastRead = i;
                anyRead = true;
            } else if (firstWrite == log_.size()) {
                firstWrite = i;
            }
        }
        return !anyRead || firstWrite == log_.size() || lastRead < firstWrite;
    }

    // Dokaz da je svaki scan zatvoren prije prvog pisanja (ugovor RowIteratora, točka 1):
    // broj događaja IteratorDestroyed prije prvog pisanja jednak je broju Scan događaja
    // prije njega. Ako nema pisanja, vraća true.
    bool iteratorsDestroyedBeforeFirstWrite() const {
        std::size_t scans = 0;
        std::size_t destroyed = 0;
        for (const Event& e : log_) {
            if (!isRead(e.op)) {
                break;
            }
            if (e.op == Op::Scan) {
                ++scans;
            } else if (e.op == Op::IteratorDestroyed) {
                ++destroyed;
            }
        }
        return destroyed == scans;
    }

  protected:
    // Kuka: poziva se na početku svake presretnute metode. FailingStorage ovdje baca.
    virtual void onCall(Op) {}

  private:
    void hit(Op o, std::optional<RID> rid = std::nullopt) {
        ++counts_[static_cast<std::size_t>(o)];
        log_.push_back(Event{o, rid});
        onCall(o);
    }

    class CountingIterator final : public RowIterator {
      public:
        CountingIterator(CountingStorage& owner, std::unique_ptr<RowIterator> it)
            : owner_(owner), it_(std::move(it)) {}
        // Bez onCall: destruktor ne smije bacati (FailingStorage).
        ~CountingIterator() override {
            ++owner_.counts_[static_cast<std::size_t>(Op::IteratorDestroyed)];
            owner_.log_.push_back(Event{Op::IteratorDestroyed, std::nullopt});
        }
        std::optional<ScanItem> next() override {
            owner_.hit(Op::Next);
            std::optional<ScanItem> r = it_->next();
            if (r) {
                owner_.log_.back().rid = r->first;
            }
            return r;
        }

      private:
        CountingStorage& owner_;
        std::unique_ptr<RowIterator> it_;
    };

    std::unique_ptr<StorageEngine> own_;
    StorageEngine& inner_;
    InMemoryStorage* memory_ = nullptr;
    std::array<std::size_t, static_cast<std::size_t>(Op::kCount)> counts_{};
    std::vector<Event> log_;
};

// Baca errors::internal("injected") na n-tom pozivu (od arm()) odabrane metode, samo jednom.
class FailingStorage final : public CountingStorage {
  public:
    FailingStorage() = default;
    explicit FailingStorage(std::unique_ptr<StorageEngine> inner)
        : CountingStorage(std::move(inner)) {}

    void arm(Op op, std::size_t n) {
        op_ = op;
        n_ = n;
        seen_ = 0;
        armed_ = true;
        fired_ = false;
    }
    void disarm() { armed_ = false; }
    bool fired() const { return fired_; }

  protected:
    void onCall(Op o) override {
        if (!armed_ || fired_ || o != op_) {
            return;
        }
        if (++seen_ == n_) {
            fired_ = true;
            throw errors::internal("injected");
        }
    }

  private:
    Op op_ = Op::Insert;
    std::size_t n_ = 0;
    std::size_t seen_ = 0;
    bool armed_ = false;
    bool fired_ = false;
};

} // namespace lusql::testutil
