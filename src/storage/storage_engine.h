// Ugovor modula storage (zahtjevi §1, §7):
// - Ovisi samo o common/, lusql/{value,type,error}.h i catalog/schema.h (samo zbog TableId).
//   Ne uključuje catalog/catalog.h ni pipeline; sheme drži kao vlastitu kopiju tipova stupaca.
// - Storage je jedino mjesto koje mijenja retke.
// - Sve greške su errors::internal("storage: ...") i imaju jaku garanciju: prvo provjera, tek onda
// izmjena.
// - poolStats() je opcionalna statistika buffer poola (nullopt kad storage nema pool).
// - InMemoryStorage jaku garanciju drži i za bad_alloc: insert/update najprije dodaju nove ključeve
//   (alocira, uz poništenje bez alokacije), a stare brišu tek potom; Index::remove postojećeg para
//   ne alocira i ne baca.
#pragma once

#include "catalog/schema.h"
#include "common/rid.h"
#include "lusql/type.h"
#include "lusql/value.h"
#include "storage/pool_stats.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lusql {

class Index; // index/index.h; ovdje samo forward deklaracija da sučelje ostane lagano

using ScanItem = std::pair<RID, Row>;

// Lijeni iterator po živim redovima tablice; ne kopira cijelu tablicu.
// Ugovor:
// 1. Pozivatelj ne mijenja tablicu dok iterator nije potrošen (DML je validate-then-apply).
//    Implementacija i tada jamči da nema UB-a (svojstvo implementacije, ne ugovor).
// 2. Ako je tablica dropana dok iterator živi, sljedeći next() baca
//    internal("storage: table N dropped during scan").
// 3. Iterator ne smije nadživjeti storage (UB).
// 4. Nakon kraja next() uvijek vraća nullopt.
// 5. Ponovno otvaranje = novi poziv StorageEngine::scan().
class RowIterator {
  public:
    virtual ~RowIterator() = default;

    // Sljedeći živi red (tombstonei se preskaču) dopunjen NULL-ovima do trenutne širine
    // tablice, ili nullopt na kraju.
    virtual std::optional<ScanItem> next() = 0;

  protected:
    RowIterator() = default;
    RowIterator(const RowIterator&) = delete;
    RowIterator& operator=(const RowIterator&) = delete;
};

// Apstraktni storage redaka. Nije kopirljiv ni premjestiv.
// Zajednički uvjeti grešaka (internal):
// - nepoznat TableId (u bilo kojoj metodi): "storage: unknown table id N"
// - RID izvan raspona: "storage: rid (p,s) out of range in table N"
// - RID na tombstoneu (get, update, remove; i dvostruki remove): "storage: rid (p,s) is deleted in
// table N"
// - row.size() != trenutna širina: "storage: row has K values, table N has W columns"
// - vrijednost koja nije NULL, a typeOf(v) != tip stupca: "storage: type mismatch at column i"
//   (NULL je dopušten svugdje)
class StorageEngine {
  public:
    virtual ~StorageEngine() = default;
    StorageEngine(const StorageEngine&) = delete;
    StorageEngine& operator=(const StorageEngine&) = delete;

    // Stvara praznu tablicu s danim tipovima stupaca (vlastita kopija, ne referenca na Catalog).
    // Baca internal za id 0 (kInvalidTableId), već postojeći id ili praznu listu tipova.
    virtual void createTable(TableId id, std::vector<Type> columnTypes) = 0;

    // Briše tablicu sa svim redcima i svim njezinim indeksima. Baca internal za nepoznat id.
    virtual void dropTable(TableId id) = 0;

    // Dodaje stupac na kraj. Postojeći retci se ne prepisuju; get i scan za njih vraćaju NULL.
    // Ne dira indekse (pozicije postojećih stupaca su stabilne). Baca internal za nepoznat id.
    virtual void addColumn(TableId id, Type type) = 0;

    // Sprema red i vraća njegov RID. Red mora imati točno trenutnu širinu tablice, a tipovi
    // moraju odgovarati (NULL svugdje dopušten). Ažurira sve indekse tablice.
    virtual RID insert(TableId id, const Row& row) = 0;

    // Vraća kopiju retka dopunjenu NULL-ovima do trenutne širine; spremljeni red se ne mijenja.
    // Nije const. Baca internal za RID izvan raspona ili na tombstoneu.
    virtual Row get(TableId id, RID rid) = 0;

