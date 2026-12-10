#!/usr/bin/env bash
# Izlazni kodovi i stderr/stdout razdvajanje binarke: cli_exit_codes.sh <lusql binarka>
#   0 = skripta prosla (i s greskama u naredbama), 1 = nepostojeca datoteka / greska otvaranja --db (zakljucana, ostecena), 2 = krivi argumenti.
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
check "--db s novim direktorijem i skriptom: 0" 0 "OK" "" -- "$bin" --db "$tmp/db" "$tmp/ok.sql"
if [ -f "$tmp/db/catalog.bin" ]; then
  echo "PASS --db je stvorio catalog.bin"
else
  echo "FAIL --db nije stvorio $tmp/db/catalog.bin"; fail=1
fi
check "--db: tablica prezivi ponovno otvaranje" 0 "table already exists: t" "" -- "$bin" --db "$tmp/db" "$tmp/ok.sql"
check "--db bez skripte (REPL na praznom stdinu): 0" 0 "lusql" "" -- "$bin" --db "$tmp/db"
check "--pool 8 s --db: 0" 0 "" "" -- "$bin" --db "$tmp/db8" --pool 8 "$tmp/ok.sql"
check "--pool 7: 2" 2 "" "--pool" -- "$bin" --db "$tmp/dbp" --pool 7 "$tmp/ok.sql"
check "--pool abc: 2" 2 "" "--pool" -- "$bin" --db "$tmp/dbp" --pool abc "$tmp/ok.sql"
check "--pool bez vrijednosti: 2" 2 "" "--pool" -- "$bin" --db "$tmp/dbp" --pool
check "--pool bez --db: 2" 2 "" "--pool requires --db" -- "$bin" --pool 9 "$tmp/ok.sql"
check "nepoznata opcija: 2" 2 "" "unknown option" -- "$bin" --nesto
check "--db bez vrijednosti: 2" 2 "" "--db" -- "$bin" --db
check "vise datoteka: 2" 2 "" "only one script" -- "$bin" "$tmp/ok.sql" "$tmp/errors.sql"
check "--help: 0, usage" 0 "usage:" "" -- "$bin" --help
check "-h: 0, usage" 0 "usage:" "" -- "$bin" -h
check "--help spominje --serve" 0 "--serve" "" -- "$bin" --help
check "--serve abc.sql x.sql: 2" 2 "" "" -- "$bin" --serve abc.sql x.sql
check "--serve 70000: 2" 2 "" "expected a port 0-65535" -- "$bin" --serve 70000
check "--serve 99999999999999999999: 2" 2 "" "expected a port 0-65535" -- "$bin" --serve 99999999999999999999
check "--serve 0 s.sql: 2" 2 "" "--serve cannot be combined with a script file" -- "$bin" --serve 0 "$tmp/ok.sql"
check "--serve s.sql: 2" 2 "" "--serve cannot be combined with a script file" -- "$bin" --serve "$tmp/ok.sql"
check "dvostruki --serve: 2" 2 "" "more than once" -- "$bin" --serve 0 --serve 0

# Zakljucana baza: jedan proces drzi --db otvoren (REPL koji ceka na stdinu preko FIFO-a),
# drugi pokusava otvoriti isti direktorij. Prvi se uvijek pospremi (trap na EXIT).
holder=
cleanup() {
  if [ -n "$holder" ]; then
    kill "$holder" 2>/dev/null
    wait "$holder" 2>/dev/null
  fi
  exec 9<&- 2>/dev/null
  rm -rf "$tmp"
}
trap cleanup EXIT
mkfifo "$tmp/hold.in"
exec 9<>"$tmp/hold.in" # otvoreno za citanje i pisanje, pa open ne blokira i stdin nikad ne dode do EOF
"$bin" --db "$tmp/locked" <&9 >/dev/null 2>"$tmp/holder.err" &
holder=$!
for _ in $(seq 1 100); do
  [ -f "$tmp/locked/catalog.bin" ] && break
  sleep 0.1
done
if ! kill -0 "$holder" 2>/dev/null; then
  echo "FAIL drzac baze je preuranjeno zavrsio: $(cat "$tmp/holder.err")"; fail=1
else
  check "zakljucana baza: 1" 1 "" "is locked by another process" -- "$bin" --db "$tmp/locked" "$tmp/ok.sql"
fi
kill "$holder" 2>/dev/null
wait "$holder" 2>/dev/null
holder=
check "nakon gasenja drzaca baza se opet otvara: 0" 0 "" "" -- "$bin" --db "$tmp/locked" "$tmp/ok.sql"

# Greske naredbi idu na stdout, ne na stderr (stderr je samo za greske pokretanja).
"$bin" "$tmp/errors.sql" >/dev/null 2>"$tmp/err"
if [ -s "$tmp/err" ]; then
  echo "FAIL greske naredbi ne smiju ici na stderr: $(cat "$tmp/err")"; fail=1
else
  echo "PASS greske naredbi nisu na stderr"
fi

exit $fail
