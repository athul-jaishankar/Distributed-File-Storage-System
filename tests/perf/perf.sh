#!/usr/bin/env bash
# Performance evidence: 1, 10 and 100 MiB uploads/downloads with elapsed time,
# throughput and peak memory. Writes test-results/perf-<timestamp>.md.
#
#   tests/perf/perf.sh            # host client: also measures client peak RSS
#   CLIENT_MODE=docker tests/perf/perf.sh
#
# Report what you measure on YOUR machine; do not promise a fixed throughput.
source "$(dirname "$0")/../integration/lib.sh"
wait_healthy || exit 1

OUTFILE="$REPO/test-results/perf-$(date -u +%Y%m%dT%H%M%SZ).md"
REPEATS="${REPEATS:-3}"
HAVE_TIME=0
[[ "$CLIENT_MODE" == host && -x /usr/bin/time ]] && HAVE_TIME=1

server_peak() {  # cgroup v2 memory.peak of a node container (bytes), or n/a
  compose exec -T "$1" sh -c 'cat /sys/fs/cgroup/memory.peak 2>/dev/null || echo n/a' 2>/dev/null | tr -d '\r'
}

timed() {  # timed <args...>  -> sets SECS and RSS_KB
  local start end tf
  tf="$(mktemp)"
  start=$(date +%s.%N)
  if [[ $HAVE_TIME -eq 1 ]]; then
    /usr/bin/time -f '%M' -o "$tf" "$CLIENT_BIN" "$@" --config "$HOST_CONFIG" >>"$LOG" 2>&1
  else
    client "$@" >/dev/null
  fi
  end=$(date +%s.%N)
  SECS=$(awk -v a="$start" -v b="$end" 'BEGIN{printf "%.4f", b-a}')
  RSS_KB=$([[ $HAVE_TIME -eq 1 ]] && cat "$tf" || echo n/a)
  rm -f "$tf"
}

{
  echo "# Performance measurements"
  echo
  echo "- Date: $(date -u)"
  echo "- Machine: $(uname -srm); CPU: $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2 | xargs); RAM: $(free -h 2>/dev/null | awk '/Mem:/{print $2}')"
  echo "- Docker: $(docker --version)"
  echo "- Client mode: $CLIENT_MODE; repeats per size: $REPEATS (median reported)"
  echo "- Wall time includes client start-up and SHA-256 hashing of the input."
  echo
  echo "| Size | Operation | Median time (s) | Throughput (MiB/s) | Client peak RSS (MiB) |"
  echo "|---:|---|---:|---:|---:|"
} > "$OUTFILE"

for mib in 1 10 100; do
  make_file "perf-$mib.bin" $((mib * 1048576)) >/dev/null
  for op in upload download; do
    times=(); rss=()
    for r in $(seq 1 "$REPEATS"); do
      if [[ $op == upload ]]; then
        key="$(unique_key "perf/$mib")"; LASTKEY="$key"
        timed upload "$(cpath "perf-$mib.bin")" --key "$key"
      else
        rm -f "${WORK:?}/perf-$mib.out"
        timed download "$LASTKEY" --output "$(cpath "perf-$mib.out")"
      fi
      times+=("$SECS"); rss+=("$RSS_KB")
    done
    med=$(printf '%s\n' "${times[@]}" | sort -g | awk '{a[NR]=$1} END{print a[int((NR+1)/2)]}')
    thr=$(awk -v m="$mib" -v t="$med" 'BEGIN{printf "%.4f", m/t}')
    maxrss=$(printf '%s\n' "${rss[@]}" | sort -g | tail -1)
    [[ "$maxrss" != n/a ]] && maxrss=$(awk -v k="$maxrss" 'BEGIN{printf "%.4f", k/1024}')
    printf '| %d MiB | %s | %.3f | %.1f | %s |\n' "$mib" "$op" "$med" "$thr" \
      "$([[ "$maxrss" == n/a ]] && echo n/a || printf '%.1f' "$maxrss")" >> "$OUTFILE"
  done
  rm -f "${WORK:?}/perf-$mib.bin" "${WORK:?}/perf-$mib.out"
done

{
  echo
  echo "Server container peak memory (cgroup memory.peak, includes page cache):"
  echo
  for s in node-a node-b node-c; do echo "- $s: $(server_peak "$s") bytes"; done
  echo
  echo "Expectation to verify: client RSS stays roughly flat from 1 MiB to 100 MiB"
  echo "because transfers use fixed 64 KiB buffers (memory does not grow with file size)."
} >> "$OUTFILE"

cat "$OUTFILE"
echo "Saved to $OUTFILE"
