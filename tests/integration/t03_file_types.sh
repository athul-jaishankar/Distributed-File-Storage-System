#!/usr/bin/env bash
# T03 File types: empty, text, binary with NULs, 1 B, 64 KiB, 64 KiB+1, 100 MiB
# round-trip byte-for-byte; 100 MiB + 1 is rejected.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

: > "$WORK/t03-empty.bin"
printf 'hello\nplain text file\n' > "$WORK/t03-text.txt"
{ printf '\0\0\0binary\0'; head -c 4000 /dev/urandom; printf '\0'; } > "$WORK/t03-nul.bin"
make_file t03-1b.bin 1 >/dev/null
make_file t03-64k.bin 65536 >/dev/null
make_file t03-64k1.bin 65537 >/dev/null
make_file t03-100m.bin 104857600 >/dev/null

for name in t03-empty.bin t03-text.txt t03-nul.bin t03-1b.bin t03-64k.bin t03-64k1.bin t03-100m.bin; do
  k="$(unique_key "types/$name")"
  rm -f "${WORK:?}/${name:?}.out"
  expect_rc 0 "upload $name" -- client upload "$(cpath "$name")" --key "$k"
  expect_rc 0 "download $name" -- client download "$k" --output "$(cpath "$name.out")"
  check "$name identical after round trip" same_file "$WORK/$name" "$WORK/$name.out"
done

make_file t03-too-big.bin 104857601 >/dev/null
expect_rc 2 "100 MiB + 1 rejected by size limit" -- \
  client upload "$(cpath t03-too-big.bin)" --key "$(unique_key types/too-big)"
rm -f "${WORK:?}/t03-100m.bin" "${WORK:?}/t03-100m.bin.out" "${WORK:?}/t03-too-big.bin"
finish
