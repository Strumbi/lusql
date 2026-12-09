#include "engine/ddl.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "catalog/schema.h"
#include "lusql/error.h"
#include "lusql/type.h"

namespace lusql::engine {

// Commit DDL-a je `catalog = std::move(next)`: mora biti noexcept, inače bi se nakon izmjene
// storagea Catalog mogao ne ažurirati. Kopija mora postojati jer se mijenja kopija.
static_assert(std::is_copy_constructible_v<Catalog> && std::is_nothrow_move_assignable_v<Catalog>,
              "DDL atomicity relies on a copyable Catalog with noexcept move assignment");

// Obrazac svake DDL naredbe (faza 11, korak 11c.3):
//   Catalog next = catalog; next.<mutator>(...);  // validacija na kopiji, ništa nije dirnuto
//   auto bytes = next.serialize();                // jedini bad_alloc prije storagea
//   storage.<op>(...);                            // izmjena u memoriji + undo zapis u storageu
//   storage.persistCatalog(bytes);                // DDL COMMIT TOČKA (rename catalog.bin)
//   catalog = std::move(next);                    // noexcept
// Ako bilo što baci prije povratka persistCatalog, Engine::execute zove rollbackStatement(),
// koji poništava DDL izmjenu storagea; Catalog nije dirnut jer se mijenja samo kopija.
//
// Zašto ovdje nema catch ni kompenzacije: kompenzacija relativnom operacijom (npr.
// storage.dropTable(id) nakon neuspjelog zapisa cataloga) i poništavanje u rollbackStatement ne
// mogu koegzistirati. dropTable bi tablicu premjestio u pendingDrops_, a rollback bi je vratio
// natrag: ostala bi "sablasna" tablica koju Catalog ne zna, pa bi sljedeći CREATE TABLE s istim
// id-em pukao. Poništavanje DDL-a zato živi samo u storageu (storage_engine.h).

namespace {

// Trenutna shema tablice u kopiji; mora biti ista tablica (id) kao u bound naredbi.
const TableSchema& requireSameTable(const Catalog& next, const std::string& name, TableId id) {
    const TableSchema* cur = next.findTable(name);
    if (cur == nullptr || cur->id != id) {
        throw errors::internal("engine: table " + name + " changed between bind and execute");
    }
    return *cur;
}

const TableSchema& requireSameTable(const Catalog& next, const TableSchema& snapshot) {
    return requireSameTable(next, snapshot.name, snapshot.id);
}

void createTable(const bound::BoundCreateTable& s, Catalog& catalog, StorageEngine& storage) {
    Catalog next = catalog;
    // nextTableId_ raste samo u kopiji; pri grešci storagea id nije potrošen.
    const TableId id = next.createTable(s.name, s.columns);
    std::vector<Type> types;
    types.reserve(s.columns.size());
    for (const ColumnDef& c : s.columns) {
        types.push_back(c.type);
    }
    const std::vector<std::uint8_t> bytes = next.serialize();
    storage.createTable(id, std::move(types));
    storage.persistCatalog(bytes); // DDL commit točka
    catalog = std::move(next);
}

void dropTable(const bound::BoundDropTable& s, Catalog& catalog, StorageEngine& storage) {
    if (!s.exists) {
        // IF EXISTS nad nepostojećom tablicom: no-op. Ništa se nije promijenilo, pa nema ni
        // zapisa cataloga (catalog.bin ostaje bajt-identičan).
        return;
    }
    Catalog next = catalog;
    // Zastarjeli DROP (DROP + CREATE iste tablice između bind i execute) ne smije obrisati
    // novu tablicu: id mora biti onaj iz trenutka vezanja (BoundDropTable::id, faza 10).
    const TableId id = requireSameTable(next, s.name, s.id).id;
    next.dropTable(s.name);
    const std::vector<std::uint8_t> bytes = next.serialize();
    // PersistentStorage tablicu samo premješta u pendingDrops_; datoteka se briše tek u
    // commitStatement, nakon potvrđenog zapisa cataloga.
    storage.dropTable(id);
    storage.persistCatalog(bytes); // DDL commit točka
    catalog = std::move(next);
}

void addColumn(const bound::BoundAlterAddColumn& s, Catalog& catalog, StorageEngine& storage) {
    Catalog next = catalog;
    const TableId id = requireSameTable(next, s.table).id;
    next.addColumn(s.table.name, s.column);
    const std::vector<std::uint8_t> bytes = next.serialize();
    storage.addColumn(id, s.column.type);
    storage.persistCatalog(bytes); // DDL commit točka
    catalog = std::move(next);
}

void createIndex(const bound::BoundCreateIndex& s, Catalog& catalog, StorageEngine& storage) {
    if (s.column >= s.table.columns.size()) {
        throw errors::internal("engine: CREATE INDEX column position out of range");
    }
    Catalog next = catalog;
    const TableId id = requireSameTable(next, s.table).id;
    const std::string& column = s.table.columns[s.column].name;
    // Catalog provjerava globalnu jedinstvenost imena indeksa (storage samo unutar tablice).
    IndexDef def = next.createIndex(s.index, s.table.name, column, s.indexKind);
    if (next.columnIndex(s.table.name, column) != std::optional<std::size_t>(s.column)) {
        throw errors::internal("engine: column " + column + " changed position since bind");
    }
    const std::vector<std::uint8_t> bytes = next.serialize();
    // Ime točno kako je u Catalogu: storage uspoređuje bajtove.
    storage.createIndex(id, std::move(def.name), s.column, s.indexKind);
    storage.persistCatalog(bytes); // DDL commit točka
    catalog = std::move(next);
}

} // namespace

bool isDdl(bound::BoundStmtKind k) noexcept {
    switch (k) {
    case bound::BoundStmtKind::CreateTable:
    case bound::BoundStmtKind::DropTable:
    case bound::BoundStmtKind::AlterAddColumn:
    case bound::BoundStmtKind::CreateIndex:
        return true;
    case bound::BoundStmtKind::Insert:
    case bound::BoundStmtKind::Update:
    case bound::BoundStmtKind::Delete:
    case bound::BoundStmtKind::Select:
        return false;
    }
    return false; // nedostižno za valjane enum vrijednosti
}

void executeDdl(const bound::BoundStatement& s, Catalog& catalog, StorageEngine& storage) {
    switch (s.kind()) {
    case bound::BoundStmtKind::CreateTable:
        createTable(s.as<bound::BoundCreateTable>(), catalog, storage);
        return;
    case bound::BoundStmtKind::DropTable:
        dropTable(s.as<bound::BoundDropTable>(), catalog, storage);
        return;
    case bound::BoundStmtKind::AlterAddColumn:
        addColumn(s.as<bound::BoundAlterAddColumn>(), catalog, storage);
        return;
    case bound::BoundStmtKind::CreateIndex:
        createIndex(s.as<bound::BoundCreateIndex>(), catalog, storage);
        return;
    case bound::BoundStmtKind::Insert:
    case bound::BoundStmtKind::Update:
    case bound::BoundStmtKind::Delete:
    case bound::BoundStmtKind::Select:
        break;
    }
    throw errors::internal("engine: executeDdl called with a non-DDL statement");
}

} // namespace lusql::engine
