#pragma once

// Engine — jedina ulazna točka (faza 10, korak 10.1; §1, §10). Javni API: uključuje samo
// lusql/result.h i std; Catalog i StorageEngine su forward deklarirani, a implementacija je iza
// pimpla (src/engine/engine.cpp). CLI i UI linkaju lusql::core koji izlaže samo include/, pa ne
// mogu zaobići Engine i zvati parser, binder ili executor izravno.
//
// Ugovor:
// - execute/explain ne bacaju: svaka greška (LusqlError, std::bad_alloc, ostali std::exception,
//   bilo što drugo) postaje Error. Jedina iznimka koja može izaći je bad_alloc pri gradnji samog
//   rezultata greške, zato metode nisu noexcept; pozivatelj (REPL) svejedno drži try/catch.
// - Nema keša: execute i explain svaki put iznova tokeniziraju, parsiraju, vežu i planiraju nad
//   trenutnim Catalogom. Engine između poziva čuva samo Catalog i storage, nikad AST, bound
//   naredbu ni plan (PLAN 8.6), pa DDL ne može ostaviti zastarjeli plan.
// - Sve semantičke greške nastaju prije nego executor dotakne ijedan red.
// - Nakon greške Engine radi dalje. Svaka naredba koja prođe bind završava uspješnim
//   commitStatement() storagea ili pozivom rollbackStatement() (i kad sam commit pukne).
// - Trajna pohrana (PersistentStorage): neuspjela naredba ne mijenja nijedan redak ni shemu;
//   rollback journal vraća originalne stranice, a indeksi se grade ponovno skeniranjem. Ako
//   rollback sam ne uspije, storage odbija daljnji rad dok se baza ponovno ne otvori.
// - InMemoryStorage: begin/commit/rollback su no-op. DDL je ipak atomaran (Catalog se mijenja
//   tek nakon uspjele izmjene storagea, koja ima jaku garanciju). INSERT/UPDATE koji puknu u
//   fazi primjene kompenziraju se u executoru (INSERT ostavlja tombstoneove potrošenih RID-ova).
//   DELETE koji pukne u fazi primjene ostavlja već obrisane retke obrisanima; to ograničenje
//   postoji samo u memoriji.
// - DDL commit točka je atomaran zapis cataloga (persistCatalog). Dok on ne uspije,
//   rollbackStatement poništava DDL izmjenu storagea; nakon njega je DDL potvrđen.
// - Nije thread-safe.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lusql/result.h"

namespace lusql {

class Catalog;       // src/catalog/catalog.h (interno)
class StorageEngine; // src/storage/storage_engine.h (interno)

// Metapodaci za .tables / .schema i UI (faza 12).
struct ColumnInfo {
    std::string name;
    Type type = Type::Integer;

    friend bool operator==(const ColumnInfo&, const ColumnInfo&) = default;
};

struct IndexInfo {
    std::string name;
    std::string column; // ime stupca iz sheme
    std::string kind;   // "HASH" ili "BTREE"

    friend bool operator==(const IndexInfo&, const IndexInfo&) = default;
};

struct TableInfo {
    std::string name;                // ime iz sheme (kako je kreirano)
    std::vector<ColumnInfo> columns; // redoslijedom deklaracije
    std::vector<IndexInfo> indexes;  // redoslijedom kreiranja

    friend bool operator==(const TableInfo&, const TableInfo&) = default;
};

// Statistika buffer poola za .stats i UI (§9, korak 11b.4). Zrcali src/storage/pool_stats.h.
// Javni API ne smije uključivati interne headere (vidi ugovor na vrhu ove datoteke), pa je
// polje po polje prepisano namjerno.
struct PoolStatsView {
    std::size_t capacity = 0;
    std::size_t resident = 0;
    std::size_t maxResident = 0;
    std::size_t dirty = 0; // broj prljavih rezidentnih frameova
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;

    friend bool operator==(const PoolStatsView&, const PoolStatsView&) = default;
};

struct StorageStats {
    std::optional<PoolStatsView>
        pool; // nullopt kad storage nema buffer pool (npr. InMemoryStorage)

    friend bool operator==(const StorageStats&, const StorageStats&) = default;
};

// Jedna naredba iz skripte ili višelinijskog unosa.
struct StatementText {
    std::string text;        // bez završnog ';', bez vodećih razmaka/komentara i završnih razmaka
    SourcePos start;         // pozicija prvog bajta teksta u izvornom ulazu
    bool terminated = false; // true ako je naredba završila s ';'

