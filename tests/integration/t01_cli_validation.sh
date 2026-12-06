#!/usr/bin/env bash
# T01 CLI validation: bad arguments, config, key, input and output fail clearly
# and change no files. Needs no running cluster.
source "$(dirname "$0")/lib.sh"

GOOD="$(make_file t01-input.bin 1000)"
echo '{ "ring_version": ' > "$WORK/t01-bad.json"
cat > "$WORK/t01-two-nodes.json" <<'JSON'
{"ring_version":"v1","replication_factor":3,"nodes":[{"id":"A","endpoint":"localhost:1"},{"id":"B","endpoint":"localhost:2"}]}
JSON
mkdir -p "$WORK/t01-dir"
echo "precious" > "$WORK/t01-existing.out"
BEFORE="$(sha256sum "$WORK/t01-existing.out")"

expect_rc 2 "no arguments"                -- client_raw
expect_rc 0 "--help"                      -- client_raw --help
expect_rc 2 "unknown command"             -- client frobnicate
expect_rc 2 "unknown option"              -- client health --verbose
expect_rc 2 "upload without --key"        -- client upload "$(cpath t01-input.bin)"
expect_rc 2 "upload without file"         -- client upload --key k
expect_rc 2 "missing --config"            -- client_raw locate somekey
expect_rc 2 "download without --output"   -- client download somekey
expect_rc 2 "malformed config JSON"       -- client_raw locate k --config "$(cpath t01-bad.json)"
expect_rc 2 "config with two nodes"       -- client_raw locate k --config "$(cpath t01-two-nodes.json)"
expect_rc 2 "missing config file"         -- client_raw locate k --config "$(cpath does-not-exist.json)"
expect_rc 2 "absolute key"                -- client upload "$(cpath t01-input.bin)" --key /etc/passwd
expect_rc 2 "dot-dot key"                 -- client upload "$(cpath t01-input.bin)" --key a/../b
expect_rc 2 "empty key"                   -- client upload "$(cpath t01-input.bin)" --key ""
expect_rc 2 "key over 512 bytes"          -- client locate "$(head -c 513 /dev/zero | tr '\0' k)"
expect_rc 2 "key with control character"  -- client locate "$(printf 'a\tb')"
expect_rc 3 "nonexistent input"           -- client upload "$(cpath nope.bin)" --key k
expect_rc 3 "directory as input"          -- client upload "$(cpath t01-dir)" --key k
if [[ "$(id -u)" != 0 ]]; then
  cp "$GOOD" "$WORK/t01-unreadable.bin"; chmod 000 "$WORK/t01-unreadable.bin"
  expect_rc 3 "unreadable input"          -- client upload "$(cpath t01-unreadable.bin)" --key k
  chmod 600 "$WORK/t01-unreadable.bin"
fi
expect_rc 3 "existing output without --force" -- client download anykey --output "$(cpath t01-existing.out)"
expect_rc 3 "output directory missing"    -- client download anykey --output "$(cpath no/such/dir/out.bin)"
check "existing output unchanged" test "$BEFORE" == "$(sha256sum "$WORK/t01-existing.out")"
check "no stray temp files in work dir" bash -c "! ls -A '$WORK' | grep -q '\.dfs-.*\.part$'"
finish
