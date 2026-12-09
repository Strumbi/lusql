# lusql — plan izrade

Plan implementacije SQL enginea **lusql** u **C++-u**, izveden iz `lusql-zahtjevi.md`.
Oznake `§N` upućuju na poglavlje u dokumentu sa zahtjevima.

Svaka faza završava **radnim, testiranim stanjem** — ne prelazi se na sljedeću fazu dok testovi
trenutne faze ne prolaze. Napredak i odluke bilježe se u `LOG.md`.

### Radni tok

- Zahtjevi: `docs/lusql-zahtjevi.md`.
- Svaka faza se radi na svojoj grani `faza-<N>-<kratki-opis>` (npr. `faza-6-tokenizer`).
- Korak (`- [ ]`) se označava kao gotov (`- [x]`) **tek kad njegovi testovi prolaze** — to radi
  samo orkestrator (`/orkestrator`). Hook `.claude/hooks/plan_progress.py` tada pokreće
  staging + commit. Kad je cijela faza označena, orkestrator pita korisnika za push, zatim otvara PR,
  mergea ga ako je provjera prošla, prebacuje se na `main`, radi pull i briše staru granu.
- Implementacija: `/orkestrator <faza|korak>`; provjera ispravnosti: `/test-orkestrator <faza|korak>`.
- Subagenti (`.claude/agents/`): `parser-subagent`, `engine-agent`, `storage-agent`, `test-agent`,
  `ui-agent`, `docs-agent`, `commit-agent`.

---

## 0. Tehničke odluke (unaprijed)

| Tema | Odluka |
|---|---|
| Jezik / standard | C++20 (`std::variant`, `std::optional`, `std::span`, `std::string_view`) |
| Build | CMake ≥ 3.20, ciljevi: `lusql_core` (statička biblioteka), `lusql` (CLI), `lusql_tests`, `lusql_bench` |
| Kompajler | Apple Clang / GCC, flagovi `-Wall -Wextra -Wpedantic -Werror`, u Debugu `-fsanitize=address,undefined` |
| Testovi | GoogleTest preko `FetchContent` — **samo** u `lusql_tests`, jezgra nema vanjskih ovisnosti (§1) |
| Greške | Hijerarhija iznimaka `LusqlError` s poljem `kind` (Parse, UnknownTable, UnknownColumn, AmbiguousColumn, Type, …) i opcionalnom pozicijom; `engine.execute()` ih hvata i vraća u `Result` |
| Vrijednost | `Value = std::variant<Null, int64_t, std::string, bool, double>` |
| Logika | `enum class Tri { False, True, Unknown }` |
| NULL u indeksima | **NULL se ne upisuje u indeks.** `= / range` nikad ne vraćaju NULL pa je to dosljedno; `IS NULL` uvijek ide preko `SeqScan + Filter` |
| Format stranice | 4 KiB slotted page, RID = `(page_id, slot_id)` |
| Zapisivanje na disk | Write-through na kraju svake naredbe + **rollback journal** (u stilu SQLite-a) za atomičnost pri killu |
| UI | Web konzola: ugrađeni minimalni HTTP server na POSIX socketima + statični HTML/JS (bez vanjskih biblioteka) |

### Struktura repozitorija

```
lusql/
├── CMakeLists.txt
├── PLAN.md  LOG.md  README.md
├── docs/
│   ├── GRAMATIKA.md        # podržani SQL podskup (EBNF) + izvan opsega
│   ├── JEZIK.md            # obrazloženje izbora C++-a
│   └── ARHITEKTURA.md      # slojevi, format stranica, journal, odluke
├── include/lusql/          # javni headeri
├── src/
│   ├── common/             # Value, Type, Tri, compare(), greške
│   ├── catalog/            # Catalog, TableSchema, ColumnDef, IndexDef
│   ├── storage/            # StorageEngine, InMemoryStorage, PersistentStorage, Pager, BufferPool, Journal
│   ├── index/              # Index, HashIndex, BTreeIndex
│   ├── sql/                # Token, Tokenizer, AST, Parser
│   ├── analyzer/           # Binder, BoundAST
│   ├── planner/            # Planner, PlanNode, ispis plana
│   ├── executor/           # Operatori (SeqScan, IndexScan, Filter, Project, NestedLoopJoin), DML/DDL izvršavanje
│   ├── engine/             # Engine::execute()
│   ├── cli/                # REPL, script mode, formatiranje tablica
│   └── ui/                 # web konzola (HTTP server + static/)
├── tests/
│   ├── unit/               # GoogleTest po modulima
│   ├── golden/             # *.sql + *.out
│   └── persistence/        # kill/restart testovi (pomoćni skripti + gtest)
├── bench/                  # benchmark indeksa
└── demo/demo.sql
```

