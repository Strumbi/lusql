#!/usr/bin/env python3
"""PostToolUse (Edit|Write|MultiEdit): pokreće `clang-format -i` na izmijenjenoj C/C++ datoteci."""
import json
import os
import shutil
import subprocess
import sys

EXTS = (".cpp", ".cc", ".cxx", ".h", ".hpp", ".hh")
FALLBACKS = ("/opt/homebrew/bin/clang-format", "/opt/homebrew/opt/llvm/bin/clang-format",
             "/usr/local/bin/clang-format")


def find_clang_format():
    exe = shutil.which("clang-format")
    if exe:
        return exe
    return next((p for p in FALLBACKS if os.path.exists(p)), None)


def main():
    try:
        data = json.load(sys.stdin)
    except Exception:
        return 0
    path = (data.get("tool_input") or {}).get("file_path") or ""
    if not path.endswith(EXTS) or not os.path.isfile(path):
        return 0
    exe = find_clang_format()
    if not exe:
        print("clang-format nije instaliran (brew install clang-format) — formatiranje preskočeno.",
              file=sys.stderr)
        return 0
    res = subprocess.run([exe, "-i", "--style=file", "--fallback-style=LLVM", path],
                         capture_output=True, text=True)
    if res.returncode != 0:
        print(f"clang-format greška za {path}: {res.stderr.strip()}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
