// Sučelje stranične I/O po ključu (table, page_id) (§9, koraci 11b.1/11b.2). Pager ga
// implementira, a BufferPool ovisi samo o njemu, pa ga testovi mogu lažirati.
#pragma once

#include "catalog/schema.h"
#include "storage/page_format.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace lusql {

struct PageKey {
    TableId table = kInvalidTableId;
    std::uint32_t page = 0;

    friend bool operator==(const PageKey&, const PageKey&) = default;
};

struct PageKeyHash {
    std::size_t operator()(const PageKey& k) const noexcept {
        std::uint64_t v = (static_cast<std::uint64_t>(k.table) << 32) | k.page;
        return std::hash<std::uint64_t>{}(v);
    }
};

class PageIO {
  public:
    virtual ~PageIO() = default;

    // Broj stranica u datoteci tablice (0 ako datoteka ne postoji).
    virtual std::uint32_t pageCount(TableId table) = 0;

    // Čita stranicu; provjerava checksum i page_id. Baca corrupt/internal.
    virtual void read(TableId table, std::uint32_t page_id, page::PageBytes out) = 0;

    // Žigosa checksum u predanu stranicu i zapisuje je. Baca internal.
    virtual void write(TableId table, std::uint32_t page_id, page::PageBytes data) = 0;

  protected:
    PageIO() = default;
    PageIO(const PageIO&) = delete;
    PageIO& operator=(const PageIO&) = delete;
};

} // namespace lusql
