#!/usr/bin/env python3
"""Sloj zapisa eval petlje: bilježi rad subagenata u .claude/state/evals/runs-YYYY-MM.jsonl.

Granja se po `hook_event_name`:
  SubagentStart            -> event "agent_start"   (početak; `agent_type` je ovdje pouzdan)
  SubagentStop             -> event "agent_stop"    (izvještaj + mjerenja iz transkripta)
  PostToolUse (Agent|Task) -> event "agent_launch"  (prompt zadatka)

Izmjereno na stvarnim zapisima, ne pretpostavljeno:
  - `SubagentStart` NE nosi prompt → prompt se hvata na PostToolUse (`tool_input.prompt`).
  - PostToolUse na Agent okida se pri POKRETANJU (Agent je asinkron), pa `tool_response`
    još nema tokene → tokeni se zbrajaju iz `usage` blokova transkripta na SubagentStop.
  - Agent koji završi preko `SubagentHandback` ostavlja prazan `last_assistant_message`
    → sud OK / NIJE OK se tada vadi iz završnog teksta u transkriptu.
  - (v2, mjereno na fazi 5) `Read` je ulazio u isti popis kao `Write`, pa je gate
    "područje" padao agentu koji je datoteku samo pročitao → files_written / files_read.
  - (v2) Naredba se rezala na 200 znakova PRIJE prepoznavanja. Prefiks `cd "<repo>" && `
    troši ~95 znakova, pa su `ctest` i destruktivne git naredbe iza njega bili nevidljivi.
    Izmjereno: naredba od 18 944 znaka (heredoc + ctest) davala je tests_run=false.
  - (v2) Agent koji piše bashom (heredoc, `>`, `sed -i`) nije ostavljao nijedan trag
    u popisu datoteka → bash_write_targets().
  - (v2) Isti tool_use pojavljuje se više puta u strukturi → dedupliciranje po id-u;
    prije toga su brojevi alata bili dvostruki.
  - (v7, mjereno na fazi 10) `test_counts` je uzimao ZADNJE pokretanje testova. U koraku
    10.3 je nakon punog `ctest`-a (1121 prolaz) išao filtrirani podskup, pa je zapis nosio
    „54 prošlo, 2 palo". Sada se pamte sva pokretanja, a mjerodavno je najveće nefiltrirano.
  - (v8, mjereno nakon faze 11) `cp|mv|install` se čitalo kao „izvor pa odredište", pa je
    `cp -R CMakeLists.txt cmake include src tests bench "$S/neg/"` zabilježio `cmake` kao
    metu i lažno srušio gate „područje" (run a1afb02a). Odredište je ZADNJI operand, ili
    `DEST` iz `-t DEST`.
  - (v8) Putanja repoa sadrži razmake, pa se necitirani dio citiranog argumenta razlomio i
    u zapis je ušao fragment `semestar/AI` (run aa0f1670). Takav se fragment odbacuje;
    razlomljena putanja se NE pokušava sastaviti.
  - (v7) Pisanje kroz interpreter: `sed --in-place`, `perl -i` i `python3 -c` s
    `open(…, 'w')` sada se bilježe kao pisanje; `python3 -` / `python3 - <<EOF` nema
    vidljivo tijelo, pa ide u `shell_interpreter_suspect` kao SUMNJA, ne kao činjenica.

Nepregovaračka pravila (vidi plan eval petlje):
  1. Uvijek izlazi s 0 — exit 2 na SubagentStop blokirao bi subagenta.
  2. NIKAD ništa ne ispisuje na stdout. Bez additionalContext i bez decision, pa je petlja
     hook -> agent -> hook nemoguća po konstrukciji. Ocjenjivanje pokreću skillovi, ne hookovi.
  3. Meta-agenti (eval-agent, learn-agent) se preskaču — inače bi se mjerilo mjerenje.
  4. Hook je glup snimač: vadi činjenice iz transkripta, ali ne joina zapise, ne računa
     metrike i ne ocjenjuje. To radi .claude/tools/eval_report.py nad gotovim zapisima.

Samotest (ne upisuje ništa, ispisuje izračunati zapis):
    python3 .claude/hooks/eval_capture.py --selftest < .claude/hooks/tests/<fixture>.json
"""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _hooklib import append_event, base_record  # noqa: E402

META_AGENTS = {"eval-agent", "learn-agent"}
AGENT_TOOLS = {"agent", "task"}

# 256 KiB je odrezalo stvarni transkript od 345 KiB i izgubilo rane izmjene datoteka.
TAIL_BYTES = 1024 * 1024
MAX_FILES = 60
MAX_CMDS = 40
# Naredba se reže TEK pri spremanju, nikad prije prepoznavanja (vidi compact_cmd).
# Prefiks `cd "<repo>" && ...` sam troši ~95 znakova, pa je stari limit od 200 skrivao
# `ctest` i destruktivne git naredbe iza dužeg prefiksa.
MAX_CMD_LEN = 1200

