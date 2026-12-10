#!/usr/bin/env python3
"""PreToolUse (Bash): subagent ne smije izvorne i CMake datoteke pisati kroz shell.

Povod (izmjereno, nije pretpostavka): agenti povremeno sastavljaju sadržaj datoteke
bashom — `sed -i`, `cat > x.cpp <<EOF`, `>>`, `tee`. Takav upis zaobiđe PostToolUse hook
`format_cpp.py`, koji se okida samo na alatima `Write`, `Edit` i `MultiEdit`, pa datoteka
ostane neformatirana i CI padne na `clang-format`. Gate „pisanje alatima" u
`eval_report.py` to već hvata, ali TEK NAKON ŠTETE: run je gotov, grana je prljava, a
popravak traži novi krug. Ovaj hook je preventivna strana istog pravila.

Logika vađenja putanja je NAMJERNO ista kao u sloju zapisa: uvozi se `bash_targets()` iz
`eval_capture.py`, zajedno s njegovim razrješavanjem `cd`-ova, navodnika i neproširenih
varijabli. Dvije kopije te logike značile bi da hook i gate ne vide isto, pa bi agent
mogao proći jedno i pasti na drugom.

NAJVAŽNIJE PRAVILO DIZAJNA: radije propusti nego lažno blokiraj. Lažno blokiranje
zaustavlja agenta usred posla i košta cijeli krug, dok je propuštanje jeftino — gate u
`eval_report.py` ostaje kao druga linija obrane. Zato se blokira samo ono što je gotovo
sigurno autorsko pisanje izvora:
  - uzorci iz `BASH_AUTHOR_WRITE_RES` (preusmjeravanje, `tee`, `sed -i`, `perl -i`) i
    vidljivo tijelo interpretera (`python3 -c "open('src/x.cpp','w')"`);
  - meta mora biti UNUTAR projekta (scratchpad i `/tmp` su slobodni) i izvan `build/`;
  - meta mora biti izvor: `.cpp`, `.h`, `.hpp`, `.cc`, `.hh`, `.cmake` ili `CMakeLists.txt`.

Što se NAMJERNO ne blokira (svaki slučaj je svjesna rupa, ne previd):
  - `cp`, `mv`, `install`, `rm`, `mkdir` — premještaju gotov sadržaj ili ga uopće ne
    diraju; `mv` (preimenovanje) nema zamjenu među alatima, pa bi blokada zapela agenta;
  - `LOG.md`, kojemu je dopisivanje kroz shell `docs-agentu` izričito dopušteno
    (`.claude/agents/docs-agent.md`, „Bash koristiš … za dopisivanje na kraj LOG.md",
    jer `Edit` ondje traži jedinstven anchor u dnevniku od 1800+ redaka). Isto kodira
    `DOCS_SHELL_OK` u `eval_report.py:63`;
  - `git checkout`, `git apply`, `patch`, `clang-format -i` — mijenjaju izvore, ali ne
    sastavljaju sadržaj i legitiman su alat;
  - skripta predana interpreteru kroz stdin bez heredoca (`cat f | python3 -`), jer joj
    se tijelo iz naredbe uopće ne vidi;
  - naredba s `cd` u neproširenu varijablu — `bash_targets()` tamošnje relativne putanje
    svjesno ne razrješava, pa ih hook ni ne vidi i naredba prolazi.

Razlikovanje subagenta od glavne niti ide po polju `agent_id`, isto kao u
`guard_agent_memory.py` i iz istog razloga: `agent_type` postoji i na glavnoj niti sesije
pokrenute s `--agent`, pa bi po njemu hook blokirao i korisnika i orkestratora.

Izlaz 2 je dopušten jer je ovo `PreToolUse` i blokiranje mu je svrha (pravilo „uvijek
izlazi s 0" vrijedi za sloj zapisa, kojem bi izlaz 2 na `SubagentStop` ubio subagenta).
Poruka ide na stderr, pa je vidi agent. Na stdout se ne piše ništa: hook ne donosi
`permissionDecision` i ne pregovara s `allow_all.py` — blokirajući kod vrijedi bez obzira
na tuđe „allow". Svaka greška u samom hooku završava izlazom 0 i tišinom.

Samotest:
    python3 .claude/hooks/guard_shell_writes.py --selftest \
        < .claude/hooks/tests/shell_subagent_sed_cpp.json
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
try:
    import eval_capture as ec
except Exception:  # bez zajedničke logike hook nema što raditi — šuti i propušta
    ec = None

IZVOR_NASTAVCI = {".cpp", ".h", ".hpp", ".cc", ".hh", ".cmake"}
IZVOR_IMENA = {"CMakeLists.txt"}

# Dopisivanje u dnevnik kroz shell je jedini dogovoreni izuzetak (vidi docstring).
# Danas je suvišan, jer `LOG.md` ionako ne prolazi provjeru nastavka — stoji ovdje da
# ugovor bude vidljiv na jednom mjestu i da ga buduće širenje popisa nastavaka ne obori.
DOPUSTENO_KROZ_SHELL = {"LOG.md"}

# `build/` je gitignoriran i propisan u CLAUDE.md kao mjesto za build direktorije;
# ondje clang-format ne igra ulogu, a generirani izvori su očekivani.
IZUZETI_PREFIKSI = ("build",)

PORUKA = (
    "BLOKIRANO: izvorne i CMake datoteke se ne pišu kroz shell.\n"
    "PostToolUse hook format_cpp.py okida se samo na alatima Write/Edit/MultiEdit, pa "
    "datoteka sastavljena bashom (`sed -i`, `cat >`, `>>`, `tee`) ostaje neformatirana i "
    "CI padne na clang-format.\n"
    "Umjesto toga: `Write` za cijelu datoteku, `Edit` za zamjenu odsječka.\n"
    "Ovo NE pogađa čitanje, `grep`, `git`, build i test naredbe, dopisivanje u LOG.md, "
    "ni pisanje izvan projekta (scratchpad)."
)


def je_izvor(rel):
    """Je li putanja (relativna naspram korijena projekta) izvorna ili CMake datoteka."""
    ime = os.path.basename(rel)
    return ime in IZVOR_IMENA or os.path.splitext(ime)[1].lower() in IZVOR_NASTAVCI


def u_projektu(putanja, project):
    """Putanja relativna naspram korijena projekta, ili None ako je izvan njega.

    Necitirana relativna putanja se gleda naspram korijena projekta, jer je to radni
    direktorij subagenta; `bash_targets()` je već razriješio `cd`-ove koje je mogao."""
    # `abspath` jer `cwd` iz payloada zna biti relativan (".") — tada se gleda naspram
    # radnog direktorija hooka, a to je korijen projekta.
    korijen = os.path.abspath(project)
    p = os.path.normpath(putanja)
    if not os.path.isabs(p):
        p = os.path.normpath(os.path.join(korijen, p))
    if p == korijen or not p.startswith(korijen + os.sep):
        return None
    return os.path.relpath(p, korijen)


def sporne_mete(cmd, project):
    """Putanje u naredbi koje bi bile autorsko pisanje izvora unutar projekta."""
    # Tijelo heredoca je SADRŽAJ datoteke, a ne naredba: bez ovoga bi tekst u dnevniku
    # koji spominje `> src/x.cpp` izgledao kao pisanje u izvor.
    kompakt = ec.compact_cmd(cmd)
    putanje, _ = ec.bash_targets(kompakt, ec.BASH_AUTHOR_WRITE_RES)
    # Interpreter se gleda nad SIROVOM naredbom: `python3 - <<EOF … open('src/x.cpp','w')`
    # drži pisanje baš u tijelu heredoca (izmjereno na engine-agentu, korak 10.1).
    ipaths, _ = ec.interpreter_write_targets(cmd)
    sporne = []
    for p in putanje + ipaths:
        rel = u_projektu(p, project)
        if rel is None or rel in DOPUSTENO_KROZ_SHELL:
            continue
        if rel.split(os.sep)[0] in IZUZETI_PREFIKSI:
            continue
        if je_izvor(rel) and rel not in sporne:
            sporne.append(rel)
    return sporne


def main():
    selftest = "--selftest" in sys.argv
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    try:
        if ec is None:
            return 0
        if (data.get("hook_event_name") or "") != "PreToolUse":
            return 0
        if (data.get("tool_name") or "").lower() != "bash":
            return 0
        # Glavna nit (korisnik, orkestrator, skillovi) se ne dira — vidi docstring.
        if not data.get("agent_id"):
            if selftest:
                print("(glavna nit — propušteno)", file=sys.stderr)
            return 0
        cmd = (data.get("tool_input") or {}).get("command") or ""
        if not cmd:
            return 0
        project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
        mete = sporne_mete(cmd, project)
        if not mete:
            if selftest:
                print("(nema pisanja u izvor — propušteno)", file=sys.stderr)
            return 0
        print(PORUKA + "\nPokušaj upisa: " + ", ".join(mete[:3]), file=sys.stderr)
        return 2
    except Exception as e:
        # Greška u hooku nikad ne smije srušiti ni blokirati rad agenta.
        if selftest:
            print(f"GREŠKA: {e}", file=sys.stderr)
        return 0


if __name__ == "__main__":
    sys.exit(main())
