# Pokretanje lusqla — vodič korak po korak

Vodič za nekoga tko je tek kloniro repo i želi vidjeti kako engine radi: od nule do upita u pregledniku.
Pregled projekta, popis značajki i tablica naredbi su u [README.md](README.md); ovdje su samo koraci.

Sve naredbe niže pokreću se iz korijena repoa. Provjerene su na macOS-u (Apple clang) s build direktorijem
imena `build/docs-verify`; u vodiču piše `build/` jer je to zadano ime iz README-a, a ponašanje je isto.

## 1. Preduvjeti

| Što | Tražena verzija | Na provjerenom stroju |
|---|---|---|
| CMake | najmanje 3.20 (`cmake_minimum_required(VERSION 3.20)`) | 4.5.1 |
| C++ prevodilac | C++20 (`CMAKE_CXX_STANDARD 20`, obavezno) | Apple clang 21.0.0 |
| `ctest` | dolazi uz CMake | — |

Provjera:

```bash
cmake --version | head -1
c++ --version | head -1
```

Za testove se GoogleTest povlači pri konfiguraciji (treba mreža pri prvom `cmake -S . -B ...`); sama
biblioteka `lusql_core` nema vanjskih ovisnosti.

## 2. Build

Dvije varijante; koju birati ovisi o tome što želiš.

**Razvojni (Debug + ASan/UBSan, zadano)** — za razvoj, testove i običnu igru s enginom. Sanitizeri hvataju
greške u memoriji, ali usporavaju program.

```bash
cmake -S . -B build
cmake --build build
```

**Release** — kad ti je bitna stvarna brzina, a posebno za benchmark. Sanitizeri iskrivljuju mjerenja
(`lusql_bench` u Debugu na stderr ispisuje `warning: not a Release build ...` i
`warning: built with AddressSanitizer; timings are not representative`), zato brojke iz Debuga ne vrijede.

```bash
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
```

Nastaju binariji `lusql` (engine, REPL i web konzola) i `lusql_bench` (benchmark). Za brži build: `cmake --build build -j8`.
Ostale opcije (`LUSQL_SANITIZE`, `LUSQL_BUILD_TESTS`) su u [README.md](README.md).

## 3. Provjera da radi

```bash
ctest --test-dir build --output-on-failure
```

U provjerenom pokretanju (Debug, macOS): `100% tests passed out of 2080` od 2082 registrirana testa;
2 su onemogućena (`AtomicChild.Job`, `CrashChild.Job` — to su pomoćni procesi, ne pravi testovi),
a ctest u ispisu navodi i testove označene `Skipped` (npr. raspon nad HASH indeksom, i `ulimit_pool`
koji se na macOS-u sam preskače). Trajanje: oko 190 s. Za brzu provjeru suzi test, npr.
`ctest --test-dir build -R Smoke`.

## 4. Tri načina korištenja

### 4.1 REPL (interaktivno)

```bash
./build/lusql
```

Naredbe završavaju s `;` i mogu se protezati kroz više redaka. Meta-naredbe (počinju točkom, bez `;`):

| Naredba | Što radi |
|---|---|
| `.help` | popis naredbi |
| `.tables` | popis tablica |
| `.schema <tablica>` | stupci, tipovi i indeksi tablice |
| `.plan <sql>` | plan izvršavanja jedne naredbe |
| `.stats` | statistika buffer poola |
| `.exit` | izlaz |

Primjer (unos preko stdina, isto kao da tipkaš):

```bash
printf 'CREATE TABLE t (id INTEGER, ime TEXT);\nINSERT INTO t VALUES (1, '"'"'ana'"'"'), (2, '"'"'ben'"'"');\n.tables\n.schema t\nSELECT * FROM t;\nCREATE INDEX i1 ON t (id) USING BTREE;\n.plan SELECT * FROM t WHERE id = 1;\n.stats\n.exit\n' | ./build/lusql
```

Stvarni ispis (skraćeno):

```
lusql 0.1.0 - SQL engine
Type .help for help, .exit to quit. Statements end with ';'.
OK
2 rows affected
t
TABLE t
  id INTEGER
  ime TEXT
id | ime
---+----
 1 | ana
 2 | ben
(2 rows)
OK
IndexScan(t, i1, id = 1)
stats: in-memory storage (no buffer pool)
```

Napomene iz stvarnog ponašanja: tip se zove `INTEGER` (`INT` daje `error: unknown type: INT`), a
`CREATE INDEX` traži `USING HASH` ili `USING BTREE` (bez toga: `expected USING, found end of input`).
`.stats` bez `--db` javlja da buffer poola nema. Cijeli jezik je u [docs/JEZIK.md](docs/JEZIK.md).

