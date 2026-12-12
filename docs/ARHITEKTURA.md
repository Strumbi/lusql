# Arhitektura lusql-a

Dokument ima dva dijela. **Dio A** opisuje slojeve pipelinea i invarijante koje ih drže na okupu, uključujući odluku o NULL-u
u indeksu (§1, §8). **Dio B** (odjeljci 1–6) opisuje trajnu pohranu: format datoteka, buffer pool, rollback journal, oporavak
i donesene odluke (§9, faza 11). Sve navedeno provjerljivo je u `src/`, u testovima i u `LOG.md`.

# Dio A — Pipeline

## A.1 Slojevi

```
Engine::execute(sql)                                     src/engine/engine.cpp
   |
   v
Tokenizer -> Parser  ->  AST (nepromjenjiv)              src/sql/
   |
   v
Analyzer / Binder  (ovisi o Catalogu)                    src/analyzer/
   |   imena -> pozicije, tipovi, dvosmislenost; sve greške prije dodira storagea
   v
Planner  (Catalog + brojevi redaka)                      src/planner/
   |   ScanPlan / JoinPlan / ProjectPlan; odabir pristupa: Seq, IndexEq, IndexRange, IndexParam
   v
Executor  (Volcano: open / next / close)                 src/executor/
   |
   v
StorageEngine (apstraktno sučelje)                       src/storage/
   |-- InMemoryStorage        + indeksi (src/index/)
   `-- PersistentStorage      + indeksi, dio B