---

## Faza 1 — Postavljanje projekta

- [x] 1. Inicijalizirati CMake projekt s ciljevima `lusql_core`, `lusql`, `lusql_tests`, `lusql_bench`.
- [x] 2. Dodati GoogleTest preko `FetchContent` samo za test cilj; `ctest` pokreće sve testove.
- [x] 3. Postaviti `.gitignore` (`build/`, `*.db`, `.DS_Store`), `.clang-format`.
- [x] 4. Kreirati kostur dokumenata: `LOG.md`, `README.md`, `docs/JEZIK.md` (obrazloženje C++-a: kontrola memorije i layouta stranica, performanse, bez GC-a, determinizam), `docs/GRAMATIKA.md` (prazan predložak).
- [x] 5. Skripta / CMake target `golden` za pokretanje golden testova (popunjava se u fazi 10).

**Gotovo kad:** `cmake --build build && ctest --test-dir build` prolazi s jednim trivijalnim testom.

---

## Faza 2 — Temeljni tipovi (§2, §12)

- [x] 1. `Type` enum: `Integer` (pokriva `INTEGER`/`BIGINT`), `Text` (pokriva `TEXT`/`VARCHAR`), `Boolean`, `Double`; parsiranje imena tipa neovisno o velikim slovima.
- [x] 2. `Value` (`std::variant`) + pomoćne funkcije `isNull()`, `typeOf()`, `toString()` za ispis.
- [x] 3. **Jedna funkcija usporedbe** `Tri compare(const Value&, CmpOp, const Value&)`:
   - bilo koja strana NULL → `Unknown`
   - INTEGER ↔ INTEGER, TEXT ↔ TEXT, BOOL ↔ BOOL (opcionalno INTEGER ↔ DOUBLE)
   - nekompatibilni tipovi → interna greška (analyzer ih mora uhvatiti ranije)
- [x] 4. `Tri triAnd`, `triOr`, `triNot` prema tablicama istinitosti iz §2.
- [x] 5. `LusqlError` hijerarhija s točnim formatima poruka iz §12 (`no such table: x`, `ambiguous column: x`, …).
- [x] 6. `Row = std::vector<Value>`, `RID { uint32_t page; uint16_t slot; }` s `==`, `<` i hashom.

**Testovi:** sve kombinacije AND/OR s Unknown; `NULL = NULL` → Unknown; usporedba 1000 vs 127 (§13); stringovi leksikografski.

---

## Faza 3 — Catalog (§1, §7)

- [x] 1. `ColumnDef { name, type }`, `IndexDef { name, table, column, kind: Hash|BTree }`, `TableSchema { name, columns, indexes }`.
- [x] 2. `Catalog` API: `createTable`, `dropTable`, `addColumn` (samo na kraj), `createIndex`, `dropIndexesOf`, `getTable`, `listTables`, `columnIndex(table, name) -> optional<size_t>`.
- [x] 3. Imena tablica/stupaca: usporedba case-insensitive, ali čuva se izvorni oblik za ispis (odluku zapisati u `GRAMATIKA.md`).
- [x] 4. Validacije: tablica već postoji, dupli stupac, nepoznat tip, ime indeksa već postoji.
- [x] 5. Catalog **ne drži podatke**; `Catalog` ne ovisi ni o čemu osim `common/`.
- [x] 6. Serijalizacija u binarni/tekstualni format (`serialize()/deserialize()`) — koristit će se u fazi 11, ali se piše i testira već sada.

