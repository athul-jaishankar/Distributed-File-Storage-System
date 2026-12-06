#!/usr/bin/env bash
# T07 Failed upload: with one replica stopped, upload does not report success.
# After restarting it, retrying identical content yields three copies.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f="$(make_file t07.bin 800000)"
k="$(unique_key failed-upload/doc)"
read -r P R1 R2 <<<"$(owners_of "$k")"
compose stop "$(service_of "$R2")" >>"$LOG" 2>&1
expect_rc 4 "upload with replica $R2 stopped is not confirmed" -- client upload "$(cpath t07.bin)" --key "$k"
check "status reported as UNAVAILABLE" bash -c 'echo "$0" | grep -q UNAVAILABLE' "$OUT"
check "no success line printed" bash -c '! echo "$0" | grep -q "^result: OK"' "$OUT"

compose start "$(service_of "$R2")" >>"$LOG" 2>&1
wait_healthy || exit 1
expect_rc 4 "stat before retry: $R2 is missing its copy" -- client stat "$k"
expect_rc 0 "retry identical upload" -- client upload "$(cpath t07.bin)" --key "$k"
expect_rc 0 "stat after retry: three verified copies" -- client stat "$k"
finish