```

`Catalog` (`src/catalog/`) drži sheme i definicije indeksa, **bez podataka**. Ovisnosti idu samo prema dolje: Catalog i
StorageEngine ne znaju za parser, analyzer ni executor. Smjer ovisnosti među modulima provjeravaju mehanički ctestovi
`*_deps` (`tests/CMakeLists.txt`, skripta `tests/check_module_deps.cmake`).

| Sloj | Što radi | Što NE radi |
|---|---|---|
| Tokenizer, Parser (`src/sql/`) | ručno pisani; rekurzivni spust, izrazi precedence climbingom; daje AST | ne zna za Catalog; ne provjerava imena ni tipove (`CREATE TABLE t (a FOO)` je sintaktički ispravan) |
| Analyzer (`src/analyzer/binder.cpp`) | razrješava imena u **pozicije** (slotove), provjerava tipove, dvosmislene stupce, `comparable()`/`assignable()` | ne dira storage |
| Planner (`src/planner/planner.cpp`) | bira IndexScan ako postoji prikladan indeks, inače SeqScan + Filter; redoslijed spajanja | ne izvršava ništa; `.plan` ispisuje stablo (`plan_printer.cpp`) |
| Executor (`src/executor/`) | gradi stablo operatora iz plana, radi po pozicijama | ne razrješava imena |
| Storage (`src/storage/`) | jedino mjesto koje mijenja retke i ažurira sve indekse tablice | ne zna za SQL |

Javni API je `include/lusql/` (`Engine`, `Result`, `Value`, `Error`). **Jedina ulazna točka je `Engine::execute(sql)`**; REPL
(`src/cli/`), script mode i web konzola (`src/ui/`) ne sadrže logiku enginea, samo zovu `Engine`.

`Engine::execute` parsira jednu naredbu, veže je (`analyzer::Binder(catalog).bind`), a tek zatim otvara granicu naredbe
`beginStatement` / `commitStatement` / `rollbackStatement` (odjeljak 4.6). Greška bilo kojeg sloja vraća se kao vrijednost
`Error` s vrstom (`ErrorKind`) i, gdje je poznata, pozicijom; `execute` ne baca.

## A.2 Invarijante

1. **Jedna `compare()`.** Sve usporedbe vrijednosti idu kroz `compare()` u `src/common/compare.cpp`; ona vraća trostruku logiku
   TRUE/FALSE/UNKNOWN (`src/common/tri.h`). `NULL = NULL` je UNKNOWN. `WHERE` i `JOIN ON` propuštaju samo TRUE. Nema implicitne
   konverzije string ↔ broj; `comparable()` dopušta samo jednake tipove (INTEGER i DOUBLE se ne uspoređuju).
2. **Parser samo sintaksa, analyzer značenje.** Semantičke greške (nepoznata tablica/stupac, dvosmislen stupac, nesukladni tipovi)
   bacaju se **prije** nego executor dotakne ijedan red.
3. **Volcano.** Svaki operator ima `open() / next() / close()` (`src/executor/operator.h`). `open()` uvijek kreće ispočetka, jer
   NestedLoopJoin iznova otvara desnu stranu.
4. **DML je validate-then-apply.** UPDATE i DELETE (`src/executor/dml.cpp`) prvo u fazi COLLECT prikupe sve parove (RID, red) i
   izračunaju nove vrijednosti, a tek onda primjenjuju. Pogreška u COLLECT-u (npr. tip) mijenja nula redaka. UPDATE kompenzira
   neuspjeh usred APPLY-ja vraćanjem starih redaka. **DELETE nad `InMemoryStorage` se u APPLY fazi ne kompenzira** (odluka iz
   faze 9: `remove` postavlja tombstone, a RID se ne smije oživjeti ni dobiti novi); nad `PersistentStorage` neuspjelu naredbu
   poništava rollback journal (odjeljak 4.6). Taj slučaj nema test (vidi `docs/POKRIVENOST.md`, stavka 4.10).
5. **RID je stabilan.** Brisanje postavlja tombstone, retci se nikad ne pomiču, RID se ne koristi ponovno. Red kraći od sheme
   (nakon `ADD COLUMN`) dopunjuje se NULL-ovima.
6. **Storage je jedino mjesto koje mijenja retke i ažurira sve indekse tablice.** Upit preko indeksa i preko punog scana mora vratiti
   iste retke istim redoslijedom (RID-ovi iz indeksa su sortirani uzlazno, kao SeqScan).

## A.3 Indeksi i NULL (odluka, §8)

**NULL se ne upisuje u indeks, a isto vrijedi i za NaN.** Ugovor je u zaglavlju `src/index/index.h`: `insert`/`remove` s takvim
ključem su no-op, a `lookup`/`range` ih ne vraćaju; odluku provodi `src/index/value_key.cpp`. Indeksi su `HASH` (samo jednakost) i
`BTREE` (jednakost i raspon), `src/index/hash_index.cpp` i `btree_index.cpp`.

Posljedice:

- **`IS NULL` uvijek ide preko SeqScan + Filter**, čak i kad stupac ima indeks, jer indeks retke s NULL-om ne poznaje. Provjereno
  izvršavanjem: za `CREATE INDEX i ON t (a) USING BTREE` plan `WHERE a IS NULL` je `SeqScan(t) + Filter`, a `WHERE a = 5` je
  `IndexScan(t, i, a = 5)`.
- Isto je s `=`, `<`, … prema NULL-u: usporedba s NULL-om je UNKNOWN i ionako ne propušta red, pa izostanak iz indeksa ne mijenja rezultat.
- `UPDATE` na NULL i s NULL-a ispravno dodaje/uklanja ključ (test `StorageIndexContract.UpdateToNullAndFromNull`).
- `CREATE INDEX` nad stupcem s NULL-ovima preskače te retke (test `Ddl.CreateIndexOverNullsSkipsThem`).

# Dio B — Trajna pohrana

Odjeljci 1–6 odnose se na `PersistentStorage`. `InMemoryStorage` ne koristi ništa od toga.

## 1. Pregled

```
Engine::execute(sql)
   |  parse -> bind -> run
   v
