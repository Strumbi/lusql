#include "storage/persistent_storage.h"

#include "index/btree_index.h"
#include "index/hash_index.h"
#include "index/value_key.h"
#include "lusql/error.h"
#include "storage/db_dir.h"
#include "storage/fault.h"
#include "storage/row_codec.h"
#include "storage/storage_contract.h"
#include "storage/table_heap.h"

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstring>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace lusql {

namespace {

using contract::checkRow;
using contract::unknownIndex;
using contract::unknownTable;

std::unique_ptr<Index> makeIndex(IndexKind k, Type t) {
    switch (k) {
    case IndexKind::Hash:
        return std::make_unique<HashIndex>(t);
    case IndexKind::BTree:
        return std::make_unique<BTreeIndex>(t);
    }
    throw errors::internal("storage: unknown index kind");
}

std::uint64_t journalKey(TableId table, std::uint32_t page) {
    return (static_cast<std::uint64_t>(table) << 32) | page;
}

Row padded(Row row, std::size_t width) {
    if (row.size() < width)
        row.resize(width, kNull);
    return row;
}

[[noreturn]] void needsRecovery() {
    throw errors::internal("storage: database needs recovery after failed rollback; reopen it");
}

} // namespace

// Lijeni iterator: drži samo kursor (najviše jedan pin između next() poziva). Svaki next()
// iznova traži tablicu i uspoređuje generaciju, pa drop daje definiranu grešku, a ne UB.
class PersistentStorage::Iterator final : public RowIterator {
  public:
    Iterator(PersistentStorage& s, TableId id, Table& t)
        : s_(s), id_(id), gen_(t.generation), cur_(TableHeap(*t.source, id).scan()) {}

    std::optional<ScanItem> next() override {
        if (done_)
            return std::nullopt;
        s_.checkUsable();
        auto it = s_.tables_.find(id_);
        if (it == s_.tables_.end() || it->second->generation != gen_)
            contract::tableDroppedDuringScan(id_);
        Table& t = *it->second;
        auto item = cur_.next();
        if (!item) {
            done_ = true;
            return std::nullopt;
        }
        return ScanItem{item->first, s_.decode(t, id_, item->first, item->second)};
    }

  private:
    PersistentStorage& s_;
    TableId id_;
    std::uint64_t gen_;
    TableHeap::Cursor cur_;
    bool done_ = false;
};

PersistentStorage::PersistentStorage(std::filesystem::path dir, std::size_t poolCapacity)
    : dir_(std::move(dir)), pager_(dir_), journal_(dir_), pool_(*this, poolCapacity) {}

// Namjerno bez flusha: vidi komentar u zaglavlju (trajnost ne ovisi o destruktorima).
PersistentStorage::~PersistentStorage() = default;

PersistentStorage::LockFd::~LockFd() {
    reset();
}

void PersistentStorage::LockFd::reset() noexcept {
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
}

std::unique_ptr<PersistentStorage> PersistentStorage::open(const std::filesystem::path& dir,
                                                           std::size_t poolCapacity) {
    // 1. direktorij
    std::filesystem::path d = dbdir::openOrCreate(dir);

    // 2. ekskluzivni neblokirajući flock; fd se drži do uništenja storagea
    const std::string lockPath = (d / std::string(dbdir::kLockFile)).string();
    int fd = ::open(lockPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        throw errors::internal("storage: cannot open lock file " + lockPath + ": " +
                               std::strerror(errno));
    LockFd lock(fd);
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK)
            throw errors::internal("storage: database " + d.string() +
                                   " is locked by another process");
        throw errors::internal("storage: flock failed on " + lockPath + ": " +
                               std::strerror(errno));
    }

    // 3. zaostali *.tmp nikad nije commit točka
    dbdir::removeStaleTmp(d);

    // 4. catalog.bin (bajtovi se samo izlažu)
    auto bytes = dbdir::readFile(d / std::string(dbdir::kCatalogFile));
    if (!bytes) {
        std::error_code ec;
        const bool hasJournal = std::filesystem::exists(d / std::string(dbdir::kJournalFile), ec);
        if (hasJournal || !dbdir::listTableFiles(d).empty())
            throw errors::corrupt("catalog: catalog.bin missing but table files exist");
    }

    auto s = std::make_unique<PersistentStorage>(d, poolCapacity);
    s->lock_ = std::move(lock);
    s->catalogBytes_ = std::move(bytes);

    // 5. oporavak iz journala, prije nego itko dotakne stranice
    s->recoverFromJournal();
    return s;
}

