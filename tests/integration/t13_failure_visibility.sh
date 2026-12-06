#!/usr/bin/env bash
# T13 Failure visibility: all owners down -> bounded failure with per-node
# errors. Full disk -> clear failure and no partially published object.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

# ---- all owners unavailable
make_file t13.bin 100000 >/dev/null
k="$(unique_key visibility/doc)"
expect_rc 0 "upload" -- client upload "$(cpath t13.bin)" --key "$k"
compose stop node-a node-b node-c >>"$LOG" 2>&1
start=$(date +%s)
rm -f "${WORK:?}/t13.out"
expect_rc 4 "download with every owner down" -- client download "$k" --output "$(cpath t13.out)"
elapsed=$(( $(date +%s) - start ))
attempts="$(echo "$OUT" | grep -c '^attempt ')"
check "one error line per owner ($attempts)" test "$attempts" -eq 3
check "failure is bounded (${elapsed}s <= 200s)" test "$elapsed" -le 200
check "no output file published" test ! -e "$WORK/t13.out"
expect_rc 4 "health reports unreachable nodes" -- client health
compose start node-a node-b node-c >>"$LOG" 2>&1
wait_healthy || exit 1

# ---- full disk on node-a (8 MiB tmpfs via compose.fulldisk.yaml)
log "recreating node-a with an 8 MiB tmpfs at /data"
docker compose -f "$REPO/compose.yaml" -f "$REPO/compose.fulldisk.yaml" up -d node-a >>"$LOG" 2>&1
wait_healthy || exit 1
make_file t13-big.bin 20000000 >/dev/null
k="$(key_with_primary A visibility/fulldisk)"
expect_rc 4 "upload larger than node-a's free space fails" -- client upload "$(cpath t13-big.bin)" --key "$k"
check "error names RESOURCE_EXHAUSTED" bash -c 'echo "$0" | grep -q RESOURCE_EXHAUSTED' "$OUT"
objs="$(compose exec -T node-a sh -c "ls -A /data/objects | grep -c '$(key_digest "$k")'" 2>>"$LOG" | tr -d ' \r')"
check "no object published on node-a" test "${objs:-0}" == "0"
tmps="$(compose exec -T node-a sh -c 'ls -A /data/tmp | wc -l' 2>>"$LOG" | tr -d ' \r')"
check "no temp files left on node-a" test "$tmps" == "0"
log "restoring node-a with its named volume"
compose up -d node-a >>"$LOG" 2>&1
wait_healthy
rm -f "${WORK:?}/t13-big.bin"
finish
