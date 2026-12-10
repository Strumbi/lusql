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

// Promatrač najave izmjene stranice (kuka za rollback journal, korak 11c.2). Poziva se iz
// PageSource::write(), PRIJE nego što se bajtovi stranice promijene. Smije baciti.
class PageWriteObserver {
  public:
    virtual ~PageWriteObserver() = default;
    virtual void beforeModify(TableId table, std::uint32_t page_id) = 0;

  protected:
    PageWriteObserver() = default;
    PageWriteObserver(const PageWriteObserver&) = delete;
    PageWriteObserver& operator=(const PageWriteObserver&) = delete;
};

class PoolPageSource final : public PageSource {
  public:
    // pool i pager moraju nadživjeti izvor; pool mora čitati i pisati kroz isti pager.
    // observer (može biti nullptr) mora nadživjeti izvor.
    PoolPageSource(BufferPool& pool, Pager& pager, TableId table,
                   PageWriteObserver* observer = nullptr);

    // Ponovno čita broj stranica iz datoteke (nakon rollbacka koji je vratio veličinu datoteke).
    // Stabilnost objekta se čuva namjerno: otvoreni kursori drže pokazivač na ovaj izvor.
    void reload();

    // Broj stranica uključujući one dodane kroz append() koje još nisu na disku.
    std::uint32_t pageCount() override;

    // BufferPool::fetch; baca za page_id >= pageCount().
    PageHandle fetch(std::uint32_t page_id) override;

    // BufferPool::create za page_id == pageCount() (bez čitanja s diska); tek nakon uspjeha
    // brojač raste.
    PageHandle append() override;

    // Najava izmjene prije mijenjanja bajtova: javlja je promatraču (journal). Prljavost ne
    // označava: to radi PageHandle::markDirty() u TableHeapu, a fetch bi lažno povećao hits.
    void write(std::uint32_t page_id) override;

  private:
    BufferPool& pool_;
    Pager& pager_;
    TableId table_;
    std::uint32_t count_;
    PageWriteObserver* observer_;
};

} // namespace lusql
