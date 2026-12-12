# lusql — SQL engine u C++20

Relacijski SQL engine napisan **od nule u C++20** bez vanjskih biblioteka (osim GoogleTest za testove). Cilj: demonstrirati načela moderne baze podataka — kontrolu memorije, trajne pohrane, indeksa i optimizacije upita — kroz koherentnu, testiranu implementaciju.

**Status:** faze 1–12 su gotove (tokenizer, parser, analyzer, planner, executor, indeksi, trajna pohrana, REPL, script mode, web konzola); faza 13 je završnica (benchmark, demo, dokumentacija). Pregled ispunjenosti zahtjeva po stavkama, s dokazima u kodu: [`docs/POKRIVENOST.md`](docs/POKRIVENOST.md).

---

## Preduvjeti

- **CMake** ≥ 3.20
- **Kompajler** s C++20 podrškom: Apple Clang, GCC 10+ ili Clang 10+
- **POSIX** (Linux, macOS): trajna pohrana koristi `pread`/`pwrite`/`fsync`/`flock`
- **Neobavezno:** `clang-format` (automatski format nakon izmjena, ako je instaliran)

## Build

Debug s Address/Undefined sanitizerima je zadan:
```bash
cmake -S . -B build
cmake --build build
```

Release (bez sanitizera, s optimizacijama) ide u **zaseban direktorij**; vrijednost `LUSQL_SANITIZE` ostaje u CMake cacheu, pa mijenjanje build tipa u istom direktoriju ne vrijedi:
```bash
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
```

Rezultat su tri izvršne datoteke: `lusql` (CLI), `lusql_bench` (benchmark) i `lusql_tests` (testovi).

**Opcije CMakea:**
- `-DLUSQL_SANITIZE=OFF` — isključi Address/Undefined sanitizere (zadano ON samo u Debugu)
- `-DLUSQL_BUILD_TESTS=OFF` — preskoči testove (zadano ON)

## Testovi

```bash
ctest --test-dir build --output-on-failure        # svi testovi (unit, golden, persistence, ...)
ctest --test-dir build -R <regex>                 # jedan test
./build/tests/lusql_tests --gtest_filter='Suite.*'
```

Test `ulimit_pool` se sam preskače (izlazni kod 77) tamo gdje `ulimit -v` ne radi, npr. na macOS-u; na Linuxu u Releaseu ga pokreće CI. Dio parametriziranih testova indeksa se preskače (`Skipped`) kad kombinacija nije primjenjiva (npr. raspon nad HASH indeksom).

**CI:** GitHub Actions (`.github/workflows/ci.yml`) na svaki PR i push na `main` gradi i testira projekt na Linuxu (GCC, Clang) i macOS-u, u Debugu (ASan/UBSan) i Releaseu, te provjerava formatiranje clang-formatom. Lokalna provjera formata, ista kao u `format` jobu (CI koristi clang-format 23.1.5):
```bash
git ls-files -z -- 'src/*.cpp' 'src/*.h' 'include/*.cpp' 'include/*.h' \
  'tests/*.cpp' 'tests/*.h' 'bench/*.cpp' 'bench/*.h' \
  | xargs -0 clang-format --dry-run --Werror
```

---

## Pokretanje

```
lusql [--db <dir> [--pool <pages>]] [--serve [<port>] | <script.sql>]
```

| Način | Naredba |
|---|---|
| REPL (in-memory baza) | `./build/lusql` |
| Script mode | `./build/lusql demo/demo.sql` |
| Skripta kroz REPL (stdin) | `./build/lusql < demo/demo-plan.txt` |
| Web konzola | `./build/lusql --serve` (zadano `http://127.0.0.1:8765/`; `--serve 0` bira slobodan port) |
| Trajna baza | `./build/lusql --db <dir>` (direktorij se stvara ako ne postoji) |
| Trajna baza, manji buffer pool | `./build/lusql --db <dir> --pool 16` (najmanje 8 stranica, zadano 256) |
| Benchmark | `./build/release/lusql_bench` (mjeri se samo u Releaseu) |