StorageEngine (apstraktno sučelje)
   |-- InMemoryStorage            (sve u memoriji, bez diska)
   `-- PersistentStorage          (rollback journal po naredbi)
          |
          v
       TableHeap                  (retci jedne tablice nad stranicama; zna samo bajtove zapisa)
          |
          v
       PageSource  <-- PoolPageSource
          |
          v
       BufferPool                 (fiksan broj frameova, LRU, pin)
          |
          v
       PageIO  <-- PersistentStorage (sam) --> Pager --> datoteke <id>.tbl
```

- `Engine` poznaje samo sučelje `StorageEngine`. Ne zna je li pod njim `InMemoryStorage` ili `PersistentStorage`;
  granica naredbe (`beginStatement`/`commitStatement`/`rollbackStatement`) i `persistCatalog` su u sučelju, a kod
  `InMemoryStorage` su no-op.
- `TableHeap` ne zna za tipove stupaca, datoteke, journal ni indekse. Tipove, indekse i journaliranje drži `PersistentStorage`.
- `BufferPool` ne zna za journal. Zna samo `PageIO` (`pageCount`, `read`, `write`), pa ga testovi mogu lažirati.
- `Pager` radi `pread`/`pwrite` nad jednom datotekom po tablici (deskriptor se otvara lijeno).

## 2. Format na disku

### 2.1 Direktorij baze

| Datoteka | Sadržaj |
|---|---|
| `catalog.bin` | serijalizirani Catalog (magic `LUSQLCAT`, verzija 1, tablice, stupci, indeksi, FNV-1a-64 checksum na kraju) |
| `<table_id>.tbl` | jedna datoteka po tablici; `table_id` desetično bez vodećih nula (`1.tbl`, `12.tbl`) |
| `journal` | rollback journal tekuće naredbe; postoji samo dok naredba traje ili nakon pada |
| `lock` | ekskluzivni neblokirajući `flock` koji `PersistentStorage::open` drži dok storage živi (druga instanca dobiva `internal: storage: database ... is locked by another process`); datoteka se stvara i nikad ne briše (test `PersistentOpenTest.LockFileIsCreatedAndNeverRemoved`) |
| `*.tmp` | privremene datoteke atomarne zamjene (`catalog.tmp`); nikad nisu commit točka |

### 2.2 Stranica (4096 B)

Sve je little-endian i kodira se bajt po bajt. Zajednički header ima 16 B:

| Pomak | Veličina | Polje |
|---|---|---|
| 0 | u32 | `page_id` |
| 4 | u8 | `page_type` (1 = meta, 2 = data) |
| 5 | u8 | rezervirano (0) |
| 6 | u16 | `slot_count` |
| 8 | u16 | `free_space_ptr` (početak područja zapisa; prazna stranica: 4096) |
| 10 | u16 | `frag_bytes` |
| 12 | u32 | `checksum` (FNV-1a-32 cijele stranice, polje checksum računato kao 0) |

Checksum upisuje `Pager::write`, a provjerava `Pager::read` (uz provjeru `page_id`). Stranica od samih nula ne prolazi.

**Data stranica** je slotted page. Slotovi (6 B po slotu: `offset` u16, `length` u16, `flags` u8, rezervirano u8) rastu od
početka iza headera, a zapisi rastu od kraja stranice prema početku. `slot_count` nikad ne pada; tombstone ima
`length` 0 i `offset` 0. Zapis zauzima `max(length, 6)` bajtova, da forward pointer (6 B) uvijek stane na mjesto starog zapisa.

**`kMaxRecord` = 4074 B** = 4096 (stranica) − 16 (header) − 6 (jedan slot). To je najveći zapis koji stane na praznu stranicu.

**Meta stranica (stranica 0)**: header, pa na pomaku 16 magic `LUSQLTBL` (8 B), `format_version` u16 = 1,
`page_size` u16 = 4096, `table_id` u32, `live_rows` u64. Ostalo su nule. **RID-ovi počinju od stranice 1**: stranica 0 nikad
ne nosi retke. Prazna tablica nema ni meta stranicu (`pageCount() == 0`); prvi insert je stvara.

### 2.3 Kodiranje reda