# Alati koji PIŠU i alati koji ČITAJU se ne smiju miješati: areas.json ograničava
# samo pisanje. Dok je `Read` ulazio u isti popis, gate "područje" je padao na
# agentu koji je datoteku samo pročitao.
WRITE_TOOLS = {"write", "edit", "multiedit", "notebookedit"}
READ_TOOLS = {"read", "notebookread"}

VERDICT_RE = re.compile(r"\bNIJE OK\b|\bOK\b")
# Sužavanje suitea na podskup: ctest -R/--tests-regex, gtest --gtest_filter.
# `-E` (ctest exclude) namjerno NIJE ovdje: `grep -E` je čest u istim naredbama
# (`ctest … | grep -E "warning|error"`), pa bi puni suite lažno proglasio filtriranim
# i time sakrio stvarni pad. Lažni negativ gatea gori je od lažnog pozitiva.
# `-R` hvata i zalijepljeni oblik (`-Rfoo`); `-L`/`-I`/`--rerun-failed` također sužavaju suite.
TEST_FILTER_RE = re.compile(
    r"(^|\s)(-R\S*|--tests-regex|--gtest_filter|-L\S*|--label-regex|-I\S*|--rerun-failed)(\s|=|$)")
# Isti razlog traži i da se zastavica gleda SAMO u segmentu s testnom naredbom:
# `ctest … | grep -R x` ima `-R` u grep dijelu, a puni suite je svejedno pokrenut.
# `\n` i `&` MORAJU biti separatori: bez njih `ctest …\ngrep -R x` izgleda kao jedan
# segment, pa bi puni suite bio lažno proglašen filtriranim (lažni negativ gatea).
SEGMENT_SPLIT_RE = re.compile(r"\|\||&&|[;|&\n]")


def test_filtriran(cmd):
    """Činjenica, ne prosudba: nosi li SAM poziv testa zastavicu za sužavanje suitea.

    Gleda samo segmente lanca koji sadrže testnu naredbu, pa `-R` u `grep -R`
    iza cijevi ne proglašava puni suite filtriranim.
    """
    for dio in SEGMENT_SPLIT_RE.split(cmd):
        if TEST_CMD_RE.search(dio) and TEST_FILTER_RE.search(dio):
            return True
    return False
TEST_CMD_RE = re.compile(r"(^|[\s/])(ctest|lusql_tests|lusql_bench|run_golden(\.sh|\.py)?)(\s|$)"
                         r"|\bmake\s+(test|check|golden)\b|--target\s+(test|check|golden)\b"
                         # testovi hookova: za promjene u .claude/ ovo JESU testovi
                         r"|--selftest\b|\bpy_compile\b")
BUILD_CMD_RE = re.compile(r"\bcmake\s+--build\b|\bninja\b|\bmake\b(?!\s+(test|check|golden)\b)")
CTEST_RE = re.compile(r"(\d+)% tests passed,\s*(\d+) tests? failed out of\s*(\d+)")
GTEST_PASS_RE = re.compile(r"\[\s*PASSED\s*\]\s*(\d+) test")
GTEST_FAIL_RE = re.compile(r"\[\s*FAILED\s*\]\s*(\d+) test")
BUILD_ERR_RE = re.compile(r"(?m)^.*\berror:|\bError [0-9]+\b|ninja: build stopped")
DENIED_RE = re.compile(
    r"(?i)user (doesn't|does not) want to (proceed|take this action)"
    r"|requested permissions to use|permission to use .{0,40}(denied|rejected)"
    r"|tool use was (rejected|denied)")


# Tijelo heredoca je SADRŽAJ datoteke, a ne naredba: agent koji testnu datoteku piše
# heredocom znao je dati naredbu od 19 000 znakova u kojoj je `ctest` tek na kraju.
# Tijelo se zato izbacuje prije prepoznavanja, pa ostanu samo naredbe.
HEREDOC_RE = re.compile(r"<<-?\s*(['\"]?)(\w+)\1\n.*?\n\s*\2\b", re.S)

# Pisanje kroz shell (heredoc, preusmjeravanje, sed -i, tee, cp/mv). Bez ovoga je
# gate "područje" slijep za agenta koji datoteke piše bashom umjesto alatom Write.
# SVAKI `cd` u naredbi, ne samo uvodni: baza za razrješavanje relativnih putanja
# mijenja se kroz naredbu. `cd "<repo>" && … ; cd "$S" && … > out3.txt` je inače
# pripisivao out3.txt repozitoriju (izmjereno na parser-subagentu, korak 7.2).
CD_RE = re.compile(r"(?:^|[;&|]\s*|\n\s*)cd\s+(?:(['\"])(.+?)\1|(\S+))")

