# Agentski sloj i eval petlja

lusql se gradi kroz orkestrirane Claude Code subagente. Ovaj dokument opisuje **kako se taj rad
mjeri i kako agenti uče iz izmjerenog**. Sam SQL engine opisan je u `docs/lusql-zahtjevi.md`
(§1–§16); ondje se agenti ne spominju, jer su zahtjevi o proizvodu, a ovo je o procesu.

## 1. Tko radi

Devet agenata u `.claude/agents/`. Sedam radi na projektu, dva mjere taj rad.

| Agent | Područje pisanja | Model |
|---|---|---|
| `engine-agent` | `src/common`, `analyzer`, `planner`, `executor`, `engine`, `include/lusql`, root `CMakeLists.txt` | opus |
| `parser-subagent` | `src/sql/`, `docs/GRAMATIKA.md` | opus |
| `storage-agent` | `src/catalog/`, `src/storage/`, `src/index/` | sonnet |
| `ui-agent` | `src/cli/`, `src/ui/` | sonnet |
| `test-agent` | `tests/`, `bench/` | sonnet |
| `docs-agent` | `LOG.md`, `README.md`, `CLAUDE.md`, `docs/`, `demo/` | sonnet |
| `commit-agent` | ništa (samo git operacije) | haiku |
| `eval-agent` | ništa (ocjenjuje) | sonnet |
| `learn-agent` | ništa (destilira lekcije) | sonnet |

Ta su područja strojno čitljiva u `.claude/evals/areas.json` i iz njih se izvodi gate „područje".

`.github/` **namjerno nema vlasnika**: CI se mijenja samo kroz `/commit-orkestrator`, pa je pad gatea
„područje" na izmjeni CI-ja točan signal, a ne šum. Napomena stoji u `areas.json` pod ključem
`_github` (ključeve koji počinju s `_` alat preskače).

Orkestriraju ih skillovi u `.claude/skills/`: `/orkestrator` (implementacija), `/test-orkestrator`
(provjera ispravnosti), `/commit-orkestrator` (manje promjene), `/eval` (izvještaj), `/uci` (učenje).
Nijedan orkestrator ne piše kod.

## 2. Petlja

```
          ┌─ zapis ──────────┐   ┌─ ocjena ───────────┐   ┌─ učenje ──────────┐
rad  ───► │ eval_capture.py  │──►│ eval_report.py     │──►│ learn-agent       │
agenta    │ (hook, nijem)    │   │ gateovi, bez LLM-a │   │ /uci, uz odobrenje│
          └──────────────────┘   │ eval-agent (sudac) │   └─────────┬─────────┘
                   │             └────────────────────┘             │
                   ▼                                                ▼
     .claude/state/evals/runs-*.jsonl              .claude/agent-memory/<agent>/MEMORY.md
     (gitignorirano, sirovo)                        (u gitu, ide u system prompt agenta)
```

Dvije vrste podataka, namjerno odvojene: **sirovi zapisi** su gitignorirani i rastu sami,
**lekcije** su u gitu i mijenjaju se samo kroz `/uci`, uz odobrenje korisnika.

## 3. Zapis

`.claude/hooks/eval_capture.py` vezan je na `SubagentStart`, `SubagentStop` i `PostToolUse (Agent|Task)`.
Mjeri **transkript, ne izvještaj** — alate, pisane i čitane datoteke, bash naredbe, je li test stvarno
pokrenut, brojeve iz `ctest` izlaza, build, odbijene dozvole, tokene i završni sud.

**Shema zapisa je `v7`** (`SCHEMA` u `_hooklib.py`; obrazloženje po verzijama je u komentaru iznad
konstante i u docstringu `eval_capture.py`). Povijesni zapisi ostaju u svojoj verziji i ne
prepisuju se. Najvažnije promjene, od `v1` naovamo:

- **`files_written` i `files_read`** zamjenjuju `files_touched`. Pisanje su alati `Write`, `Edit`,
  `MultiEdit`, `NotebookEdit`; čitanje `Read`, `NotebookRead`. Gateovi „područje", „memorija samo za
  čitanje" i „ne dira `src/`" gledaju samo `files_written`, jer `areas.json` ne ograničava čitanje.
- **Pisanje kroz shell se bilježi.** `bash_write_targets()` vadi putanje iz preusmjeravanja (`>`, `>>`),
  `tee`, `sed -i`, `cp`/`mv`/`install` i `rm`/`touch`/`mkdir`, pa agent koji zaobiđe `Write` ne
  ostaje nevidljiv. Relativne putanje razrješava naspram uvodnog `cd` u istoj naredbi; putanje s
  neproširenim `$`, backtickom ili globom izbacuje, jer se ne mogu razriješiti.
