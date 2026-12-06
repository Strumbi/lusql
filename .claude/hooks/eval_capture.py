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

TAIL_BYTES = 256 * 1024
MAX_FILES = 60
MAX_CMDS = 40
MAX_CMD_LEN = 200

VERDICT_RE = re.compile(r"\bNIJE OK\b|\bOK\b")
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
    m = {"tools": {}, "files_touched": [], "bash_cmds": [], "tests_run": False,
         "test_counts": None, "build_ok": None, "permission_denied": 0,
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

    uses, results = [], {}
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

    files, cmds = [], []
    for u in uses:
        name = u.get("name") or "?"
        m["tools"][name] = m["tools"].get(name, 0) + 1
        inp = u.get("input") if isinstance(u.get("input"), dict) else {}
        if name == "SubagentHandback":
            # Završni izvještaj agenta ide kroz ovaj alat, a ne kao tekst poruke.
            m["handback"] = inp.get("message") or m["handback"]
        fp = inp.get("file_path") or inp.get("notebook_path")
        if fp and fp not in files:
            files.append(fp)
        if name == "Bash":
            cmd = (inp.get("command") or "")[:MAX_CMD_LEN]
            if cmd:
                cmds.append(cmd)
            out = results.get(u.get("id"), "")
            if TEST_CMD_RE.search(cmd):
                m["tests_run"] = True
                cm = CTEST_RE.search(out)
                if cm:
                    total, failed = int(cm.group(3)), int(cm.group(2))
                    m["test_counts"] = {"passed": total - failed, "failed": failed}
                elif GTEST_PASS_RE.search(out) or GTEST_FAIL_RE.search(out):
                    pm, fm = GTEST_PASS_RE.search(out), GTEST_FAIL_RE.search(out)
                    m["test_counts"] = {"passed": int(pm.group(1)) if pm else 0,
                                        "failed": int(fm.group(1)) if fm else 0}
            elif BUILD_CMD_RE.search(cmd):
                m["build_ok"] = not BUILD_ERR_RE.search(out)

    for text in results.values():
        if DENIED_RE.search(text):
            m["permission_denied"] += 1

    m["files_touched"] = files[:MAX_FILES]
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