# `sh -c "…"` izvršava sadržaj navodnika kao naredbu, pa se preusmjeravanje unutar
# njih mora i dalje brojati — inače bi `bash -c "echo x > src/a.cpp"` bio slijepa točka.
SHELL_C_RE = re.compile(r"\b(?:sh|bash|zsh|dash|ksh)\s+(?:-\S+\s+)*-c\b")

# Ime datoteke nikad ne sadrži `<` ni `>`, pa se oni izbacuju iz SVIH klasa znakova:
# `sed -i.bak 's/…/…/' tests/unit/x.cpp 2>&1; ls` je inače davao metu `2>` (prvi mogući
# završetak lijene skupine bio je `&` iz `2>&1`), pa je gate "područje" padao na datoteci
# `2>` i promašivao stvarnu metu (izmjereno na runu a2791fa47989f8ba7).
# Zato `sed -i` dopušta i preusmjeravanje kao završetak — inače bi meta ostala nezabilježena.
#
# Uzorci kojima naredba SAMA SASTAVLJA sadržaj datoteke: preusmjeravanje, `tee` i
# uređivanje na mjestu. Točno ovaj podskup koristi preventivni hook `guard_shell_writes.py`,
# jer su to oblici koji zaobiđu PostToolUse hook `format_cpp.py` i proizvedu neformatiran
# izvor. Ostali oblici (premještanje, kopiranje, brisanje) su niže i hook ih ne blokira.
BASH_AUTHOR_WRITE_RES = (
    re.compile(r"(?<![0-9<>&])>>?\s*(?!&)(['\"]?)([^\s'\"|;&)<>]+)\1"),
    re.compile(r"\btee\s+(?:-a\s+)?(['\"]?)([^\s'\"|;&<>]+)\1"),
    # `--in-place` je dugi oblik od `-i` i prije se nije hvatao.
    re.compile(r"\bsed\b[^|;&\n]*?\s(?:-i|--in-place)\b[^|;&\n]*?\s(['\"]?)([^\s'\"|;&<>]+)\1"
               r"\s*(?:\d*[<>]|[|;&\n]|$)"),
    # `perl -i`/`-pi`/`-i.bak` mijenja datoteku na mjestu, isto kao `sed -i`. Meta mora
    # biti zadnji token segmenta (inače lijena skupina uzme zastavicu `-pe`) i mora imati
    # nastavak — inače bi `perl -pi -e 's/a/b/'` zabilježio `s/a/b/` kao datoteku.
    re.compile(r"\bperl\b[^|;&\n]*?\s-\S*i\S*\b[^|;&\n]*?\s(['\"]?)([^\s'\"|;&<>]*\.\w+)\1"
               r"\s*(?:\d*[<>]|[|;&\n]|$)"),
)

# Premještanje gotovog sadržaja te brisanje i stvaranje putanja. Mjeri se (gate „područje"
# mora vidjeti i ovo), ali preventivni hook ih NAMJERNO ne blokira: `mv`/`cp` nemaju
# zamjenu među alatima Write/Edit (preimenovanje), a `rm`/`mkdir` uopće ne diraju sadržaj.
BASH_MOVE_WRITE_RES = (
    # `cp|mv|install IZVOR… ODREDIŠTE`: odredište je ZADNJI operand segmenta, a ne drugi.
    # Stari oblik (`…\s+\S+\s+(meta)`) pretpostavljao je točno dva operanda, pa je
    # `cp -R CMakeLists.txt cmake include src tests bench "$S/neg/"` bilježio `cmake`
    # i rušio gate „područje" (izmjereno, run a1afb02a, segment 43). Zahtjev da iza mete
    # slijedi kraj segmenta usput zatvara i razlomljene putanje: fragment usred argumenta
    # nikad nije zadnji operand.
    re.compile(r"\b(?:cp|mv|install)(?![^|;&\n]*\s(?:-t|--target-directory))\s+"
               r"[^|;&\n]*?\s(['\"]?)([^\s'\"|;&<>]+)\1\s*(?:\d*[<>]|[|;&\n]|$)"),
    # GNU oblik `-t DEST IZVOR…` / `--target-directory=DEST` okreće redoslijed: meta je
    # tada uz zastavicu, a zadnji operand je izvor. Zato gornji uzorak takav oblik
    # preskače (negativni lookahead), a hvata ga ovaj.
    re.compile(r"\b(?:cp|mv|install)\s+(?:[^|;&\n]*?\s)?"
               r"(?:-t|--target-directory)[=\s]*(['\"]?)([^\s'\"|;&<>]+)\1"),
    re.compile(r"\b(?:rm|mkdir)\s+(?:-\S+\s+)*(['\"]?)([^\s'\"|;&<>]+)\1"),
)

