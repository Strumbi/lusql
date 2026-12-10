// PersistentStorage (§9, korak 11c.2): trajna implementacija StorageEngine-a nad
// TableHeap + PoolPageSource + BufferPool + Pager, s rollback journalom po naredbi.
//
// Struktura:
// - PersistentStorage je sam PageIO za BufferPool. Njegov write() je JEDINI put do pwritea u
//   .tbl datoteku (izbacivanje i flush idu kroz pool, pool kroz ovaj write()), a on prvo zove
//   journal.syncIfDirty(). Pravilo "journal je na disku prije podataka" je zato strukturno.
// - PersistentStorage je i PageWriteObserver: PoolPageSource::write() mu javlja izmjenu stranice
//   prije mijenjanja bajtova, a on journalira originalnu sliku (najviše jednom po naredbi).
// - Indeksi su samo u memoriji (ne journaliraju se); rollback ih gradi ponovno skeniranjem.
// - Sheme tipova su vlastita kopija; Catalog se ne uključuje.
//
// Granice naredbe: vidi StorageEngine. Bez beginStatement() sve radi (journaliranje je lijeno),
// samo je cijeli niz izmjena jedna "naredba" do commitStatement()/rollbackStatement().
//
// dropTable ne briše .tbl odmah: unlink se odgađa do commitStatement(), a rollbackStatement()
// vraća tablicu (shemu, indekse, stranice) u memoriju.
//
// "Otrovano" stanje: ako rollbackStatement() ne uspije, sve ostale metode bacaju
// internal("storage: database needs recovery after failed rollback; reopen it"), a journal
// ostaje na disku da ga sljedeće otvaranje oporavi.
#pragma once

#include "index/index.h"
#include "storage/buffer_pool.h"
#include "storage/journal.h"
#include "storage/page_io.h"
#include "storage/pager.h"
#include "storage/pool_page_source.h"
#include "storage/storage_engine.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lusql {

class PersistentStorage final : public StorageEngine, private PageIO, private PageWriteObserver {
  public:
    static constexpr std::size_t kDefaultPoolCapacity = 256;

    // dir mora postojati (dbdir::openOrCreate). poolCapacity < BufferPool::kMinCapacity baca
    // internal("storage: buffer pool capacity must be at least 8 pages"). Konstruktor ne dira
    // disk: oporavak i prijavu postojećih tablica radi pozivatelj (recoverFromJournal,
    // attachTable), po redoslijedu pokretanja iz §9.
    explicit PersistentStorage(std::filesystem::path dir,
                               std::size_t poolCapacity = kDefaultPoolCapacity);

    // Cjelovito otvaranje baze (korak 11c.5), redoslijed: openOrCreate -> flock(<dir>/lock, LOCK_EX
    // |LOCK_NB; zauzeto = internal("storage: database DIR is locked by another process")) ->
    // removeStaleTmp -> čitanje catalog.bin (nema ga, a postoje .tbl ili journal =
    // corrupt("catalog: catalog.bin missing but table files exist")) -> Journal::replay.
    // Catalog se NE deserijalizira ovdje (storage ne smije uključiti catalog/catalog.h): bajtovi
    // su u catalogBytes(), a Engine zatim zove removeOrphans(keep), attachTable i createIndex.
    // Zaključavanje drži deskriptor dok storage živi; datoteka lock se nikad ne briše.
    static std::unique_ptr<PersistentStorage> open(const std::filesystem::path& dir,
                                                   std::size_t poolCapacity = kDefaultPoolCapacity);

    // Bajtovi catalog.bin pročitani u open(); nullopt = nova baza (Engine zapisuje početni catalog
    // kroz persistCatalog). Za storage koji nije stvoren kroz open() uvijek nullopt.
    const std::optional<std::vector<std::uint8_t>>& catalogBytes() const noexcept {
        return catalogBytes_;
    }

    // Briše .tbl datoteke čiji id nije u `keep` (dbdir::removeOrphanTableFiles). Zovi nakon
    // deserijalizacije cataloga, a prije attachTable; nikad prije oporavka journala.
    void removeOrphans(const std::vector<TableId>& keep);

    // Oporavak iz journala (Journal::replay nad vlastitim Pagerom). Zovi prije attachTable i
    // prije prvog čitanja stranica. Nema journala = no-op.
    void recoverFromJournal();

    // Prijavljuje tablicu koja već postoji na disku (ili je prazna, bez datoteke): učitava
    // pageCount i live_rows. Za razliku od createTable ne dira datoteku. Baca internal za id 0,
    // već prijavljen id ili praznu listu tipova. Indekse gradi pozivatelj kroz createIndex.
    void attachTable(TableId id, std::vector<Type> columnTypes);

    // Destruktor NE flusha stranice (korak 11c.4): nakon svake naredbe nema prljavih stranica
    // (write-through u commitStatement), pa nema što flushati. Trajnost ne smije ovisiti o
    // destruktorima, jer se pri kill -9 ne izvršavaju; inače bi testovi s urednim gašenjem bili
    // zeleni, a prava baza bi gubila podatke. Samo zatvara resurse (članovi se sami zatvaraju).
    ~PersistentStorage() override;

