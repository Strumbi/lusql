#!/usr/bin/env python3
"""PreToolUse: privremeno automatsko odobravanje izmjena i naredbi.

Uključuje ga skill `/allow-all`. Sam skill ne može odobriti ništa — skill je samo prompt.
Odobrava ovaj hook, vraćanjem `permissionDecision: "allow"`, isto kao što `truncate_tests.py`
već radi za čiste testne naredbe.

Prekidač je datoteka `.claude/state/allow-all.json` (gitignorirana). Blok `permissions` u
`settings.json` se NIKAD ne mijenja — uključivanje i isključivanje diraju samo tu datoteku.
Kad prekidača nema, hook odmah izađe i ponašanje je identično stanju bez njega.

Tri ograničenja koja se ne daju isključiti:

1. **Vezan je uz jednu sesiju.** Prekidač nastaje bez `session_id`; prvi hook koji ga vidi
   upiše svoj. Od tada vrijedi samo za tu sesiju, pa ga druga sesija ne naslijedi.
2. **Istječe sam**, pa zaboravljen prekidač ne ostaje vječno.
3. **Opasne naredbe nikad ne prolaze** — push na `main`, `--force`, brisanje remote grane,
   `reset --hard`, `branch -D`, `git clean -f` i brisanje korijena ili home direktorija.
   To su iste zabrane iz `CLAUDE.md` i `permissions.deny`. Hook za njih jednostavno ne vrati
   "allow", pa ide normalno pitanje — time nema sudara oko toga ima li `deny` prednost.

Testne naredbe se preskaču: njih obrađuje `truncate_tests.py`, koji im skraćuje izlaz.

Upravljanje (koristi ih skill `/allow-all`):
    python3 .claude/hooks/allow_all.py --on [minuta]   # zadano 120, najviše 480
    python3 .claude/hooks/allow_all.py --off
    python3 .claude/hooks/allow_all.py --status
"""
import json
import os
import re
import sys
import time

ZADANO_MIN = 120
MAX_MIN = 480

OPASNO_RE = re.compile(
    r"\bpush\b.*(--force\b|-f\b|--force-with-lease\b)"
    r"|\bpush\b.*\borigin\s+main\b"
    r"|\bpush\b.*--delete\b"
    r"|\breset\s+--hard\b"
    r"|\bbranch\s+-D\b"
    r"|\bstash\s+drop\b"
    r"|\bgit\s+clean\s+-[a-z]*f"
    r"|\brm\s+-[a-z]*[rf][a-z]*\s+(/|~|\$HOME)(\s|/|$)")

TEST_RE = re.compile(
    r"(^|[\s/])(ctest|lusql_tests|lusql_bench|run_golden(\.sh|\.py)?)(\s|$)"
    r"|\bmake\s+(test|check|golden)\b|--target\s+(test|check|golden)\b")


def put(project):
    return os.path.join(project, ".claude", "state", "allow-all.json")


def projekt():
    return os.environ.get("CLAUDE_PROJECT_DIR") or os.getcwd()


def ukljuci(minuta):
    minuta = max(1, min(int(minuta), MAX_MIN))
    p = put(projekt())
    os.makedirs(os.path.dirname(p), exist_ok=True)
    do = time.time() + minuta * 60
    with open(p, "w", encoding="utf-8") as f:
        json.dump({"until": do, "session_id": None, "minuta": minuta}, f, indent=2)
    print(f"/allow-all UKLJUČEN na {minuta} min (do {time.strftime('%H:%M', time.localtime(do))}). "
          f"Veže se uz prvu sesiju koja ga upotrijebi. Opasne naredbe i dalje pitaju.")


def iskljuci():
    p = put(projekt())
    if os.path.exists(p):
        os.remove(p)
        print("/allow-all ISKLJUČEN. Dozvole su opet one iz settings.json.")
    else:
        print("/allow-all već je isključen.")


def status():
    p = put(projekt())
    if not os.path.isfile(p):
        print("/allow-all: isključen.")
        return
    try:
        with open(p, encoding="utf-8") as f:
            d = json.load(f)
    except Exception:
        print("/allow-all: prekidač je neispravan; ponašanje je kao da je isključen.")
        return
    preostalo = int((float(d.get("until") or 0) - time.time()) / 60)
    if preostalo <= 0:
        print("/allow-all: prekidač je istekao (briše se pri prvom sljedećem pozivu alata).")
    else:
        vez = d.get("session_id") or "još nevezan"
        print(f"/allow-all: UKLJUČEN, preostalo ~{preostalo} min, sesija: {vez}")


def aktivan(project, session_id):
    """Vraća True ako prekidač vrijedi za ovu sesiju. Usput veže sesiju i briše istekli."""
    p = put(project)
    if not os.path.isfile(p):
        return False
    try:
        with open(p, encoding="utf-8") as f:
            d = json.load(f)
    except Exception:
        return False
    if time.time() > float(d.get("until") or 0):
        try:
            os.remove(p)
        except Exception:
            pass
        return False
    sid = d.get("session_id")
    if sid is None:
        d["session_id"] = session_id
        try:
            with open(p, "w", encoding="utf-8") as f:
                json.dump(d, f, indent=2)
        except Exception:
            pass
        return True
    return sid == session_id


def main():
    if "--on" in sys.argv:
        i = sys.argv.index("--on")
        minuta = sys.argv[i + 1] if len(sys.argv) > i + 1 else ZADANO_MIN
        try:
            ukljuci(minuta)
        except Exception as e:
            print(f"GREŠKA: {e}")
        return 0
    if "--off" in sys.argv:
        iskljuci()
        return 0
    if "--status" in sys.argv:
        status()
        return 0

    selftest = "--selftest" in sys.argv
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    try:
        project = os.environ.get("CLAUDE_PROJECT_DIR") or data.get("cwd") or os.getcwd()
        if not aktivan(project, data.get("session_id")):
            return 0

        if (data.get("tool_name") or "") == "Bash":
            cmd = (data.get("tool_input") or {}).get("command") or ""
            if OPASNO_RE.search(cmd):
                if selftest:
                    print("(opasna naredba — pita korisnika)", file=sys.stderr)
                return 0
            if TEST_RE.search(cmd):
                if selftest:
                    print("(testna naredba — vlasnik je truncate_tests.py)", file=sys.stderr)
                return 0

        izlaz = {"hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "allow",
            "permissionDecisionReason": "/allow-all je uključen za ovu sesiju.",
        }}
        if selftest:
            print(json.dumps(izlaz, ensure_ascii=False, indent=2), file=sys.stderr)
        else:
            print(json.dumps(izlaz, ensure_ascii=False))
    except Exception:
        return 0  # greška nikad ne odobrava
    return 0


if __name__ == "__main__":
    sys.exit(main())