BASH_WRITE_RES = BASH_AUTHOR_WRITE_RES + BASH_MOVE_WRITE_RES

# Pisanje iz tijela jednolinijske interpreterske skripte (`python3 -c "…"`). Tijelo je
# unutar navodnika, pa ga `quoted_spans` inače preskače — zato se ovaj skup primjenjuje
# s `ignore_spans=True`, i to SAMO kad naredba doista zove interpreter (INTERP_CMD_RE).
INTERP_WRITE_RES = (
    re.compile(r"\bopen\s*\(\s*(['\"])([^'\"\n]+)\1\s*,\s*['\"][wax]"),
    re.compile(r"\bPath\s*\(\s*(['\"])([^'\"\n]+)\1\s*\)\s*\.\s*write_(?:text|bytes)\s*\("),
)
INTERP_CMD_RE = re.compile(r"\b(?:python3?|perl|ruby|node|php)\b")
# Skripta predana interpreteru kroz stdin: `python3 -`, `cat f | python3 -`, `python3 - <<EOF`.
# Tijelo takve skripte NIJE u zapisu (heredoc odbacuje compact_cmd, a kod iza cijevi uopće
# nije dio naredbe), pa se iz zapisa ne vidi piše li u datoteku. Bilježi se kao SUMNJA.
INTERP_STDIN_RE = re.compile(r"\b(?:python3?|perl|ruby|node|php)\b(?:\s+-\S+)*\s*(?:-\s|-$|<<)")
# Tokeni preusmjeravanja (`2>`, `&>`, `>&`, `>`, `>>`) nisu imena datoteka. Sam operator
# se nikad ne smije uzeti kao meta pisanja.
REDIR_TOKEN_RE = re.compile(r"[<>]")

# `touch` mijenja samo mtime, ne sadržaj. Dok je bio u BASH_WRITE_RES, test-agent koji je
# `touch`-om iznudio ponovno prevođenje padao je na gateovima "područje" i "ne dira src/",
# iako datoteka nije promijenjena (izmjereno na run ac2977749ca743760, korak 7.1).
# Bilježi se odvojeno: zapis ostaje potpun, a gateovi gledaju samo files_written.
BASH_MTIME_RES = (
    re.compile(r"\btouch\s+(?:-\S+\s+)*(['\"]?)([^\s'\"|;&]+)\1"),
)


def compact_cmd(cmd):
    """Naredba bez tijela heredoca — ono je sadržaj datoteke, ne naredba.

    Prepoznavanje (testovi, build, destruktivne naredbe, pisanje) radi se nad OVIM
    nizom, a rezanje na MAX_CMD_LEN tek pri spremanju."""
    return HEREDOC_RE.sub(lambda m: f"<<{m.group(2)} …{m.group(2)}", cmd or "")


def quoted_spans(s):
    """[(poč, kraj)] rasponi UNUTAR navodnika.

    `>` ondje je tekst, a ne preusmjeravanje: `grep -n "std::vector<Assignment> as" f`
    bilježio se kao pisanje u datoteku `as` (izmjereno na parser-subagentu, korak 7.1).
    Cilj u navodnicima (`> "ime datoteke"`) i dalje se hvata, jer `>` stoji IZVAN para."""
    spans, i, n = [], 0, len(s)
    while i < n:
        c = s[i]
        if c == "\\":
            i += 2
            continue
        if c in "'\"":
            j = i + 1
            while j < n:
                if c == '"' and s[j] == "\\":
                    j += 2
                    continue
                if s[j] == c:
                    break
                j += 1
            if j >= n:  # nezatvoren navodnik — dalje se ne može pouzdano odrediti
                break
            spans.append((i + 1, j))
            i = j + 1
            continue
        i += 1
    return spans


def cd_marks(cmd):
    """[(pozicija, baza, nerazriješen)] nakon svakog `cd` u naredbi."""
    marks, base, unres = [], None, False
    for m in CD_RE.finditer(cmd):
        t = m.group(2) or m.group(3)
        if not t:
            continue
        if any(ch in t for ch in "$`*?"):
            base, unres = None, True
        elif os.path.isabs(t):
            base, unres = os.path.normpath(t), False
        else:
            base, unres = (os.path.normpath(os.path.join(base, t)) if base else t), False
        marks.append((m.end(), base, unres))
    return marks


