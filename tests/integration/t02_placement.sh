#!/usr/bin/env bash
# T02 Placement: `file-client locate` (C++) agrees with the independent Python
# reference for many keys, always three distinct owners; servers accept an
# upload only at the primary the client computed (see also T11 probe).
source "$(dirname "$0")/lib.sh"

mismatch=0
for i in $(seq 1 60); do
  k="placement/key-$i"
  client locate "$k" >/dev/null
  cxx="$(field owners | sed 's/ (primary)//; s/,//g')"
  py="$(python3 "$REPO/tests/reference/ring_reference.py" "$HOST_CONFIG" "$k" | cut -f2 | tr ',' ' ')"
  distinct="$(echo "$cxx" | tr ' ' '\n' | sort -u | wc -l)"
  if [[ "$cxx" != "$py" || "$distinct" -ne 3 ]]; then
    mismatch=$((mismatch + 1)); log "mismatch $k: c++='$cxx' py='$py'"
  fi
done
check "60 keys: C++ locate == Python reference, 3 distinct owners" test "$mismatch" -eq 0

# Fixed vectors also embedded in the unit tests.
client locate reports/report.pdf >/dev/null
check "vector reports/report.pdf -> B, C, A" test "$(field owners)" == "B (primary), C, A"
client locate wrap/29 >/dev/null
check "wraparound vector wrap/29 -> C, A, B" test "$(field owners)" == "C (primary), A, B"

# Server-side agreement: an upload succeeds only via the computed primary.
wait_healthy || exit 1
make_file t02.bin 5000 >/dev/null
expect_rc 0 "upload accepted by computed primary" -- client upload "$(cpath t02.bin)" --key "$(unique_key placement/live)"
finish
