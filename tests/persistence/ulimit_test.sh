#!/usr/bin/env bash
# Rad pod ograničenjem virtualne memorije (§15, korak 11c.6):
#   ulimit_test.sh <lusql binarka> <LUSQL_SANITIZE: ON|OFF> <CMAKE_SYSTEM_NAME>
#
# Trajna baza uz --pool 16 (64 KiB) i 50x više podataka (>= 3,2 MB tablica) mora se napuniti,
# upitati, izmijeniti i ponovno otvoriti pod `ulimit -v`, bez pada i bez greške.
#
# KADA SE POKREĆE (inače se uredno preskače, izlaz 77 = ctest SKIP, uz poruku):
#   - samo na Linuxu: RLIMIT_AS se na macOS-u ne provodi (ulimit -v se prihvati, ali ne vrijedi);
#   - samo kad je LUSQL_SANITIZE OFF: ASan rezervira golem virtualni prostor (shadow memorija,
#     terabajti VSZ), pa bi svaki smislen ulimit -v srušio proces već pri pokretanju, bez ikakve
#     veze s lusqlom. Zato koristi zaseban release build direktorij:
#       cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DLUSQL_SANITIZE=OFF
#       cmake --build build/release && ctest --test-dir build/release -R ulimit_pool
#
# Što test dokazuje, a što ne: granica je 128 MiB virtualne memorije, a podaci su ~4 MB. Ovo hvata
# nekontrolirani rast memorije (npr. kopiranje cijele tablice u RAM po upitu, curenje po retku),
# ali stroga granica "pool nikad ne prelazi 16 stranica" dokazuje se u big_data_test.cpp
# (maxResident <= 16), ne ovdje.
#
# LUSQL_ULIMIT_FORCE=1 preskače provjere platforme i sanitizera (samo za lokalni suhi prolaz
# logike skripte, npr. na macOS-u; tamo se ulimit -v ne provodi pa test ne dokazuje ništa).
set -u

if [ "$#" -ne 3 ]; then
  echo "usage: $0 <lusql binary> <LUSQL_SANITIZE ON|OFF> <system name>" >&2
  exit 2
fi
bin=$1
sanitize=$2
os=$3
force=${LUSQL_ULIMIT_FORCE:-0}

if [ "$force" != "1" ]; then
  if [ "$os" != "Linux" ]; then
    echo "SKIP ulimit_pool: platforma je '$os'; RLIMIT_AS (ulimit -v) se provodi samo na Linuxu"
    exit 77
  fi
  case "$sanitize" in
    OFF | off | FALSE | false | 0 | "")
      ;;
    *)
      echo "SKIP ulimit_pool: LUSQL_SANITIZE=$sanitize; ASan rezervira golem virtualni prostor pa je ulimit -v neupotrebljiv." \
        "Pokreni u release buildu s -DLUSQL_SANITIZE=OFF."
      exit 77
      ;;
  esac
fi

if [ ! -x "$bin" ]; then
  echo "binarka nije izvrsna: $bin" >&2
  exit 2
fi
bin=$(cd "$(dirname "$bin")" && pwd)/$(basename "$bin")

tmp=$(mktemp -d "${TMPDIR:-/tmp}/lusql-ulimit.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

limit_kb=131072 # 128 MiB
rows=20000      # ~200 B po retku => ~4 MB na disku, > 50 x (16 x 4096 B)
pad=$(printf 'a%.0s' $(seq 1 170))

# Skripta za punjenje: 200 naredbi INSERT po 100 redaka, pa izmjena, brisanje i upiti.
{
  echo "CREATE TABLE big (id INTEGER, grp INTEGER, txt TEXT);"
  echo "CREATE INDEX big_id ON big(id) USING BTREE;"
  echo "CREATE INDEX big_grp ON big(grp) USING HASH;"
  awk -v rows="$rows" -v pad="$pad" 'BEGIN {
    for (base = 0; base < rows; base += 100) {
      line = "INSERT INTO big VALUES ";
      for (i = base; i < base + 100; i++) {
        line = line (i > base ? "," : "") "(" i "," (i % 97) ",\x27" pad "\x27)";
      }
      print line ";";
    }
  }'
  echo "SELECT id FROM big WHERE id = 12345;"
  echo "SELECT id FROM big WHERE id >= 19995;"
  echo "UPDATE big SET grp = 0 WHERE id < 5000;"
  echo "DELETE FROM big WHERE grp = 1;"
  echo "SELECT id FROM big WHERE id = 12345 OR id = 12345;"
} >"$tmp/load.sql"

# Drugi prolaz: ponovno otvaranje iste baze (gradnja indeksa skeniranjem) uz isti mali pool.
{
  echo "SELECT id FROM big WHERE id = 19999;"
  echo "SELECT id FROM big WHERE id >= 19995;"
}  >"$tmp/reopen.sql"

# run <skripta> <izlaz>: pokreće lusql pod ograničenjem; izlazni kod 0 i nikakva "error:" linija.
run() {
  (
    if ! ulimit -v "$limit_kb"; then
      if [ "$force" = "1" ]; then
        echo "UPOZORENJE: ulimit -v nije podrzan; nastavljam bez ogranicenja (LUSQL_ULIMIT_FORCE)" >&2
      else
        echo "FAIL: ulimit -v $limit_kb nije moguce postaviti" >&2
        exit 3
      fi
    fi
    exec "$bin" --db "$tmp/db" --pool 16 "$1"
  ) >"$2" 2>&1
}

fail=0
check() { # check <opis> <uvjet: 0 = ok>
  if [ "$2" -eq 0 ]; then
    echo "PASS $1"
  else
    echo "FAIL $1"
    fail=1
  fi
}

run "$tmp/load.sql" "$tmp/load.out"
rc=$?
check "punjenje + izmjene pod ulimit -v $limit_kb, pool 16: izlazni kod 0 (dobiven $rc)" "$rc"
grep -q '^error' "$tmp/load.out"
check "punjenje: nema ni jedne greske u izlazu" $((1 - $? ))
grep -qx '12345' "$tmp/load.out"
check "punjenje: id = 12345 pronaden" "$?"
grep -q '^(5 rows)' "$tmp/load.out"
check "punjenje: raspon id >= 19995 daje 5 redaka" "$?"

# Datoteke tablica moraju biti barem 50x veće od poola (16 x 4096 B = 65536 B).
bytes=0
for f in "$tmp"/db/*.tbl; do
  [ -f "$f" ] && bytes=$((bytes + $(wc -c <"$f")))
done
[ "$bytes" -ge $((50 * 16 * 4096)) ]
check "podaci na disku ($bytes B) >= 50 x pool (3276800 B)" "$?"

run "$tmp/reopen.sql" "$tmp/reopen.out"
rc=$?
check "ponovno otvaranje pod ulimit -v, pool 16: izlazni kod 0 (dobiven $rc)" "$rc"
grep -q '^error' "$tmp/reopen.out"
check "ponovno otvaranje: nema ni jedne greske u izlazu" $((1 - $? ))
grep -qx '19999' "$tmp/reopen.out"
check "ponovno otvaranje: id = 19999 pronaden" "$?"

if [ "$fail" -ne 0 ]; then
  echo "--- load.out (zadnjih 20 redaka) ---"
  tail -n 20 "$tmp/load.out"
  echo "--- reopen.out (zadnjih 20 redaka) ---"
  tail -n 20 "$tmp/reopen.out"
  exit 1
fi
echo "ulimit_pool: OK"