    // Nakon neuspjelog rollbacka.
    bool poisoned() const noexcept { return poisoned_; }

    void createTable(TableId id, std::vector<Type> columnTypes) override;
    void dropTable(TableId id) override;
    void addColumn(TableId id, Type type) override;
    RID insert(TableId id, const Row& row) override;
    Row get(TableId id, RID rid) override;
    void update(TableId id, RID rid, const Row& row) override;
    void remove(TableId id, RID rid) override;
    std::unique_ptr<RowIterator> scan(TableId id) override;
    std::size_t rowCount(TableId id) override;
    void createIndex(TableId id, std::string name, std::size_t column, IndexKind kind) override;
    void dropIndex(TableId id, std::string_view name) override;
    const Index& index(TableId id, std::string_view name) override;
    std::optional<PoolStats> poolStats() const override { return pool_.stats(); }

    void beginStatement() override;
    void commitStatement() override;
    void rollbackStatement() noexcept override;
    void persistCatalog(const std::vector<std::uint8_t>& bytes) override;

  private:
    // Zapis za poništavanje DDL-a naredbe (rollbackStatement ga primjenjuje obrnutim redom).
    struct DdlUndo {
        enum class Kind { CreatedTable, AddedColumn, CreatedIndex, DroppedTable };
        Kind kind;
        TableId table;
        std::size_t oldWidth = 0; // AddedColumn
        std::string indexName;    // CreatedIndex
    };

    struct IndexEntry {
        std::string name;
        std::size_t column;
        IndexKind kind;
        std::unique_ptr<Index> index;
    };
    struct Table {
        std::uint64_t generation = 0;
        std::vector<Type> types;
        std::unique_ptr<PoolPageSource> source;
        std::uint64_t liveRows = 0; // keš meta stranice; rollback ga ponovno čita
        std::vector<IndexEntry> indexes;
    };

    class Iterator;

    // PageIO (private): jedini put do pwritea.
    std::uint32_t pageCount(TableId table) override;
    void read(TableId table, std::uint32_t page_id, page::PageBytes out) override;
    void write(TableId table, std::uint32_t page_id, page::PageBytes data) override;

    // PageWriteObserver (private)
    void beforeModify(TableId table, std::uint32_t page_id) override;

    void checkUsable() const;
    Table& tableOrThrow(TableId id);
    static IndexEntry* findIndex(Table& t, std::string_view name) noexcept;
    std::unique_ptr<Table> makeTable(TableId id, std::vector<Type> types);

    // Prije prve izmjene tablice u naredbi: pamti početni pageCount i zapisuje FILE_SIZE.
    void touch(TableId id);
    void clearStatementState() noexcept;
    // Briše datoteku dropane tablice i sinkronizira direktorij; ukida zapis odgođenog dropa.
    void finalizeDrop(std::size_t i);
    // Finalizira sve odgođene dropove, gutajući greške (datoteka ostaje siroče).
    void finalizeDropsBestEffort() noexcept;

    Row decode(const Table& t, TableId id, RID rid, const std::vector<std::uint8_t>& bytes) const;
    std::unique_ptr<Index> buildIndex(Table& t, TableId id, std::size_t column, IndexKind kind);
    void reloadTable(TableId id, Table& t);

    // RAII deskriptor flocka; deklariran prvi pa se zatvara zadnji (zaključavanje nestaje pri
    // uništenju storagea).
    class LockFd {
      public:
        LockFd() = default;
        explicit LockFd(int fd) noexcept : fd_(fd) {}
        LockFd(LockFd&& o) noexcept : fd_(o.fd_) { o.fd_ = -1; }
        LockFd& operator=(LockFd&& o) noexcept {
            if (this != &o) {
                reset();
                fd_ = o.fd_;
                o.fd_ = -1;
            }
            return *this;
        }
        LockFd(const LockFd&) = delete;
        LockFd& operator=(const LockFd&) = delete;
        ~LockFd();

      private:
        void reset() noexcept;
        int fd_ = -1;
    };

    LockFd lock_;
    std::optional<std::vector<std::uint8_t>> catalogBytes_;
    std::filesystem::path dir_;
    Pager pager_;
    Journal journal_;
    BufferPool pool_;
    std::unordered_map<TableId, std::unique_ptr<Table>> tables_;
    std::uint64_t nextGeneration_ = 1;
    bool poisoned_ = false;

    // Stanje naredbe.
    std::unordered_map<TableId, std::uint32_t> startPages_; // + FILE_SIZE zapisan za te tablice
    std::vector<TableId> touched_;                          // redoslijed prvog dodira
    std::unordered_set<std::uint64_t> journaled_;           // (table << 32 | page)
    std::vector<std::pair<TableId, std::unique_ptr<Table>>> pendingDrops_;
    // DDL naredbe: dok persistCatalog nije uspio, rollbackStatement poništava ove zapise;
    // nakon uspjeha je ddlUndo_ prazan, a ddlCommitted_ = true (dropovi se samo finaliziraju).
    std::vector<DdlUndo> ddlUndo_;
    bool ddlCommitted_ = false;
    bool flushing_ = false;
    bool flushedFirst_ = false;
};

} // namespace lusql
