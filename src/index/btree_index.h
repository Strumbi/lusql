#pragma once

#include <map>
#include <vector>

#include "index/index.h"
#include "index/value_key.h"

namespace lusql {

// Uređeni indeks (točno podudaranje i raspon). Za sada std::map; kasnije pravi B+-tree
// iza istog sučelja.
// range(): granica koja je NULL/NaN daje {}; lo > hi daje {}; lo == hi s bar jednom
// isključivom stranom daje {}. Rezultat je globalno sortiran uzlazno po RID-u.
class BTreeIndex final : public Index {
  public:
    explicit BTreeIndex(Type keyType);

    void insert(const Value& key, RID rid) override;
    void remove(const Value& key, RID rid) override;
    std::vector<RID> lookup(const Value& key) const override;
    std::vector<RID> range(const std::optional<Value>& lo, const std::optional<Value>& hi,
                           bool loIncl, bool hiIncl) const override;
    bool supportsRange() const noexcept override { return true; }
    std::size_t entryCount() const noexcept override { return entries_; }
    std::size_t keyCount() const noexcept override { return map_.size(); }

  private:
    std::map<Value, std::vector<RID>, KeyLess> map_;
    std::size_t entries_ = 0;
};

} // namespace lusql
