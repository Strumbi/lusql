# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**lusql** je SQL engine napisan od nule u C++20 (projekt kolegija). Dokumentacija i komunikacija su na hrvatskom.
Izvori istine: `docs/lusql-zahtjevi.md` (zahtjevi, §1–§16), `PLAN.md` (faze, koraci i tehničke odluke u odjeljku 0)
i `LOG.md` (donesene odluke po koraku). Prije rada na koraku pročitaj njegov odjeljak u PLAN.md i relevantne §.

## Naredbe

```bash
cmake -S . -B build                    # Debug + ASan/UBSan (zadano)
cmake --build build
ctest --test-dir build --output-on-failure
ctest --test-dir build -R <regex>      # jedan test (imena su Suite.Test, npr. Smoke.VersionMatchesProject)
./build/tests/lusql_tests --gtest_filter='Suite.*'
cmake --build build --target golden          # golden testovi (ctest ih također pokreće kao test "golden")
cmake --build build --target golden-update   # regenerira tests/golden/*.out — samo namjerno, pa pregledaj diff
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release   # ostali build direktoriji idu pod build/ (gitignore)
```

Opcije: `LUSQL_SANITIZE` (zadano ON samo u Debugu; vrijednost ostaje u CMake cacheu, pa za drugi build type koristi novi
build direktorij) i `LUSQL_BUILD_TESTS` (zadano ON).

## Build pravila

- Nema globalnih flagova. Svaki naš cilj linka `lusql::warnings` (PRIVATE) koji donosi `-Wall -Wextra -Wpedantic -Werror`.
  Sanitizere nosi `lusql::sanitizers`, PUBLIC na `lusql_core`. Ne koristi `add_compile_options` ni `CMAKE_CXX_FLAGS`.
- `lusql_core` (statička biblioteka) mora ostati **bez vanjskih ovisnosti** (§1). GoogleTest postoji samo u `tests/CMakeLists.txt`.
- Izvori se ne skupljaju globom. Novi `.cpp` dodaj u popis `lusql_core` u root `CMakeLists.txt`, a novi test u popis
  `lusql_tests` u `tests/CMakeLists.txt`.
- `include/lusql/` je javni API (PUBLIC), a `src/` interni headeri (`#include "common/..."`). Testovi imaju `src/` u include pathu.
- Golden test: `tests/golden/<ime>.sql` se izvrši kao `lusql <ime>.sql` iz tog direktorija, a stdout+stderr se uspoređuje s `<ime>.out`.
  Izlaz mora biti deterministički.

## Arhitektura (ciljno stanje — gradi se po fazama, vidi PLAN.md)

Pipeline je jednosmjeran: **Tokenizer → Parser (AST) → Analyzer/Binder → Planner → Executor**. Ovisi o `Catalog`
(sheme i definicije indeksa, bez podataka) i o apstraktnom `StorageEngine` (`InMemoryStorage`, kasnije `PersistentStorage`),
a nikad obrnuto. Jedina ulazna točka je `Engine::execute(sql)`; REPL, script mode, testovi i web UI ne sadrže logiku enginea.

Invarijante koje se lako prekrše:
- Sve usporedbe vrijednosti idu kroz **jednu** funkciju `compare()`, koja vraća TRUE/FALSE/UNKNOWN (trostruka logika).
  `NULL = NULL` je UNKNOWN. `WHERE` i `JOIN ON` propuštaju samo TRUE. Nema implicitne konverzije string ↔ broj.
- Parser provjerava samo sintaksu. Imena, tipove i dvosmislene stupce provjerava analyzer, i to **prije** nego executor dotakne ijedan red.
  Analyzer imena pretvara u pozicije, a executor radi po pozicijama.
- Executor je Volcano (`open/next/close`). Operatori moraju biti ponovno otvorivi, jer nested-loop iznova skenira desnu stranu.
- DML je validate-then-apply: prvo se prikupe svi parovi (RID, novi red), tek onda se primijene. Neuspjela naredba mijenja nula redaka.
- RID je stabilan. Brisanje postavlja tombstone, a retci se nikad ne pomiču. Red kraći od sheme (nakon `ADD COLUMN`) daje NULL.
- Storage je jedino mjesto koje mijenja retke i ažurira **sve** indekse tablice. NULL se ne upisuje u indeks.
  Upit preko indeksa i preko punog scana mora vratiti iste retke.
- Trajnost (faza 11): commit točka je kraj naredbe (rollback journal → flush → `fsync` → brisanje journala). Catalog se mijenja
  atomarno (`tmp` → `fsync` → `rename`). Indeksi se ne spremaju, nego se grade pri pokretanju. Trajnost ne smije ovisiti o destruktorima.

## Radni tok (obavezno)

- Implementacija se radi preko `/orkestrator <faza|N.M|sljedeći>`, a provjera preko `/test-orkestrator`. Manje promjene izvan
  koraka plana (konfiguracija, ispravci dokumenata) idu preko `/commit-orkestrator <opis>`: grana `chore/<opis>`, provjera, commit,
  a uz pitanje korisnika i PR i merge. Orkestrator ne piše kod;
  posao delegira subagentima iz `.claude/agents/`, koji imaju podijeljena područja datoteka (vidi njihove opise). Nakon svakog
  subagenta test-agent provjerava rezultat.
- Svaka faza ima svoju granu `faza-<N>-<opis>` (manje promjene: `chore/<opis>`). Korak u PLAN.md (`- [ ]` → `- [x]`) označava samo orkestrator, i to tek kad su testovi zeleni.
  Hook `.claude/hooks/plan_progress.py` tada traži commit (commit-agent, poruku odobrava korisnik). Kad je faza kompletna,
  orkestrator pita korisnika za push, a zatim slijede PR, merge, `git switch main`, `git pull` i `git branch -d`.