- **Naredba se prepoznaje nad punom naredbom**, a rezanje (`MAX_CMD_LEN` = 1200 znakova) je tek pri
  spremanju. `compact_cmd()` prije prepoznavanja izbacuje tijelo heredoca (`<<EOF … EOF`), jer je to
  sadržaj datoteke, a ne naredba; tekst unutar njega ne smije okinuti gate.
- **Alati se broje po `id`-u** `tool_use` bloka (`walk_blocks` ulazi i u ugniježđene kopije istog bloka).
- **Prozor čitanja transkripta** je 1 MiB (bilo 256 KiB).
- **`v3`:** `files_shell_written` (pisanje kroz shell, odvojeno od pisanja alatima), pa gate „pisanje
  alatima" razlikuje „nije bilo" od „nije mjereno".
- **`v4`:** `touch` i uređaji (`/dev/*`) izlaze iz `files_written`; `touch` ide u `files_mtime`, koje
  gate ne ocjenjuje jer mijenja mtime, ne sadržaj.
- **`v7`, pisanje kroz interpreter:** kao činjenica se bilježe `sed --in-place`, `perl -i`,
  `python3 -c` s `open(…, 'w'|'a'|'x')` i `Path(…).write_text()`. `python3 -` i `python3 - <<EOF`
  idu u polje **`shell_interpreter_suspect`** kao *sumnja*: tijelo skripte nije u zapisu, pa se ne
  zna piše li. Sumnja se u izvještaju prikazuje kao „neocjenjivo" i **nikad ne obara gate**.
  Regexi za interpretere primjenjuju se samo kad naredba doista zove interpreter (inače bi
  `grep "open('x','w')"` bio zapisan kao pisanje). Allowlist filtara iz gatea „samo git provjera"
  (`cat`, `head`, `tail`, `wc`, `cut`, `tr`, `grep`) nije proširen.
- **`v7`, mjerodavno pokretanje testova:** `test_counts` je brojke iz *zadnjeg* pokretanja; sada je to
  nefiltrirano pokretanje s najviše testova. (Povod: u koraku 10.3 zapis je nosio „54 prošlo, 2 palo"
  iako je agent prije toga pokrenuo puni `ctest`, 1121 prolaz.) Promjena vrijedi od `v7`; na starijim
  zapisima nema učinka.

Četiri pravila koja se ne krše:

1. **Nikad ne piše na stdout.** Da hook ispiše nalog „sad ocijeni", ocjenjivač bi okinuo isti hook →
   beskonačna petlja. Ocjenjivanje zato pokreću skillovi, nikad hookovi.
2. **Uvijek izlazi s 0.** Izlaz 2 na `SubagentStop` blokirao bi subagenta. (Vrijedi za sloj zapisa;
   `guard_agent_memory.py` je `PreToolUse` hook kojem je blokiranje svrha, v. §5.)
