#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "common/rid.h"
#include "lusql/type.h"
#include "lusql/value.h"

namespace lusql {

// Pomoćne funkcije za ključeve indeksa. Sve je u imenskom prostoru lusql (bez podprostora
// index), jer bi lusql::index došao u sukob s POSIX funkcijom index() iz <strings.h>.
//
// Odluke:
// - Indeksabilan ključ nije NULL i nije NaN. NULL ne ulazi u indeks, a NaN bi prekršio strict
//   weak ordering u std::map (compare() za NaN nikad ne daje True za = < <= > >=, pa ga ni
//   puni scan ne bi vratio).
// - Jednakost je stroga: prvo tip (variant::index()), pa compare(Eq) == True. Vlastite logike
//   usporedbe nema. NULL i NaN se izbacuju prije kontejnera, jer compare() za NULL daje Unknown.
// - -0.0 == 0.0 (numerička usporedba), pa hash normalizira -0.0.
// - Poredak je: prvo index() alternative, pa compare(Lt) == True unutar istog tipa.

// !NULL && !NaN.
bool isIndexable(const Value& v) noexcept;

// Oba ključa moraju biti indeksabilna.
bool keyEquals(const Value& a, const Value& b);
bool keyLess(const Value& a, const Value& b);

// Invarijanta: keyEquals(a, b) => keyHash(a) == keyHash(b).
std::size_t keyHash(const Value& v) noexcept;

struct KeyHash {
    std::size_t operator()(const Value& v) const noexcept { return keyHash(v); }
};
struct KeyEq {
    bool operator()(const Value& a, const Value& b) const { return keyEquals(a, b); }
};
struct KeyLess {
    bool operator()(const Value& a, const Value& b) const { return keyLess(a, b); }
};

// Baca internal("index: key type mismatch: expected T, got U") ako je v indeksabilan
// i njegov tip nije t. NULL i NaN prolaze.
void checkKeyType(Type t, const Value& v);

// Lista RID-ova uvijek ostaje sortirana uzlazno.
// insertRid: false ako RID već postoji (lista se ne mijenja).
inline bool insertRid(std::vector<RID>& v, RID r) {
    auto it = std::lower_bound(v.begin(), v.end(), r);
    if (it != v.end() && *it == r)
        return false;
    v.insert(it, r);
    return true;
}

// eraseRid: false ako RID ne postoji.
inline bool eraseRid(std::vector<RID>& v, RID r) {
    auto it = std::lower_bound(v.begin(), v.end(), r);
    if (it == v.end() || !(*it == r))
        return false;
    v.erase(it);
    return true;
}

inline bool containsRid(const std::vector<RID>& v, RID r) {
    return std::binary_search(v.begin(), v.end(), r);
}

} // namespace lusql