**Testovi (preko API-ja, bez parsera — §15):** create/drop/alter; greške za duplikate; round-trip serijalizacije.

---

## Faza 4 — StorageEngine + InMemoryStorage (§1, §7)

- [x] 1. Apstraktno sučelje `StorageEngine`:
   ```cpp
   virtual RID   insert(TableId, const Row&) = 0;
   virtual Row   get(TableId, RID) = 0;
   virtual void  update(TableId, RID, const Row&) = 0;
   virtual void  remove(TableId, RID) = 0;
   virtual std::unique_ptr<RowIterator> scan(TableId) = 0;   // next() -> optional<pair<RID,Row>>
   virtual void  createTable / dropTable / addColumn / createIndex ...;
   ```
- [x] 2. `InMemoryStorage`: tablica = `std::vector<Slot>`, `Slot { bool deleted; Row row; }`; RID = indeks slota (page=0).
- [x] 3. **Tombstone** brisanje — slot se nikad ne pomiče, scan preskače obrisane.
- [x] 4. `get()` na redu kraćem od sheme (nakon `ADD COLUMN`) dopunjuje `NULL`-ovima — red se ne prepisuje.
- [x] 5. Iterator radi lijeno (ne kopira cijelu tablicu).

**Testovi:** insert/get/update/delete; RID stabilan nakon brisanja iz sredine (§13, §15); scan preskače tombstoneove; stari redovi nakon `ADD COLUMN` → NULL.

---

## Faza 5 — Indeksi (§8)

- [x] 1. Sučelje `Index`: `insert(key, rid)`, `remove(key, rid)`, `lookup(key) -> vector<RID>`, `range(lo, hi, loIncl, hiIncl) -> vector<RID>`, `supportsRange()`.
- [x] 2. `HashIndex`: `std::unordered_map<Value, std::vector<RID>>` (vlastiti hash za `Value`); `range()` baca grešku / `supportsRange() == false`.
- [x] 3. `BTreeIndex`: `std::map<Value, std::vector<RID>>` s vlastitim komparatorom (opcijski kasnije pravi B+-tree, iza istog sučelja). Otvorene granice za `>`, `<` i `BETWEEN`.
- [x] 4. Duplikati: ključ → lista RID-ova; `remove` miče samo jedan RID, ključ se briše kad je lista prazna.
- [x] 5. NULL se preskače pri `insert/remove` (odluka iz faze 0).
- [x] 6. **Integracija u storage:** storage drži indekse po tablici i u `insert/update/delete` ažurira **sve** indekse (update = remove stari ključ + insert novi). Storage je jedino mjesto koje mijenja retke.
- [x] 7. `createIndex` na tablici s podacima odmah gradi indeks skeniranjem; `dropTable` briše indekse.

**Testovi:** duplikati; brisanje jednog od više RID-ova; NULL ne ulazi; nakon nasumičnog niza insert/update/delete rezultat `lookup/range` == rezultat filtriranog scana (property test, §15).

---

## Faza 6 — Tokenizer (§3)

- [x] 1. `Token { kind, text, value, line, col }`.
- [x] 2. Vrste: ključna riječ, identifikator, INTEGER literal (64-bit, provjera overflowa), STRING literal (`'it''s'`), TRUE/FALSE, NULL, operatori `= <> < <= > >=` (opcionalno `!=` → odbaciti ili mapirati — dokumentirati), interpunkcija `( ) , ; . *`, EOF.
- [x] 3. Ključne riječi case-insensitive; identifikatori čuvaju izvorni oblik.
- [x] 4. **Lista rezerviranih riječi** u jednoj tablici u kodu + dokumentirana u `GRAMATIKA.md`. Uključiti i riječi izvan opsega (`GROUP`, `ORDER`, `LIMIT`, `DISTINCT`, `LEFT`, `UNION`, `PRIMARY`…) kako bi parser mogao dati jasnu grešku "unsupported".
- [x] 5. Komentari `-- ...` (korisno za skripte).
- [x] 6. Greške: nezatvoreni string, nepoznati znak — s redak/stupac pozicijom.

