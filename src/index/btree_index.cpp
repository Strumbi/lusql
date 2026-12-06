#include "index/btree_index.h"

#include <algorithm>
#include <string>

#include "lusql/error.h"

namespace lusql {

namespace {
std::string ridText(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}
} // namespace

BTreeIndex::BTreeIndex(Type keyType) : Index(keyType) {}

void BTreeIndex::insert(const Value& key, RID rid) {
    if (!isIndexable(key))
        return;
    checkKeyType(keyType(), key);
    auto it = map_.find(key);
    if (it == map_.end()) {
        map_.emplace(key, std::vector<RID>{rid});
    } else {
        if (containsRid(it->second, rid))
            throw errors::internal("index: duplicate entry for rid " + ridText(rid));
        insertRid(it->second, rid);
    }
    ++entries_;
}

void BTreeIndex::remove(const Value& key, RID rid) {
    if (!isIndexable(key))
        return;
    checkKeyType(keyType(), key);
    auto it = map_.find(key);
    if (it == map_.end() || !containsRid(it->second, rid))
        throw errors::internal("index: no entry for rid " + ridText(rid));
    eraseRid(it->second, rid);
    if (it->second.empty())
        map_.erase(it);
    --entries_;
}

std::vector<RID> BTreeIndex::lookup(const Value& key) const {
    if (!isIndexable(key))
        return {};
    checkKeyType(keyType(), key);
    auto it = map_.find(key);
    if (it == map_.end())
        return {};
    return it->second;
}

std::vector<RID> BTreeIndex::range(const std::optional<Value>& lo, const std::optional<Value>& hi,
                                   bool loIncl, bool hiIncl) const {
    if (lo)
        checkKeyType(keyType(), *lo);
    if (hi)
        checkKeyType(keyType(), *hi);
    if ((lo && !isIndexable(*lo)) || (hi && !isIndexable(*hi)))
        return {};
    if (lo && hi) {
        if (keyLess(*hi, *lo))
            return {};
        if ((!loIncl || !hiIncl) && keyEquals(*lo, *hi))
            return {};
    }
    auto first = !lo ? map_.begin() : (loIncl ? map_.lower_bound(*lo) : map_.upper_bound(*lo));
    auto last = !hi ? map_.end() : (hiIncl ? map_.upper_bound(*hi) : map_.lower_bound(*hi));

    std::vector<RID> out;
    for (auto it = first; it != last; ++it)
        out.insert(out.end(), it->second.begin(), it->second.end());
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace lusql
