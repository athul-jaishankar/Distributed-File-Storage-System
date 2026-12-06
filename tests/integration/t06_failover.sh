#!/usr/bin/env bash
# T06 Failover: stop the primary, then a second owner; download still succeeds
# from the remaining valid replica. Nodes restored afterwards.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f="$(make_file t06.bin 1500000)"
k="$(unique_key failover/doc)"
expect_rc 0 "upload" -- client upload "$(cpath t06.bin)" --key "$k"
read -r P R1 R2 <<<"$(owners_of "$k")"
log "owners: primary=$P replicas=$R1,$R2"
new_key="$(key_with_primary "$R2" failover/new)"

compose stop "$(service_of "$P")" >>"$LOG" 2>&1
rm -f "${WORK:?}/t06-a.out"
expect_rc 0 "download with primary $P stopped" -- client download "$k" --output "$(cpath t06-a.out)"
check "served by first replica $R1" test "$(field 'served by')" == "$R1"
check "bytes identical" same_file "$f" "$WORK/t06-a.out"

compose stop "$(service_of "$R1")" >>"$LOG" 2>&1
rm -f "${WORK:?}/t06-b.out"
expect_rc 0 "download with $P and $R1 stopped" -- client download "$k" --output "$(cpath t06-b.out)"
check "served by last replica $R2" test "$(field 'served by')" == "$R2"
check "bytes identical" same_file "$f" "$WORK/t06-b.out"

expect_rc 4 "new upload not confirmed while owners are down (no write failover)" -- \
  client upload "$(cpath t06.bin)" --key "$new_key"

compose start "$(service_of "$P")" "$(service_of "$R1")" >>"$LOG" 2>&1
wait_healthy
expect_rc 0 "stat after restore" -- client stat "$k"
finish