```
u16 col_count | null bitmapa ceil(col_count/8) B (bit i, LSB-first, 1 = NULL) | vrijednosti
```

Vrijednosti idu redom za stupce koji nisu NULL: `Integer` i64 (8 B), `Double` bit-točno (8 B), `Boolean` u8 0/1,
`Text` u32 duljina + bajtovi.

`col_count` je broj **spremljenih** vrijednosti u tom zapisu. Zbog njega `ALTER TABLE ... ADD COLUMN` ne prepisuje retke:
stariji red ima manje vrijednosti od sheme, dekodira se kakav jest, a storage ga dopunjava NULL-ovima do trenutne širine.

### 2.4 Zastavice slota i forward pointeri

| Zastavica | Vrijednost | Značenje |
|---|---|---|
| `kLive` | 0 | home slot s redom |
| `kDeleted` | 1 | tombstone (`length` 0) |
| `kForwarded` | 2 | home slot; zapis je pointer (stranica u32, slot u16), 6 B |
| `kMoved` | 4 | cilj forwarda; nosi zapis, nije adresa reda |

Dopuštene su samo te četiri vrijednosti; ostalo je `corrupt`. RID `(page, slot)` dodjeljuje se samo home slotovima i
**stabilan je**: brisanje postavlja tombstone, retci se nikad ne pomiču, RID se ne koristi ponovno.

Ako ažurirani red ne stane na svoju stranicu (ni uz kompakciju), zapis se seli na zadnju ili novu stranicu (slot `kMoved`),
a home slot postaje `kForwarded`. **Najviše jedan skok**: kad proslijeđeni red ponovno naraste, prvo se pokuša na ciljnom slotu,
a ako ne stane, novi cilj zamjenjuje stari (stari postaje `kDeleted`), dok home slot samo mijenja pointer.

**Insert ide samo na zadnju stranicu** (ili na novu), nikad u rupe ranijih stranica. Zato je redoslijed RID-ova jednak
redoslijedu umetanja, isto kao u `InMemoryStorage`, pa scan vraća iste retke istim redoslijedom.

Zapis veći od 4074 B odbija `checkRecordSize` s `unsupported: row too large: N bytes, page limit is 4074 bytes`. Provjera
je prije ikakvog dodira stranice.

## 3. Buffer pool

- **Fiksan broj frameova** od 4 KiB (zadano 256, `PersistentStorage::kDefaultPoolCapacity`). Frameovi se alociraju jednom u konstruktoru.
- Svaki frame je u točno jednoj od tri liste: slobodni, nepinani rezidentni (LRU) ili pinani. Žrtva se bira s početka LRU liste, dakle
  **izbacuju se samo nepinane stranice**.
- **Pin kroz `PageHandle` (RAII)**: pin se otpušta u destruktoru, pa i pri iznimci.
- **Prljava žrtva se zapisuje prije izbacivanja** (`PageIO::write`). Ako zapis baci, žrtva ostaje rezidentna i prljava.
- Ako su svi frameovi pinani, `fetch` baca `internal: storage: buffer pool exhausted: all N pages pinned`.

### 3.1 Minimalni kapacitet je 8

`BufferPool::kMinCapacity = 8`; manji kapacitet baca `internal`. Razlog (iz `LOG.md`): nested-loop join s k tablica drži
k pinova, plus jedan za forward pointer, plus jedan za `get` iz IndexScana, a DML `prepare` drži do tri. Scan sam drži
najviše jednu pinanu stranicu između poziva `next()` (plus jednu prolazno dok slijedi forward pointer), pa pool od 8
podnosi scan tablice s proizvoljno mnogo stranica.

### 3.2 Brojači i invarijante

| Brojač | Značenje |
|---|---|
| `hits` | `fetch` je našao stranicu rezidentnu |
| `misses` | `fetch` je morao čitati kroz `PageIO::read`; broji se tek nakon uspješnog čitanja |
| `evictions` | žrtva izbačena radi oslobađanja frame-a (čista ili prljava), tek nakon uspješnog zapisa prljave |

