#include "index/hash_index.h"

#include <string>

#include "lusql/error.h"

namespace lusql {

namespace {
std::string ridText(RID r) {
    return "(" + std::to_string(r.page) + "," + std::to_string(r.slot) + ")";
}
} // namespace

HashIndex::HashIndex(Type keyType) : Index(keyType) {}

void HashIndex::insert(const Value& key, RID rid) {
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

void HashIndex::remove(const Value& key, RID rid) {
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

std::vector<RID> HashIndex::lookup(const Value& key) const {
    if (!isIndexable(key))
        return {};
    checkKeyType(keyType(), key);
    auto it = map_.find(key);
    if (it == map_.end())
        return {};
    return it->second;
}

std::vector<RID> HashIndex::range(const std::optional<Value>&, const std::optional<Value>&, bool,
                                  bool) const {
    throw errors::internal("index: hash index does not support range");
}

} // namespace lusql
