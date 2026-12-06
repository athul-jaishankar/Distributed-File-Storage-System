#!/usr/bin/env bash
# Runs the acceptance suite T01-T13 against the local Compose cluster and
# writes logs plus a summary under test-results/<timestamp>/.
#
#   tests/integration/run_all.sh              # host client (needs ./build)
#   CLIENT_MODE=docker tests/integration/run_all.sh   # client in a container
#   tests/integration/run_all.sh t06 t08      # only selected tests
set -uo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$REPO" || exit 1

STAMP="$(date -u +%Y%m%dT%H%M%SZ)"
export RESULTS_DIR="$REPO/test-results/$STAMP"
mkdir -p "$RESULTS_DIR"
ln -sfn "$STAMP" "$REPO/test-results/latest"
: > "$RESULTS_DIR/summary.txt"

if [[ "${CLIENT_MODE:-host}" == host && ! -x "$REPO/build/file-client" ]]; then
  echo "build/file-client not found. Build it (cmake --build build) or use CLIENT_MODE=docker." >&2
  exit 2
fi

echo "Starting cluster..."
docker compose up --build -d >"$RESULTS_DIR/compose-up.log" 2>&1 || { cat "$RESULTS_DIR/compose-up.log"; exit 2; }

{
  echo "date: $(date -u)"
  echo "host: $(uname -srm)"
  echo "cpu: $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2 | xargs)"
  echo "docker: $(docker --version)"
  echo "client mode: ${CLIENT_MODE:-host}"
} > "$RESULTS_DIR/environment.txt"

selected=("$@")
overall=0
for t in "$REPO"/tests/integration/t[0-9][0-9]_*.sh; do
  name="$(basename "$t" .sh)"
  if [[ ${#selected[@]} -gt 0 ]]; then
    match=0
    for s in "${selected[@]}"; do [[ "$name" == "$s"* ]] && match=1; done
    [[ $match -eq 0 ]] && continue
  fi
  echo "=== $name"
  TEST_NAME="$name" bash "$t"; rc=$?
  echo "$name exit=$rc" >> "$RESULTS_DIR/exit-codes.txt"
  [[ $rc -ne 0 ]] && overall=1
done

docker compose logs --no-color --timestamps > "$RESULTS_DIR/cluster.log" 2>&1
echo
echo "Results in $RESULTS_DIR"
awk '{printf "%-26s %3d passed %3d failed\n", $1, $2, $3}' "$RESULTS_DIR/summary.txt"
exit $overall
