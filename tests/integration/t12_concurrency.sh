#!/usr/bin/env bash
# T12 Concurrent work: >= 5 simultaneous distinct-key transfers complete
# correctly; simultaneous same-key writes with different bytes are serialized
# (exactly one wins, the other gets ALREADY_EXISTS) and contents never mix.
source "$(dirname "$0")/lib.sh"
wait_healthy || exit 1

run_bg() {  # run_bg <logfile> <client args...>
  local lf="$1"; shift
  if [[ "$CLIENT_MODE" == docker ]]; then
    compose run --rm -T --user "$(id -u):$(id -g)" client "$@" --config /etc/dfs/cluster.json >"$lf" 2>&1 &
  else
    "$CLIENT_BIN" "$@" --config "$HOST_CONFIG" >"$lf" 2>&1 &
  fi
}

N=6
declare -a PIDS KEYS
for i in $(seq 1 $N); do
  make_file "t12-$i.bin" $((3000000 + i * 1000)) >/dev/null
  KEYS[$i]="$(unique_key "concurrent/$i")"
  run_bg "$WORK/t12-up-$i.log" upload "$(cpath "t12-$i.bin")" --key "${KEYS[$i]}"
  PIDS[$i]=$!
done
for i in $(seq 1 $N); do
  wait "${PIDS[$i]}"; rc=$?
  cat "$WORK/t12-up-$i.log" >>"$LOG"
  check "concurrent upload $i (exit $rc)" test "$rc" -eq 0
done
for i in $(seq 1 $N); do
  rm -f "${WORK:?}/t12-$i.out"
  run_bg "$WORK/t12-down-$i.log" download "${KEYS[$i]}" --output "$(cpath "t12-$i.out")"
  PIDS[$i]=$!
done
for i in $(seq 1 $N); do
  wait "${PIDS[$i]}"; rc=$?
  check "concurrent download $i (exit $rc) identical" bash -c "[[ $rc -eq 0 ]] && cmp -s '$WORK/t12-$i.bin' '$WORK/t12-$i.out'"
done

# Same key, different contents, at the same time.
make_file t12-x.bin 20000000 >/dev/null
make_file t12-y.bin 20000000 >/dev/null
k="$(unique_key concurrent/same)"
run_bg "$WORK/t12-x.log" upload "$(cpath t12-x.bin)" --key "$k"; px=$!
run_bg "$WORK/t12-y.log" upload "$(cpath t12-y.bin)" --key "$k"; py=$!
wait "$px"; rx=$?
wait "$py"; ry=$?
cat "$WORK/t12-x.log" "$WORK/t12-y.log" >>"$LOG"
codes="$(printf '%s\n%s\n' "$rx" "$ry" | sort | tr '\n' ' ')"
check "same-key race: one success, one conflict (exits: $codes)" test "$codes" == "0 7 "
rm -f "${WORK:?}/t12-same.out"
expect_rc 0 "download race winner" -- client download "$k" --output "$(cpath t12-same.out)"
check "stored bytes equal exactly one writer's file (no mixing)" bash -c \
  "cmp -s '$WORK/t12-x.bin' '$WORK/t12-same.out' || cmp -s '$WORK/t12-y.bin' '$WORK/t12-same.out'"
expect_rc 0 "three consistent copies of the winner" -- client stat "$k"
finish
