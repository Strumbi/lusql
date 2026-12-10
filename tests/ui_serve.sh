#!/usr/bin/env bash
# End-to-end web konzola (korak 12.1): ui_serve.sh <lusql binarka>
#   lusql --serve 0 ispisuje adresu, odgovara na HTTP preko /dev/tcp (bez curla), a SIGTERM i SIGINT
#   ga gase s izlaznim kodom 0. Drugi server na zauzetom portu i drugi proces nad istom --db daju 1.
set -u
bin=$1
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lusql-serve.XXXXXX")
fail=0
pids=()

cleanup() {
  exec 3<&- 2>/dev/null
  for p in "${pids[@]:-}"; do
    [ -n "$p" ] && kill -KILL "$p" 2>/dev/null
  done
  for p in "${pids[@]:-}"; do
    [ -n "$p" ] && wait "$p" 2>/dev/null
  done
  rm -rf "$tmp"
}
trap cleanup EXIT

ok() { echo "PASS $1"; }
bad() { echo "FAIL $1"; fail=1; }

# start_server <ime> [argumenti...]: pokrece lusql --serve u pozadini, ceka do 10 s na redak s
# adresom. Postavlja SRV_PID i SRV_PORT; vraca 1 ako adresa nije stigla.
start_server() {
  local name=$1
  shift
  "$bin" "$@" >"$tmp/$name.out" 2>"$tmp/$name.err" </dev/null &
  SRV_PID=$!
  pids+=("$SRV_PID")
  SRV_PORT=
  for _ in $(seq 1 100); do
    SRV_PORT=$(sed -n 's|^lusql web console: http://127.0.0.1:\([0-9][0-9]*\)/.*|\1|p' "$tmp/$name.out" | head -n 1)
    [ -n "$SRV_PORT" ] && return 0
    kill -0 "$SRV_PID" 2>/dev/null || return 1
    sleep 0.1
  done
  return 1
}

# http <port> <sirovi zahtjev s \r\n>: ispisuje cijeli odgovor.
http() {
  local port=$1 req=$2
  exec 3<>"/dev/tcp/127.0.0.1/$port" || return 1
  printf '%b' "$req" >&3
  cat <&3
  exec 3<&-
}

# wait_exit <pid>: ceka do 10 s da proces zavrsi; postavlja WAIT_RC.
wait_exit() {
  local pid=$1
  for _ in $(seq 1 100); do
    kill -0 "$pid" 2>/dev/null || break
    sleep 0.1
  done
  if kill -0 "$pid" 2>/dev/null; then
    WAIT_RC=hang
    kill -KILL "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
  else
    wait "$pid"
    WAIT_RC=$?
  fi
}

# ---------------------------------------------------------------- SIGTERM
if ! start_server a --serve 0; then
  bad "--serve 0 nije ispisao adresu: $(cat "$tmp/a.err")"