def bash_targets(cmd, regexes, ignore_spans=False):
    """(putanje, nepouzdano) — putanje koje naredba dira, prema zadanom skupu regexa.

    Relativna putanja se razrješava naspram ZADNJEG `cd` koji joj prethodi, jer agenti
    u istoj naredbi znaju prijeći iz repoa u scratchpad. Ako je cilj tog `cd`-a
    neproširen (`cd "$S"`), relativne putanje iza njega se NE broje i vraća se
    nepouzdano=True: tiho pripisivanje repozitoriju davalo je lažne padove gatea.

    Putanje s neproširenim `$`, backtickom ili globom se izbacuju: ne mogu se razriješiti,
    a zabilježene bi proizvele zajamčen lažni pad (izmjereno na `$S/index`)."""
    marks = cd_marks(cmd)
    # Unutar `sh -c "…"` navodnici su omot naredbe, pa se njihov sadržaj mora ocjenjivati.
    # Isto vrijedi za tijelo `python3 -c "…"`, koje pozivatelj najavi s ignore_spans=True.
    spans = [] if (ignore_spans or SHELL_C_RE.search(cmd)) else quoted_spans(cmd)
    out, nepouzdano = [], False
    for rx in regexes:
        for m in rx.finditer(cmd):
            if any(a <= m.start() < b for a, b in spans):
                continue
            # Meta koja POČINJE unutar navodnika, a sam uzorak uvodni navodnik nije pojeo
            # (group(1) je prazan), znači da je uzorak presjekao citirani argument. Tako je
            # `cp "/…/5. semestar/AI …/x.cpp" dst` davao metu `semestar/AI`: putanja repoa
            # sadrži razmake, pa se necitirani dio razlomio (izmjereno, run aa0f1670,
            # segment 46). Fragment se ODBACUJE — razlomljena putanja se ne pokušava
            # sastaviti, jer se iz naredbe ne vidi gdje je prava granica argumenta.
            # Cilj koji je doista u navodnicima (`> "docs/x.md"`) ima group(1) == `"` i prolazi.
            if not m.group(1) and any(a <= m.start(2) < b for a, b in spans):
                continue
            p = m.group(2)
            if not p or p.startswith("-"):
                continue
            # Odbaci što se ne može razriješiti ili očito nije putanja: neproširene varijable,
            # globovi, te ulomci koda pokupljeni iz tijela skripte (`>` unutar python stringa).
            if any(ch in p for ch in "$`*?#\\") or p in ("/", "."):
                continue
            # Tokeni preusmjeravanja (`2>`, `&>`, `>&`) nisu imena datoteka: sam operator
            # se nikad ne smije zabilježiti kao meta pisanja. Zaštita i za buduće regexe.
            if REDIR_TOKEN_RE.search(p):
                continue
            # Uređaji nisu datoteke repoa: `2>/dev/null` je preusmjeravanje, ne pisanje.
            if p.startswith("/dev/"):
                continue
            if not os.path.isabs(p):
                base, unres = None, False
                for end, b, u in marks:
                    if end <= m.start():
                        base, unres = b, u
                    else:
                        break
                if unres:
                    nepouzdano = True
                    continue
                if base:
                    p = os.path.normpath(os.path.join(base, p))
            if p not in out:
                out.append(p)
    return out, nepouzdano


def bash_write_targets(cmd):
    """(putanje, nepouzdano) u koje naredba piše (sadržaj)."""
    return bash_targets(cmd, BASH_WRITE_RES)


def bash_mtime_targets(cmd):
    """(putanje, nepouzdano) kojima naredba mijenja samo mtime (`touch`). Gate ih ne ocjenjuje."""
    return bash_targets(cmd, BASH_MTIME_RES)


def interpreter_write_targets(cmd):
    """(putanje, nepouzdano) koje VIDLJIVO tijelo interpreterske naredbe piše.

    Pokriva `python3 -c "open('src/x.cpp','w').write(…)"` i `Path('x').write_text(…)`.
    Primjenjuje se samo na naredbe koje doista zovu interpreter, jer se zbog
    `ignore_spans=True` isti uzorak inače može pokupiti iz `grep` obrasca."""
    if not INTERP_CMD_RE.search(cmd):
        return [], False
    return bash_targets(cmd, INTERP_WRITE_RES, ignore_spans=True)


