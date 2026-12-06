#!/usr/bin/env bash
# T11 Protocol defenses: every node rejects data-before-metadata, repeated
# metadata, empty/oversize chunks, oversize files, wrong/malformed checksums,
# short/long streams, wrong ring version, wrong role and bad keys, with the
# specified gRPC status and nothing published.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

for n in A B C; do
  if [[ "$CLIENT_MODE" == docker ]]; then
    OUT="$(compose run --rm -T --entrypoint protocol-probe client --config /etc/dfs/cluster.json --node "$n" 2>&1)"; rc=$?
  else
    OUT="$("$PROBE_BIN" --config "$HOST_CONFIG" --node "$n" 2>&1)"; rc=$?
  fi
  echo "$OUT" >>"$LOG"
  check "node $n: $(echo "$OUT" | tail -1)" test "$rc" -eq 0
done
finish
