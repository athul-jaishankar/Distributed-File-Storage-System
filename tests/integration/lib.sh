#!/usr/bin/env bash
# Shared helpers for the acceptance tests (T01-T13).
#
# Two ways to run the CLI:
#   CLIENT_MODE=host   (default) uses ./build/file-client + config/cluster.host.json
#   CLIENT_MODE=docker uses `docker compose run client` + the container config,
#                      so the host needs only Docker.
# Files the client reads/writes live in ./work (mounted at /work in docker mode).

set -uo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CLIENT_MODE="${CLIENT_MODE:-host}"
CLIENT_BIN="${CLIENT_BIN:-$REPO/build/file-client}"
PROBE_BIN="${PROBE_BIN:-$REPO/build/protocol-probe}"
HOST_CONFIG="${HOST_CONFIG:-$REPO/config/cluster.host.json}"
WORK="$REPO/work"
RESULTS_DIR="${RESULTS_DIR:-$REPO/test-results/latest}"
TEST_NAME="${TEST_NAME:-$(basename "${0%.sh}")}"
LOG="$RESULTS_DIR/$TEST_NAME.log"
PASS=0
FAIL=0

mkdir -p "$WORK" "$RESULTS_DIR"
: > "$LOG"
cd "$REPO" || exit 1

compose() { docker compose -f "$REPO/compose.yaml" "$@"; }

log() { echo "[$(date -u +%H:%M:%S)] $*" | tee -a "$LOG"; }

# Path of a work file as the client sees it.
cpath() {
  if [[ "$CLIENT_MODE" == docker ]]; then echo "/work/$1"; else echo "$WORK/$1"; fi
}

# Runs file-client; output goes to $OUT (and the log). Returns its exit code.
OUT=""
client() {
  local rc
  if [[ "$CLIENT_MODE" == docker ]]; then
    OUT="$(compose run --rm -T --user "$(id -u):$(id -g)" client "$@" --config /etc/dfs/cluster.json 2>&1)"
    rc=$?
  else
    OUT="$("$CLIENT_BIN" "$@" --config "$HOST_CONFIG" 2>&1)"
    rc=$?
  fi
  { echo "\$ file-client $* -> exit $rc"; echo "$OUT" | sed 's/^/    /'; } >> "$LOG"
  return $rc
}

# Like client() but with no --config appended (for T01 usage checks).
client_raw() {
  local rc
  if [[ "$CLIENT_MODE" == docker ]]; then
    OUT="$(compose run --rm -T --user "$(id -u):$(id -g)" client "$@" 2>&1)"; rc=$?
  else
    OUT="$("$CLIENT_BIN" "$@" 2>&1)"; rc=$?
  fi
  { echo "\$ file-client $* -> exit $rc"; echo "$OUT" | sed 's/^/    /'; } >> "$LOG"
  return $rc
}

pass() { PASS=$((PASS + 1)); log "PASS: $*"; }
fail() { FAIL=$((FAIL + 1)); log "FAIL: $*"; }

# expect_rc <expected> <description> -- <command...>
expect_rc() {
  local want="$1" desc="$2"; shift 3
  "$@"; local got=$?
  if [[ "$got" == "$want" ]]; then pass "$desc (exit $got)"; else fail "$desc (expected exit $want, got $got)"; fi
}

check() {  # check <description> <command...>
  local desc="$1"; shift
  if "$@"; then pass "$desc"; else fail "$desc"; fi
}

same_file() { cmp -s "$1" "$2"; }

# Deterministic pseudo-random file of N bytes (contains NUL bytes).
make_file() {  # make_file <name> <bytes>
  local path="$WORK/$1"
  if [[ "$2" -eq 0 ]]; then : > "$path"; else head -c "$2" /dev/urandom > "$path"; fi
  echo "$path"
}

field() {  # field <name> -> value of "name: value" from $OUT
  echo "$OUT" | sed -n "s/^$1: //p" | head -n1
}

owners_of() {  # owners_of <key> -> "A B C" (primary first)
  # The Python reference is instant; T02 separately proves it equals `locate`.
  if command -v python3 >/dev/null 2>&1; then
    python3 "$REPO/tests/reference/ring_reference.py" "$HOST_CONFIG" "$1" | cut -f2 | tr ',' ' '
  else
    client locate "$1" >/dev/null
    field owners | sed 's/ (primary)//; s/,//g'
  fi
}

service_of() { echo "node-$(echo "$1" | tr '[:upper:]' '[:lower:]')"; }

key_digest() { printf '%s' "$1" | sha256sum | cut -d' ' -f1; }

object_path() { echo "/data/objects/$(key_digest "$1")/data.bin"; }

# Returns a fresh unique key whose primary is <node>.
key_with_primary() {  # key_with_primary <node> <prefix>
  local i k
  for i in $(seq 1 500); do
    k="$2/$RANDOM$RANDOM/$i"
    if [[ "$(owners_of "$k" | cut -d' ' -f1)" == "$1" ]]; then echo "$k"; return 0; fi
  done
  return 1
}

unique_key() { echo "$1/$(date +%s%N)-$RANDOM"; }

wait_healthy() {  # wait until all nodes answer Health (max 60 s)
  local i
  for i in $(seq 1 60); do
    if client health >/dev/null 2>&1; then return 0; fi
    sleep 1
  done
  log "cluster did not become healthy"
  return 1
}

finish() {
  log "SUMMARY $TEST_NAME: $PASS passed, $FAIL failed"
  echo "$TEST_NAME $PASS $FAIL" >> "$RESULTS_DIR/summary.txt"
  [[ "$FAIL" -eq 0 ]]
}