- **`hits + misses` = broj uspješnih `fetch` poziva.** `fetch` koji baci ne ulazi ni u jedan brojač. `create` ne broji ni hit ni miss
  (ne čita s diska), ali eviction koji izazove ipak se broji. `discard` i odgođeno odbacivanje nisu evictioni.
- **`resident <= capacity`** (i `maxResident <= capacity`). U Debug buildu to brani `assert`; u Release buildu `assert` ne postoji,
  pa invarijantu tamo brani **test**, ne assert.
- `.stats` / `Engine::storageStats()` izlažu `capacity`, `resident`, `maxResident`, `dirty`, `hits`, `misses`, `evictions`.
  `InMemoryStorage` nema pool pa vraća prazno.

## 4. Trajnost

### 4.1 Odabir: write-through na kraju naredbe

Prljave stranice se ne zadržavaju između naredbi. `commitStatement()` zapisuje sve prljave stranice dirnutih tablica
(`flush`), radi `fsync` njihovih datoteka i tek onda briše journal. **Nakon svake naredbe nema prljavih stranica.** Pool
se između naredbi ponaša kao keš čitanja. Jedina odstupanja tijekom naredbe su izbacivanja prljavih stranica kad pool
ostane bez mjesta; i ona idu kroz journal (odjeljak 4.3).

Invarijantu "nakon commita `dirty == 0`" provjerava `assert` na kraju `commitStatement()`. Kao i svaki `assert`, aktivan je samo
u Debug buildu.

### 4.2 Trajnost ne ovisi o destruktorima

Pri `kill -9` destruktori se ne izvršavaju. Zato `~PersistentStorage()` **ne flusha** stranice (nema što flushati, vidi 4.1), a
`~Journal()` zatvara deskriptor i **ne briše** datoteku. Da trajnost ovisi o destruktoru, testovi s urednim gašenjem bili bi
zeleni, a prava baza bi gubila podatke.

### 4.3 Rollback journal

Datoteka `journal` (little-endian):

```
Header (16 B): "LUSQLJNL" (8) | version u16 = 1 | page_size u16 = 4096 | rezervirano u32 = 0
Zapis:         type u8 | 3 B nule | table_id u32 | value u32 | payload_len u32 | payload
               | checksum u64 = FNV-1a-64(16 B zaglavlja zapisa + payload)
```

| Tip | Naziv | `value` | `payload` |
|---|---|---|---|
| 1 | `FILE_SIZE` | broj stranica datoteke na početku naredbe (0 = datoteka nije postojala) | prazan |
| 2 | `PAGE` | `page_id` | **originalna** stranica, 4096 B |

- Prvi dodir tablice u naredbi zapisuje `FILE_SIZE`. Prije prve izmjene stranice koja je postojala na početku naredbe zapisuje se
  `PAGE` s originalom (najviše jednom po stranici i naredbi). Stranice dodane u istoj naredbi nemaju original; poništava ih `FILE_SIZE`
  (truncate).
- **Lijeni `fsync`**: journal se sinkronizira (`syncIfDirty`) **jednom, neposredno prije prvog `pwrite`a u neku `.tbl` datoteku**
  (ili u `commitStatement`, prije flusha), a ne po zapisu. Jamstvo je isto kao "dopiši + `fsync` po zapisu" (nijedna `.tbl` se ne dira
  prije nego što su svi dotadašnji zapisi na disku), ali veliki INSERT radi jedan `fsync` umjesto jednog po stranici. Pri stvaranju
  journala sinkronizira se i direktorij.
- **Commit = brisanje journala** (`unlink` + `fsync` direktorija), i to je zadnji korak `commitStatement()`.

### 4.4 `PersistentStorage` je sam `PageIO`