else
  ok "--serve 0 ispisuje adresu (port $SRV_PORT)"
  pidA=$SRV_PID
  portA=$SRV_PORT

  resp=$(http "$portA" "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
  case "$resp" in
    "HTTP/1.1 200 OK"*) ok "GET / -> 200" ;;
    *) bad "GET / nije 200: $resp" ;;
  esac
  [[ "$resp" == *"Content-Type: text/html"* ]] && ok "GET / je text/html" || bad "GET / nije text/html"

  # Tijelo GET / je ugradjeni frontend (a ne datoteka s diska): sadrzi sve id-eve.
  missing=
  for id in editor run explain file results tables plan stats; do
    [[ "$resp" == *"id=\"$id\""* ]] || missing="$missing $id"
  done
  [ -z "$missing" ] && ok "GET / tijelo sadrzi sve id-eve frontenda" || bad "GET / tijelu nedostaju id-evi:$missing"

  resp=$(http "$portA" "GET /nema HTTP/1.1\r\nHost: localhost:$portA\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 404 Not Found"* ]] && ok "GET /nema -> 404" || bad "GET /nema nije 404: $resp"

  resp=$(http "$portA" "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n")
  if [[ "$resp" == "HTTP/1.1 405 Method Not Allowed"* && "$resp" == *"Allow: GET"* ]]; then
    ok "POST / -> 405 s Allow: GET"
  else
    bad "POST / nije 405 s Allow: $resp"
  fi

  resp=$(http "$portA" "GET / HTTP/1.1\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 400 Bad Request"* ]] && ok "bez Host -> 400" || bad "bez Host nije 400: $resp"

  resp=$(http "$portA" "GET / HTTP/1.1\r\nHost: evil.com\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 403 Forbidden"* ]] && ok "Host: evil.com -> 403" || bad "tudji Host nije 403: $resp"

  resp=$(http "$portA" "POST / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 411 Length Required"* ]] && ok "POST bez Content-Length -> 411" || bad "POST bez CL nije 411: $resp"

  # Prazna konekcija (spekulativni preconnect) ne smije blokirati ni srusiti server.
  exec 3<>"/dev/tcp/127.0.0.1/$portA"
  exec 3<&-
  resp=$(http "$portA" "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 200 OK"* ]] && ok "server prezivi praznu konekciju" || bad "nakon prazne konekcije: $resp"

  # Drugi server na zauzetom portu -> 1.
  "$bin" --serve "$portA" >"$tmp/dup.out" 2>"$tmp/dup.err" </dev/null
  rc=$?
  if [ "$rc" -eq 1 ] && grep -q "cannot listen on 127.0.0.1:$portA: Address already in use" "$tmp/dup.err"; then
    ok "drugi --serve na zauzetom portu: 1"
  else
    bad "drugi --serve: kod $rc, stderr: $(cat "$tmp/dup.err")"
  fi

  kill -TERM "$pidA"
  wait_exit "$pidA"
  [ "$WAIT_RC" = 0 ] && ok "SIGTERM -> izlaz 0" || bad "SIGTERM: izlaz $WAIT_RC"
  [ -s "$tmp/a.err" ] && bad "stderr servera nije prazan: $(cat "$tmp/a.err")" || ok "stderr servera prazan"
  if [ "$(wc -l <"$tmp/a.out" | tr -d ' ')" = 1 ]; then
    ok "stdout servera je samo redak s adresom (nema logiranja po zahtjevu)"
  else
    bad "stdout servera: $(cat "$tmp/a.out")"
  fi
fi

# ---------------------------------------------------------------- SIGINT
if ! start_server b --serve 0; then
  bad "drugi --serve 0 nije ispisao adresu: $(cat "$tmp/b.err")"
else
  pidB=$SRV_PID
  kill -INT "$pidB"
  wait_exit "$pidB"
  [ "$WAIT_RC" = 0 ] && ok "SIGINT -> izlaz 0" || bad "SIGINT: izlaz $WAIT_RC"
fi

# ---------------------------------------------------------------- --db + flock
mkdir "$tmp/data"
if ! start_server c --serve 0 --db "$tmp/data/db"; then
  bad "--serve 0 --db nije ispisao adresu: $(cat "$tmp/c.err")"
else
  pidC=$SRV_PID
  printf 'CREATE TABLE t (a INTEGER);\n' >"$tmp/ok.sql"
  "$bin" --db "$tmp/data/db" "$tmp/ok.sql" >"$tmp/lock.out" 2>"$tmp/lock.err" </dev/null
  rc=$?
  if [ "$rc" -eq 1 ] && grep -q "is locked by another process" "$tmp/lock.err"; then
    ok "lusql --db dok server drzi bazu: 1"
  else
    bad "zakljucana baza: kod $rc, stderr: $(cat "$tmp/lock.err")"
  fi
  resp=$(http "$SRV_PORT" "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
  [[ "$resp" == "HTTP/1.1 200 OK"* ]] && ok "server s --db odgovara" || bad "server s --db: $resp"
  kill -TERM "$pidC"
  wait_exit "$pidC"
  [ "$WAIT_RC" = 0 ] && ok "SIGTERM nad --db serverom -> 0" || bad "SIGTERM --db: izlaz $WAIT_RC"
  # Nakon gasenja baza se opet otvara.
  "$bin" --db "$tmp/data/db" "$tmp/ok.sql" >"$tmp/re.out" 2>"$tmp/re.err" </dev/null
  rc=$?
  [ "$rc" -eq 0 ] && ok "nakon gasenja servera baza se opet otvara: 0" || bad "ponovno otvaranje: kod $rc, $(cat "$tmp/re.err")"
fi

exit $fail
