#!/usr/bin/env python3
"""Zajedničke funkcije hookova: parsiranje PLAN.md, git grana i upis eval zapisa.

Koriste ga plan_progress.py i eval_capture.py. Nema vanjskih ovisnosti.
Sve funkcije su tolerantne na greške — hook nikad ne smije pasti zbog ovog modula.
"""
import json
import os
import re
import subprocess
import time

# v2: files_touched (čitanje + pisanje pomiješani) zamijenjen je s files_written i
# files_read; naredbe se prepoznaju prije rezanja. Zapisi v1 ostaju kakvi jesu, pa ih
# eval_report.py čita kroz fallback i označava kao nepouzdane za gate "područje".
# v3: dodan files_shell_written (pisanje kroz shell, odvojeno od pisanja alatima), pa gate
# "pisanje alatima" zna razlikovati "nije bilo" od "nije mjereno".
# v4: `touch` i uređaji (/dev/*) izbačeni iz files_written; `touch` ide u novo polje
# files_mtime, koje gate ne ocjenjuje, jer mijenja mtime a ne sadržaj. Zapisi v<=3 mogu
# imati metu `touch`-a u files_written, pa im gate "područje" ondje daje lažni pad
# (povijest se ne prepisuje — vidi LOG.md). files_mtime NIJE v1 polje files_touched,
# koje je značilo čitanje i pisanje pomiješano.
# v7: `test_counts` više nije zadnje nego najveće NEFILTRIRANO pokretanje testova (zapis
# 205 je nosio brojeve filtriranog podskupa iako je agent pokrenuo i puni ctest). Dodano je
# polje files/shell_interpreter_suspect: naredbe koje skriptu daju interpreteru kroz stdin
# (`python3 - <<EOF`), gdje se iz zapisa NE vidi piše li u datoteku — sumnja, ne činjenica.
SCHEMA = 7

PHASE_RE = re.compile(r"^## Faza (\d+)\s*[—-]\s*(.*)$")
SUB_RE = re.compile(r"^### (\d+[a-z])\.")
BOX_RE = re.compile(r"^- \[([ xX])\] (\d+)\.\s*(.*)$")


def parse_plan(path):
    """PLAN.md -> {faza: {"title": str, "steps": {"N.M": (checked, tekst)}}} (redoslijed očuvan)."""
    phases = {}
    phase = sub = None
    in_code = False
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.lstrip().startswith("```"):
                in_code = not in_code
                continue
            if in_code:
                continue
            if line.startswith("## "):
                m = PHASE_RE.match(line)
                phase, sub = (m.group(1), None) if m else (None, None)
                if m:
                    phases[phase] = {"title": m.group(2).strip(), "steps": {}}
                continue
            if phase is None:
                continue
            m = SUB_RE.match(line)
            if m:
                sub = m.group(1)
                continue
            m = BOX_RE.match(line)
            if m:
                prefix = sub if sub else phase
                phases[phase]["steps"][f"{prefix}.{m.group(2)}"] = (
                    m.group(1).lower() == "x", m.group(3)[:120])
    return phases


def first_unchecked(phases):
    """Prvi neoznačeni korak u PLAN.md — najbolja aproksimacija "korak u tijeku",
    jer orkestrator označava [x] tek kad su testovi zeleni. Vraća (step_id, faza)."""
    for name, p in phases.items():
        for sid, (checked, _) in p["steps"].items():
            if not checked:
                return sid, name
    return None, None


def current_branch(cwd):
    try:
        out = subprocess.run(["git", "branch", "--show-current"], cwd=cwd, capture_output=True,
                             text=True, timeout=5).stdout.strip()
        return out or None
    except Exception:
        return None


def evals_dir(project):
    return os.path.join(project, ".claude", "state", "evals")


def append_event(project, record):
    """Dopisuje jedan JSON redak u .claude/state/evals/runs-YYYY-MM.jsonl.

    Direktorij je gitignoriran (.claude/state/), pa zapisi nikad ne ulaze u commit.
    Upis je pod flockom jer orkestratori pokreću više subagenata odjednom.

    Zapisi iz fixtura se nikad ne upisuju: fixture su jednom pokrenute bez `--selftest`
    i zagadile stvarni dnevnik izmišljenim runovima, pa ih `session_id` sada izdvaja.
    """
    if str(record.get("session_id") or "").startswith("FIXTURE"):
        return None
    try:
        d = evals_dir(project)
        os.makedirs(d, exist_ok=True)
        path = os.path.join(d, time.strftime("runs-%Y-%m.jsonl", time.gmtime()))
        line = json.dumps(record, ensure_ascii=False, separators=(",", ":")) + "\n"
        with open(path, "a", encoding="utf-8") as f:
            try:
                import fcntl
                fcntl.flock(f.fileno(), fcntl.LOCK_EX)
            except Exception:
                pass
            f.write(line)
            f.flush()
        return path
    except Exception:
        return None


def base_record(data, event, project):
    """Polja zajednička svim zapisima."""
    rec = {
        "v": SCHEMA,
        "ts": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "event": event,
        "session_id": data.get("session_id"),
        "agent_id": data.get("agent_id"),
        "branch": current_branch(project),
        "plan_step": None,
        "plan_src": None,
    }
    try:
        plan = os.path.join(project, "PLAN.md")
        if os.path.isfile(plan):
            sid, _ = first_unchecked(parse_plan(plan))
            if sid:
                rec["plan_step"] = sid
                rec["plan_src"] = "first_unchecked"
    except Exception:
        pass
    return rec
