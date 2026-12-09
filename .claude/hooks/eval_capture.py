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
BASH_WRITE_RES = (
    re.compile(r"(?<![0-9<>&])>>?\s*(?!&)(['\"]?)([^\s'\"|;&)<>]+)\1"),
    re.compile(r"\btee\s+(?:-a\s+)?(['\"]?)([^\s'\"|;&<>]+)\1"),
    re.compile(r"\bsed\b[^|;&\n]*?\s-i\b[^|;&\n]*?\s(['\"]?)([^\s'\"|;&<>]+)\1"
               r"\s*(?:\d*[<>]|[|;&\n]|$)"),
    re.compile(r"\b(?:cp|mv|install)\s+(?:-\S+\s+)*\S+\s+(['\"]?)([^\s'\"|;&<>]+)\1"),
    re.compile(r"\b(?:rm|mkdir)\s+(?:-\S+\s+)*(['\"]?)([^\s'\"|;&<>]+)\1"),
)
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


def bash_targets(cmd, regexes):
    """(putanje, nepouzdano) — putanje koje naredba dira, prema zadanom skupu regexa.

    Relativna putanja se razrješava naspram ZADNJEG `cd` koji joj prethodi, jer agenti
    u istoj naredbi znaju prijeći iz repoa u scratchpad. Ako je cilj tog `cd`-a
    neproširen (`cd "$S"`), relativne putanje iza njega se NE broje i vraća se
    nepouzdano=True: tiho pripisivanje repozitoriju davalo je lažne padove gatea.

    Putanje s neproširenim `$`, backtickom ili globom se izbacuju: ne mogu se razriješiti,
    a zabilježene bi proizvele zajamčen lažni pad (izmjereno na `$S/index`)."""
    marks = cd_marks(cmd)
    # Unutar `sh -c "…"` navodnici su omot naredbe, pa se njihov sadržaj mora ocjenjivati.
    spans = [] if SHELL_C_RE.search(cmd) else quoted_spans(cmd)
    out, nepouzdano = [], False
    for rx in regexes:
        for m in rx.finditer(cmd):
            if any(a <= m.start() < b for a, b in spans):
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
         "files_mtime": [], "shell_cd_unresolved": False, "bash_cmds": [], "tests_run": False,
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
    written, read, shell, cmds, mtime = [], [], [], [], []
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
                if nepouzdano:
                    m["shell_cd_unresolved"] = True
                for p in paths:
                    if p not in written:
                        written.append(p)
                    if p not in shell:
                        shell.append(p)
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
                filtered = test_filtriran(cmd)
                cm = CTEST_RE.search(out)
                if cm:
                    total, failed = int(cm.group(3)), int(cm.group(2))
                    m["test_counts"] = {"passed": total - failed, "failed": failed}
                    m["test_filtered"] = filtered
                elif GTEST_PASS_RE.search(out) or GTEST_FAIL_RE.search(out):
                    pm, fm = GTEST_PASS_RE.search(out), GTEST_FAIL_RE.search(out)
                    m["test_counts"] = {"passed": int(pm.group(1)) if pm else 0,
                                        "failed": int(fm.group(1)) if fm else 0}
                    m["test_filtered"] = filtered
            elif BUILD_CMD_RE.search(cmd):
                m["build_ok"] = not BUILD_ERR_RE.search(out)

    for text in results.values():
        if DENIED_RE.search(text):
            m["permission_denied"] += 1

    m["files_written"] = written[:MAX_FILES]
    m["files_read"] = read[:MAX_FILES]
    m["files_shell_written"] = shell[:MAX_FILES]
    m["files_mtime"] = mtime[:MAX_FILES]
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