void PersistentStorage::removeOrphans(const std::vector<TableId>& keep) {
    checkUsable();
    dbdir::removeOrphanTableFiles(dir_, keep);
}

// ---- PageIO: jedini put do .tbl datoteka ----

std::uint32_t PersistentStorage::pageCount(TableId table) {
    return pager_.pageCount(table);
}

void PersistentStorage::read(TableId table, std::uint32_t page_id, page::PageBytes out) {
    pager_.read(table, page_id, out);
}

void PersistentStorage::write(TableId table, std::uint32_t page_id, page::PageBytes data) {
    // Pravilo "journal na disku prije podataka": nijedan pwrite u .tbl ne zaobilazi ovo.
    journal_.syncIfDirty();
    pager_.write(table, page_id, data);
    if (flushing_) {
        if (!flushedFirst_) {
            flushedFirst_ = true;
            fault::crashPoint("mid_flush");
        }
    } else {
        fault::crashPoint("evict_write");
    }
}

// ---- journaliranje ----

void PersistentStorage::touch(TableId id) {
    if (startPages_.contains(id))
        return;
    const std::uint32_t pages = tableOrThrow(id).source->pageCount();
    journal_.recordFileSize(id, pages);
    startPages_.emplace(id, pages);
    touched_.push_back(id);
}

void PersistentStorage::beforeModify(TableId table, std::uint32_t page_id) {
    const auto it = startPages_.find(table);
    if (it == startPages_.end())
        throw errors::internal("storage: write to table " + std::to_string(table) +
                               " outside a journaled operation");
    // Nove stranice naredbe nemaju original; poništava ih FILE_SIZE (truncate).
    if (page_id >= it->second)
        return;
    const std::uint64_t key = journalKey(table, page_id);
    if (journaled_.contains(key))
        return;
    // Original: stranica < početnog pageCount nikad nije izmijenjena u ovoj naredbi dok nije
    // journalirana (svaka izmjena prolazi kroz ovu najavu), pa je disk još uvijek original,
    // bez obzira na to je li stranica rezidentna. Čitanje s Pagera ne dira hits/misses.
    page::PageBuffer original;
    pager_.read(table, page_id, original);
    journal_.recordPage(table, page_id, original);
    journaled_.insert(key);
}

void PersistentStorage::clearStatementState() noexcept {
    startPages_.clear();
    touched_.clear();
    journaled_.clear();
    pendingDrops_.clear();
    ddlUndo_.clear();
    ddlCommitted_ = false;
    flushing_ = false;
    flushedFirst_ = false;
}

void PersistentStorage::finalizeDropsBestEffort() noexcept {
    while (!pendingDrops_.empty()) {
        const std::size_t before = pendingDrops_.size();
        try {
            finalizeDrop(0);
        } catch (...) {
            // Ako je greška prije izbacivanja zapisa, izbaci ga ručno (nema beskonačne petlje).
            if (pendingDrops_.size() == before)
                pendingDrops_.erase(pendingDrops_.begin());
        }
    }
}

void PersistentStorage::finalizeDrop(std::size_t i) {
    const TableId id = pendingDrops_[i].first;
    fault::failPoint("drop_unlink");
    pager_.remove(id);
    pendingDrops_.erase(pendingDrops_.begin() + static_cast<std::ptrdiff_t>(i));
    pager_.sync(id); // fsync direktorija nakon unlinka
}

void PersistentStorage::checkUsable() const {
    if (poisoned_)
        needsRecovery();
}

// ---- granice naredbe ----