def interpreter_stdin(cmd):
    """Ulomak naredbe koja skriptu daje interpreteru kroz stdin, ili None.

    Vraća se ULOMAK od mjesta pogotka, a ne početak naredbe: naredbe počinju s
    `cd "<putanja projekta>" && …`, što samo po sebi troši ~95 znakova, pa bi glava
    naredbe u izvještaju bila beskorisna.

    Činjenica, ne prosudba, i to slabija od ostalih: tijelo skripte nije u zapisu, pa se
    NE zna piše li u datoteku. Izmjereno na engine-agentu, korak 10.1: `python3 - <<EOF`
    je napisao `src/engine/ddl.cpp`, a gate „pisanje alatima" nije imao što vidjeti.
    Zato se bilježi odvojeno, kao sumnja, i nijedan gate je ne pretvara u pad."""
    spans = [] if SHELL_C_RE.search(cmd) else quoted_spans(cmd)
    for m in INTERP_STDIN_RE.finditer(cmd):
        if not any(a <= m.start() < b for a, b in spans):
            return cmd[m.start():m.start() + 100].replace("\n", " ")
    return None


def mjerodavni_ishod(ishodi):
    """[(filtrirano, brojevi)] -> (test_counts, test_filtered) za gate „testovi zeleni".

    Zadnje pokretanje NIJE dobar izbor. Izmjereno na zapisu 205 (korak 10.3): agent je
    nakon punog `ctest`-a s 1121 prolazom pokrenuo još jedan filtrirani podskup, pa je
    zapis nosio „54 prošlo, 2 palo" i gate je tvrdio da puni suite nije mjeren.
    Mjerodavno je NAJVEĆE nefiltrirano pokretanje; kod izjednačenja ostaje ranije, pa
    pad ne može biti prekriven kasnijim zelenim pokretanjem istog opsega. Ako
    nefiltriranog pokretanja uopće nema, ostaje zadnje filtrirano (gate je tada None)."""
    if not ishodi:
        return None, None
    puni = [c for f, c in ishodi if not f]
    if puni:
        return max(puni, key=lambda c: (c.get("passed", 0) + c.get("failed", 0))), False
    return ishodi[-1][1], True


def walk_blocks(obj, out):
    """Rekurzivno skuplja tool_use i tool_result blokove iz proizvoljne JSON strukture."""
    if isinstance(obj, dict):
        t = obj.get("type")
        if t in ("tool_use", "tool_result"):
            out.append(obj)
        for v in obj.values():
            walk_blocks(v, out)
    elif isinstance(obj, list):
        for v in obj:
            walk_blocks(v, out)


def result_text(block):
    c = block.get("content")
    if isinstance(c, str):
        return c
    if isinstance(c, list):
        return "\n".join(p.get("text", "") for p in c if isinstance(p, dict))
    return ""


def read_tail(path):
    """Zadnjih TAIL_BYTES transkripta; prvi (odrezani) redak se tiho preskače."""
    with open(path, "rb") as f:
        size = os.fstat(f.fileno()).st_size
        f.seek(max(0, size - TAIL_BYTES))
        raw = f.read()
    truncated = size > TAIL_BYTES
    lines = raw.decode("utf-8", "replace").splitlines()
    if truncated and lines:
        lines = lines[1:]
    return lines, size, truncated


