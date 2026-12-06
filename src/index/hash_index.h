#pragma once

#include <unordered_map>
#include <vector>

#include "index/index.h"
#include "index/value_key.h"

namespace lusql {

// Hash indeks: samo točno podudaranje. supportsRange() == false, range() baca
// internal("index: hash index does not support range"); planner mora provjeriti supportsRange().
class HashIndex final : public Index {
  public:
    explicit HashIndex(Type keyType);

    void insert(const Value& key, RID rid) override;
    void remove(const Value& key, RID rid) override;
    std::vector<RID> lookup(const Value& key) const override;
    std::vector<RID> range(const std::optional<Value>& lo, const std::optional<Value>& hi,
                           bool loIncl, bool hiIncl) const override;
    bool supportsRange() const noexcept override { return false; }
    std::size_t entryCount() const noexcept override { return entries_; }
    std::size_t keyCount() const noexcept override { return map_.size(); }

  private:
    std::unordered_map<Value, std::vector<RID>, KeyHash, KeyEq> map_;
    std::size_t entries_ = 0;
};

} // namespace lusql
