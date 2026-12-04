# Obrazloženje izbora C++20

Zašto je lusql pisan u C++20 bez vanjskih biblioteka (osim testova)?

## Kontrola memorije i layouta podataka

Relacijska baza mora kontrolirati memoriju i raspored podataka:

- **Stranice fiksne veličine (4 KiB).** Koriste se bajt-polja (`std::array<uint8_t, 4096>` ili `std::unique_ptr<uint8_t[]>`). Stranica se adresira ručno — nikad se ne relocira tijekom programa (§7 i §9).

- **Redovi su kodirani bajt po bajt.** Null bitmap + vrijednosti u fiksnom rasporedu — bez meta-podataka po vrijednosti (§7).

- **Buffer pool s točno ograničenim brojem stranica.** Npr. 64 stranice u memoriji; kad je pool pun, izbacuje se stranica po LRU pravilu (§9). Broj stranica nikad ne prelazi kapacitet.

## Performanse

Nativni kod bez interpretera ili garbage collectora. Benchmark indeksa (faza 13) mjeri brzinu na stvarnim podacima.

## Determinizam

Nema GC pauziranja. Objekti se uništavaju deterministički — destruktor se poziva čim objekt izlazi iz scope-a ili se baci iznimka.

## Upravljanje resursima (RAII)

RAII automatski oslobađa resurse — file deskriptore, memoriju, lock-e — čak i pri iznimkama. Primjer: `std::unique_ptr<T>` briše `T` kad izlazi iz scope-a.

**Napomena:** Trajnost pri `kill -9` **ne ovisi o destruktorima** (oni se ne izvršavaju). Prema §9 zahtjeva i PLAN.md 11c, commit točka je kraj svake naredbe: rollback journal se zapisuje, prljave stranice zapišu (flush) na disk, `fsync` čeka da se podaci zapišu na disk, journal se briše. Catalog se zamjenjuje atomarno: `catalog.tmp` → `fsync` → `rename` → `fsync` direktorija.

## Direktan pristup POSIX-u

Dostupne su funkcije `pread`/`pwrite` za čitanje i pisanje stranica, `fsync`/`rename` za trajnost.

## Standardna biblioteka je dovoljna

Nema vanjskih ovisnosti u jezgri (§1). Koriste se `std::variant`, `std::map`, `std::unordered_map`, `std::optional`, `std::string_view`, `std::unique_ptr`.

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
- **Sporiji razvoj.** Rješenje: GoogleTest testovi po modulu (planirani) otkrivaju greške ranije.
- **Složenost.** Rješenje: zahtjev §1 propisuje nepromjenjive AST čvorove (planirano, faza 7); `std::variant` za razlikovanje vrsta vrijednosti i čvorova.
