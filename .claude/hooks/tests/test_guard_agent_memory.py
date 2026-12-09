#!/usr/bin/env python3
"""Testovi za `.claude/hooks/guard_agent_memory.py` — zabrana da subagent piše u memoriju.

Pokretanje iz korijena repoa:
    python3 .claude/hooks/tests/test_guard_agent_memory.py

Hook se pokreće kao pravi proces, s payloadom na stdin, jer se mjeri upravo ono što
Claude Code gleda: IZLAZNI KOD. Dvije strane su jednako važne:
  - subagent (payload ima `agent_id`) mora biti BLOKIRAN (izlaz 2),
  - glavna nit (bez `agent_id`) mora PROĆI, inače bi hook ubio skill `/uci`, koji je
    jedini legitimni pisac te memorije.

Prije popravka ovaj test pada u svim slučajevima iz skupine „blokira": hooka nije bilo,
a zabrana je postojala samo kao rečenica u promptu agenta.
"""
import json
import os
import subprocess
import sys

KORIJEN = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
HOOK = os.path.join(KORIJEN, ".claude", "hooks", "guard_agent_memory.py")
FIXTURI = os.path.join(KORIJEN, ".claude", "hooks", "tests")

slucajevi = []


def pokreni(payload):
    """(izlazni kod, stdout, stderr) hooka za zadani payload."""
    okolina = dict(os.environ, CLAUDE_PROJECT_DIR=KORIJEN)
    p = subprocess.run([sys.executable, HOOK], input=json.dumps(payload),
                       capture_output=True, text=True, timeout=20, env=okolina)
    return p.returncode, p.stdout, p.stderr


def t(ime, uvjet):
    slucajevi.append((ime, bool(uvjet)))


def iz_fixturea(ime):
    with open(os.path.join(FIXTURI, ime), encoding="utf-8") as f:
        return json.load(f)


def osnova(**kw):
    p = {"hook_event_name": "PreToolUse", "session_id": "FIXTURE-TEST",
         "cwd": KORIJEN, "tool_name": "Write",
         "tool_input": {"file_path": ".claude/agent-memory/commit-agent/MEMORY.md"}}
    p.update(kw)
    return p


# --- 1. Subagent biva blokiran -----------------------------------------------
# Stvarni slučaj: commit-agent je napisao feedback_message_accuracy.md i dopisao u MEMORY.md.

for ime in ("memory_subagent_write.json", "memory_subagent_edit.json"):
    kod, out, err = pokreni(iz_fixturea(ime))
    t(f"{ime}: subagent je blokiran (izlaz 2)", kod == 2)
    t(f"{ime}: poruka objašnjava što raditi umjesto upisa",
       "/uci" in err and "izvještaj" in err)
    t(f"{ime}: ništa na stdout", out == "")

for alat in ("Write", "Edit", "MultiEdit", "NotebookEdit"):
    kod, _, _ = pokreni(osnova(tool_name=alat, agent_id="ag-1"))
    t(f"alat {alat} je blokiran za subagenta", kod == 2)

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_input={
    "file_path": os.path.join(KORIJEN, ".claude", "agent-memory", "docs-agent", "MEMORY.md")}))
t("apsolutna putanja u memoriju je blokirana", kod == 2)

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_input={
    "file_path": ".claude/agent-memory/test-agent/novo_zapazanje.md"}))
t("nova datoteka uz MEMORY.md je također blokirana", kod == 2)

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_input={
    "file_path": "src/../.claude/agent-memory/ui-agent/MEMORY.md"}))
t("zaobilaženje kroz `..` je blokirano", kod == 2)

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_name="MultiEdit", tool_input={
    "edits": [{"file_path": ".claude/agent-memory/engine-agent/MEMORY.md",
               "old_string": "a", "new_string": "b"}]}))
t("putanja u popisu `edits` je blokirana", kod == 2)

# --- 2. Glavna nit NIJE blokirana --------------------------------------------
# Bez ovoga bi hook srušio skill /uci, koji jedini smije upisivati lekcije.

kod, out, err = pokreni(iz_fixturea("memory_main_write.json"))
t("glavna nit (/uci) piše u memoriju bez smetnje", kod == 0)
t("glavna nit: ništa na stdout", out == "")
t("glavna nit: ništa na stderr", err == "")

kod, _, _ = pokreni(osnova(agent_type="commit-agent"))
t("NEG: sam `agent_type` bez `agent_id` NE znači subagent (sesija s --agent)", kod == 0)

# --- 3. Sve ostalo prolazi ----------------------------------------------------

kod, _, err = pokreni(iz_fixturea("memory_subagent_izvan.json"))
t("subagent piše izvan memorije — propušteno", kod == 0 and err == "")

for put in [".claude/agent-memoryX/MEMORY.md", ".claude/agents/commit-agent.md",
            "docs/AGENTI.md", "LOG.md", ".claude/evals/areas.json"]:
    kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_input={"file_path": put}))
    t(f"NEG: `{put}` nije memorija i prolazi", kod == 0)

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_name="Bash",
                           tool_input={"command": "cat .claude/agent-memory/x/MEMORY.md"}))
t("drugi alat se ne dira (Bash nije u matcheru)", kod == 0)

kod, _, _ = pokreni(osnova(agent_id="ag-1", hook_event_name="PostToolUse"))
t("drugi događaj se ne dira", kod == 0)

# Hook nikad ne smije srušiti rad agenta zbog neispravnog ulaza.
okolina = dict(os.environ, CLAUDE_PROJECT_DIR=KORIJEN)
p = subprocess.run([sys.executable, HOOK], input="{nije json,,", capture_output=True,
                   text=True, timeout=20, env=okolina)
t("neispravan JSON ne ruši hook", p.returncode == 0 and p.stdout == "")
p = subprocess.run([sys.executable, HOOK], input="", capture_output=True,
                   text=True, timeout=20, env=okolina)
t("prazan ulaz ne ruši hook", p.returncode == 0 and p.stdout == "")

kod, _, _ = pokreni(osnova(agent_id="ag-1", tool_input={}))
t("poziv bez putanje prolazi", kod == 0)

# --- ispis -------------------------------------------------------------------

palo = 0
for ime, ok in slucajevi:
    if ok:
        print(f"ok: {ime}")
    else:
        palo += 1
        print(f"PALO: {ime}")

print(f"\n{len(slucajevi)} testova, palih: {palo}")
sys.exit(1 if palo else 0)
