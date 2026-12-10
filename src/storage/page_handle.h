// RAII pin stranice (§9, korak 11a.4). Stranica ostaje u memoriji (ne može se izbaciti iz
// buffer poola) dok postoji PageHandle koji je drži. Samo move.
#pragma once

#include "storage/page_format.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace lusql {

// Onaj tko izdaje pinove (BufferPool ili testni izvor). Metode su noexcept jer se zovu iz
// destruktora PageHandlea.
class PinOwner {
  public:
    virtual ~PinOwner() = default;
    virtual void unpin(std::size_t frame) noexcept = 0;
    virtual void markDirty(std::size_t frame) noexcept = 0;

  protected:
    PinOwner() = default;
    PinOwner(const PinOwner&) = delete;
    PinOwner& operator=(const PinOwner&) = delete;
};

class PageHandle {
  public:
    PageHandle() = default;
    PageHandle(PinOwner* owner, std::size_t frame, std::uint32_t page_id,
               page::PageBytes data) noexcept
        : owner_(owner), frame_(frame), page_id_(page_id), data_(data.data()) {}

    PageHandle(PageHandle&& o) noexcept
        : owner_(std::exchange(o.owner_, nullptr)), frame_(o.frame_), page_id_(o.page_id_),
          data_(std::exchange(o.data_, nullptr)) {}

    PageHandle& operator=(PageHandle&& o) noexcept {
        if (this != &o) {
            release();
            owner_ = std::exchange(o.owner_, nullptr);
            frame_ = o.frame_;
            page_id_ = o.page_id_;
            data_ = std::exchange(o.data_, nullptr);
        }
        return *this;
    }

    PageHandle(const PageHandle&) = delete;
    PageHandle& operator=(const PageHandle&) = delete;

    // Destruktor oslobađa pin i na iznimku, ali ne poništava bajtove: bajtovi se mijenjaju samo
    // u noexcept apply fazi (TableHeap::Prepared*::apply).
    ~PageHandle() { release(); }

    bool valid() const noexcept { return owner_ != nullptr; }
    std::uint32_t pageId() const noexcept { return page_id_; }
    // Preduvjet: valid().
    page::PageBytes data() const noexcept { return page::PageBytes(data_, page::kPageSize); }

    // Označava stranicu prljavom (mora se zapisati prije izbacivanja).
    void markDirty() noexcept {
        if (owner_)
            owner_->markDirty(frame_);
    }

    // Oslobađa pin; nakon toga handle nije valjan. Idempotentno.
    void release() noexcept {
        if (owner_) {
            owner_->unpin(frame_);
            owner_ = nullptr;
            data_ = nullptr;
        }
    }

  private:
    PinOwner* owner_ = nullptr;
    std::size_t frame_ = 0;
    std::uint32_t page_id_ = 0;
    std::uint8_t* data_ = nullptr;
};

} // namespace lusql
