// PageSource nad BufferPoolom i Pagerom za jednu tablicu (§9, korak 11b.5). Ovo je veza
// između TableHeapa (koji zna samo PageSource) i diska.
//
// Invarijanta pinova (jamči rad s podacima većima od memorije): scan (TableHeap::Cursor) drži
// najviše jednu pinanu stranicu između poziva next(), plus najviše jednu dodatnu prolazno dok
// slijedi forward pointer (jedna za home slot, jedna za cilj). Zato se ništa ne nakuplja i
// pool kapaciteta BufferPool::kMinCapacity (8) podnosi scan tablice s proizvoljno mnogo
// stranica. Ova klasa sama ne drži pinove: svaki PageHandle vlasnik je pozivatelj (RAII).
#pragma once

#include "storage/buffer_pool.h"
#include "storage/page_source.h"
#include "storage/pager.h"

#include <cstdint>

namespace lusql {

class PoolPageSource final : public PageSource {
  public:
    // pool i pager moraju nadživjeti izvor; pool mora čitati i pisati kroz isti pager.
    PoolPageSource(BufferPool& pool, Pager& pager, TableId table);

    // Broj stranica uključujući one dodane kroz append() koje još nisu na disku.
    std::uint32_t pageCount() override;

    // BufferPool::fetch; baca za page_id >= pageCount().
    PageHandle fetch(std::uint32_t page_id) override;

    // BufferPool::create za page_id == pageCount() (bez čitanja s diska); tek nakon uspjeha
    // brojač raste.
    PageHandle append() override;

    // Najava izmjene prije mijenjanja bajtova. Trenutno bez učinka: prljavost označava sam
    // PageHandle::markDirty() u TableHeapu. Hook za rollback journal (korak 11c.2).
    void write(std::uint32_t page_id) override;

  private:
    BufferPool& pool_;
    Pager& pager_;
    TableId table_;
    std::uint32_t count_;
};

} // namespace lusql