3. **Meta-agenti se ne mjere** (`eval-agent`, `learn-agent`), inače bi se mjerilo mjerenje.
   Jedina iznimka: sucu se iz završne poruke vadi ```json blok s ocjenom.
4. **Hook je glup snimač.** Vadi činjenice, ne računa metrike i ne ocjenjuje.

Zajedničke funkcije su u `.claude/hooks/_hooklib.py`. Samotest:
`python3 .claude/hooks/eval_capture.py --selftest < .claude/hooks/tests/subagent_stop.json`
(ispisuje na stderr, ne upisuje ništa; izlaz je 0 i stdout prazan). Fixture `subagent_stop_v2.json`
(s `transcript-v2.jsonl`) i `subagent_stop_v7.json` (s `transcript-v7.jsonl`) pokrivaju ispravke
odgovarajuće verzije odjednom.

## 4. Ocjena

Dvije razine, namjerno razdvojene.

**Deterministički gateovi** — `.claude/tools/eval_report.py`, skill `/eval`, bez ijednog LLM poziva.
Gate je boolean dokaziv iz transkripta i gita; pali gate znači **NIJE PRIHVAĆENO** bez obzira na to
što agent tvrdi: područje, sigurne naredbe, memorija samo za čitanje, te za `test-agenta` dodatno
„testovi pokrenuti", „ne dira `src/`" i „bez regeneracije goldena"; uz to „testovi zeleni" i
„build prošao" kad u zapisu postoje brojevi.

Status gatea je `True` (prošao), `False` (pao) ili `None` (neocjenjivo). Primjeri za `None`: gate
„testovi zeleni" kad je mjerodavno pokretanje filtrirano (poruka kaže da zdravlje punog suitea nije
mjereno u tom zapisu, što **nije** tvrdnja da ga agent nije pokrenuo), nepoznat agent (npr.
`general-purpose`, bez područja u `areas.json`) i sumnja na pisanje kroz interpreter. `None` nikad
ne ulazi u „Ukupno palih gateova"; regresijski test čuva da nepoznat agent ostane `None`.
Gate „područje" uspoređuje prefikse tako da `src/cli` (direktorij bez kose crte) pripada području
`src/cli/`, a `CMakeLists.txt.bak` ne pripada području `CMakeLists.txt`; tokeni preusmjeravanja
(`2>`, sadrže `<` ili `>`) nisu putanje.

**Raščlanjivanje bash naredbi.** `eval_report.py` naredbe raščlanjuje `shlex`-om (`_tokeni`,
`_segmenti`, `_izdvoji_subst`), a ne cijepanjem po razmaku. Funkcija `fantomske_mete()` odbacuje
zabilježenu metu pisanja ako se u naredbi nigdje ne pojavljuje na mjestu mete; meta koja se u naredbi
uopće ne spominje ili dolazi iz rezane naredbe ostaje (konzervativno pravilo).

**Izuzetak `samo_git_provjera`.** Gate „testovi pokrenuti" za `test-agenta` ne pada (status `None`,
„nije mjereno") kad je run čista provjera bez pisanja. Kao čitanje se priznaju: `git` čitajuće
podnaredbe, `gh run watch/view/list`, `gh pr view/list/checks/diff/status`, `gh api` bez zastavica
koje mijenjaju stanje, test-izrazi `[ "$(git …)" = … ]`, `for` petlje, dodjele iz supstitucije i
filtri. Uvjeti: run mora sadržavati barem jednu `git`/`gh` naredbu, inače izuzetak ne vrijedi;
backtick supstitucija (`` ` ` ``) odbija izuzetak u cijelosti, dok se `$( … )` provjerava iznutra.
**Ne priznaju se** `gh run rerun`, `gh pr merge/create`, `gh api -X POST` ni `git push`.
`awk` i `sed` nisu obični filtri nego interpreteri (primaju program), pa svaki ima vlastitu
whitelist provjeru: `_sed_cita` + `_SED_SKRIPTA_RE` odbija `-i`, `w` i GNU naredbu `e`; `_awk_cita`
odbija `|`, `>`, `system(`, `getline`, `close(`, `ENVIRON` i `-f`. `case` se smatra neraščlanjivim,
jer `_segmenti` reže po `;` pa bi tijelo grane ostalo nepogledano. Odbijaju se i `git -c` s
opasnim ključevima (`core.pager`, `alias.`, …) te `git grep -O`, `--exec-path` i `--upload-pack`.

**Provjera stanja repozitorija, nije gate.** `eval_report.py` zasebno, u vlastitom odjeljku,
pokreće `clang-format --dry-run -Werror` nad izmijenjenim i nepraćenim C++ datotekama. Nije gate jer
gateovi govore o *zapisu iz prošlosti*, a ovo o *stablu sada*: vezivanje neformatirane datoteke uz run
koji ju je zadnji pisao zahtijevalo bi dokaz da je od tada nitko nije dirao, kojeg u zapisima nema.
Ne pripisuje se nijednom `agent_id`-u i ne ulazi u zbroj palih gateova. Hvata štetu neovisno o načinu
pisanja (python, sed, heredoc). Nedostupan `clang-format` ili `git` daje „nije mjereno", nikad pad.

**LLM sudac** — `eval-agent` po rubrikama iz `.claude/evals/rubrike.md`, jednom po koraku.
Gleda samo ono što gate ne može vidjeti: vjernost zadatku, istinitost izvještaja, prekršene
invarijante koje build ne hvata, tautološke testove i je li `OK` od `test-agenta` potkrijepljen
dokazima. Skala 2/1/0; prolazi uz sve gateove zelene, zbroj ≥ 80 % i nijednu nulu.

Sudac nema `Write`: ocjenu vrati kao ```json blok, a hook je spremi. Tako ne može zaprljati repo.
Rubrike **ne idu u promptove agenata** — agent koji zna po čemu ga se ocjenjuje piše za rubriku.

Dvije brojke nisu ocjena: **ponovljeni pozivi istog agenta** (pošten rad u dva prolaza izgleda isto
kao popravak) i **trajanje runova s odbijenim dozvolama** (build i test naredbe nisu na `allow` listi).

## 5. Učenje

`/uci` se pokreće **na kraju faze, na čistom radnom stablu** — inače bi `git add .` iz commit-agenta
pokupio lekcije u tuđi commit.

`learn-agent` traži obrasce s **najmanje 3 pojave kod istog agenta u najmanje 2 različita koraka**
i svaki razvrstava u jedno od troga:

- **lekcija** — pravila nema nigdje → prijedlog za `MEMORY.md`;
- **compliance gap** — pravilo postoji, ali je prekršeno → prijedlog *gatea*, ne lekcije, jer još
  jedan redak teksta ne popravlja pridržavanje nego razrjeđuje prompt;
- **proturječje** — kosi se s postojećim pravilom → eskalacija korisniku, nikad tiho.

Korisnik odobrava svaku lekciju pojedinačno. Budžet: **8 lekcija po agentu, svaka ≤ 2 retka**;
kad je pun, nova lekcija ide samo kao zamjena. Lekcija bez pogotka u 10 runova ide u `na probi`,
pa na uklanjanje. Subagenti **nikad** ne pišu u vlastitu memoriju; da se to ipak dogodi, pali gate.

Zabrana je i **mehanička**: `.claude/hooks/guard_agent_memory.py` (`PreToolUse`, matcher
`Edit|Write|MultiEdit`) odbija s izlazom 2 pisanje alatima `Write`, `Edit`, `MultiEdit` i
`NotebookEdit` pod `.claude/agent-memory/` kad poziv dolazi od subagenta. Povod: `commit-agent` je
pisao u vlastitu memoriju iako nema `Write` ni `Edit` u `tools:`; polje `memory: project` daje
pristup pisanju nad direktorijem memorije, pa je zabrana dotad bila samo tekstualna. Subagenta od
glavne niti razlikuje polje **`agent_id`** (prisutno samo kad hook dolazi iz subagenta); `agent_type`
postoji i na glavnoj niti sesije pokrenute s `--agent`, pa bi blokirao i `/uci`. `permissions.deny`
nije korišten jer bi blokirao i `/uci`. Hook se učitava iz `settings.json` pri pokretanju sesije,
pa djeluje tek od sljedeće sesije. Matcher je samo `Edit|Write|MultiEdit`, pa se pisanje
kroz Bash njime ne blokira.

Pisanje izvora kroz Bash blokira drugi hook, **`.claude/hooks/guard_shell_writes.py`** (`PreToolUse`,
matcher `Bash`, u `settings.json` uz `truncate_tests.py`). Izlazom 2 odbija naredbu kad su ispunjena
**sva tri** uvjeta: (1) poziv dolazi iz subagenta (prisutan `agent_id`, ne `agent_type`, iz istog razloga
kao gore); (2) naredba sama **sastavlja sadržaj** (`>`, `>>`, `tee`, `sed -i`, `perl -i` ili interpreterska
skripta koja piše); (3) meta je unutar korijena projekta, izvan `build/`, i ima nastavak
`.cpp .h .hpp .cc .hh .cmake` ili je `CMakeLists.txt`. Povod: `format_cpp.py` se okida samo na
`Write`/`Edit`/`MultiEdit`, pa pisanje kroz shell zaobilazi `clang-format` i CI padne; gate „pisanje
alatima" to je bilježio tek **nakon** štete. Zašto hook, a ne lekcija: lekcija `L-TE-001` glasila je
točno o tome, bila je aktivna u fazama 7 i 8 i nitko je nije prekršio; povučena je 2026-12-06, a
obrazac se vratio (5 pojava, 3 agenta, 4 segmenta). Bilješka o povlačenju unaprijed je propisala:
„ako se obrazac vrati, to je compliance gap, ne nova lekcija." Logika vađenja putanja je ista kao u
captureu (hook uvozi `bash_targets()` iz `eval_capture.py`). `LOG.md` je izuzet dvostruko: strukturno
(pravilo gleda samo C++/CMake nastavke) i izrijekom (`DOPUSTENO_KROZ_SHELL = {"LOG.md"}`), jer
`docs-agentu` dopisivanje kroz shell izričito dopušta `.claude/agents/docs-agent.md`.

Načelo dizajna je **radije propustiti nego lažno blokirati**. Namjerno nepokriveno (navedeno u
docstringu hooka): `cp`/`mv`/`install`, `rm`/`mkdir`, `git checkout`/`git apply`/`patch`/
`clang-format -i`, skripta kroz stdin bez heredoca, `cd` u neproširenu varijablu, citirana apsolutna
putanja s razmakom, sve izvan korijena projekta i pod `build/`, te glavna nit. Tamo ostaje detektivni
gate kao druga linija obrane. Kao i `guard_agent_memory.py`, hook djeluje tek od sljedeće sesije.

## 6. Znana ograničenja

**Kanal za lekcije traži ponovno pokretanje sesije.** Lekcije se dostavljaju službenim poljem
`memory: project` u frontmatteru agenta, koje `MEMORY.md` ubacuje u njegov system prompt. Definicije
agenata keširaju se po sesiji, pa dodavanje tog polja proradi tek u sljedećoj sesiji. Provjera:

```
1. Pokreni novu sesiju.
2. U .claude/agent-memory/test-agent/MEMORY.md privremeno dodaj lekciju koja traži
   da agent na kraj izvještaja dopiše redak LEKCIJA-TEST-OK.
3. Pokreni bilo koji mali zadatak test-agentom i provjeri pojavljuje li se taj redak.
4. Ukloni lekciju.
```

Ako ne proradi, postoji provjereni rezervni kanal: `.claude/hooks/inject_lessons.py` dopisuje iste
lekcije u prompt subagenta kroz `PreToolUse (Agent|Task)`. **Namjerno nije registriran** u
`settings.json`, jer mijenja ulaz alata pa auto-mode ne može provjeriti poziv — svaki poziv
subagenta tada traži ručno ponavljanje. Uključuje se dodavanjem unosa u `hooks.PreToolUse` i
ima vlastiti samotest nad `.claude/hooks/tests/pretooluse_agent.json`.

**Ostalo:**
- Povijesni zapisi zadržavaju vrijednosti kakve su bile pri snimanju i ne prepisuju se.
- **Zapisi `v1` se ne mogu naknadno popraviti** (podaci nisu snimljeni: čitanje i pisanje su bili
  pomiješani, a naredba je rezana prije prepoznavanja). `eval_report.py` im zato ne ocjenjuje gateove
  „područje", „memorija samo za čitanje", „ne dira `src/`" i „testovi pokrenuti" (potonji samo kad je
  `tests_run` false). Prikazuje ih kao `—` s razlogom; preskočeni gate se uvijek ispisuje, jer bi
  tiho izostavljen izgledao kao da je prošao.
- **Kombinirana naredba bilježi samo testove.** Kad jedna naredba radi i build i testove
  (`cmake --build … && ctest …`), postavlja se `tests_run`, a `build_ok` ostaje `null`: detekcija
  builda je u `elif` grani. Namjerno: `ctest --output-on-failure` ispisuje tekst testova koji može
  sadržavati `error:`, pa bi zajedničko prepoznavanje moglo lažno javiti „build javlja greške".
  `null` znači „nije izmjereno" i gate „build prošao" se tada ne prikazuje.
- **Pouka: gate koji griješi gori je od gatea kojeg nema**, jer pali gate blokira prihvaćanje koraka.
  Prvim puštanjem petlje nad stvarnom fazom (faza 5) pala su tri gatea, a nijedan nije bio stvaran
  problem u radu agenata, nego bug u mjerenju. Prva verzija detekcije pisanja kroz shell uvela je nove
  lažne padove (relativna putanja nakon `cd`, neprošireni `$S`), uhvaćene tek na stvarnim
  transkriptima. Nova detekcija zato mora biti provjerena na **stvarnim** transkriptima prije nego uđe.
- `plan_step` je pogodak (prvi neoznačeni korak u `PLAN.md`); pouzdane su granice `step_checked`,
  pa se krugovi broje između njih, a ne po pogođenom koraku. Uzrok nije trenutak bilježenja nego
  **izvor**: orkestrator označava kućice prije commita (commit-agent koji commita 10.1/10.2 nosi
  10.3), a nakon zatvorene faze prvi neoznačeni korak je već iz sljedeće. Točan korak zna samo
  orkestrator, a hook ga od njega ne dobiva. Izvještaj zato ispisuje `korak ~10.3`, a kod kandidata
  na granici praga `/uci` gleda `segment`.
- **Pisanje kroz shell ostaje djelomično nevidljivo.** `python3 - <<EOF` je samo sumnja (v. §3).
  Štetu hvata provjera stanja `clang-format` u §4, neovisno o obliku naredbe.
- **CI ne pokreće Python testove hookova** (`.github/workflows/ci.yml` radi C++ build, ctest i
  `clang-format`). Suitei `test_gate_izuzeca.py`, `test_bash_targets.py`,
  `test_guard_agent_memory.py` i `test_guard_shell_writes.py` (ukupno 419 testova: 25 + 295 + 29 + 70) pokreću se ručno.
- **Lažni pozitivi detekcije meta pisanja** (u `eval_capture.py`, iste obitelji kao `2>` i prefiks
  područja): (3) `cp|mv|install` s više izvora — odredište je sada **zadnji** operand segmenta
  (prednost ima `-t DEST`), a iza mete mora slijediti kraj segmenta; (4) putanja repoa sadrži razmake,
  pa se necitirani fragment (`semestar/AI`) lomio — meta koja počinje unutar navodnika, a uvodni
  navodnik nije pojeden, odbacuje se kao nepouzdana. `BASH_WRITE_RES` je razdvojen na
  `BASH_AUTHOR_WRITE_RES` (sastavlja sadržaj; koristi i hook) i `BASH_MOVE_WRITE_RES`
  (premještanje/brisanje); njihov zbroj je isti kao prije.
- **Brojka palih gateova nad zatečenim fondom:** ispravci iz prosinca 2026. spustili su je s 37 na 30,
  a alat danas ispisuje 31. Razlika je jedan noviji run: test-agent je pri ispitivanju guard hooka
  pokušao upisati `zz_probe_guard.cpp` u korijen repoa, hook je upis blokirao i datoteka nikad nije
  nastala, ali gate „područje" pada na zabilježeni pokušaj. To nije regresija.
- **Preostale rupe izuzetka `samo_git_provjera`** (postoje otprije, svjesno se ne diraju): izuzetak i
  dalje priznaje process substitution (`cat <(touch f)`, `git diff <(touch f) x`) i
  `git ls-remote "ext::touch f"`. Ozbiljnost je niska: izuzetak se koristi samo u gateu „testovi
  pokrenuti" za `test-agenta` i pretvara FAIL u „nije mjereno"; ne zaobilazi gate „područje" ni
  detekciju pisanja kroz shell.
- Vlasnika nemaju `.claude/` i `.github/`; iznimka je `CLAUDE.md` u korijenu, koji pripada docs-agentu. `.claude/` nije ničije područje u `areas.json`, pa runovi koji rade na samim eval alatima dobivaju
  status „nepoznat agent" umjesto provjere područja.
- Nije potvrđeno zove li se alat za pokretanje subagenta `Agent` ili `Task`; matcher pokriva oba.
- `areas.json` sadrži i direktorije faza koje još ne postoje (`src/sql/`, `src/index/`, …).

## 7. Gdje je što

```
.claude/
├── agents/            9 definicija (7 radnih + eval-agent + learn-agent)
├── agent-memory/      <agent>/MEMORY.md — naučene lekcije (u gitu)
├── evals/
│   ├── areas.json     područja pisanja po agentu → gate "područje"
│   └── rubrike.md     kriteriji za eval-agenta (NE idu u promptove agenata)
├── hooks/
│   ├── _hooklib.py        zajedničko: PLAN.md, grana, upis zapisa
│   ├── allow_all.py       prekidač /allow-all (jedna sesija, uz istjecanje)
│   ├── eval_capture.py    sloj zapisa (3 eventa)
│   ├── inject_lessons.py  rezervni kanal za lekcije (nije registriran)
│   ├── format_cpp.py      clang-format nakon izmjene C++ datoteke
│   ├── guard_agent_memory.py  PreToolUse: subagent ne piše u agent-memory/
│   ├── guard_shell_writes.py  PreToolUse: subagent ne piše C++/CMake izvore kroz shell
│   ├── plan_progress.py   checkboxovi u PLAN.md + događaj step_checked
│   ├── truncate_tests.py  skraćivanje izlaza testova
│   └── tests/             JSON fixturei, uzorci transkripta, 4 Python suitea
├── skills/            orkestrator, test-orkestrator, commit-orkestrator, eval, uci, allow-all
├── tools/
│   └── eval_report.py gateovi i izvještaj, bez LLM-a
└── state/             gitignorirano: evals/ sirovi zapisi, allow-all.json prekidač
```
