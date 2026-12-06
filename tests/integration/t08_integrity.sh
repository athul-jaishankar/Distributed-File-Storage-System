#!/usr/bin/env bash
# T08 Integrity: corrupt one stored copy -> client rejects it and uses a healthy
# replica. Corrupt all copies -> no output published. Identical re-upload repairs.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

corrupt() {  # corrupt <node> <key>: overwrite the first byte in place
  compose exec -T "$(service_of "$1")" sh -c \
    "printf 'X' | dd of='$(object_path "$2")' bs=1 seek=0 conv=notrunc 2>/dev/null" >>"$LOG" 2>&1
}

f="$(make_file t08.bin 500000)"
printf 'A' | dd of="$f" bs=1 seek=0 conv=notrunc 2>/dev/null   # first byte is not 'X'
k="$(unique_key integrity/doc)"
expect_rc 0 "upload" -- client upload "$(cpath t08.bin)" --key "$k"
read -r P R1 R2 <<<"$(owners_of "$k")"

corrupt "$P" "$k"
rm -f "${WORK:?}/t08-a.out"
expect_rc 0 "download with corrupted primary $P" -- client download "$k" --output "$(cpath t08-a.out)"
check "primary attempt reported DATA_LOSS" bash -c 'echo "$0" | grep -q "^attempt $1: DATA_LOSS"' "$OUT" "$P"
check "served by healthy replica $R1" test "$(field 'served by')" == "$R1"
check "bytes identical to original" same_file "$f" "$WORK/t08-a.out"
expect_rc 5 "stat flags the corrupt copy" -- client stat "$k"

corrupt "$R1" "$k"
corrupt "$R2" "$k"
rm -f "${WORK:?}/t08-b.out"
expect_rc 5 "download with all copies corrupted fails with integrity error" -- \
  client download "$k" --output "$(cpath t08-b.out)"
check "no final output published" test ! -e "$WORK/t08-b.out"
check "no partial temp file left" bash -c '! ls -A "$0" | grep -q "^\.t08-b\.out\.dfs-"' "$WORK"

expect_rc 0 "re-upload of identical bytes repairs all owners" -- client upload "$(cpath t08.bin)" --key "$k"
expect_rc 0 "stat after repair" -- client stat "$k"
finish
