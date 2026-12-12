#!/usr/bin/env bash
# Golden test nad demo skriptama (korak 13.3): demo_golden.sh <lusql binarka> <korijen repoa> <script|repl> [--update-golden]
#   script: ./lusql demo/demo.sql           -> tests/golden_demo/demo.out
#   repl:   ./lusql < demo/demo-plan.txt    -> tests/golden_demo/demo-plan.out
# Usporeduje stdout+stderr bajt po bajt. Skripte se NE kopiraju: citaju se iz demo/.
# Izvrsava se iz korijena repoa pa izlaz ne sadrzi apsolutne putanje. Nikad ne regenerira
# .out osim uz izricit --update-golden (cmake target demo-golden-update).
set -euo pipefail

if [ "$#" -lt 3 ] || [ "$#" -gt 4 ]; then
  echo "usage: $0 <lusql binary> <repo root> <script|repl> [--update-golden]" >&2
  exit 2
fi

bin=$1
root=$2
mode=$3
update=0
if [ "$#" -eq 4 ]; then
  if [ "$4" = "--update-golden" ]; then
    update=1
  else
    echo "unknown option: $4" >&2
    exit 2
  fi
fi

if [ ! -x "$bin" ]; then
  echo "binarka nije izvrsna: $bin" >&2
  exit 2
fi
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")

case "$mode" in
  script) name=demo ;;
  repl) name=demo-plan ;;
  *)
    echo "nepoznat nacin: $mode" >&2
    exit 2
    ;;
esac

expected="$root/tests/golden_demo/$name.out"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lusql-demo-golden.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
actual="$tmp/actual.out"

# Greske su dio izlaza, pa exit kod binarke ignoriramo.
if [ "$mode" = "script" ]; then
  ( cd "$root" && "$bin" demo/demo.sql ) >"$actual" 2>&1 || true
else
  ( cd "$root" && "$bin" < demo/demo-plan.txt ) >"$actual" 2>&1 || true
fi

if [ "$update" -eq 1 ]; then
  mkdir -p "$root/tests/golden_demo"
  cp "$actual" "$expected"
  echo "UPDATED $name"
  exit 0
fi

if [ ! -f "$expected" ]; then
  echo "FAIL $name (nedostaje $expected; pokreni target demo-golden-update)"
  exit 1
fi
if diff -u "$expected" "$actual"; then
  echo "PASS $name"
else
  echo "FAIL $name (demo i ocekivani izlaz se razlikuju; ako je promjena namjerna: demo-golden-update, pa pregledaj diff)"
  exit 1
fi
