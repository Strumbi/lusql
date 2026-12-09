#!/usr/bin/env bash
# Izlazni kodovi i stderr/stdout razdvajanje binarke: cli_exit_codes.sh <lusql binarka>
#   0 = skripta prosla (i s greskama u naredbama), 1 = nepostojeca datoteka / --db, 2 = krivi argumenti.
set -u
bin=$1
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lusql-exit.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail=0

# check <opis> <ocekivani kod> <ocekivani stdout (podniz, "" = ne provjeravaj)> <ocekivani stderr (podniz)> -- cmd...
check() {
  local desc=$1 want=$2 want_out=$3 want_err=$4
  shift 5
  local out err rc
  "$@" >"$tmp/out" 2>"$tmp/err" </dev/null
  rc=$?
  out=$(cat "$tmp/out")
  err=$(cat "$tmp/err")
  if [ "$rc" -ne "$want" ]; then
    echo "FAIL $desc: kod $rc, ocekivan $want"; fail=1; return
  fi
  if [ -n "$want_out" ] && [[ "$out" != *"$want_out"* ]]; then
    echo "FAIL $desc: stdout ne sadrzi '$want_out': $out"; fail=1; return
  fi
  if [ -n "$want_err" ] && [[ "$err" != *"$want_err"* ]]; then
    echo "FAIL $desc: stderr ne sadrzi '$want_err': $err"; fail=1; return
  fi
  echo "PASS $desc"
}

printf 'CREATE TABLE t (a INTEGER);\nSELECT * FROM nope;\nSELECT * FROM t;\n' >"$tmp/errors.sql"
printf 'CREATE TABLE t (a INTEGER);\n' >"$tmp/ok.sql"
printf 'SELET;\n' >"$tmp/parse.sql"
: >"$tmp/empty.sql"

check "skripta bez gresaka: 0" 0 "OK" "" -- "$bin" "$tmp/ok.sql"
check "skripta s greskama u naredbama: 0, greska na stdoutu" 0 "error: no such table: nope" "" -- "$bin" "$tmp/errors.sql"
check "skripta s parse greskom: 0" 0 "error: parse error" "" -- "$bin" "$tmp/parse.sql"
check "prazna skripta: 0" 0 "" "" -- "$bin" "$tmp/empty.sql"
check "REPL na praznom stdinu: 0" 0 "lusql" "" -- "$bin"
check "nepostojeca datoteka: 1" 1 "" "cannot open file" -- "$bin" "$tmp/nema.sql"
check "--db: 1 (do faze 11)" 1 "" "persistent storage is not available yet" -- "$bin" --db "$tmp/db" "$tmp/ok.sql"
check "--db bez skripte: 1" 1 "" "persistent storage is not available yet" -- "$bin" --db "$tmp/db"
check "nepoznata opcija: 2" 2 "" "unknown option" -- "$bin" --nesto
check "--db bez vrijednosti: 2" 2 "" "--db" -- "$bin" --db
check "vise datoteka: 2" 2 "" "only one script" -- "$bin" "$tmp/ok.sql" "$tmp/errors.sql"
check "--help: 0, usage" 0 "usage:" "" -- "$bin" --help
check "-h: 0, usage" 0 "usage:" "" -- "$bin" -h

# Greske naredbi idu na stdout, ne na stderr (stderr je samo za greske pokretanja).
"$bin" "$tmp/errors.sql" >/dev/null 2>"$tmp/err"
if [ -s "$tmp/err" ]; then
  echo "FAIL greske naredbi ne smiju ici na stderr: $(cat "$tmp/err")"; fail=1
else
  echo "PASS greske naredbi nisu na stderr"
fi

exit $fail
