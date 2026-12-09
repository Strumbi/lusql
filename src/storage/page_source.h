// Apstraktni izvor stranica jedne tablice (§9, korak 11a.4). TableHeap radi samo nad ovim
// sučeljem; konkretnu implementaciju nad buffer poolom daje korak 11b.5, a testovi mogu
// koristiti jednostavan izvor u memoriji.
#pragma once

#include "storage/page_handle.h"

#include <cstdint>

namespace lusql {

class PageSource {
  public:
    virtual ~PageSource() = default;

    // Broj stranica tablice (uključujući meta stranicu 0). Prazna tablica ima 0.
    virtual std::uint32_t pageCount() = 0;

    // Pinira stranicu. Baca za page_id >= pageCount() ili I/O/corrupt grešku.
    virtual PageHandle fetch(std::uint32_t page_id) = 0;

    // Dodaje novu nuliranu stranicu na kraj i vraća je pinanu; njezin page_id je
    // pageCount() prije poziva. Pozivatelj (TableHeap) upisuje header.
    virtual PageHandle append() = 0;

    // Najava izmjene stranice, poziva se PRIJE mijenjanja bajtova (hook za rollback journal u
    // koraku 11c.2). Smije baciti; smije se pozvati više puta za istu stranicu.
    virtual void write(std::uint32_t page_id) = 0;

  protected:
    PageSource() = default;
    PageSource(const PageSource&) = delete;
    PageSource& operator=(const PageSource&) = delete;
};

} // namespace lusql
