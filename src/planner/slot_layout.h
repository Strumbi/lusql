#pragma once

// Raspored slotova u retku koji teče kroz stablo operatora (faza 9, PLAN P2).
//
// Bound stablo stupce adresira logičkim slotom tablice (FROM redoslijed), a ne pozicijom u
// spojenom retku. Planer gradi left-deep stablo i za svaki slot računa pomak (offset) njegovih
// stupaca u retku: prva tablica dobiva 0, svaka sljedeća unutarnja dotadašnju širinu.
// Pozicija stupca je zato offset[c.tableSlot] + c.columnIndex — indeksiranje, ne traženje po imenu.
//
// Ovisnosti: samo analyzer/bound.h, common/, lusql/ i standardna biblioteka.

#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

#include "analyzer/bound.h"

namespace lusql::planner {

struct SlotLayout {
    // Slot nije prisutan u retku (npr. Filter na scanu jedne tablice u joinu).
    static constexpr std::size_t kAbsent = std::numeric_limits<std::size_t>::max();

    std::vector<std::size_t> offset; // po slotu

    // Layout s `slotCount` slotova u kojem je prisutan samo `slot`, s pomakom 0.
    static SlotLayout single(std::size_t slotCount, std::size_t slot) {
        SlotLayout l;
        l.offset.assign(slotCount, kAbsent);
        if (slot < slotCount) {
            l.offset[slot] = 0;
        }
        return l;
    }

    // Pozicija stupca u retku ili nullopt ako njegov slot nije u ovom layoutu.
    // Ne provjerava širinu retka; to radi evaluator.
    std::optional<std::size_t> position(const bound::BoundColumn& c) const noexcept {
        if (c.tableSlot >= offset.size() || offset[c.tableSlot] == kAbsent) {
            return std::nullopt;
        }
        return offset[c.tableSlot] + c.columnIndex;
    }
};

} // namespace lusql::planner