`PersistentStorage` implementira `PageIO` koji dobiva `BufferPool`. Njegov `write()` je **jedini put do `pwrite`a u `.tbl`**
(izbacivanje i flush idu kroz pool, a pool kroz taj `write()`), i on prvo zove `journal.syncIfDirty()`. Redoslijed
"journal je na disku prije podataka" zato je **strukturno zajamčen**, a nije stvar discipline na svakom pozivištu.

Isti razred je i `PageWriteObserver`: `PoolPageSource::write()` mu javlja izmjenu stranice **prije** mijenjanja bajtova, a on
journalira originalnu sliku. Original čita izravno s `Pagera` (ne kroz pool), pa to ne dira `hits`/`misses`. Izmjena bez
prethodno otvorene naredbe (tablica nije "dirnuta") baca `internal`.

### 4.5 Oporavak journala

`Journal::replay` (isti kod za pokretanje i za `rollbackStatement`):

1. Nema journala: ništa. Journal kraći od headera ili bez magica: briše se (nijedan `pwrite` u `.tbl` nije mu prethodio, jer
   `fsync` journala dolazi prije).
2. Čitaju se zapisi do prvog skraćenog zapisa ili zapisa s lošim checksumom. **Odrezan rep nije korupcija**: taj dio nikad nije bio
   sinkroniziran, pa nijedna stranica ne ovisi o njemu. Nepoznat tip ili kriva duljina zapisa s valjanim checksumom je `corrupt`.
3. **Prvo se vraćaju sve `PAGE` stranice, tek onda se primjenjuje `FILE_SIZE`.** Obrnuto bi truncate odsjekao stranicu koju
   treba vratiti. `FILE_SIZE` 0 briše datoteku; inače se datoteka samo skraćuje (nikad produljuje), što odsijeca i djelomičnu zadnju stranicu.
   Vrijedi prvi `FILE_SIZE` po tablici (stanje na početku naredbe).
4. `fsync` dirnutih tablica, `unlink` journala, `fsync` direktorija.

Oporavak je **idempotentan**: svaki korak je "postavi na originalno stanje", a journal se briše tek na kraju, pa pad usred
oporavka samo ponavlja iste korake.

### 4.6 Granica naredbe i DDL

U `Engine::execute` se nakon bindanja (semantičke greške su već bačene, storage nije dirnut) radi:

```
try {
    storage.beginStatement();
    Result r = run(...);
    storage.commitStatement();
    return r;
} catch (...) {
    storage.rollbackStatement();   // noexcept
    throw;
}
```

`beginStatement` i `commitStatement` su unutar `try`, pa neuspjeh bilo kojeg od njih (ili `run`) vodi u `rollbackStatement`.
Rollback vraća stranice iz journala, odbacuje rezidentne stranice dirnutih tablica, ponovno učitava broj stranica i `live_rows`
i **gradi indekse iznova skeniranjem** (indeksi nisu journalirani). Ako rollback sam ne uspije, storage je "otrovan": sve
ostale metode bacaju `internal: ... database needs recovery after failed rollback; reopen it`, a journal ostaje na disku da ga
sljedeće otvaranje oporavi.

**DDL.** Svaka DDL naredba u `ddl.cpp` radi ovako: promjena na **kopiji** Cataloga, serijalizacija, izmjena storagea u memoriji,
`storage.persistCatalog(bytes)`, pa `catalog = std::move(next)` (noexcept). **Commit točka DDL-a je atomarni zapis cataloga**
(`replaceFileAtomic`): `write(catalog.tmp)` → `fsync` → `rename` na `catalog.bin` → `fsync` direktorija. Rename je atomaran na
POSIX-u, pa čitatelj vidi staru ili novu datoteku, nikad mješavinu.

| DDL | Redoslijed |
|---|---|
| `CREATE TABLE` | storage stvara tablicu u memoriji (datoteka lijeno), zatim catalog |
| `DROP TABLE` | zatim catalog, **tek u `commitStatement` brisanje datoteke** (`unlink` se odgađa); siročad čisti `removeOrphanTableFiles` |
| `ADD COLUMN` | samo catalog; retci se ne diraju zbog `col_count` |
| `CREATE INDEX` | samo catalog; indeks se gradi u memoriji |

