#!/usr/bin/env bash
# T10 Conflict/retry: same key + same bytes accepted repeatedly; same key +
# different bytes rejected (exit 7) without modifying the stored content.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f1="$(make_file t10-v1.bin 250000)"
make_file t10-v2.bin 250000 >/dev/null
k="$(unique_key conflict/doc)"
expect_rc 0 "first upload" -- client upload "$(cpath t10-v1.bin)" --key "$k"
expect_rc 0 "identical re-upload (idempotent)" -- client upload "$(cpath t10-v1.bin)" --key "$k"
expect_rc 0 "identical re-upload again" -- client upload "$(cpath t10-v1.bin)" --key "$k"
expect_rc 7 "different bytes under same key rejected" -- client upload "$(cpath t10-v2.bin)" --key "$k"
check "reported as ALREADY_EXISTS" bash -c 'echo "$0" | grep -q ALREADY_EXISTS' "$OUT"
rm -f "${WORK:?}/t10.out"
expect_rc 0 "download" -- client download "$k" --output "$(cpath t10.out)"
check "stored content is still version 1" same_file "$f1" "$WORK/t10.out"
expect_rc 0 "all three copies unchanged" -- client stat "$k"
finish