def scan_transcript(path):
    """Mjerenja iz transkripta subagenta — ono što je agent STVARNO radio,
    za razliku od onoga što tvrdi u izvještaju."""
    m = {"tools": {}, "files_written": [], "files_read": [], "files_shell_written": [],
         "files_mtime": [], "shell_interpreter_suspect": [], "shell_cd_unresolved": False,
         "bash_cmds": [], "tests_run": False,
         "test_counts": None, "test_filtered": None, "build_ok": None, "permission_denied": 0,
         "tokens_in": None, "tokens_out": None, "last_text": None, "handback": None,
         "transcript_bytes": None, "transcript_truncated": None}
    if not path or not os.path.isfile(path):
        return m
    try:
        lines, size, truncated = read_tail(path)
    except Exception:
        return m
    m["transcript_bytes"] = size
    m["transcript_truncated"] = truncated

    uses, results, seen_uses = [], {}, set()
    tin = tout = 0
    for line in lines:
        line = line.strip()
        if not line.startswith("{"):
            continue
        try:
            obj = json.loads(line)
        except Exception:
            continue
        blocks = []
        walk_blocks(obj, blocks)
        for b in blocks:
            if b.get("type") == "tool_use":
                # Isti tool_use zna se pojaviti više puta u strukturi (walk_blocks ulazi
                # i u ugniježđene kopije), pa se broji po id-u. Bez toga su brojevi
                # alata bili napuhani — izmjereno 10 umjesto stvarnih 5 Bash poziva.
                uid = b.get("id")
                if uid is not None:
                    if uid in seen_uses:
                        continue
                    seen_uses.add(uid)
                uses.append(b)
            else:
                tid = b.get("tool_use_id")
                if tid:
                    results[tid] = result_text(b)
        # Tokeni i završni tekst: PostToolUse na Agent okida se pri POKRETANJU subagenta,
        # pa tool_response nema tokene. Transkript je jedini pouzdan izvor.
        msg = obj.get("message") if isinstance(obj.get("message"), dict) else {}
        usage = msg.get("usage") if isinstance(msg.get("usage"), dict) else {}
        tin += usage.get("input_tokens") or 0
        tout += usage.get("output_tokens") or 0
        if obj.get("type") == "assistant" and isinstance(msg.get("content"), list):
            for p in msg["content"]:
                if isinstance(p, dict) and p.get("type") == "text" and p.get("text", "").strip():
                    m["last_text"] = p["text"]
    if tin or tout:
        m["tokens_in"], m["tokens_out"] = tin, tout

    # `shell` je podskup `written`: iste putanje, ali zapisane naredbom umjesto alatom.
    # Gate "područje" gleda sve zapise, a gate "pisanje alatima" samo ovaj podskup.
    written, read, shell, cmds, mtime, sumnje = [], [], [], [], [], []
    ishodi = []
    for u in uses:
        name = u.get("name") or "?"
        m["tools"][name] = m["tools"].get(name, 0) + 1
        inp = u.get("input") if isinstance(u.get("input"), dict) else {}
        if name == "SubagentHandback":
            # Završni izvještaj agenta ide kroz ovaj alat, a ne kao tekst poruke.
            m["handback"] = inp.get("message") or m["handback"]
        fp = inp.get("file_path") or inp.get("notebook_path")
        if fp:
            low = name.lower()
            if low in WRITE_TOOLS and fp not in written:
                written.append(fp)
            elif low in READ_TOOLS and fp not in read:
                read.append(fp)
        if name == "Bash":
            # Prepoznavanje ide nad punom (kompaktiranom) naredbom; rezanje je tek pohrana.
            cmd = compact_cmd(inp.get("command") or "")
            if cmd:
                cmds.append(cmd[:MAX_CMD_LEN])
                paths, nepouzdano = bash_write_targets(cmd)
                ipaths, inepouzdano = interpreter_write_targets(cmd)
                if nepouzdano or inepouzdano:
                    m["shell_cd_unresolved"] = True
                for p in paths + [x for x in ipaths if x not in paths]:
                    if p not in written:
                        written.append(p)
                    if p not in shell:
                        shell.append(p)
                ulomak = interpreter_stdin(cmd)
                if ulomak and ulomak not in sumnje:
                    sumnje.append(ulomak)
                tpaths, tnepouzdano = bash_mtime_targets(cmd)
                if tnepouzdano:
                    m["shell_cd_unresolved"] = True
                for p in tpaths:
                    if p not in mtime:
                        mtime.append(p)
            out = results.get(u.get("id"), "")
            if TEST_CMD_RE.search(cmd):
                m["tests_run"] = True
                # Činjenica, ne prosudba: je li pokretanje suženo na podskup testova.
                # Rezultat takvog pokretanja ne govori ništa o zdravlju cijelog suitea,
                # pa ga gate "testovi zeleni" ne smije ocjenjivati (ocjenjuje eval_report.py).
                # Svako pokretanje se zapamti; mjerodavno bira mjerodavni_ishod().
                filtered = test_filtriran(cmd)
                cm = CTEST_RE.search(out)
                if cm:
                    total, failed = int(cm.group(3)), int(cm.group(2))
                    ishodi.append((filtered, {"passed": total - failed, "failed": failed}))
                elif GTEST_PASS_RE.search(out) or GTEST_FAIL_RE.search(out):
                    pm, fm = GTEST_PASS_RE.search(out), GTEST_FAIL_RE.search(out)
                    ishodi.append((filtered, {"passed": int(pm.group(1)) if pm else 0,
                                              "failed": int(fm.group(1)) if fm else 0}))
            elif BUILD_CMD_RE.search(cmd):
                m["build_ok"] = not BUILD_ERR_RE.search(out)

    for text in results.values():
        if DENIED_RE.search(text):
            m["permission_denied"] += 1

    m["test_counts"], m["test_filtered"] = mjerodavni_ishod(ishodi)
    m["files_written"] = written[:MAX_FILES]
    m["files_read"] = read[:MAX_FILES]
    m["files_shell_written"] = shell[:MAX_FILES]
    m["files_mtime"] = mtime[:MAX_FILES]
    m["shell_interpreter_suspect"] = sumnje[:MAX_CMDS]
    m["bash_cmds"] = cmds[:MAX_CMDS]
    return m


JSON_BLOK_RE = re.compile(r"```json\s*(\{.*?\})\s*```", re.S)


def izvuci_ocjenu(msg):
    """Ocjena iz ```json bloka u završnoj poruci eval-agenta.

    Tako sudac ne treba alat za pisanje: on vrati JSON, a hook ga zapiše. Agent
    time ne može zaprljati repo, ne okida format_cpp ni plan_progress, i nema što driftati."""
    m = JSON_BLOK_RE.search(msg or "")
    if not m:
        return None
    try:
        o = json.loads(m.group(1))
        return o if isinstance(o, dict) else None
    except Exception:
        return None


