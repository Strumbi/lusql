#!/usr/bin/env python3
"""PreToolUse (Agent|Task): naučene lekcije dopisuje u prompt subagenta.

Rezervni kanal za lekcije. Primarni je službeni `memory: project` u frontmatteru agenta,
koji isti `MEMORY.md` ubacuje u system prompt — ali se aktivira tek nakon ponovnog
pokretanja sesije, jer su definicije agenata keširane. Ovaj hook radi odmah i čita
isti izvor, pa su oba kanala zamjenjiva bez promjene formata lekcija.

Prednost ovog kanala: agent fizički ne može pisati po svojim lekcijama, jer datoteka
nije u promptu nego je hook čita izvan njegova dosega, a veličina je tvrdo ograničena.

Budžet: najviše 8 lekcija, svaka najviše 2 retka, ukupno najviše 1200 znakova.
Promptovi agenata su 26–70 redaka; dvadesetak redaka lekcija razvodnilo bi ih.

Samotest:
    python3 .claude/hooks/inject_lessons.py --selftest < .claude/hooks/tests/pretooluse_agent.json
"""
import json
import os
import re
import sys

AGENT_TOOLS = {"agent", "task"}
MAX_LEKCIJA = 8
MAX_REDAKA = 2
MAX_ZNAKOVA = 1200

KOMENTAR_RE = re.compile(r"<!--.*?-->", re.S)
NASLOV_RE = re.compile(r"^###\s+(.*)$")


def ucitaj_lekcije(project, agent):
    """[(naslov, tijelo)] iz .claude/agent-memory/<agent>/MEMORY.md, bez metapodataka."""
    p = os.path.join(project, ".claude", "agent-memory", agent, "MEMORY.md")
    if not os.path.isfile(p):
        return []
    try:
        with open(p, encoding="utf-8") as f:
            tekst = KOMENTAR_RE.sub("", f.read())
    except Exception:
        return []
    lekcije, naslov, tijelo = [], None, []
    for red in tekst.splitlines():
        m = NASLOV_RE.match(red)
        if m:
            if naslov:
                lekcije.append((naslov, tijelo[:MAX_REDAKA]))
            naslov, tijelo = m.group(1).strip(), []
        elif naslov and red.strip():
            tijelo.append(red.strip())
    if naslov:
        lekcije.append((naslov, tijelo[:MAX_REDAKA]))
    return lekcije[:MAX_LEKCIJA]


def blok(lekcije):
    if not lekcije:
        return ""
    redovi = ["", "## Naučene lekcije (iz ranijih koraka — poštuj ih)"]
    for naslov, tijelo in lekcije:
        redovi.append(f"- **{naslov}**: " + " ".join(tijelo))
    tekst = "\n".join(redovi)
    if len(tekst) > MAX_ZNAKOVA:
        tekst = tekst[:MAX_ZNAKOVA].rsplit("\n", 1)[0] + "\n- (popis skraćen)"
    return tekst


def main():
    selftest = "--selftest" in sys.argv
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    try:
        if (data.get("tool_name") or "").lower() not in AGENT_TOOLS:
            return 0
        tool_input = data.get("tool_input") or {}
        agent = tool_input.get("subagent_type")
        prompt = tool_input.get("prompt")
        if not agent or not isinstance(prompt, str):
            return 0
        project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
        dodatak = blok(ucitaj_lekcije(project, agent))
        if not dodatak:
            return 0

        novi = dict(tool_input)
        novi["prompt"] = prompt.rstrip() + "\n" + dodatak + "\n"
        izlaz = {"hookSpecificOutput": {"hookEventName": "PreToolUse", "updatedInput": novi}}
        if selftest:
            print(json.dumps(izlaz, ensure_ascii=False, indent=2), file=sys.stderr)
        else:
            print(json.dumps(izlaz, ensure_ascii=False))
    except Exception as e:
        if selftest:
            print(f"GREŠKA: {e}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