### 4.2 Script mode

```bash
./build/lusql demo/demo.sql
```

Izvršava sve naredbe iz datoteke redom i **nastavlja nakon greške**; izlazni kod je 0 i kad pojedine
naredbe završe greškom. `demo/demo.sql` prolazi kroz sve funkcionalnosti i **namjerno sadrži greške**
(označene komentarom „NAMJERNA GREŠKA"), pa `error: ...` u ispisu nije kvar nego demonstracija
(u provjerenom pokretanju ispis sadrži 28 redaka s `error:`).

Meta-naredbe, među njima `.plan`, rade samo u REPL-u. Zato postoji `demo/demo-plan.txt`, koji se
pušta kroz REPL preko stdina:

```bash
./build/lusql < demo/demo-plan.txt
```

Na početku ispiše banner REPL-a (dva retka), zatim izvršava fixture, `.tables`, `.schema` i `.plan` primjere.

### 4.3 Web konzola (SQL server)

Oblik naredbe (iz `usage` u `src/cli/main.cpp`):

```
lusql [--db <dir> [--pool <pages>]] [--serve [<port>] | <script.sql>]
```

- `--serve [port]` — web konzola na `http://127.0.0.1:<port>/`; zadani port je **8765**, `0` znači
  „bilo koji slobodan port". Argument sastavljen samo od znamenki iza `--serve` uvijek je port.
- `--db <dir>` — trajna baza u direktoriju (stvara se ako ne postoji). Bez `--db` je sve u memoriji i
  nestaje gašenjem.
- `--pool <pages>` — veličina buffer poola, najmanje 8, zadano 256; traži `--db`.
- `--serve` se ne može kombinirati sa skriptom.

**Pokretanje:**

```bash
./build/lusql --serve
```

Program ispiše jedan redak (s `--serve 0` port je nasumičan i čita se iz ovog retka):

```
lusql web console: http://127.0.0.1:8765/ (Ctrl-C to stop)
```

Otvori taj URL u pregledniku. Gasi se s **Ctrl+C** (SIGINT; SIGTERM također) — proces tada izlazi s kodom 0.

**S trajnom bazom:**

```bash
./build/lusql --db ./mojabaza --serve 8765
```

U provjerenom pokretanju (`--db <dir> --serve 18765`): tablica kreirana kroz konzolu preživjela je gašenje, a
`printf 'SELECT * FROM p;\n' | ./build/lusql --db <dir>` ju je vratio. U direktoriju su nastale datoteke
`catalog.bin`, `lock` i `1.tbl`. Jednu bazu u isto vrijeme može otvoriti samo jedan proces.

**Što nudi sučelje** (`src/ui/index.html`): lijevo popis tablica (**Tables**) i statistika buffer poola (**Buffer pool**);
u sredini uređivač SQL-a (`textarea`) s gumbima **Run** i **Explain** te odabirom `.sql` datoteke;
ispod su **Results** (svaka naredba kao blok: tablica redaka, „rows affected" ili poruka o grešci uz tekst naredbe)
i **Plan** (ispis plana za Explain). **Ctrl+Enter / Cmd+Enter** pokreće označeni dio ili cijeli uređivač ako ništa nije označeno.

**HTTP sučelje** (za skripte i provjeru; stvarno isprobano na slobodnom portu):

| Zahtjev | Odgovor |
|---|---|
| `GET /` | HTML konzole, status 200 |
| `GET /tables`, `GET /schema?t=<tablica>`, `GET /stats` | JSON |
| `POST /execute` (tijelo = SQL) | JSON s rezultatom svake naredbe |
| `POST /plan` (tijelo = točno jedna naredba) | JSON `{"type":"plan","plan":"..."}` |

`POST` zahtjevi moraju nositi zaglavlje `X-Lusql-Request: 1` (CSRF zaštita), a zaglavlje `Host` smije biti
samo `127.0.0.1` ili `localhost` (zaštita od DNS rebindinga).

```bash
curl -s -o /dev/null -w '%{http_code}\n' http://127.0.0.1:8765/
# 200
curl -s -X POST -H 'X-Lusql-Request: 1' --data 'CREATE TABLE t (id INTEGER); INSERT INTO t VALUES (1); SELECT * FROM t;' http://127.0.0.1:8765/execute
# {"results":[{"sql":"CREATE TABLE t (id INTEGER)",...,"result":{"type":"ok"}},{...,"result":{"type":"affected","count":1}},{...,"result":{"type":"rows","columns":[{"name":"id","type":"INTEGER"}],"rows":[["1"]],"rowCount":1,"truncated":false}}]}
curl -s -X POST --data 'SELECT 1;' http://127.0.0.1:8765/execute
# {"error":{"kind":"request","message":"missing X-Lusql-Request header","pos":null}}
curl -s -X POST -H 'X-Lusql-Request: 1' -H 'Host: evil.com' --data 'SELECT 1;' http://127.0.0.1:8765/execute
# {"error":{"kind":"request","message":"forbidden Host","pos":null}}
```

**Sigurnost:** server sluša samo na `127.0.0.1` (ispisani URL i poruka greške `cannot listen on 127.0.0.1:<port>`),
a zahtjeve s tuđim `Host` zaglavljem odbija. Namijenjen je lokalnoj uporabi; ne izlaži ga na mrežu
(npr. preusmjeravanjem porta), jer nema autentikacije.

## 5. Benchmark

Samo iz Release builda (vidi točku 2):

```bash
./build/release/lusql_bench --rows 1000 --reps 3 --warmup 1
```

Opcije (`--help`): `--rows <n>` (ponovljiva, najmanje 100; zadano 10000 i 100000), `--reps <n>`
(izmjerena ponavljanja po upitu, najmanje 1; zadano 31), `--warmup <n>` (zagrijavanja koja se ne mjere; zadano 5).
Bez opcija mjeri zadane veličine i traje dulje. Stvarni ispis (Release, macOS; brojke ovise o stroju):

```
lusql_bench 0.1.0  build: Release  sanitizers: off  warmup=1 reps=3
load: 1000 rows x2 tables in 1.9 ms, CREATE INDEX x2 in 0.2 ms

rows     query                            rows_out  seq_median_us  idx_median_us   speedup
1000     id = K (HASH)                           1           53.8            2.5     21.5x
1000     age BETWEEN 40 AND 41 (BTREE)          18           64.7            5.9     11.0x
1000     age BETWEEN 0 AND 49 (BTREE)          515           81.8           38.8      2.1x
(min us seq/idx: 1000/id:52.4/2.5 1000/age:64.0/4.2 1000/age:80.0/38.1)
checksum: 4272
```

Isto u Debug buildu na stderr ispisuje upozorenja `warning: not a Release build (NDEBUG off); timings are not representative`
i `warning: built with AddressSanitizer; timings are not representative`, a vrijeme učitavanja je
za red veličine dulje (omjer varira od mjerenja do mjerenja, otprilike 30 do 50 puta) — brojke se ne smiju
uspoređivati ni citirati.

## 6. Rješavanje problema

Izlazni kodovi `lusql`-a (komentar u `src/cli/main.cpp`): **0** = uspjeh (i kad pojedine naredbe skripte
završe greškom), **1** = greška pokretanja (nepostojeća datoteka, otvaranje `--db`), **2** = krivi argumenti (i `--pool`).

| Situacija | Stvarna poruka (stderr) | Izlazni kod |
|---|---|---|
| Port zauzet (`--serve 18765` dok drugi proces sluša) | `error: cannot listen on 127.0.0.1:18765: Address already in use` | 1 |
| `--pool` manji od 8 (`--pool 4 --db <dir>`) | `error: --pool: expected an integer >= 8, got '4'` | 2 |
| `--pool` bez `--db` | `error: --pool requires --db` | 2 |
| Port izvan raspona (`--serve 70000`) | `error: --serve: expected a port 0-65535, got '70000'` | 2 |
| Nepostojeća skripta (`lusql nema.sql`) | `error: cannot open file: nema.sql` | 1 |
| Nepoznata opcija (`--nepoznato`) | `error: unknown option: --nepoznato` | 2 |
| `--serve` uz skriptu (`--serve nema.sql`) | `error: --serve cannot be combined with a script file` | 2 |
| Baza već otvorena u drugom procesu | `error: internal error: storage: database <dir> is locked by another process` | 1 |
| `lusql_bench --rows 50` | `lusql_bench: --rows must be at least 100` | 2 |

Uz greške argumenata ispiše se i `usage`; isti tekst daje `lusql --help` (izlaz 0).
Ako je port 8765 zauzet, pokreni s drugim (`--serve 9000`) ili s `--serve 0`.

## Gdje dalje

- [README.md](README.md) — pregled projekta, značajke, build opcije i primjeri.
- [docs/JEZIK.md](docs/JEZIK.md) — referenca SQL jezika koji lusql podržava.
- [docs/GRAMATIKA.md](docs/GRAMATIKA.md) — formalna gramatika jezika.
- [docs/ARHITEKTURA.md](docs/ARHITEKTURA.md) — pipeline (tokenizer, parser, analyzer, planner, executor) i storage.
- [docs/POKRIVENOST.md](docs/POKRIVENOST.md) — pregled zahtjeva §1–§16 s dokazima u kodu.