**Testovi:** svaki tip tokena; pozicije; escape navodnika; mješovita velika/mala slova.

---

## Faza 7 — AST i parser (§3, §4)

- [x] 1. Nepromjenjivi AST čvorovi (`const` članovi, `std::unique_ptr<const Expr>` / `shared_ptr<const>`):
   - Izrazi: `Literal`, `ColumnRef{qualifier?, name}`, `Compare`, `And`, `Or`, `Not`(opcionalno), `IsNull{negated}`, `Between`.
   - Naredbe: `CreateTable`, `DropTable{ifExists}`, `AlterAddColumn`, `CreateIndex{using}`, `Insert{columns?, rows}`, `Update{assignments, where?}`, `Delete{where?}`, `Select{projections|*, from, joins[], where?}`.
- [x] 2. Recursive-descent parser za naredbe; **precedence climbing** za izraze: `OR` < `AND` < (usporedbe, `IS [NOT] NULL`, `BETWEEN`) < primarni (literal, stupac, zagrade).
- [x] 3. `BETWEEN a AND b` — pažljivo razdvojiti `AND` iz `BETWEEN` od logičkog `AND`.
- [x] 4. `JOIN` == `INNER JOIN`; alias s ili bez `AS`.
- [x] 5. Prepoznavanje konstrukcija izvan opsega (§4) i bacanje `unsupported: GROUP BY` itd. (`LEFT JOIN`, `ORDER BY`, subquery `(SELECT`, `COUNT(`, aritmetika `+ - * /`, `PRIMARY KEY`…).
- [x] 6. Parser provjerava **samo sintaksu** (ne zna za catalog).
- [x] 7. `parseScript()` — dijeli ulaz na više naredbi po `;` (s ispravnim tretiranjem `;` unutar stringova).
- [x] 8. Napisati EBNF u `docs/GRAMATIKA.md`.

**Testovi:** svaki primjer iz §4 parsira se u očekivani AST (AST printer za usporedbu); `a OR b AND c` = `a OR (b AND c)`; `SELET * FROM t` → parse error s pozicijom; svaka značajka izvan opsega → `unsupported`.

---

## Faza 8 — Analyzer / Binder (§5)

- [x] 1. `Binder` prima AST + `Catalog`, vraća **bound** strukturu:
   - `BoundColumn { tableSlot, columnIndex, type }` — imena se pretvaraju u pozicije **jednom**.
   - `BoundExpr` s pridruženim tipom rezultata (Boolean za predikate).
- [x] 2. Razrješavanje imena: tablica postoji, alias jedinstven, stupac postoji; nekvalificirani stupac u više tablica → `ambiguous column: x`.
- [x] 3. Provjera tipova odozdo prema gore: usporedba samo kompatibilnih tipova (`INTEGER > TEXT` → greška tipa), `WHERE` mora biti Boolean, `SET col = expr` mora odgovarati tipu stupca, `NULL` literal je kompatibilan sa svime.
- [x] 4. `INSERT`: broj vrijednosti == broj (navedenih) stupaca, tipovi odgovaraju, nepoznati stupci u listi, duplikati u listi stupaca; nenavedeni stupci → NULL.
- [x] 5. DDL validacije (tablica postoji/ne postoji, dupli stupac, nepoznat tip, indeks na nepostojećem stupcu).
- [x] 6. Binding se radi **pri svakom `execute()`** (nema keša planova → nema problema s DDL-om; zapisati u LOG).
- [x] 7. Garancija: sve greške se otkrivaju prije nego executor dotakne ijedan red.

**Testovi:** sve greške iz §12; ambiguous u joinu iz fixturea; `UPDATE users SET age = 'x'` → greška tipa.

---

## Faza 9 — Planer i executor (§1, §6)

### 9a. Operatori (Volcano model)