    // Zamjenjuje cijeli red (novi red mora biti pune trenutne širine, i na prije kratkom retku).
    // RID ostaje stabilan: ako novi red ne stane na staro mjesto, zapis se seli, a na starom
    // slotu ostaje forward pointer. Ažurira sve indekse. Baca internal za RID izvan raspona,
    // tombstone, krivu širinu ili tip.
    virtual void update(TableId id, RID rid, const Row& row) = 0;

    // Postavlja tombstone; RID se nikad ne koristi ponovno. Ažurira sve indekse.
    // Baca internal za RID izvan raspona ili već obrisan red.
    virtual void remove(TableId id, RID rid) = 0;

    // Otvara lijeni iterator po živim redovima (vidi ugovor u RowIterator).
    // Baca internal za nepoznat id.
    virtual std::unique_ptr<RowIterator> scan(TableId id) = 0;

    // Broj živih redova tablice (tombstonei se ne broje). Planer ga koristi kao heuristiku za
    // redoslijed joina; ne otvara scan i ne dira retke. Baca internal za nepoznat id.
    virtual std::size_t rowCount(TableId id) = 0;

    // Stvara indeks `name` nad stupcem `column` i odmah ga gradi iz postojećih živih redova
    // (kratki red -> NULL -> ne ulazi). Tip ključa = tip stupca. Jaka garancija: indeks se gradi
    // sa strane i tek onda dodaje. Ime se uspoređuje točno (bajt po bajt). Baca internal:
    // - nepoznata tablica (zajednička poruka)
    // - "storage: index NAME already exists in table N"
    // - "storage: column I out of range in table N"
    virtual void createIndex(TableId id, std::string name, std::size_t column, IndexKind kind) = 0;

    // Uklanja indeks. Nakon koraka 11c.3 engine ga više ne zove za poništavanje DDL-a (to radi
    // rollbackStatement); metoda ostaje dio sučelja. Baca internal:
    // - "storage: unknown index NAME in table N"
    virtual void dropIndex(TableId id, std::string_view name) = 0;

    // Read-only pristup za IndexScan. Referenca vrijedi do dropIndex/dropTable te tablice;
    // pozivatelj odmah kopira rezultat lookup/range (vector<RID>). Baca internal kao dropIndex.
    virtual const Index& index(TableId id, std::string_view name) = 0;

    // Statistika buffer poola za .stats. Zadano nullopt (storage bez poola, npr. InMemoryStorage);
    // PersistentStorage (11c) vraća BufferPool::stats(). Ne baca i ne mijenja stanje.
    virtual std::optional<PoolStats> poolStats() const { return std::nullopt; }

    // Granice naredbe (korak 11c.2). Zadano su no-op (InMemoryStorage i testni dvojnici).
    // - beginStatement(): najavljuje početak naredbe; PersistentStorage od tada journalira
    //   originalne stranice prije prve izmjene.
    // - commitStatement(): COMMIT TOČKA. Nakon uspješnog povratka izmjene naredbe su trajne
    //   (flush + fsync, pa brisanje journala). Može baciti; tada naredba nije potvrđena
    //   i pozivatelj zove rollbackStatement().
    // - rollbackStatement(): noexcept; vraća stanje (stranice, veličine datoteka) na početak
    //   naredbe. Smije se zvati i kad commitStatement nije uspio, i bez prethodnog begina.
    // - DDL (createTable, dropTable, addColumn, createIndex) poništava rollbackStatement(), i to
    //   samo dok persistCatalog() nije uspio u toj naredbi. Poništavanje DDL-a zato živi na
    //   jednom mjestu (ovdje), a ne kao kompenzacija u engineu. InMemoryStorage ga ne treba:
    //   njegov persistCatalog je no-op koji ne može pasti.
    virtual void beginStatement() {}
    virtual void commitStatement() {}
    virtual void rollbackStatement() noexcept {}

    // DDL commit točka. Zadano no-op (InMemoryStorage, dvojnici). PersistentStorage atomarno
    // zamjenjuje catalog.bin. Nakon uspjeha su DDL izmjene naredbe potvrđene: rollbackStatement
    // ih više ne poništava, a commitStatement za tu naredbu ne baca. Ako baci, DDL izmjene
    // naredbe još nisu potvrđene i pozivatelj zove rollbackStatement(). Ne miješati s DML-om
    // iste naredbe.
    virtual void persistCatalog(const std::vector<std::uint8_t>& bytes) { (void)bytes; }

  protected:
    StorageEngine() = default;
};

} // namespace lusql
