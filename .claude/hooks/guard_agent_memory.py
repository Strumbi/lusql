#!/usr/bin/env python3
"""PreToolUse: subagent ne smije pisati u `.claude/agent-memory/`.

Povod (izmjereno, nije pretpostavka): `commit-agent` je nakon commita napisao
`.claude/agent-memory/commit-agent/feedback_message_accuracy.md` i dopisao redak u svoj
`MEMORY.md`, iako u toj datoteci stoji komentar da je upisuje isključivo `/uci` uz
korisnikovo odobrenje, a `.claude/agents/commit-agent.md` kaže „Ti je nikad ne mijenjaš".
Taj agent u frontmatteru NEMA `Write` ni `Edit` (`tools: Bash, Read, Glob, Grep`), pa je
pristup pisanju došao uz `memory: project`. Zabrana je time bila samo tekstualna kod svih
sedam agenata — ovaj hook je čini mehaničkom.

`permissions.deny` nije rješenje: on ne razlikuje tko zove alat, pa bi blokirao i skill
`/uci`, koji u tu memoriju legitimno upisuje odobrene lekcije iz glavne niti.

Razlikovanje subagenta od glavne niti ide po polju `agent_id` u payloadu. Mjereno na
shemi hook ulaza u Claude Code 2.1.331, gdje opis polja doslovno glasi:
  agent_id:  "Subagent identifier. Present only when the hook fires from within a
              subagent (e.g., a tool called by an AgentTool worker). Absent for the main
              thread, even in --agent sessions. Use this field (not agent_type) to
              distinguish subagent calls from main-thread calls."
  agent_type: "… Present when the hook fires from within a subagent (alongside agent_id),
              or on the main thread of a session started with --agent (without agent_id)."
Zato je signal `agent_id`, a NE `agent_type`: `agent_type` postoji i na glavnoj niti
sesije pokrenute s `--agent`, pa bi po njemu `/uci` mogao biti blokiran.

Za razliku od `eval_capture.py`, ovaj hook SMIJE izaći s 2 — to je `PreToolUse` i
blokiranje je njegova svrha (pravilo „uvijek izlazi s 0" vrijedi za sloj zapisa, koji na
`SubagentStop` izlazom 2 blokirao bi subagenta). Poruka ide na stderr, pa je vidi agent.
Na stdout se ne piše ništa: ovaj hook ne donosi `permissionDecision` i ne ulazi u
pregovor s `allow_all.py` — blokirajući izlazni kod vrijedi bez obzira na tuđe „allow".

Svaka druga situacija (glavna nit, drugi alat, putanja izvan memorije, bilo kakva greška)
završava izlazom 0 i tišinom.

Samotest:
    python3 .claude/hooks/guard_agent_memory.py --selftest \
        < .claude/hooks/tests/memory_subagent_write.json
"""
import json
import os
import sys

MEMORY_DIR = os.path.join(".claude", "agent-memory")
WRITE_TOOLS = {"write", "edit", "multiedit", "notebookedit"}

PORUKA = (
    "BLOKIRANO: subagent ne piše u .claude/agent-memory/ — ni u MEMORY.md ni u nove "
    "datoteke uz njega.\n"
    "Tu memoriju upisuje isključivo skill /uci, uz korisnikovo odobrenje svake lekcije "
    "(CLAUDE.md, odjeljak Eval petlja).\n"
    "Umjesto upisa: zapažanje o vlastitom radu stavi u izvještaj orkestratoru. "
    "Orkestrator ga prosljeđuje, a /uci ga na kraju faze destilira u trajnu lekciju.\n"
    "Nastavi sa zadatkom bez ovog upisa."
)


def ciljane_putanje(tool_input):
    """Sve putanje koje poziv alata namjerava pisati."""
    out = []
    for k in ("file_path", "notebook_path", "path"):
        v = tool_input.get(k)
        if isinstance(v, str) and v:
            out.append(v)
    # MultiEdit nosi jednu `file_path`, ali neke inačice šalju i popis `edits` s putanjama.
    edits = tool_input.get("edits")
    if isinstance(edits, list):
        for e in edits:
            if isinstance(e, dict) and isinstance(e.get("file_path"), str):
                out.append(e["file_path"])
    return out


def u_memoriji(putanja, project):
    """Je li putanja unutar `.claude/agent-memory/` ovog projekta.

    Relativna putanja se razrješava naspram korijena projekta, jer alati Write/Edit
    rade naspram njega. Usporedba ide po komponentama, pa `.claude/agent-memoryX`
    ne prolazi kao memorija."""
    p = os.path.normpath(putanja)
    if not os.path.isabs(p):
        p = os.path.normpath(os.path.join(project, p))
    korijen = os.path.normpath(os.path.join(project, MEMORY_DIR))
    return p == korijen or p.startswith(korijen + os.sep)


def main():
    selftest = "--selftest" in sys.argv
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    try:
        if (data.get("hook_event_name") or "") != "PreToolUse":
            return 0
        if (data.get("tool_name") or "").lower() not in WRITE_TOOLS:
            return 0
        # Glavna nit (skill /uci) nema `agent_id` — nju hook ne dira.
        if not data.get("agent_id"):
            if selftest:
                print("(glavna nit — propušteno)", file=sys.stderr)
            return 0
        project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
        mete = [p for p in ciljane_putanje(data.get("tool_input") or {})
                if u_memoriji(p, project)]
        if not mete:
            if selftest:
                print("(izvan memorije — propušteno)", file=sys.stderr)
            return 0
        print(PORUKA + "\nPokušaj upisa: " + ", ".join(mete[:3]), file=sys.stderr)
        return 2
    except Exception as e:
        # Greška nikad ne blokira rad agenta.
        if selftest:
            print(f"GREŠKA: {e}", file=sys.stderr)
        return 0


if __name__ == "__main__":
    sys.exit(main())
