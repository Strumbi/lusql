#include "storage/buffer_pool.h"

#include "lusql/error.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <string>

namespace lusql {

BufferPool::BufferPool(PageIO& io, std::size_t capacity) : io_(io) {
    if (capacity < kMinCapacity)
        throw errors::internal("storage: buffer pool capacity must be at least 8 pages");
    frames_.resize(capacity);
    map_.reserve(capacity);
    for (std::size_t i = 0; i < capacity; ++i) {
        free_.push_back(i);
        frames_[i].node = std::prev(free_.end());
    }
}

void BufferPool::noteOccupied() noexcept {
    ++resident_;
    maxResident_ = std::max(maxResident_, resident_);
    assert(resident_ <= frames_.size());
}

std::size_t BufferPool::acquire() {
    if (!free_.empty())
        return free_.front();
    if (lru_.empty())
        throw errors::internal("storage: buffer pool exhausted: all " +
                               std::to_string(frames_.size()) + " pages pinned");
    const std::size_t victim = lru_.front();
    Frame& f = frames_[victim];
    if (f.dirty) {
        // Ako zapis baci, žrtva ostaje rezidentna i prljava.
        io_.write(f.key.table, f.key.page, page::PageBytes(f.data));
        f.dirty = false;
    }
    map_.erase(f.key);
    f.resident = false;
    --resident_; // tek nakon uspješnog zapisa
    ++evictions_;
    free_.splice(free_.begin(), lru_, f.node);
    return victim;
}

PageHandle BufferPool::fetch(PageKey key) {
    if (auto it = map_.find(key); it != map_.end()) {
        Frame& f = frames_[it->second];
        if (f.pins == 0)
            pinned_.splice(pinned_.end(), lru_, f.node);
        ++f.pins;
        ++hits_;
        return PageHandle(this, it->second, key.page, page::PageBytes(f.data));
    }
    const std::size_t idx = acquire();
    Frame& f = frames_[idx];
    io_.read(key.table, key.page, page::PageBytes(f.data)); // baci: frame ostaje u free_
    ++misses_;
    f.key = key;
    f.resident = true;
    f.dirty = false;
    f.discarded = false;
    f.pins = 1;
    map_.emplace(key, idx);
    pinned_.splice(pinned_.end(), free_, f.node);
    noteOccupied();
    return PageHandle(this, idx, key.page, page::PageBytes(f.data));
}

PageHandle BufferPool::create(PageKey key) {
    if (auto it = map_.find(key); it != map_.end()) {
        Frame& f = frames_[it->second];
        std::fill(f.data.begin(), f.data.end(), std::uint8_t{0});
        f.dirty = true;
        if (f.pins == 0)
            pinned_.splice(pinned_.end(), lru_, f.node);
        ++f.pins;
        return PageHandle(this, it->second, key.page, page::PageBytes(f.data));
    }
    const std::size_t idx = acquire();
    Frame& f = frames_[idx];
    std::fill(f.data.begin(), f.data.end(), std::uint8_t{0});
    f.key = key;
    f.resident = true;
    f.dirty = true;
    f.discarded = false;
    f.pins = 1;
    map_.emplace(key, idx);
    pinned_.splice(pinned_.end(), free_, f.node);
    noteOccupied();
    return PageHandle(this, idx, key.page, page::PageBytes(f.data));
}

PoolStats BufferPool::stats() const noexcept {
    PoolStats s;
    s.capacity = frames_.size();
    s.resident = resident_;
    s.maxResident = maxResident_;
    for (const Frame& f : frames_) {
        if (f.resident && !f.discarded && f.dirty)
            ++s.dirty;
    }
    s.hits = hits_;
    s.misses = misses_;
    s.evictions = evictions_;
    return s;
}

void BufferPool::flush(TableId table) {
    for (Frame& f : frames_) {
        if (f.resident && !f.discarded && f.dirty && f.key.table == table) {
            io_.write(f.key.table, f.key.page, page::PageBytes(f.data));
            f.dirty = false;
        }
    }
}

void BufferPool::discard(TableId table) {
    for (Frame& f : frames_) {
        if (!f.resident || f.discarded || f.key.table != table)
            continue;
        map_.erase(f.key);
        f.dirty = false;
        if (f.pins == 0) {
            f.resident = false;
            --resident_;
            free_.splice(free_.begin(), lru_, f.node);
        } else {
            f.discarded = true; // oslobađa se pri unpinu
        }
    }
}

void BufferPool::unpin(std::size_t frame) noexcept {
    Frame& f = frames_[frame];
    if (f.pins == 0)
        return;
    if (--f.pins != 0)
        return;
    if (f.discarded) {
        f.resident = false;
        f.discarded = false;
        f.dirty = false;
        --resident_; // odgođeno odbacivanje: frame se oslobađa tek sada
        free_.splice(free_.begin(), pinned_, f.node);
    } else {
        lru_.splice(lru_.end(), pinned_, f.node);
    }
}

void BufferPool::markDirty(std::size_t frame) noexcept {
    frames_[frame].dirty = true;
}

} // namespace lusql
