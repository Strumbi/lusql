// BufferPool (§9, korak 11b.2): fiksni broj frameova od 4 KiB, pin/unpin, LRU izbacivanje
// samo nepinanih stranica, prljava stranica se zapisuje prije izbacivanja. Ne zna za journal.
//
// Svaki frame je u točno jednoj od tri liste (free_, lru_, pinned_), a prelazi među njima
// idu kroz splice, pa nema alokacije u vrućem putu.
#pragma once

#include "storage/page_handle.h"
#include "storage/page_io.h"

#include <cstddef>
#include <list>
#include <unordered_map>
#include <vector>

namespace lusql {

class BufferPool final : public PinOwner {
  public:
    // Najmanji dopušteni kapacitet; manji baca internal.
    static constexpr std::size_t kMinCapacity = 8;

    BufferPool(PageIO& io, std::size_t capacity);

    std::size_t capacity() const noexcept { return frames_.size(); }

    // Broj trenutno zauzetih frameova (stranica u mapi); invarijanta: resident() <= capacity().
    std::size_t resident() const noexcept { return resident_; }

    // Najveći broj istovremeno rezidentnih stranica ikad; invarijanta: <= capacity().
    std::size_t maxResident() const noexcept { return maxResident_; }

    // Pinira stranicu (čita je s diska ako nije rezidentna). Baca ako su svi frameovi
    // pinani, ako zapis prljave žrtve ne uspije (žrtva ostaje rezidentna i prljava) ili ako
    // čitanje ne uspije.
    PageHandle fetch(PageKey key);

    // Pinira nuliranu, prljavu stranicu bez čitanja s diska. Ako je stranica već
    // rezidentna, nulira se.
    PageHandle create(PageKey key);

    // Zapisuje sve prljave rezidentne stranice tablice (i pinane); bez fsync-a.
    void flush(TableId table);

    // Odbacuje sve rezidentne stranice tablice bez zapisa. Pinani frame se odbacuje pri
    // unpinu; novi fetch istog ključa čita s diska.
    void discard(TableId table);

    void unpin(std::size_t frame) noexcept override;
    void markDirty(std::size_t frame) noexcept override;

  private:
    struct Frame {
        page::PageBuffer data{};
        PageKey key{};
        std::list<std::size_t>::iterator node;
        std::size_t pins = 0;
        bool resident = false;
        bool dirty = false;
        bool discarded = false;
    };

    // Vraća frame (u free_ ili na početku lru_) spreman za novu stranicu; zapisuje prljavu
    // žrtvu prije izbacivanja.
    std::size_t acquire();

    // Poziva se nakon što je frame postao rezidentan; održava maxResident_ i provjerava
    // invarijantu.
    void noteOccupied() noexcept;

    PageIO& io_;
    std::size_t resident_ = 0;
    std::size_t maxResident_ = 0;
    std::vector<Frame> frames_;
    std::list<std::size_t> free_;
    std::list<std::size_t> lru_; // nepinani rezidentni; front = najstariji
    std::list<std::size_t> pinned_;
    std::unordered_map<PageKey, std::size_t, PageKeyHash> map_;
};

} // namespace lusql