- [x] 1. Sučelje `Operator { open(); optional<Row> next(); close(); }` — **ponovno otvorivo** (`open()` nakon `close()` kreće ispočetka).
- [x] 2. `SeqScan(table)` — preko `storage.scan()`.
- [x] 3. `IndexScan(table, index, eq | range)` — dohvaća RID-ove iz indeksa pa `storage.get()`.
- [x] 4. `Filter(pred)` — propušta samo `Tri::True`.
- [x] 5. `Project(columnPositions)`.
- [x] 6. `NestedLoopJoin(left, right, onPred)` — za svaki lijevi red ponovno otvara desnu stranu; red je konkatenacija; zadržava samo `True` (NULL ključ se nikad ne spaja).
- [x] 7. Evaluator izraza nad `Row` po pozicijama (bez traženja po imenu).

### 9b. Planer

- [x] 1. Razdvojiti `WHERE` na konjunkte (`AND`) i dodijeliti ih tablicama (push-down filtera na scan).
- [x] 2. **Odabir pristupa** za svaku tablicu:
   - `col = literal` + bilo koji indeks → `IndexScan` (eq)
   - `col < > <= >= / BETWEEN` + BTREE → `IndexScan` (range)
   - inače `SeqScan + Filter`
   - preostali konjunkti ostaju u `Filter` iznad scana.
- [x] 3. **Redoslijed joina (heuristika):** tablica koja ima indeks na stupcu iz `ON` uvjeta ide na unutarnju (desnu) stranu i koristi `IndexScan` s ključem iz lijevog reda (parametrizirani index lookup); inače manja tablica (po broju redaka) ide unutra.
- [x] 4. Budući da redoslijed tablica u planu može odstupati od `FROM`, `Project` na kraju mapira stupce prema originalnom upitu → rezultat ne ovisi o redoslijedu u `FROM/JOIN`.
- [x] 5. Ispis plana kao stablo (`├─ └─`) u formatu iz §6, npr. `IndexScan(users, idx_users_id, id = 1000)`, `SeqScan(users) + Filter`.

### 9c. DML i DDL izvršavanje

- [x] 1. **Validate-then-apply**: `UPDATE`/`DELETE` prvo prikupe sve `(RID, novi red)` parove (materijalizacija — rješava i Halloween problem), tek onda primjenjuju. `INSERT` s više redaka prvo validira i izgradi sve redove pa ih tek onda upisuje.
- [x] 2. Vraća točan broj promijenjenih redaka.
- [x] 3. DDL atoman: validira se kompletno prije bilo kakve promjene catalog/storagea.

**Testovi:** svaki operator zasebno; re-open; join s NULL ključevima i višestrukim podudaranjima; identični rezultati s indeksom i bez (§8); plan za upite iz fixturea.
**Prijenos iz faze 8:** end-to-end dokaz da neuspjela naredba ne pročita nijedan red i ne promijeni nijedan redak, te da `Engine::execute` ne kešira planove. Oboje je nedokazivo prije executora; faza 8 ima samo strukturni dokaz (ctest `analyzer_deps` i `BinderDoesNotMutateCatalog`).

---

## Faza 10 — Engine fasada, REPL i script mode (§1, §10)

- [x] 1. `class Engine { Result execute(std::string_view sql); std::string explain(sql); Catalog& catalog(); }` — **jedina ulazna točka**; konstruira se s `StorageEngine` (in-memory ili persistent).
- [x] 2. `Result` = varijanta: `RowSet{columns, rows}`, `Affected{n}`, `Ok`, `Error{kind, message}`.
- [x] 3. Formatter: poravnata tekstualna tablica + `(N rows)`; `N rows affected`; `OK`; `error: <poruka>`. Deterministično.
- [x] 4. REPL: banner, prompt `lusql> ` / nastavak `   ...> `, višelinijski unos do `;`, meta-naredbe `.help`, `.tables`, `.schema <t>`, `.plan <sql>`, `.exit`. Nijedna greška ne ruši program (try/catch oko svakog poziva).
- [x] 5. Script mode: `lusql skripta.sql` izvršava sve naredbe, greške ispisuje i nastavlja.
- [x] 6. Argument `--db <dir>` odabire `PersistentStorage` (faza 11); bez njega `InMemoryStorage`.
- [x] 7. **Golden testovi:** `tests/golden/*.sql` + `*.out`; CMake/ctest pokreće `lusql` nad svakim `.sql` i uspoređuje izlaz (`diff`). Opcija `--update-golden` za regeneraciju.
- [x] 8. Fixture iz §14 kao `tests/golden/fixture.sql` sa svim upitima iz tablice.

