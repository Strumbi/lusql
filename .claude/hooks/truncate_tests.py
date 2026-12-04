#!/usr/bin/env python3
"""PreToolUse (Bash): naredbe za testiranje preusmjerava kroz `| tail -n 100`.

Preko `updatedInput` mijenja naredbu u:
    set -o pipefail; { <naredba> ; } 2>&1 | tail -n 100
pa Claude vidi samo zadnjih 100 redaka, a izlazni kod ostaje kod testa (pipefail radi u bash i zsh).

Ako je naredba isključivo testiranje (ctest, lusql_tests, golden runner, uz opcionalni `cd`),
dozvoljava se bez pitanja (testovi ne mijenjaju izvorne datoteke). Sve ostalo (npr. kombinacija
s buildom ili `--update-golden`) ide uz pitanje korisnika.
"""
import json
import re
import sys

TEST_RE = re.compile(
    r"(^|[\s/])(ctest|lusql_tests|lusql_bench|run_golden(\.sh|\.py)?)(\s|$)"
    r"|\bmake\s+(test|check|golden)\b"
    r"|--target\s+(test|check|golden)\b"
)
SAFE_PART_RE = re.compile(r"^\s*(cd\s+\S.*|true|:)\s*$")


def is_test(cmd: str) -> bool:
    return bool(TEST_RE.search(cmd))


def only_tests(cmd: str) -> bool:
    if "--update-golden" in cmd or re.search(r"(^|[^|>])>(?!&)", cmd):
        return False
    parts = re.split(r"&&|\|\||;", cmd)
    return all(is_test(p) or SAFE_PART_RE.match(p) or not p.strip() for p in parts)


def main():
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    tool_input = data.get("tool_input") or {}
    cmd = tool_input.get("command") or ""
    if not is_test(cmd) or re.search(r"\|\s*tail\b", cmd):
        return 0

    new_input = dict(tool_input)
    new_input["command"] = f"set -o pipefail; {{ {cmd.rstrip().rstrip(';')} ; }} 2>&1 | tail -n 100"
    decision = "allow" if only_tests(cmd) else "ask"
    print(json.dumps({
        "hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": decision,
            "permissionDecisionReason": "Testna naredba: izlaz skraćen na zadnjih 100 redaka.",
            "updatedInput": new_input,
        }
    }))
    return 0


if __name__ == "__main__":
    sys.exit(main())