- **REPL** prima naredbe završene s `;` i meta-naredbe: `.help`, `.tables`, `.schema <tablica>`, `.plan <sql>` (ispis plana bez izvršavanja), `.stats` (brojači buffer poola; u in-memory modu ispisuje da pool ne postoji) i `.exit`. Komentari su `--`.
- **Script mode** izvršava svaku naredbu iz datoteke; greška jedne naredbe ne prekida ostale. `.plan` i ostale meta-naredbe postoje samo u REPL-u, zato je uz `demo.sql` i `demo-plan.txt`.
- **Izlazni kodovi:** 0 = uspjeh (i kad pojedine naredbe skripte završe greškom; greške su dio izlaza), 1 = greška pokretanja (nepostojeća datoteka, zaključana ili oštećena baza), 2 = krivi argumenti.
- **Trajna baza** drži zaključan direktorij (`flock`) dok proces živi; druga instanca na istom direktoriju javlja grešku. Podaci su trajni nakon svake naredbe (rollback journal, `fsync`). Detalji: [`docs/ARHITEKTURA.md`](docs/ARHITEKTURA.md), dio B.
- **Web konzola** sluša samo na `127.0.0.1`; Ctrl-C je gasi. Provjereno je da se pokrene i uredno ugasi; nije provjereno u pregledniku (JS je provjeren samo statički, vidi `docs/POKRIVENOST.md`, §11).

### Benchmark

```bash
./build/release/lusql_bench                       # zadano: 10000 i 100000 redaka
./build/release/lusql_bench --rows 2000 --reps 3 --warmup 1
```

Uspoređuje upit preko indeksa (HASH za jednakost, BTREE za raspon) s punim skeniranjem iste tablice i ispisuje medijan, minimum i ubrzanje. Provjerava da oba puta vraćaju iste retke. Ubrzanje se samo ispisuje, nikad ne ulazi u uvjet uspjeha. U Debugu ili s ASan-om ispis to označava i brojke nisu mjerodavne. Opcije: `--rows <n>` (može se ponoviti), `--reps <n>`, `--warmup <n>`.

### Primjeri

REPL:
```
$ ./build/lusql
lusql 0.1.0 - SQL engine
lusql> CREATE TABLE users (id INTEGER, name TEXT, age INTEGER);
OK
lusql> INSERT INTO users VALUES (1, 'Ada', 30), (2, 'Ben', NULL);
2 rows affected
lusql> CREATE INDEX idx_users_id ON users (id) USING HASH;
OK
lusql> .plan SELECT * FROM users WHERE id = 1
IndexScan(users, idx_users_id, id = 1)
lusql> SELECT name FROM users WHERE age IS NULL;
name
----
Ben
(1 row)
```
Prompt `lusql> ` ispisuje se samo kad je stdin terminal; ispis naredbi je dobiven izvršavanjem istih naredbi kroz stdin.

Cjelovit prolaz kroz sve podržane naredbe, NULL logiku, indekse i greške je u [`demo/demo.sql`](demo/demo.sql) (script mode) i [`demo/demo-plan.txt`](demo/demo-plan.txt) (REPL, uključuje `.plan`). Njihov izlaz je zaključan golden testovima (`demo_golden_script`, `demo_golden_repl`).

Trajna baza preživi ponovno pokretanje:
```bash
printf 'CREATE TABLE t (a INTEGER);\nINSERT INTO t VALUES (1),(2);\n' | ./build/lusql --db /tmp/mojabaza
echo 'SELECT * FROM t;' | ./build/lusql --db /tmp/mojabaza
```

---

## Podržani SQL

Cjelovita gramatika, rezervirane riječi, poruke o greškama i popis odbijenih konstrukcija: [`docs/GRAMATIKA.md`](docs/GRAMATIKA.md). Zahtjevi: `docs/lusql-zahtjevi.md` (§1–§16).

**Kratko:**
- **DDL:** `CREATE TABLE`, `DROP TABLE [IF EXISTS]`, `ALTER TABLE … ADD COLUMN`, `CREATE INDEX … USING HASH|BTREE`
- **DML:** `INSERT` (jedan ili više redaka), `UPDATE`, `DELETE`
- **SELECT:** `SELECT * / stupci FROM tablica [WHERE uvjet]`, te N-way `INNER JOIN` s uvjetima jednakosti
- **Izrazi:** `=`, `<>`, `<`, `<=`, `>`, `>=`, `AND`, `OR`, `NOT`, `IS [NOT] NULL`, `[NOT] BETWEEN`, zagrade; trostruka logika (`NULL = NULL` je UNKNOWN)
- **Tipovi:** `INTEGER`/`BIGINT`, `TEXT`/`VARCHAR`, `BOOLEAN`, `DOUBLE`
- **Planer:** IndexScan ako postoji prikladan indeks, inače SeqScan + Filter. `NULL` se ne upisuje u indeks, pa `IS NULL` uvijek ide preko SeqScan
- **Trajnost:** `PersistentStorage` — datoteke na disku, buffer pool s LRU-om, rollback journal po naredbi, atomarna zamjena cataloga