**Gotovo kad:** svi upiti iz §14 daju točno navedene rezultate; svi rubni slučajevi iz §13 pokriveni golden testovima.

---

## Faza 11 — Trajna pohrana (§9)

### 11a. Format na disku

- [x] 1. Direktorij baze: `catalog.bin`, jedna datoteka po tablici `<table_id>.tbl`, `journal` (privremeno).
- [x] 2. **Slotted page** (4 KiB): header (`page_id`, `slot_count`, `free_space_ptr`), niz slotova (`offset`, `length`, `flags: deleted|forwarded`), zapisi rastu od kraja stranice.
- [x] 3. Kodiranje reda: `col_count` + null bitmapa + vrijednosti (int64 fiksno, string = len + bajtovi, bool 1 bajt). `col_count` omogućuje `ADD COLUMN` bez prepisivanja — kraći red → NULL.
- [x] 4. `UPDATE` koji ne stane na mjesto: zapis se seli na drugu stranicu, a originalni slot postaje **forward pointer** → RID ostaje stabilan.
- [x] 5. Red veći od stranice → jasna greška (dokumentirano ograničenje).

### 11b. Pager i buffer pool

- [x] 1. `Pager`: čita/piše stranicu po `(file, page_id)` (`pread/pwrite`), alocira nove stranice.
- [ ] 2. `BufferPool(capacity)`: `fetch(page) -> PageHandle` (pin), `unpin(dirty)`, LRU lista (`std::list` + `unordered_map`), izbacivanje samo nepinanih stranica, prljava se zapisuje prije izbacivanja.
- [ ] 3. Invarijanta: broj stranica u memoriji **nikad** > `capacity` (assert + test).
- [ ] 4. Brojači: `hits`, `misses`, `evictions` — izloženi preko `.stats` meta-naredbe.
- [ ] 5. Scan iterator drži pinanu samo trenutnu stranicu → rad s podacima većima od memorije.

### 11c. Trajnost i oporavak

- [ ] 1. **Catalog**: zapis u `catalog.tmp` → `fsync` → `rename` na `catalog.bin` → `fsync` direktorija (atomarna zamjena). Piše se pri kreiranju baze i nakon svake DDL naredbe.
- [ ] 2. **Rollback journal** po naredbi:
   - prije prve izmjene stranice u naredbi, originalna stranica se dopisuje u `journal` (+ `fsync`);
   - na kraju naredbe: flush prljavih stranica + `fsync` datoteka → brisanje journala (= commit);
   - pri pokretanju: ako `journal` postoji → vrati originalne stranice (naredba se poništava) i obriši journal.
- [ ] 3. Redoslijed DDL-a koji osigurava konzistentnost pri killu:
   - `CREATE TABLE`: prvo catalog, datoteka tablice se stvara lijeno;
   - `DROP TABLE`: prvo catalog, zatim brisanje datoteke; pri pokretanju se brišu "siroče" datoteke koje nisu u catalogu;
   - `ADD COLUMN`: samo catalog (redovi se ne diraju zbog `col_count`);
   - `CREATE INDEX`: samo catalog (indeksi se ne spremaju).
- [ ] 4. Odabrani način: **write-through na kraju naredbe** (dokumentirati u `ARHITEKTURA.md`); eksplicitni flush pri zatvaranju i nakon DDL-a.
- [ ] 5. Pokretanje: **učitaj catalog → oporavi journal → otvori stranice na zahtjev → izgradi indekse** skeniranjem.
- [ ] 6. `PersistentStorage` implementira isto `StorageEngine` sučelje — ostatak enginea se ne mijenja (cijeli test suite se pokreće nad oba storagea, parametrizirani testovi).

