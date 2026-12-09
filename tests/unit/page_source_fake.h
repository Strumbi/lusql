// Testni dvojnik PageSource-a nad std::vector stranica u memoriji (koraci 11a.4 i 11a.5).
// Ujedno glumi PinOwner: broji pinove po stranici, pamti najveći istodobni broj pinova i
// bilježi sve najave write() (hook za journal).
#pragma once

#include "lusql/error.h"
#include "storage/page_source.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lusql::testing {

class VectorPageSource final : public PageSource, public PinOwner {
  public:
    std::uint32_t pageCount() override { return static_cast<std::uint32_t>(pages_.size()); }

    PageHandle fetch(std::uint32_t page_id) override {
        if (page_id >= pages_.size())
            throw errors::internal("fake: page " + std::to_string(page_id) + " out of range");
        return pin(page_id);
    }

    PageHandle append() override {
        pages_.push_back(std::make_unique<page::PageBuffer>());
        pages_.back()->fill(0);
        pins_.push_back(0);
        return pin(static_cast<std::uint32_t>(pages_.size() - 1));
    }

    void write(std::uint32_t page_id) override { announced_.push_back(page_id); }

    void unpin(std::size_t frame) noexcept override {
        --pins_[frame];
        --total_pins_;
    }

    void markDirty(std::size_t) noexcept override { ++dirty_marks_; }

    // ---- uvid za testove ----
    int totalPins() const { return total_pins_; }
    int maxPins() const { return max_pins_; }
    void resetMaxPins() { max_pins_ = total_pins_; }
    int pinsOn(std::uint32_t page_id) const { return pins_.at(page_id); }
    int dirtyMarks() const { return dirty_marks_; }
    const std::vector<std::uint32_t>& announced() const { return announced_; }
    void clearAnnounced() { announced_.clear(); }

    // Izravan pristup bajtovima (bez pina), za snimke i ručno kvarenje stranica.
    page::PageBuffer& raw(std::uint32_t page_id) { return *pages_.at(page_id); }
    std::vector<page::PageBuffer> snapshot() const {
        std::vector<page::PageBuffer> out;
        for (const auto& p : pages_)
            out.push_back(*p);
        return out;
    }

  private:
    PageHandle pin(std::uint32_t page_id) {
        ++pins_[page_id];
        ++total_pins_;
        max_pins_ = std::max(max_pins_, total_pins_);
        return PageHandle(this, page_id, page_id, page::PageBytes(*pages_[page_id]));
    }

    std::vector<std::unique_ptr<page::PageBuffer>> pages_;
    std::vector<int> pins_;
    std::vector<std::uint32_t> announced_;
    int total_pins_ = 0;
    int max_pins_ = 0;
    int dirty_marks_ = 0;
};

} // namespace lusql::testing
