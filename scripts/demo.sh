#!/usr/bin/env bash
# Scripted 5-10 minute demo: healthy upload, three copies, primary failure,
# replica download, corruption detection, persistence across restart.
# Press Enter between steps.  Uses the host client by default
# (CLIENT_MODE=docker to run the CLI in a container).
TEST_NAME=demo
source "$(dirname "$0")/../tests/integration/lib.sh"

step() { echo; echo "==== $*"; read -r -p "(press Enter) " _; }
show() { echo "$OUT"; }

step "1. Start the cluster and check health"
docker compose up --build -d
wait_healthy; client health; show

step "2. Upload a 5 MiB file"
make_file demo.bin 5242880 >/dev/null
KEY="demo/report-$(date +%s).bin"
client upload "$(cpath demo.bin)" --key "$KEY"; show
read -r P R1 R2 <<<"$(owners_of "$KEY")"

step "3. Show the three copies (Stat on every owner + files on disk)"
client stat "$KEY"; show
for n in $P $R1 $R2; do
  echo "--- $(service_of "$n"):"
  docker compose exec -T "$(service_of "$n")" ls -l "/data/objects/$(key_digest "$KEY")/"
done

step "4. Stop the primary ($P) and download from a replica"
docker compose stop "$(service_of "$P")"
rm -f "${WORK:?}/demo.out"
client download "$KEY" --output "$(cpath demo.out)"; show
cmp "$WORK/demo.bin" "$WORK/demo.out" && echo "bytes identical"
docker compose start "$(service_of "$P")"; wait_healthy

step "5. Corrupt the primary's copy; the client detects it and uses a replica"
docker compose exec -T "$(service_of "$P")" sh -c \
  "printf 'XXXX' | dd of=/data/objects/$(key_digest "$KEY")/data.bin bs=1 seek=100 conv=notrunc"
rm -f "${WORK:?}/demo.out"
client download "$KEY" --output "$(cpath demo.out)"; show
client stat "$KEY"; show

step "6. Repair by re-uploading identical bytes (idempotent)"
client upload "$(cpath demo.bin)" --key "$KEY"; show
client stat "$KEY"; show

step "7. Persistence: delete and recreate all containers (volumes kept)"
docker compose down
docker compose up -d
wait_healthy
rm -f "${WORK:?}/demo.out"
client download "$KEY" --output "$(cpath demo.out)"; show
cmp "$WORK/demo.bin" "$WORK/demo.out" && echo "bytes identical after restart"
echo; echo "Demo complete."
