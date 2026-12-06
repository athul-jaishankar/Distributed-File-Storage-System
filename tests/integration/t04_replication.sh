#!/usr/bin/env bash
# T04 Replication: after upload, Stat and direct on-disk reads show matching
# size and checksum on all three owners.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

f="$(make_file t04.bin 300000)"
want="$(sha256sum "$f" | cut -d' ' -f1)"
k="$(unique_key replication/doc)"
expect_rc 0 "upload" -- client upload "$(cpath t04.bin)" --key "$k"
check "three acknowledged replicas" bash -c 'echo "$0" | grep -q "^acknowledged replicas: 3"' "$OUT"
expect_rc 0 "stat: all owners verified and consistent" -- client stat "$k"
for n in $(owners_of "$k"); do
  svc="$(service_of "$n")"
  got="$(compose exec -T "$svc" sha256sum "$(object_path "$k")" 2>>"$LOG" | cut -d' ' -f1)"
  check "direct read on $n ($svc) matches checksum" test "$got" == "$want"
done
finish