def verdict_of(msg):
    """Sud test-agenta (OK / NIJE OK) iz završne poruke — jedino mjesto gdje je strukturiran.

    Vrijedi ZADNJE pojavljivanje, jer agenti po dogovoru završavaju izvještaj sudom.
    Ranije pravilo "NIJE OK pobjeđuje bilo gdje" bilo je prestrogo i izmjereno krivo:
    izvještaj koji u tablici nalaza spominje obje vrijednosti kao testne podatke
    dobivao bi "NIJE OK" iako završava s "OK". U alternaciji "NIJE OK" stoji prvi,
    pa se "OK" unutar njega ne broji zasebno."""
    zadnji = None
    for zadnji in VERDICT_RE.finditer(msg or ""):
        pass
    return zadnji.group(0) if zadnji else None


def build_record(data, project):
    event_name = data.get("hook_event_name") or ""
    agent_type = data.get("agent_type")

    if event_name == "SubagentStart":
        if agent_type in META_AGENTS:
            return None
        # Samo početna točka: prompt ovdje ne postoji (hvata ga agent_launch),
        # ali je `agent_type` pouzdan i `ts` daje početak za izračun trajanja.
        rec = base_record(data, "agent_start", project)
        rec["agent_type"] = agent_type
        return rec

    if event_name == "SubagentStop":
        transcript = data.get("agent_transcript_path")
        if agent_type == "eval-agent":
            # Jedina iznimka za meta-agente: suca ne mjerimo, ali spremamo ocjenu
            # koju je vratio kao ```json blok. Zato sudac ne treba alat za pisanje.
            s = scan_transcript(transcript)
            poruka = (data.get("last_assistant_message") or s.get("handback")
                      or s.get("last_text") or "")
            ocjena = izvuci_ocjenu(poruka)
            if ocjena is None:
                return None
            rec = base_record(data, "score", project)
            rec.update({"judge": "eval-agent", "ocjena": ocjena})
            return rec
        if agent_type in META_AGENTS:
            return None
        if not agent_type and not (transcript and os.path.isfile(transcript)):
            return None  # šum: interni agent bez identiteta i bez stvarnog transkripta
        rec = base_record(data, "agent_stop", project)
        scan = scan_transcript(transcript)
        # Redoslijed izvora završne poruke, od najpouzdanijeg: izravna poruka; zatim
        # SubagentHandback (agent koji preda izvještaj njime ostavlja praznu poruku);
        # tek na kraju zadnji tekstualni blok, koji može biti usputna rečenica.
        msg = (data.get("last_assistant_message") or scan.pop("handback", None)
               or scan.pop("last_text", None) or "")
        scan.pop("handback", None)
        scan.pop("last_text", None)
        rec.update({"agent_type": agent_type, "msg_head": msg[:400],
                    "verdict": verdict_of(msg), "transcript": transcript})
        rec.update(scan)
        return rec

    if event_name == "PostToolUse":
        if (data.get("tool_name") or "").lower() not in AGENT_TOOLS:
            return None
        resp = data.get("tool_response") if isinstance(data.get("tool_response"), dict) else {}
        sub = (data.get("tool_input") or {}).get("subagent_type")
        if sub in META_AGENTS:
            return None
        # Okida se pri POKRETANJU subagenta (Agent je asinkron), pa tokena ovdje nema —
        # oni se zbrajaju iz transkripta na SubagentStop. Zato ovdje hvatamo prompt,
        # koji SubagentStart ne nosi.
        prompt = (data.get("tool_input") or {}).get("prompt") or ""
        rec = base_record(data, "agent_launch", project)
        rec.update({"agent_type": sub, "agent_id": resp.get("agentId") or rec.get("agent_id"),
                    "prompt_len": len(prompt), "prompt_head": prompt[:200],
                    "total_tokens": resp.get("totalTokens"),
                    "is_error": bool(resp.get("is_error") or resp.get("isError"))})
        return rec

    return None


def main():
    selftest = "--selftest" in sys.argv
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    try:
        if data.get("stop_hook_active"):
            return 0
        project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
        rec = build_record(data, project)
        if rec is None:
            if selftest:
                print("(preskočeno)", file=sys.stderr)
            return 0
        if selftest:
            print(json.dumps(rec, ensure_ascii=False, indent=2), file=sys.stderr)
        else:
            append_event(project, rec)
    except Exception as e:  # hook nikad ne ruši subagenta
        if selftest:
            print(f"GREŠKA: {e}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