- **Jedan Edit u `PLAN.md` = jedna kućica = jedan commit.** Orkestrator nikad ne označava više koraka odjednom, čak ni kad su
  implementirani zajedno kao jedan komad posla. Podjela rada među agentima i granularnost commita su dvije različite stvari:
  implementacija smije pokriti više koraka, ali se onda označava i commita korak po korak. Inače `git bisect` i revert jednog
  koraka prestaju biti mogući. Pravilo vrijedi bez iznimke. (Uvedeno nakon faze 10, gdje je 8 koraka završilo u 2 commita.)
- Commit poruke su Conventional Commits na hrvatskom (`feat(parser): …`) i završavaju doslovnim retkom
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Stageaj s `git add . ':!.DS_Store'`, jer je `.DS_Store` praćen od
  initial commita.
- Push na `main`, `--force` i brisanje remote grane zabranjeni su u `.claude/settings.json`.
- **Merge konflikt u `LOG.md` razrješava `docs-agent`**, kojem to područje pripada; `commit-agent` samo
  dovrši merge commit. Pravilo „commit-agent ne mijenja datoteke" nema izuzetaka.
- Mehaničke ctestove ovisnosti (`*_deps`, `*_deps_selftest`) i njihove fixture pod `tests/fixtures/deps/` uvijek
  postavlja **test-agent**, nikad implementacijski agent — `tests/` je njegovo područje i nalog drukčije obara gate `područje`.
- Git hook `.githooks/commit-msg` odbija poruku bez doslovnog `Co-Authored-By` retka. Aktivira se
  jednom po klonu: `git config core.hooksPath .githooks`.
- Hookovi: nakon Edit/Write `.cpp` ili `.h` datoteke automatski se pokreće `clang-format -i` (stil je u `.clang-format`).
  Testne naredbe (`ctest`, `lusql_tests`, golden) automatski se prosljeđuju kroz `| tail -n 100`. Za više detalja suzi test s `-R` ili `--gtest_filter`.
- `/allow-all` privremeno isključuje pitanja za dopuštenje (`Edit`, `Write`, obične bash naredbe), za **jednu sesiju** i uz
  istjecanje. Blok `permissions` se ne mijenja; prekidač je datoteka `.claude/state/allow-all.json`, a `/allow-all off` vraća
  staro stanje. Push na `main`, `--force`, brisanje remote grane, `reset --hard`, `branch -D` i `rm -rf ~` **uvijek** pitaju.
- Nove odluke upisuju se u `LOG.md` (docs-agent). U dokumentaciju ne upisuj ništa što nije provjerljivo u kodu ili u PLAN.md.

## Eval petlja

Rad subagenata se mjeri. `.claude/hooks/eval_capture.py` je na `SubagentStart`, `SubagentStop` i
`PostToolUse (Agent|Task)` i dopisuje po jedan JSON redak u `.claude/state/evals/runs-YYYY-MM.jsonl`
(gitignorirano — eval zapisi nikad ne ulaze u commit). Bilježi što je agent *stvarno* radio
(alati, **napisane** i pročitane datoteke odvojeno, je li test pokrenut, brojevi iz `ctest`), a ne
što tvrdi u izvještaju. Gateovi gledaju samo pisanje — čitanje nije ograničeno.

Analiza je odvojena od zapisa: `.claude/tools/eval_report.py` (skill `/eval`) spaja zapise po
`agent_id` i primjenjuje **determinističke gateove** — izlazak iz područja definiranih u
`.claude/evals/areas.json`, destruktivne git naredbe, **pisanje izvora i build datoteka kroz shell**
umjesto alatima `Write`/`Edit` (tada se `format_cpp.py` ne pokrene i CI `clang-format` padne),
`test-agent` koji nije pokrenuo testove,
pali testovi. Bez ijednog LLM poziva. Pali gate znači NIJE PRIHVAĆENO bez obzira na agentov izvještaj.

Pravila koja se ne krše:
- Sloj zapisa je nijem: nikad ne piše na stdout i nikad ne vraća `additionalContext`. Time je petlja
  hook → agent → hook nemoguća. **Ocjenjivanje pokreću skillovi, nikad hookovi.**
- Hook uvijek izlazi s 0. Izlaz 2 na `SubagentStop` blokirao bi subagenta.
- Meta-agenti (`eval-agent`, `learn-agent`) se ne mjere.
- Hook je glup snimač: vadi činjenice, ne računa metrike i ne ocjenjuje.
- Zajedničke funkcije hookova su u `.claude/hooks/_hooklib.py`.

Ocjenu kvalitete (samo ono što gate ne vidi) radi `eval-agent` po rubrikama iz `.claude/evals/rubrike.md`,
jednom po koraku. Rubrike **ne idu u promptove agenata**. Lekcije iz ponovljenih propusta destilira
`learn-agent` kroz skill `/uci`, na kraju faze i na čistom stablu; korisnik odobrava svaku lekciju,
a upisuju se u `.claude/agent-memory/<agent>/MEMORY.md` (polje `memory: project`, aktivira se tek u
sljedećoj sesiji). **Subagenti nikad ne pišu u vlastitu memoriju.**

Cjelovit opis sustava i njegovih ograničenja je u `docs/AGENTI.md`.

Samotest (ispisuje izračunati zapis na stderr, ne upisuje ništa; pokreće se iz korijena repoa):

```bash
python3 .claude/hooks/eval_capture.py --selftest < .claude/hooks/tests/subagent_stop.json
```