**Izvan opsega** (parser ih odbija greškom `unsupported` s pozicijom): subupiti, `GROUP BY`, agregatne funkcije, `HAVING`, `ORDER BY`, `LIMIT`, `DISTINCT`, outer joinovi, `UNION`, transakcije, viewovi, aritmetika u izrazima, `PRIMARY KEY`, `UNIQUE`, `FOREIGN KEY`.

**Poznata ograničenja** (potpuni popis u `docs/ARHITEKTURA.md` §5 i `docs/GRAMATIKA.md`): nema decimalnih literala (DOUBLE stupac je usporediv samo s DOUBLE stupcem ili NULL-om); `SELECT` materijalizira cijeli rezultat u memoriji (rad s podacima većima od memorije vrijedi za skeniranje stranica, ne za veličinu rezultata); indeksi su u memoriji i grade se pri pokretanju; red veći od 4074 B daje grešku `unsupported`.

---

## Struktura repozitorija

```
lusql/
├── CMakeLists.txt           # Build konfiguracija
├── PLAN.md                  # Plan razvoja (faze 1–13)
├── LOG.md                   # Dnevnik napretka i odluka
├── README.md                # Ovaj dokument
├── docs/
│   ├── lusql-zahtjevi.md    # Funkcionalni zahtjevi (§1–§16)
│   ├── POKRIVENOST.md       # Pregled ispunjenosti zahtjeva s dokazima u kodu
│   ├── GRAMATIKA.md         # SQL gramatika, rezervirane riječi, poruke o greškama
│   ├── ARHITEKTURA.md       # Slojevi pipelinea, invarijante, trajna pohrana
│   ├── JEZIK.md             # Obrazloženje izbora C++20
│   └── AGENTI.md            # Sustav agenata i eval petlja
├── include/lusql/           # Javni API (Engine, Result, Value, Error, ...)
├── src/
│   ├── common/              # Value, Type, compare(), trostruka logika, greške
│   ├── catalog/             # Sheme i definicije indeksa (bez podataka)
│   ├── sql/                 # Tokenizer, parser, AST
│   ├── analyzer/            # Binder: imena u pozicije, tipovi
│   ├── planner/             # Plan upita, odabir indeksa, ispis plana
│   ├── executor/            # Volcano operatori, SELECT, DML
│   ├── index/               # HASH i BTREE indeksi
│   ├── storage/             # InMemoryStorage, PersistentStorage, buffer pool, journal
│   ├── engine/              # Engine::execute, DDL
│   ├── cli/                 # REPL i script mode
│   └── ui/                  # Web konzola (HTTP poslužitelj)
├── tests/                   # unit/ (GoogleTest), golden/, golden_demo/, persistence/, ...
├── bench/bench_main.cpp     # lusql_bench
└── demo/                    # demo.sql, demo-plan.txt
```

---

## Radni tok

Projekt koristi orkestrator i subagente (`.claude/agents/`): `parser-subagent`, `engine-agent`, `storage-agent`, `test-agent`, `ui-agent`, `docs-agent`, `commit-agent`, te meta-agente `eval-agent` i `learn-agent`. Skillovi (`.claude/skills/`) uključuju `/orkestrator` (implementacija faza i koraka) i `/test-orkestrator` (provjera). Svaka faza ima svoju granu `faza-<N>-<opis>`, korak u `PLAN.md` označava samo orkestrator tek kad su testovi zeleni, a push na `main` je zabranjen u postavkama. Cjelovit opis, uključujući eval petlju i njezina ograničenja: [`docs/AGENTI.md`](docs/AGENTI.md).

Dnevnik odluka po koraku: `LOG.md`. Plan i zahtjevi: `PLAN.md`, `docs/lusql-zahtjevi.md`.

---

## Licenca

Licenca još nije odabrana.
