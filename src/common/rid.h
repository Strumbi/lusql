#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace lusql {

// Stabilna adresa retka u tablici (§10). Brisanje postavlja tombstone, retci se nikad ne
// pomiču, pa RID ostaje valjan cijeli život retka. Poredak je leksikografski: page pa slot.
struct RID {
    std::uint32_t page = 0;
    std::uint16_t slot = 0;

    friend bool operator==(const RID&, const RID&) = default;
    friend auto operator<=>(const RID&, const RID&) = default;
};

} // namespace lusql

namespace std {

// Hash za unordered kontejnere. (page << 16) | slot je injektivno za 32-bitni page i
// 16-bitni slot (ukupno 48 bita), pa različiti RID-ovi daju različit ulaz u hash.
template <> struct hash<lusql::RID> {
    size_t operator()(const lusql::RID& r) const noexcept {
        return std::hash<std::uint64_t>{}((std::uint64_t{r.page} << 16) | r.slot);
    }
};

} // namespace std
