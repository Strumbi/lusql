#!/usr/bin/env bash
# Golden runner: run_golden.sh <lusql binarka> <golden dir> [--update-golden]
# Za svaki <ime>.sql pokrece `lusql <ime>.sql`, hvata stdout+stderr i usporeduje
# s <ime>.out. Radi na macOS (BSD) i Linuxu.
set -euo pipefail

if [ "$#" -lt 2 ] || [ "$#" -gt 3 ]; then
  echo "usage: $0 <lusql binary> <golden dir> [--update-golden]" >&2
  exit 2
fi

bin=$1
dir=$2
update=0
persistent=0
if [ "$#" -eq 3 ]; then
  if [ "$3" = "--update-golden" ]; then
    update=1
  elif [ "$3" = "--persistent" ]; then
    # Korak 11c.6: iste .sql skripte i ISTE .out datoteke, ali nad trajnom pohranom
    # (--db <svjez temp direktorij> --pool 16). Nikad ne regenerira .out.
    persistent=1
  else
    echo "unknown option: $3" >&2
    exit 2
  fi
fi

if [ ! -x "$bin" ]; then
  echo "binarka nije izvrsna: $bin" >&2
  exit 2
fi
if [ ! -d "$dir" ]; then
  echo "direktorij ne postoji: $dir" >&2
  exit 2
fi

# Apsolutna putanja jer se skripta izvodi iz golden direktorija.
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")

tmp=$(mktemp -d "${TMPDIR:-/tmp}/lusql-golden.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# Deterministicno sortiranje (LC_ALL=C), sigurno za razmake u imenima.
files=()
while IFS= read -r f; do
  files+=("$f")
done < <(LC_ALL=C find "$dir" -maxdepth 1 -type f -name '*.sql' | LC_ALL=C sort)

if [ "${#files[@]}" -eq 0 ]; then
  echo "golden: 0 testova (popunjava se u fazi 10)"
  exit 0
fi

passed=0
failed=0
updated=0
for sql in "${files[@]}"; do
  name=$(basename "$sql" .sql)
  expected="$dir/$name.out"
  actual="$tmp/actual.out"

  # Izlaz hvatamo bez obzira na exit kod binarke (greske su dio izlaza).
  if [ "$persistent" -eq 1 ]; then
    # Svaka skripta dobiva vlastitu praznu bazu (pool 16); direktorij nestaje s $tmp (trap).
    dbdir="$tmp/db-$name"
    ( cd "$dir" && "$bin" --db "$dbdir" --pool 16 "$name.sql" ) >"$actual" 2>&1 || true
  else
    ( cd "$dir" && "$bin" "$name.sql" ) >"$actual" 2>&1 || true
  fi

  if [ "$update" -eq 1 ]; then
    cp "$actual" "$expected"
    echo "UPDATED $name"
    updated=$((updated + 1))
    continue
  fi

  if [ ! -f "$expected" ]; then
    echo "FAIL $name (nedostaje $name.out; pokreni s --update-golden)"
    failed=$((failed + 1))
  elif diff -u "$expected" "$actual" >"$tmp/diff" 2>&1; then
    echo "PASS $name"
    passed=$((passed + 1))
  else
    echo "FAIL $name"
    cat "$tmp/diff"
    failed=$((failed + 1))
  fi
done

if [ "$update" -eq 1 ]; then
  echo "golden: $updated updated"
  exit 0
fi

echo "golden: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