**Poništavanje DDL-a živi isključivo u `rollbackStatement`** (zapisi `DdlUndo`, obrnutim redom, samo dok `persistCatalog`
nije uspio). U `ddl.cpp` namjerno nema `catch` ni kompenzacije: kompenzacija relativnom operacijom (npr. `storage.dropTable(id)`
nakon neuspjelog zapisa cataloga) i poništavanje u rollbacku ne mogu koegzistirati. `dropTable` bi tablicu premjestio u odgođene
dropove, rollback bi je vratio, i ostala bi "sablasna" tablica koju Catalog ne zna, pa bi sljedeći `CREATE TABLE` s istim id-em
pukao. Dvostruko poništavanje je ista klasa greške.

### 4.7 Pokretanje

`Engine::persistent(dir, opts)` (`src/engine/engine.cpp`) radi ovim redoslijedom; `lusql --db <dir>` ga zove:

1. `PersistentStorage::open`: `dbdir::openOrCreate`, `flock` na `lock`, `dbdir::removeStaleTmp` (zaostali `*.tmp`, pad prije
   rename-a), čitanje `catalog.bin` i `Journal::replay` (oporavak journala, prije prvog čitanja stranica). Ako `catalog.bin` ne
   postoji, a postoje datoteke tablica ili journal, to je `corrupt`.
2. `Catalog::deserialize` (magic, verzija i checksum se provjeravaju). Nova baza dobiva prazan catalog zapisan istim okvirom kao
   DDL (begin → `persistCatalog` → commit).
3. `removeOrphans`: briše `<id>.tbl` kojih nema u catalogu (pad nakon catalog commita, a prije `unlink`a, ili pad prije commita
   `CREATE TABLE`).
4. `attachTable` po tablici iz cataloga: učitava broj stranica i `live_rows`; stranice se inače otvaraju na zahtjev.
5. Indeksi se **grade skeniranjem** (`createIndex`), jer se ne spremaju.

**Kako se pad testira.** PLAN.md 11c opisuje `fork()` + `kill -9`; stvarni mehanizam u glavnom testu pada
(`tests/persistence/crash_test.cpp`) je drukčiji. Roditelj pokreće isti test binarij kroz `posix_spawn` s okolinom
`LUSQL_CRASH_AT`, a dijete se ubija sa `raise(SIGKILL)` u `fault::crashPoint` (`src/storage/fault.cpp`) na determinističkoj točki
usred naredbe. Dokazuje se isto (proces je umro bez destruktora, a ponovno otvaranje daje konzistentnu bazu), ali točka pada nije
vremenski nasumična i nije vanjski `kill` (vidi odjeljak 5). Razlog za `posix_spawn` (komentar u testu): pod ASan-om na macOS-u
dijete može umrijeti unutar samog `fork()`-a, u atfork handleru, a ta smrt izgleda kao `SIGKILL` iz `crashPoint`-a pa bi test
lažno prošao. `fork()` + `execve()` koriste dva druga testa (grep po `tests/`, `src/` i `bench/` ne nalazi treći): `tests/unit/db_dir_atomic_test.cpp` (atomarna zamjena datoteke, dijete se ubija na točki pada) i `tests/unit/persistent_open_test.cpp` (dokaz da deskriptor `lock` ne preživi `execve`).

## 5. Poznata ograničenja

- **`kill -9` ne dokazuje redoslijed `fsync`.** Page cache operacijskog sustava preživi smrt procesa, pa testovi dokazuju da
  baza preživi **gašenje procesa**, ali ne i **nestanak napajanja**. Zahtjev §9 je prvo; drugo nije u opsegu. Redoslijed
  zapisa brani dizajn (`PersistentStorage` kao `PageIO`, odjeljak 4.4), ne test.
