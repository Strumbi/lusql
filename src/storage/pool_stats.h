// Statistika buffer poola (§9, korak 11b.4). Zaseban header da StorageEngine ne mora ovisiti
// o buffer_pool.h (pool je niža razina).
#pragma once

#include <cstddef>
#include <cstdint>

namespace lusql {

struct PoolStats {
    std::size_t capacity = 0;
    std::size_t resident = 0;
    std::size_t maxResident = 0;
    std::size_t dirty = 0; // broj prljavih rezidentnih frameova
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;
};

} // namespace lusql
