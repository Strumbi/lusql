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
| `docs-agent` | `LOG.md`, `README.md`, `docs/`, `demo/` | sonnet |
| `commit-agent` | ništa (samo git operacije) | haiku |
| `eval-agent` | ništa (ocjenjuje) | sonnet |
| `learn-agent` | ništa (destilira lekcije) | sonnet |

Ta su područja strojno čitljiva u `.claude/evals/areas.json` i iz njih se izvodi gate „područje".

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

**Shema zapisa je `v2`** (`SCHEMA` u `_hooklib.py`). Što se promijenilo naspram `v1`:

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

Četiri pravila koja se ne krše:

1. **Nikad ne piše na stdout.** Da hook ispiše nalog „sad ocijeni", ocjenjivač bi okinuo isti hook →
   beskonačna petlja. Ocjenjivanje zato pokreću skillovi, nikad hookovi.
2. **Uvijek izlazi s 0.** Izlaz 2 na `SubagentStop` blokirao bi subagenta.
3. **Meta-agenti se ne mjere** (`eval-agent`, `learn-agent`), inače bi se mjerilo mjerenje.
   Jedina iznimka: sucu se iz završne poruke vadi ```json blok s ocjenom.
4. **Hook je glup snimač.** Vadi činjenice, ne računa metrike i ne ocjenjuje.

Zajedničke funkcije su u `.claude/hooks/_hooklib.py`. Samotest:
`python3 .claude/hooks/eval_capture.py --selftest < .claude/hooks/tests/subagent_stop.json`
(ispisuje na stderr, ne upisuje ništa). Fixtura ima deset. Nova fixtura `subagent_stop_v2.json`
(s `transcript-v2.jsonl`) pokriva sve gore navedene ispravke odjednom.

## 4. Ocjena

Dvije razine, namjerno razdvojene.

**Deterministički gateovi** — `.claude/tools/eval_report.py`, skill `/eval`, bez ijednog LLM poziva.
Gate je boolean dokaziv iz transkripta i gita; pali gate znači **NIJE PRIHVAĆENO** bez obzira na to
što agent tvrdi: područje, sigurne naredbe, memorija samo za čitanje, te za `test-agenta` dodatno
„testovi pokrenuti", „ne dira `src/`" i „bez regeneracije goldena"; uz to „testovi zeleni" i
„build prošao" kad u zapisu postoje brojevi.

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
  pa se krugovi broje između njih, a ne po pogođenom koraku.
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
│   ├── plan_progress.py   checkboxovi u PLAN.md + događaj step_checked
│   ├── truncate_tests.py  skraćivanje izlaza testova
│   └── tests/             20 fixtura + 3 uzorka transkripta
├── skills/            orkestrator, test-orkestrator, commit-orkestrator, eval, uci, allow-all
├── tools/
│   └── eval_report.py gateovi i izvještaj, bez LLM-a
└── state/             gitignorirano: evals/ sirovi zapisi, allow-all.json prekidač
```