**Testovi (§15):**
- restart nakon čistog gašenja → shema i podaci netaknuti;
- `fork()` + `kill -9` usred velikog `INSERT`-a → nakon restarta ili svi redovi ili nijedan;
- kill između zapisa redaka i cataloga (fault-injection hook u kodu, npr. `LUSQL_CRASH_AT=after_rows`) → konzistentno stanje;
- indeksirani upit nakon restarta → isti rezultat kao prije;
- pool od 16–64 stranice + 10–50× više podataka → rezultati ispravni, `max_resident <= capacity`;
- rad pod `ulimit -v` / malim poolom bez pada.

---

## Faza 12 — Grafičko sučelje (§11)

- [ ] 1. `lusql --serve [port] [--db dir]` pokreće minimalni HTTP server (POSIX socketi, jedan thread, bez vanjskih biblioteka).
- [ ] 2. Endpointi: `POST /execute` (SQL → JSON rezultat), `GET /tables`, `GET /schema?t=`, `POST /plan`, statični `index.html` ugrađen u binarnu datoteku.
- [ ] 3. Frontend (vanilla HTML/JS): editor upita, gumb Run (Ctrl+Enter), učitavanje `.sql` datoteke, rezultat kao HTML tablica, greške kao crvena poruka, bočna traka s tablicama/shemama, prikaz plana kao stabla, prikaz statistike buffer poola.
- [ ] 4. UI sloj samo poziva `engine.execute()` / `explain()` i serijalizira `Result` u JSON — **nikakva logika enginea**.

**Gotovo kad:** demo skripta se može učitati i izvršiti kroz UI, prikazuju se rezultati, greške, sheme i plan.

---

## Faza 13 — Benchmark, završno testiranje i dokumentacija (§8, §15, §16)

- [ ] 1. `lusql_bench`: tablica s ≥ 10 000 (i 100 000) redaka, zagrijavanje, N ponavljanja, medijan vremena — `WHERE id = x` preko hash indeksa, `WHERE age BETWEEN` preko BTREE, isto bez indeksa; ispis tablice ubrzanja. Rezultate zapisati u `LOG.md`.
- [ ] 2. Pregled pokrivenosti zahtjeva — proći tablicu sljedivosti ispod i označiti svaku stavku.
- [ ] 3. `demo/demo.sql`: DDL, DML, svi oblici SELECT-a, JOIN s 3 tablice, NULL logika, indeksi + `.plan`, greške svake vrste.
- [ ] 4. Dovršiti `docs/GRAMATIKA.md`, `docs/JEZIK.md`, `docs/ARHITEKTURA.md`, `README.md` (build, pokretanje, primjeri).
- [ ] 5. Završni prolaz: ASan/UBSan build bez upozorenja, svi testovi zeleni nad oba storagea.

---

## Sljedivost zahtjeva

| Zahtjev | Faza |
|---|---|
| §1 Arhitektura, `execute()`, Volcano | 1, 4, 9, 10 |
| §2 Tipovi, NULL, trostruka logika | 2 |
| §3 Tokenizer i parser | 6, 7 |
| §4 Podržani SQL / izvan opsega | 7, 8, 9 |
| §5 Analyzer / binder | 8 |
| §6 Planer i executor, `.plan` | 9, 10 |
| §7 Storage, RID, tombstone | 4 |
| §8 Indeksi + benchmark | 5, 9, 13 |
| §9 Trajna pohrana, buffer pool | 11 |
| §10 REPL i script mode | 10 |
| §11 UI | 12 |
| §12 Poruke o greškama | 2, 6, 7, 8 |
| §13 Rubni slučajevi | 4, 9, 10 (golden) |
| §14 Fixture | 10 (golden) |
| §15 Testiranje | sve faze, 11, 13 |
| §16 Prateći dokumenti | 1, 7, 13 |

## Redoslijed i ovisnosti

```
1 → 2 → 3 → 4 → 5 ─┐
        └→ 6 → 7 → 8 → 9 → 10 → 11 → 12 → 13
```

Faze 3–5 (catalog, storage, indeksi) i 6–7 (tokenizer, parser) su neovisne i mogu se raditi paralelno;
spajaju se u fazi 8. Faza 11 počinje tek kad cijeli pipeline radi nad `InMemoryStorage`.
