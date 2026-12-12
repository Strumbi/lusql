# Obrazloženje izbora C++20

Zašto je lusql pisan u C++20 bez vanjskih biblioteka (osim testova)?

## Kontrola memorije i layouta podataka

Relacijska baza mora kontrolirati memoriju i raspored podataka:

- **Stranice fiksne veličine (4 KiB).** Stranica je `std::array<uint8_t, 4096>` (`page::PageBuffer`, `src/storage/page_format.h`) unutar framea buffer poola. Frameovi se alociraju jednom i ne relociraju se tijekom rada (§7 i §9).

- **Redovi su kodirani bajt po bajt.** Null bitmap + vrijednosti u fiksnom rasporedu — bez meta-podataka po vrijednosti (§7).

- **Buffer pool s točno ograničenim brojem stranica.** Zadano 256 stranica (`--pool <n>`, najmanje 8); kad je pool pun, izbacuje se stranica po LRU pravilu (§9). Broj stranica nikad ne prelazi kapacitet.

## Performanse

Nativni kod bez interpretera ili garbage collectora. Benchmark indeksa (`lusql_bench`, `bench/bench_main.cpp`) uspoređuje upit s indeksom i puni scan; mjerodavan je samo u Release buildu (vidi `README.md`).

## Determinizam

Nema GC pauziranja. Objekti se uništavaju deterministički — destruktor se poziva čim objekt izlazi iz scope-a ili se baci iznimka.

## Upravljanje resursima (RAII)

RAII automatski oslobađa resurse — file deskriptore, memoriju, lock-e — čak i pri iznimkama. Primjer: `std::unique_ptr<T>` briše `T` kad izlazi iz scope-a.

**Napomena:** Trajnost pri `kill -9` **ne ovisi o destruktorima** (oni se ne izvršavaju). Prema §9 zahtjeva i PLAN.md 11c, commit točka je kraj svake naredbe: rollback journal se zapisuje, prljave stranice zapišu (flush) na disk, `fsync` čeka da se podaci zapišu na disk, journal se briše. Catalog se zamjenjuje atomarno: `catalog.tmp` → `fsync` → `rename` → `fsync` direktorija.

## Direktan pristup POSIX-u

Dostupne su funkcije `pread`/`pwrite` za čitanje i pisanje stranica, `fsync`/`rename` za trajnost.

## Standardna biblioteka je dovoljna

Nema vanjskih ovisnosti u jezgri (§1). Koriste se `std::variant`, `std::map`, `std::unordered_map`, `std::optional`, `std::string_view`, `std::unique_ptr`. Jedina ovisnost izvan standardne biblioteke je POSIX (`pread`, `pwrite`, `fsync`, `flock`, `rename`) u trajnoj pohrani.

## Alati

- **ASan/UBSan** — opcija `LUSQL_SANITIZE` u CMakeLists.txt; otkriva buffer overflow, use-after-free, undefined behavior tijekom testiranja.
- **clang-format** — automatski format koda.
- **GoogleTest** — samo za testove; jezgra bez vanjskih ovisnosti.

## Alternative

**Rust:** sličnu kontrolu memorije, ali strmija krivulja učenja.

**Go, Java, Python:** garbage collector ometa determinizam memorije.

**C:** bez RAII-ja, `std::variant`, kontejnera — veći kod.

## Nedostaci C++20 i ublažavanje

- **Ručno upravljanje memorijom.** Rješenje: `std::unique_ptr`, `std::shared_ptr`, sanitizeri.
- **Sporiji razvoj.** Rješenje: GoogleTest testovi po modulu (`tests/unit/`), golden testovi i mehanički testovi smjera ovisnosti među modulima (`*_deps`) otkrivaju greške ranije.
- **Složenost.** Rješenje: AST je nepromjenjiv (`const` članovi, `std::unique_ptr<const T>`, vidi `docs/GRAMATIKA.md`); `std::variant` razlikuje vrste vrijednosti (`include/lusql/value.h`).