    friend bool operator==(const StatementText&, const StatementText&) = default;
};

// Dijeli ulaz na naredbe po ';' izvan stringova i '--' komentara; prazne naredbe se odbacuju.
// Ne tokenizira i ne parsira, pa nikad ne baca zbog sadržaja ulaza (osim bad_alloc).
// Script mode: execute(s.text, s.start) za svaku naredbu daje apsolutne pozicije grešaka.
// REPL: unos je dovršen kad zadnji element ima terminated == true.
std::vector<StatementText> splitStatements(std::string_view sql, SourcePos origin = {});

// Opcije trajne baze (Engine::persistent). Na razini namespacea, a ne ugniježđeno u Engine:
// ugniježđena struktura s inicijalizatorom člana ne smije biti zadani argument metode iste klase.
struct PersistentOptions {
    std::size_t poolPages = 256; // kapacitet buffer poola u stranicama (najmanje 8)
};

class Engine {
  public:
    // Prazna baza u memoriji (InMemoryStorage).
    static Engine inMemory();

    // Otvara ili stvara trajnu bazu u direktoriju `dir` (korak 11c.5, §9). Redoslijed: otvaranje
    // direktorija, zaključavanje i oporavak journala (PersistentStorage::open) -> učitavanje
    // cataloga (nova baza: zapis početnog cataloga) -> brisanje datoteka tablica kojih nema u
    // catalogu -> prijava tablica (stranice se čitaju tek na zahtjev) -> gradnja indeksa
    // skeniranjem. Baca LusqlError (npr. zaključana baza, oštećen catalog, premali pool).
    // Direktorij ostaje zaključan dok Engine živi; drugo otvaranje iste baze tada baca.
    static Engine persistent(std::string_view dir, PersistentOptions opts = {});

    // Preuzima storage (InMemoryStorage, PersistentStorage, testni dvojnici) i počinje s praznim
    // Catalogom. Preduvjet (samo za ovaj konstruktor): storage je prazan. Postojeću trajnu bazu
    // otvara persistent(), koji Catalog čita s diska. storage != nullptr, inače
    // errors::internal. Pozivatelj mora imati potpun tip.
    explicit Engine(std::unique_ptr<StorageEngine> storage);

    ~Engine();
    Engine(Engine&&) noexcept;
    Engine& operator=(Engine&&) noexcept;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Izvršava točno jednu naredbu (opcionalni završni ';'). Više naredbi ili prazan ulaz daju
    // parse grešku i ništa se ne izvršava. origin je pozicija prvog bajta sql-a u izvornom
    // tekstu (za poruke grešaka). Na pomaknutom (moved-from) Engineu vraća Internal grešku.
    Result execute(std::string_view sql, SourcePos origin = {});

    // Tekst plana (format §6, svaki redak završava s '\n'), bez izvršavanja. SELECT daje stablo
    // plana, UPDATE/DELETE pristupni plan tablice; INSERT i DDL daju Unsupported grešku
    // ("unsupported: plan for INSERT"). Storage dira samo kroz rowCount (heuristika joina).
    OrError<std::string> explain(std::string_view sql, SourcePos origin = {});

    // Imena tablica kako su kreirana, sortirano neovisno o velikim i malim slovima.
    std::vector<std::string> tables() const;

    // Shema tablice (ime se traži neovisno o velikim i malim slovima) ili UnknownTable greška.
    OrError<TableInfo> describe(std::string_view table) const;

    // Statistika storagea za .stats i UI. Ne dira podatke ni Catalog. Na pomaknutom Engineu
    // vraća prazan StorageStats (pool == nullopt), kao što tables() vraća praznu listu.
    StorageStats storageStats() const;

    // Read-only pogled na Catalog (koristi ga kod s internim headerima, npr. testovi). Referenca
    // vrijedi koliko i Engine; reference na sheme iz nje poništava svaki DDL.
    // Preduvjet: Engine nije pomaknut.
    const Catalog& catalog() const noexcept;

  private:
    // persistent(): Catalog dolazi s diska i odgovara sadržaju storagea.
    Engine(std::unique_ptr<StorageEngine> storage, Catalog catalog);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lusql
