# lusql — SQL engine u C++20

Relacijski SQL engine napisan **od nule u C++20** bez vanjskih biblioteka (osim GoogleTest za testove). Cilj: demonstrirati načela moderne baze podataka — kontrolu memorije, trajne pohrane, indeksa i optimizacije upita — kroz koherentnu, testiranu implementaciju.

**Status:** Faza 1 — postavljanje projekta (CMake, GoogleTest, dokumentacija). Funkcionalnost se razvija po fazama (vidi `PLAN.md`).

---

## Preduvjeti

- **CMake** ≥ 3.20
- **Kompajler** s C++20 podrškom: Apple Clang, GCC 10+ ili Clang 10+
- **Neobavezno:** `clang-format` (automatski format nakon izmjena, ako je instaliran)

## Build i testovi

Osnovni build (Debug s Address/Undefined sanitizerima):
```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Pokretanje CLI-ja:
```bash
./build/lusql
```

Release build (bez sanitizera, optimizacije):
```bash
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
./build/release/lusql
```

**Opcije CMakea:**
- `-DLUSQL_SANITIZE=OFF` — isključi Address/Undefined sanitizere (zadano ON u Debug)
- `-DLUSQL_BUILD_TESTS=OFF` — preskoči testove (zadano ON)

**CI:** GitHub Actions (`.github/workflows/ci.yml`) na svaki PR i push na `main` gradi i testira projekt na Linuxu (GCC, Clang) i macOS-u, u Debugu (ASan/UBSan) i Releaseu, te provjerava formatiranje clang-formatom. Lokalna provjera formata, ista kao u `format` jobu (CI koristi clang-format 23.1.5):
```bash
git ls-files -z -- 'src/*.cpp' 'src/*.h' 'include/*.cpp' 'include/*.h' \
  'tests/*.cpp' 'tests/*.h' 'bench/*.cpp' 'bench/*.h' \
  | xargs -0 clang-format --dry-run --Werror
```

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
│   ├── JEZIK.md             # Obrazloženje izbora C++20
│   ├── GRAMATIKA.md         # SQL gramatika (predložak; popunjava se u fazama 6–7)
│   └── ARHITEKTURA.md       # (planirano)
├── include/lusql/
│   └── version.h            # Javni API — verzija (vidi PLAN.md, odjeljak 0)
├── src/
│   ├── common/              # Zasad samo version.cpp; temeljni tipovi dolaze u fazi 2
│   ├── catalog/             # Planirano, faza 3
│   ├── storage/             # Planirano, faza 4–11
│   ├── index/               # Planirano, faza 5
│   ├── sql/                 # Planirano, faza 6–7
│   ├── analyzer/            # Planirano, faza 8
│   ├── planner/             # Planirano, faza 9
│   ├── executor/            # Planirano, faza 9
│   ├── engine/              # Planirano, faza 10
│   ├── cli/                 # main.cpp ispisuje verziju; REPL planiran faza 10
│   └── ui/                  # Planirano, faza 12
├── tests/
│   ├── CMakeLists.txt       # GoogleTest konfiguracija
│   ├── unit/                # smoke_test.cpp (verzija); ostali testovi po fazama
│   ├── golden/              # runner `run_golden.sh` postoji; golden testovi dolaze u fazi 10
│   └── persistence/         # Planirano, faza 11
├── bench/
│   └── bench_main.cpp       # Placeholder; benchmark indeksa planiran faza 13
└── demo/
    └── demo.sql             # Planirano, faza 13
```
---

## Radni tok

Projekt koristi orkestrator i subagente:

- **Orkestrator** (`/orkestrator`) — koordinira faze, poziva subagente, prati progres kroz `PLAN.md` checkboxe
- **Subagenti** (`.claude/agents/`) — točno 7:
  - `parser-subagent` — tokenizer, parser, AST (faza 6–7)
  - `engine-agent` — temeljni tipovi, analyzer, planner, executor, Engine (faza 2, 8–10)
  - `storage-agent` — catalog, storage, indeksi, trajna pohrana (faza 3–5, 11)
  - `test-agent` — testovi i provjera ispravnosti
  - `ui-agent` — REPL, script mode, web UI (faza 10, 12)
  - `docs-agent` — dokumentacija (LOG, README, GRAMATIKA, JEZIK, ARHITEKTURA)
  - `commit-agent` — grane, commitovi; na kraju faze push (uz odobrenje), PR, merge i usklađivanje maina

Skillovi (`.claude/skills/`): `/orkestrator` (implementacija faza i koraka), `/test-orkestrator` (provjera ispravnosti).

Grane:
- `main` — stabilan kod
- `faza-1-postavljanje`, `faza-2-tipovi`, itd. — radne grane po fazi
- Hook `.claude/hooks/plan_progress.py` — kad orkestrator označi korak u `PLAN.md`, hook notificira commit-agenta; kad je faza kompletna, javlja orkestratoru da napravi završnu provjeru i pita korisnika za push. Hook sam ništa ne commita ni ne pusha.

Kraj faze:
1. Orkestrator pokrene završnu provjeru i **pita korisnika** za dopuštenje.
2. Tek na "da" commit-agent radi `git push -u origin <grana>` (korisnik odobrava i u dijalogu) i otvara PR prema `main`.
3. Test-agent provjerava PR. Ako je u redu, commit-agent ga mergea (merge commit), lokalno se prebacuje na `main`, radi `git pull` i briše staru granu (`git branch -d`).
4. Push je dopušten samo za granu faze. Push na `main`, `--force` i brisanje grane na remoteu zabranjeni su u postavkama.

---

## SQL funkcionalnost (planirana)

Detaljan popis podržanog SQL-a u `docs/lusql-zahtjevi.md` (§1–§4).

**Kratko:**
- **DDL:** `CREATE TABLE`, `DROP TABLE`, `ALTER TABLE ADD COLUMN`, `CREATE INDEX` (HASH, BTREE)
- **DML:** `INSERT` (jedan ili više redaka), `UPDATE`, `DELETE`
- **SELECT:**
  - Jednostavna: `SELECT * / [stupci] FROM tablica WHERE [uvjet]`
  - JOIN: `INNER JOIN` s uvjetima jednakosti (3+ tablice)
  - Operatori: `=`, `<>`, `<`, `<=`, `>`, `>=`, `AND`, `OR`, `IS NULL`, `IS NOT NULL`, `BETWEEN`
- **Indeksi:** IndexScan ako je dostupan, inače SeqScan + Filter
- **Trajnost (planirana, faza 11):** PersistentStorage — trajna pohrana na disku s buffer poolom i rollback journalom

Što **nije** podržano (planirano za odbacivanje s greškom):
- Subupiti, `GROUP BY`, agregatne funkcije, `HAVING`, `ORDER BY`, `LIMIT`, `DISTINCT`
- Outer join-ovi, `UNION`, transakcije, view-ovi, aritmetika u izrazima, `PRIMARY KEY`, `UNIQUE`, `FOREIGN KEY`

---

## Razvoj i testiranje

Svaka faza završava kad svi testovi te faze prolaze:

```bash
ctest --test-dir build --output-on-failure
```

Detaljan plan: `PLAN.md` (odjeljak "Faza 1–13").

Dnevnik: `LOG.md` — sve odluke i testovi po koraku.

---

## Licenca

Licenca još nije odabrana.
