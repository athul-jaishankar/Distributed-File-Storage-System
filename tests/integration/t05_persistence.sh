#!/usr/bin/env bash
# T05 Persistence: replace containers WITHOUT deleting volumes; data survives.
# (Never use `down -v` here: it deletes the volumes on purpose.)
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f="$(make_file t05.bin 2000000)"
k="$(unique_key persistence/doc)"
expect_rc 0 "upload before restart" -- client upload "$(cpath t05.bin)" --key "$k"

log "docker compose down (no -v) + up: containers are deleted and recreated"
compose down >>"$LOG" 2>&1
compose up -d >>"$LOG" 2>&1
wait_healthy || exit 1
rm -f "${WORK:?}/t05.out"
expect_rc 0 "download after container replacement" -- client download "$k" --output "$(cpath t05.out)"
check "bytes identical" same_file "$f" "$WORK/t05.out"

log "force-recreate all containers"
compose up -d --force-recreate >>"$LOG" 2>&1
wait_healthy || exit 1
expect_rc 0 "stat after force-recreate: three verified copies" -- client stat "$k"
finish