void PersistentStorage::beginStatement() {
    checkUsable();
    // Prethodna naredba nije zatvorena: vrati je, inače bi deduplikacija journala izgubila
    // original i journal bi sadržavao već izmijenjene stranice.
    // DDL bez granica naredbe (npr. postavljanje u testovima: createTable pa odmah begin) ostaje
    // kakav je bio: zapisi poništavanja se odbacuju (implicitno potvrđeno), a odgođeni dropovi
    // se i dalje vraćaju starom petljom u rollbackStatement. Samo ddlCommitted_ traži zatvaranje.
    if (!ddlCommitted_)
        ddlUndo_.clear();
    if (!touched_.empty() || !pendingDrops_.empty() || journal_.active() || ddlCommitted_) {
        rollbackStatement();
        checkUsable();
    }
    clearStatementState();
}

void PersistentStorage::commitStatement() {
    checkUsable();
    if (touched_.empty()) {
        // Ništa journalirano (npr. samo DDL): preostaju odgođeni unlinkovi.
        if (ddlCommitted_) {
            // Catalog je već potvrdio DDL: greška unlinka ne smije srušiti naredbu; datoteka
            // ostaje siroče za removeOrphanTableFiles.
            finalizeDropsBestEffort();
        } else {
            while (!pendingDrops_.empty())
                finalizeDrop(0);
        }
        journal_.discard();
        clearStatementState();
        // Invarijanta write-through: naredba bez dirnutih tablica ne ostavlja prljave stranice.
        assert(pool_.stats().dirty == 0);
        return;
    }

    journal_.syncIfDirty();
    fault::crashPoint("journal_synced");

    flushing_ = true;
    flushedFirst_ = false;
    try {
        for (TableId id : touched_) {
            if (tables_.contains(id))
                pool_.flush(id);
        }
    } catch (...) {
        flushing_ = false;
        throw;
    }
    flushing_ = false;

    for (TableId id : touched_) {
        if (tables_.contains(id))
            pager_.sync(id); // i fsync direktorija ako je datoteka nova
    }
    fault::crashPoint("after_rows");

    if (ddlCommitted_) {
        finalizeDropsBestEffort();
    } else {
        while (!pendingDrops_.empty())
            finalizeDrop(0);
    }

    journal_.discard(); // COMMIT TOČKA
    fault::crashPoint("after_commit");
    clearStatementState();
    // Invarijanta write-through: nakon naredbe nema prljavih stranica (flush ih je zapisao).
    assert(pool_.stats().dirty == 0);
}