- Koristi se običan `fsync`, ne `F_FULLFSYNC`. Model pada je `kill -9`, a `F_FULLFSYNC` bi znatno usporio rad bez dobitka za taj model.
- Red veći od 4074 B daje `unsupported`. I/O greška daje `internal` (nema novog `ErrorKind`), pa **pun disk korisnik vidi kao
  "internal error", što je blago netočno**.
- `dropTable(T)` pa `createTable(T)` u istoj naredbi trajno briše staru datoteku. Engine radi jedan DDL po naredbi, pa je to nedostižno.
- **Indeksi i "collect" faza DML-a su u memoriji**, O(broj redaka). "Podaci veći od memorije" odnosi se na **stranice u poolu**
  (scan, tablica), ne na indekse ni na skup redaka koje DML prikupi prije primjene.
- **SELECT materijalizira cijeli rezultat.** `executor::runSelect` (`src/executor/select.cpp`, `result.rows.push_back` u petlji nad operatorom; `Engine` ga u `src/engine/engine.cpp:runSelect` prenosi u `RowSet`) skuplja **cijeli** rezultat u `RowSet` prije
  nego išta izađe iz enginea. Volcano operatori rade red po red, ali izlaz se materijalizira. Posljedica: `SELECT` nad rezultatom
  većim od dostupne memorije sruši proces, pa tvrdnja „rad s podacima većima od memorije" vrijedi za **skeniranje stranica**
  (buffer pool drži fiksan broj frameova), ne za veličinu rezultata. **To je svjesna odluka, ne propust:** ograničenje je poznato,
  utvrđeno pregledom koda i svjesno prihvaćeno. Streaming bi tražio kursor u `Result` i promjenu javnog API-ja, a time i CLI-ja, web konzole i velikog
  dijela testova; to je opseg nove faze, a ne završnice. Vidi i `docs/POKRIVENOST.md` (stavke 1.8, 9.16, 15.12).
- Nema WAL-a, transakcija preko više naredbi (svaka naredba je jedna transakcija), višedretvenosti ni overflow stranica za velike retke.
- Ako `replaceFileAtomic` baci nakon `rename` (npr. `fsync` direktorija), disk može već imati novi catalog dok naredba javlja
  grešku. Obje verzije su konzistentne s datotekama na disku.
- `assert` invarijante (`dirty == 0` nakon commita, `resident <= capacity`) u Release buildu ne postoje.

## 6. Zašto baš ovako

- **Slotted page**: promjenjive duljine zapisa uz stabilan indeks slota; RID = (stranica, slot) preživljava kompakciju stranice.
- **`col_count` u svakom zapisu**: `ADD COLUMN` je promjena samo cataloga, bez prepisivanja tablice.
- **Insert samo na zadnju stranicu**: redoslijed RID-ova = redoslijed umetanja, pa `PersistentStorage` i `InMemoryStorage` daju isti izlaz.
- **Forward pointeri umjesto pomicanja redaka**: RID ostaje stabilan, pa ga indeksi smiju pamtiti. Granica od jednog skoka drži
  čitanje na najviše dvije stranice.
- **Rollback journal umjesto WAL-a**: jedna naredba je jedna transakcija, pa je dovoljno pamtiti originale dirnutih stranica;
  commit je jedno brisanje datoteke, a oporavak je "vrati i obriši".
- **`PersistentStorage` kao `PageIO`**: "journal prije podataka" proizlazi iz strukture (jedini put do `pwrite`a), a ne iz
  discipline pozivatelja.
- **Write-through na kraju naredbe**: nakon naredbe nema prljavih stranica, pa gašenje procesa u bilo kojem trenutku nikad ne gubi
  potvrđenu naredbu, a destruktori ne nose trajnost.
- **Catalog atomarnom zamjenom, indeksi se ne spremaju**: jedna commit točka za DDL; indeksi su izvedeni podaci i grade se
  skeniranjem pri pokretanju.
