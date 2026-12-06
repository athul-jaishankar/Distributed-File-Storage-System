#!/usr/bin/env bash
# T09 Interrupted stream: kill a client, then a server, mid-transfer. No
# incomplete object is ever served, temporary files are cleaned, and a retry
# succeeds.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f="$(make_file t09.bin 104857600)"

tmp_count() {  # number of entries in a node's /data/tmp
  compose exec -T "$(service_of "$1")" sh -c 'ls -A /data/tmp | wc -l' 2>>"$LOG" | tr -d ' \r'
}

start_upload_bg() {  # start_upload_bg <key>; sets BG_PID
  if [[ "$CLIENT_MODE" == docker ]]; then
    compose run --rm -T --name dfs-t09-client --user "$(id -u):$(id -g)" client \
      upload "$(cpath t09.bin)" --key "$1" --config /etc/dfs/cluster.json >>"$LOG" 2>&1 &
  else
    "$CLIENT_BIN" upload "$(cpath t09.bin)" --key "$1" --config "$HOST_CONFIG" >>"$LOG" 2>&1 &
  fi
  BG_PID=$!
}

kill_client() {
  if [[ "$CLIENT_MODE" == docker ]]; then docker kill dfs-t09-client >>"$LOG" 2>&1; fi
  kill -9 "$BG_PID" 2>/dev/null
  wait "$BG_PID" 2>/dev/null
}

# ---- (a) kill the client mid-upload
interrupted=0
for delay in 0.3 0.15 0.05; do
  k="$(unique_key interrupted/client)"
  P="$(owners_of "$k" | cut -d' ' -f1)"
  start_upload_bg "$k"
  sleep "$delay"
  if kill -0 "$BG_PID" 2>/dev/null; then
    kill_client
    interrupted=1
    break
  fi
  wait "$BG_PID"
  log "upload finished before ${delay}s; retrying with a shorter delay"
done
if [[ "$interrupted" -eq 1 ]]; then
  sleep 3   # let the server observe the cancellation and clean up
  expect_rc 6 "no object visible on any owner after client kill" -- client stat "$k"
  check "primary $P temp directory cleaned" test "$(tmp_count "$P")" == "0"
  expect_rc 0 "retry upload after client kill" -- client upload "$(cpath t09.bin)" --key "$k"
  expect_rc 0 "three verified copies after retry" -- client stat "$k"
else
  fail "could not interrupt the client: transfer completes faster than 0.05 s (inconclusive)"
fi

# ---- (b) kill the primary server mid-upload
k="$(unique_key interrupted/server)"
P="$(owners_of "$k" | cut -d' ' -f1)"
start_upload_bg "$k"
sleep 0.2
compose kill -s KILL "$(service_of "$P")" >>"$LOG" 2>&1
wait "$BG_PID"; rc=$?
check "client reports failure when primary dies (exit $rc)" test "$rc" -ne 0
compose start "$(service_of "$P")" >>"$LOG" 2>&1
wait_healthy || exit 1
check "restarted primary removed abandoned temp files" test "$(tmp_count "$P")" == "0"
compose logs --no-color "$(service_of "$P")" 2>/dev/null | grep 'op=startup' | tail -1 >>"$LOG"
client stat "$k"; rc=$?
check "no incomplete object served (stat exit $rc is 6 or 4, not 0)" test "$rc" -ne 0
expect_rc 0 "retry upload after server kill" -- client upload "$(cpath t09.bin)" --key "$k"
rm -f "${WORK:?}/t09.bin"
finish