void PersistentStorage::rollbackStatement() noexcept {
    if (poisoned_)
        return;
    try {
        std::vector<TableId> ids = touched_;
        for (const auto& d : pendingDrops_) {
            if (std::find(ids.begin(), ids.end(), d.first) == ids.end())
                ids.push_back(d.first);
        }
        for (TableId id : ids)
            pool_.discard(id);

        // Zatvori deskriptor, a datoteku ostavi: replay je čita po putanji i briše je tek kad
        // je sve vraćeno. Isti kod kao oporavak pri pokretanju.
        journal_.abandon();
        Journal::replay(dir_, pager_);

        // Poništavanje DDL-a obrnutim redom (prazno ako je persistCatalog uspio ili nije bilo
        // DDL-a). Indeksi se grade tek NAKON ovoga (reloadTable niže), kad su stupac
        // (AddedColumn) i indeks (CreatedIndex) već uklonjeni.
        for (std::size_t k = ddlUndo_.size(); k > 0; --k) {
            const DdlUndo& u = ddlUndo_[k - 1];
            switch (u.kind) {
            case DdlUndo::Kind::CreatedTable: {
                pool_.discard(u.table);
                tables_.erase(u.table);
                pager_.remove(u.table);
                break;
            }
            case DdlUndo::Kind::AddedColumn: {
                auto it = tables_.find(u.table);
                if (it != tables_.end() && it->second->types.size() > u.oldWidth)
                    it->second->types.erase(it->second->types.begin() +
                                                static_cast<std::ptrdiff_t>(u.oldWidth),
                                            it->second->types.end());
                break;
            }
            case DdlUndo::Kind::CreatedIndex: {
                auto it = tables_.find(u.table);
                if (it != tables_.end()) {
                    if (IndexEntry* e = findIndex(*it->second, u.indexName))
                        it->second->indexes.erase(it->second->indexes.begin() +
                                                  (e - it->second->indexes.data()));
                }
                break;
            }
            case DdlUndo::Kind::DroppedTable: {
                // Zapis se izbacuje iz pendingDrops_ čim se tablica vrati: nikad ne ostaje
                // zapis s moved-from (nullptr) pokazivačem koji bi kasnije petlja ispod
                // ugurala u tables_ (npr. kad isti slijed ima CreatedTable za isti id).
                for (std::size_t i = 0; i < pendingDrops_.size(); ++i) {
                    if (pendingDrops_[i].first != u.table)
                        continue;
                    if (pendingDrops_[i].second && !tables_.contains(u.table))
                        tables_.emplace(u.table, std::move(pendingDrops_[i].second));
                    pendingDrops_.erase(pendingDrops_.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
                break;
            }
            }
        }

        if (ddlCommitted_) {
            // Catalog je potvrdio DDL: dropovi se ne vraćaju nego finaliziraju (best-effort).
            finalizeDropsBestEffort();
        } else {
            // Tablice dropane u ovoj naredbi vraćaju se u memoriju (datoteka nije obrisana).
            for (auto& d : pendingDrops_) {
                if (d.second && !tables_.contains(d.first))
                    tables_.emplace(d.first, std::move(d.second));
            }
            pendingDrops_.clear();
        }

        for (TableId id : ids) {
            auto it = tables_.find(id);
            if (it != tables_.end() && it->second)
                reloadTable(id, *it->second);
        }
        clearStatementState();
    } catch (...) {
        // Journal ostaje na disku: sljedeće otvaranje baze oporavlja iz njega.
        poisoned_ = true;
        journal_.abandon();
    }
}

// ---- tablice ----

PersistentStorage::Table& PersistentStorage::tableOrThrow(TableId id) {
    auto it = tables_.find(id);
    if (it == tables_.end())
        unknownTable(id);
    return *it->second;
}

std::unique_ptr<PersistentStorage::Table> PersistentStorage::makeTable(TableId id,
                                                                       std::vector<Type> types) {
    auto t = std::make_unique<Table>();
    t->types = std::move(types);
    PageWriteObserver* observer = this;
    t->source = std::make_unique<PoolPageSource>(pool_, pager_, id, observer);
    return t;
}

void PersistentStorage::recoverFromJournal() {
    checkUsable();
    Journal::replay(dir_, pager_);
}

void PersistentStorage::attachTable(TableId id, std::vector<Type> columnTypes) {
    checkUsable();
    if (id == kInvalidTableId)
        contract::invalidTableId();
    if (tables_.contains(id))
        contract::tableExists(id);
    if (columnTypes.empty())
        contract::tableNoColumns(id);
    auto t = makeTable(id, std::move(columnTypes));
    t->liveRows = TableHeap(*t->source, id).liveRows();
    t->generation = nextGeneration_;
    tables_.emplace(id, std::move(t));
    ++nextGeneration_;
}

void PersistentStorage::createTable(TableId id, std::vector<Type> columnTypes) {
    checkUsable();
    if (id == kInvalidTableId)
        contract::invalidTableId();
    if (tables_.contains(id))
        contract::tableExists(id);
    if (columnTypes.empty())
        contract::tableNoColumns(id);
    // Ista tablica dropana u istoj naredbi: ponovno stvaranje je konačni drop (id-evi se u
    // pravilu ne ponavljaju, pa se ovo događa samo bez granica naredbe).
    for (std::size_t i = 0; i < pendingDrops_.size(); ++i) {
        if (pendingDrops_[i].first == id) {
            finalizeDrop(i);
            break;
        }
    }
    ddlUndo_.reserve(ddlUndo_.size() + 1); // push_back niže ne smije baciti
    // Zaostala datoteka bez tablice je siroče (pad prije commita cataloga); nova tablica
    // mora početi prazna.
    pager_.remove(id);
    pager_.sync(id);
    auto t = makeTable(id, std::move(columnTypes));
    t->generation = nextGeneration_;
    tables_.emplace(id, std::move(t));
    ++nextGeneration_;
    ddlUndo_.push_back(DdlUndo{DdlUndo::Kind::CreatedTable, id, 0, {}});
}

void PersistentStorage::dropTable(TableId id) {
    checkUsable();
    auto it = tables_.find(id);
    if (it == tables_.end())
        unknownTable(id);
    pendingDrops_.reserve(pendingDrops_.size() + 1); // emplace_back niže ne smije baciti
    ddlUndo_.reserve(ddlUndo_.size() + 1);
    pool_.discard(id);
    pendingDrops_.emplace_back(id, std::move(it->second));
    tables_.erase(it);
    ddlUndo_.push_back(DdlUndo{DdlUndo::Kind::DroppedTable, id, 0, {}});
}

void PersistentStorage::addColumn(TableId id, Type type) {
    checkUsable();
    Table& t = tableOrThrow(id);
    ddlUndo_.reserve(ddlUndo_.size() + 1);
    const std::size_t oldWidth = t.types.size();
    t.types.push_back(type);
    ddlUndo_.push_back(DdlUndo{DdlUndo::Kind::AddedColumn, id, oldWidth, {}});
}

Row PersistentStorage::decode(const Table& t, TableId id, RID rid,
                              const std::vector<std::uint8_t>& bytes) const {
    auto row = decodeRow(bytes, t.types);
    if (!row)
        throw errors::corrupt("table " + std::to_string(id) + " rid " + contract::ridText(rid) +
                              ": bad record");
    return padded(std::move(*row), t.types.size());
}

std::unique_ptr<Index> PersistentStorage::buildIndex(Table& t, TableId id, std::size_t column,
                                                     IndexKind kind) {
    auto idx = makeIndex(kind, t.types[column]);
    TableHeap heap(*t.source, id);
    auto cur = heap.scan();
    while (auto item = cur.next()) {
        const Row row = decode(t, id, item->first, item->second);
        idx->insert(row[column], item->first);
    }
    return idx;
}

void PersistentStorage::reloadTable(TableId id, Table& t) {
    t.source->reload();
    t.liveRows = TableHeap(*t.source, id).liveRows();
    // Indeksi su samo u memoriji i nisu journalirani: grade se ponovno iz vraćenih stranica.
    for (IndexEntry& e : t.indexes)
        e.index = buildIndex(t, id, e.column, e.kind);
}

// ---- retci ----

RID PersistentStorage::insert(TableId id, const Row& row) {
    checkUsable();
    Table& t = tableOrThrow(id);
    checkRow(t.types, id, row);
    const std::vector<std::uint8_t> rec = encodeRow(row, t.types);
    checkRecordSize(rec.size());
    touch(id);
    TableHeap heap(*t.source, id);
    TableHeap::PreparedInsert p = heap.prepareInsert(rec); // sve što smije baciti
    const RID rid = p.rid;
    std::size_t done = 0;
    try {
        for (; done < t.indexes.size(); ++done) {
            IndexEntry& e = t.indexes[done];
            e.index->insert(row[e.column], rid);
        }
    } catch (...) {
        while (done > 0) {
            --done;
            IndexEntry& e = t.indexes[done];
            try {
                e.index->remove(row[e.column], rid);
            } catch (...) {
            }
        }
        throw;
    }
    p.apply();
    ++t.liveRows;
    return rid;
}

Row PersistentStorage::get(TableId id, RID rid) {
    checkUsable();
    Table& t = tableOrThrow(id);
    TableHeap heap(*t.source, id);
    return decode(t, id, rid, heap.get(rid));
}

void PersistentStorage::update(TableId id, RID rid, const Row& row) {
    checkUsable();
    Table& t = tableOrThrow(id);
    TableHeap heap(*t.source, id);
    // Najprije RID (redoslijed grešaka kao u InMemoryStorage), pa red.
    const Row oldRow = decode(t, id, rid, heap.get(rid));
    checkRow(t.types, id, row);
    const std::vector<std::uint8_t> rec = encodeRow(row, t.types);
    checkRecordSize(rec.size());
    touch(id);
    TableHeap::PreparedUpdate p = heap.prepareUpdate(rid, rec);

    // Indeks se dira samo kad se ključ promijenio (inače bi RID bio dvaput pod istim ključem).
    auto changes = [&](const IndexEntry& e) {
        const Value& oldK = oldRow[e.column];
        const Value& newK = row[e.column];
        const bool oldOk = isIndexable(oldK);
        const bool newOk = isIndexable(newK);
        return !((!oldOk && !newOk) || (oldOk && newOk && keyEquals(oldK, newK)));
    };
    // Faza 1 (alocira): novi ključevi. Pri kvaru se uklone samo upravo ubačeni parovi.
    std::vector<std::size_t> inserted;
    inserted.reserve(t.indexes.size());
    try {
        for (std::size_t k = 0; k < t.indexes.size(); ++k) {
            IndexEntry& e = t.indexes[k];
            if (!changes(e))
                continue;
            if (isIndexable(row[e.column]))
                e.index->insert(row[e.column], rid);
            inserted.push_back(k);
        }
    } catch (...) {
        for (std::size_t j = inserted.size(); j > 0; --j) {
            IndexEntry& e = t.indexes[inserted[j - 1]];
            if (isIndexable(row[e.column]))
                e.index->remove(row[e.column], rid);
        }
        throw;
    }
    p.apply(); // noexcept
    // Faza 2 (ne alocira): stari ključevi.
    for (std::size_t k : inserted) {
        IndexEntry& e = t.indexes[k];
        if (isIndexable(oldRow[e.column]))
            e.index->remove(oldRow[e.column], rid);
    }
}

void PersistentStorage::remove(TableId id, RID rid) {
    checkUsable();
    Table& t = tableOrThrow(id);
    TableHeap heap(*t.source, id);
    const Row oldRow = decode(t, id, rid, heap.get(rid));
    touch(id);
    TableHeap::PreparedRemove p = heap.prepareRemove(rid);
    // Index::remove postojećeg para ne alocira i ne baca; tombstone tek nakon svih.
    for (IndexEntry& e : t.indexes)
        e.index->remove(oldRow[e.column], rid);
    p.apply();
    if (t.liveRows > 0)
        --t.liveRows;
}

std::unique_ptr<RowIterator> PersistentStorage::scan(TableId id) {
    checkUsable();
    Table& t = tableOrThrow(id);
    return std::make_unique<Iterator>(*this, id, t);
}

std::size_t PersistentStorage::rowCount(TableId id) {
    checkUsable();
    return static_cast<std::size_t>(tableOrThrow(id).liveRows);
}

// ---- indeksi ----

PersistentStorage::IndexEntry* PersistentStorage::findIndex(Table& t,
                                                            std::string_view name) noexcept {
    for (IndexEntry& e : t.indexes) {
        if (e.name == name)
            return &e;
    }
    return nullptr;
}

void PersistentStorage::createIndex(TableId id, std::string name, std::size_t column,
                                    IndexKind kind) {
    checkUsable();
    Table& t = tableOrThrow(id);
    if (findIndex(t, name))
        contract::indexExists(name, id);
    if (column >= t.types.size())
        contract::columnOutOfRange(column, id);
    ddlUndo_.reserve(ddlUndo_.size() + 1);
    DdlUndo undo{DdlUndo::Kind::CreatedIndex, id, 0, name}; // kopija imena prije moveanja
    auto idx = buildIndex(t, id, column, kind);
    t.indexes.push_back(IndexEntry{std::move(name), column, kind, std::move(idx)});
    ddlUndo_.push_back(std::move(undo));
}

void PersistentStorage::persistCatalog(const std::vector<std::uint8_t>& bytes) {
    checkUsable();
    if (!touched_.empty())
        throw errors::internal("storage: catalog persisted with uncommitted row changes");
    dbdir::replaceFileAtomic(dir_, dbdir::kCatalogFile, bytes);
    // Od ovdje DDL naredbe je potvrđen (noexcept dio).
    ddlUndo_.clear();
    ddlCommitted_ = true;
}

void PersistentStorage::dropIndex(TableId id, std::string_view name) {
    checkUsable();
    Table& t = tableOrThrow(id);
    IndexEntry* e = findIndex(t, name);
    if (!e)
        unknownIndex(name, id);
    t.indexes.erase(t.indexes.begin() + (e - t.indexes.data()));
}

const Index& PersistentStorage::index(TableId id, std::string_view name) {
    checkUsable();
    Table& t = tableOrThrow(id);
    IndexEntry* e = findIndex(t, name);
    if (!e)
        unknownIndex(name, id);
    return *e->index;
}

} // namespace lusql
