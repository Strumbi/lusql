#!/usr/bin/env python3
"""PostToolUse (Edit|Write|MultiEdit) na PLAN.md: prati checkboxove koraka.

- Novi `- [x]` korak  → kontekst "HOOK [korak gotov]": delegiraj commit-agentu staging + commit.
- Sve stavke faze [x] → kontekst "HOOK [faza gotova]": završna provjera, pitaj korisnika za push,
  pa PR preko commit-agenta.

Stanje prethodno označenih koraka čuva se u .claude/state/plan-progress.json.
Uz to se u eval zapise dopisuje događaj "step_checked" — granice koraka u vremenskoj crti,
po kojima eval_report.py računa koliko je krugova po koraku trebalo.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _hooklib import append_event, base_record, current_branch, parse_plan  # noqa: E402


def main():
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    path = (data.get("tool_input") or {}).get("file_path") or ""
    project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
    plan = os.path.join(project, "PLAN.md")
    if not path or os.path.realpath(path) != os.path.realpath(plan) or not os.path.isfile(plan):
        return 0

    phases = parse_plan(plan)
    checked = {sid for p in phases.values() for sid, (c, _) in p["steps"].items() if c}
    complete = {n for n, p in phases.items() if p["steps"] and all(c for c, _ in p["steps"].values())}

    state_dir = os.path.join(project, ".claude", "state")
    state_file = os.path.join(state_dir, "plan-progress.json")
    os.makedirs(state_dir, exist_ok=True)
    first_run = not os.path.exists(state_file)
    prev = {"checked": [], "complete": []}
    if not first_run:
        try:
            with open(state_file, encoding="utf-8") as f:
                prev = json.load(f)
        except Exception:
            pass
    with open(state_file, "w", encoding="utf-8") as f:
        json.dump({"checked": sorted(checked), "complete": sorted(complete)}, f, indent=2)

    new_steps = sorted(checked - set(prev.get("checked", [])))
    new_phases = sorted(complete - set(prev.get("complete", [])), key=int)
    if first_run and not new_steps:
        return 0
    if not new_steps and not new_phases:
        return 0

    if new_steps:
        try:
            rec = base_record(data, "step_checked", project)
            rec.update({"steps": new_steps, "phases_completed": new_phases})
            append_event(project, rec)
        except Exception:
            pass

    msgs = []
    if new_steps:
        lines = []
        for sid in new_steps:
            ph = next(n for n, p in phases.items() if sid in p["steps"])
            lines.append(f"  - Faza {ph}, korak {sid}: {phases[ph]['steps'][sid][1]}")
        msgs.append(
            "HOOK [korak gotov]: u PLAN.md su označeni kao gotovi:\n" + "\n".join(lines) +
            "\nOdmah delegiraj commit-agentu staging (`git add .`) i commit za ove korake "
            "(proslijedi fazu, korak, naslov i sažetak promjena). Korisnik odobrava commit poruku.")
    branch = current_branch(project) or "<grana>"
    for n in new_phases:
        msgs.append(
            f"HOOK [faza gotova]: Faza {n} ({phases[n]['title']}) je kompletna. Nakon commita: "
            f"napravi završnu provjeru, zatim PITAJ korisnika smije li se napraviti `git push -u origin {branch}`. "
            "Tek na njegovo 'da' delegiraj commit-agentu push i PR, test-agentu provjeru PR-a, pa "
            "commit-agentu merge te `git switch main && git pull && git branch -d` (vidi /orkestrator, Kraj faze).")

    print(json.dumps({"hookSpecificOutput": {"hookEventName": "PostToolUse",
                                             "additionalContext": "\n\n".join(msgs)}}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
