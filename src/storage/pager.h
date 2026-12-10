// Pager (§9, korak 11b.1): čita i piše stranice od 4 KiB po (table, page_id) preko
// pread/pwrite. Drži po jedan deskriptor po tablici, otvoren lijeno. Ne zna za slotove,
// journal ni buffer pool.
#pragma once

#include "storage/page_io.h"

#include <filesystem>
#include <unordered_map>

namespace lusql {

class Pager final : public PageIO {
  public:
    // dir mora postojati (dbdir::openOrCreate).
    explicit Pager(std::filesystem::path dir);
    ~Pager() override;

    // Veličina datoteke / 4096; 0 ako datoteka ne postoji. Veličina koja nije višekratnik
    // od 4096 baca corrupt.
    std::uint32_t pageCount(TableId table) override;

    // Stranica izvan datoteke, loš checksum ili kriv page_id bacaju corrupt.
    void read(TableId table, std::uint32_t page_id, page::PageBytes out) override;

    // Žigosa checksum u data, pa pwrite. Stvara datoteku po potrebi (O_CREAT) i pamti da
    // treba syncDir.
    void write(TableId table, std::uint32_t page_id, page::PageBytes data) override;

    // fsync datoteke tablice (ako je otvorena) i, ako je od zadnjeg sync-a stvorena ili
    // obrisana datoteka, fsync direktorija.
    void sync(TableId table);

    // Skraćuje datoteku na `pages` stranica; 0 briše datoteku (unlink).
    void truncate(TableId table, std::uint32_t pages);

    // Zatvara i briše datoteku tablice; nepostojeća nije greška.
    void remove(TableId table);

  private:
    class File {
      public:
        File() = default;
        explicit File(int fd) : fd_(fd) {}
        ~File();
        File(File&& o) noexcept;
        File& operator=(File&& o) noexcept;
        File(const File&) = delete;
        File& operator=(const File&) = delete;
        int fd() const { return fd_; }

      private:
        int fd_ = -1;
    };

    std::filesystem::path pathOf(TableId table) const;
    // Vraća fd ili -1 ako datoteka ne postoji i create je false.
    int openFile(TableId table, bool create);

    std::filesystem::path dir_;
    std::unordered_map<TableId, File> files_;
    bool dir_dirty_ = false;
};

} // namespace lusql
