# Test results report

Maps acceptance tests T01–T13 to automated evidence. **Status values are
honest:** "Passed" means the evidence was produced by an actual run, and
"To run" means the automation exists but hasn't been executed against a live
cluster yet. After running `tests/integration/run_all.sh`, replace "To run"
with the outcome and attach `test-results/<timestamp>/` (logs, exit codes,
`summary.txt`, `cluster.log`).

## 1. What has been executed

Unit and cross-implementation tests: **37 unit tests + 1 reference check, all passing.**

```
Environment: Ubuntu 24.04, g++ 13.3.0, CMake 3.28.3, OpenSSL 3.0.13
$ cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure
100% tests passed, 0 tests failed out of 11      (10 unit suites + reference.ring_vectors)
$ ./build/unit_tests
37 tests, 0 failed
```

The same 37 tests also pass under AddressSanitizer + UndefinedBehaviorSanitizer
and under ThreadSanitizer (`-fsanitize=address,undefined` / `-fsanitize=thread`),
with no reports.

The gRPC layer (`src/server`, `src/client/client_ops.cpp`,
`src/common/rpc_util.cpp`, `tests/tools/protocol_probe.cpp`) was type-checked
against the gRPC C++ API but **not yet compiled against a real gRPC
installation or run**. The first `docker compose up --build` compiles it,
and the image build also runs the unit tests. Record the first successful
image build here: ______

## 2. Acceptance matrix

| Test | Automated by | Unit-level evidence (executed) | Cluster status |
|---|---|---|---|
| T01 CLI validation | `tests/integration/t01_cli_validation.sh` | `Cli.ParsesAllCommands`, `Cli.RejectsBadArguments`, `Key.RejectsInvalidKeys`, `Config.RejectsBadConfigs`, `Fs.PublishFileRespectsForce` | To run |
| T02 Placement | `t02_placement.sh` (C++ `locate` vs Python for 60 keys + live upload) | `Ring.MatchesReferenceVectors`, `Ring.WrapAround`, `Ring.ExactTokenMatchUsesThatToken`, `Ring.AlwaysThreeDistinctOwners`, `Ring.PlacementIgnoresEndpoints`, `reference.ring_vectors` | To run |
| T03 File types | `t03_file_types.sh` (empty, text, NUL binary, 1 B, 64 KiB, 64 KiB+1, 100 MiB, 100 MiB+1 rejected) | `Stream.AcceptsWellFormedStreams` (0, 1, 64 KiB, 64 KiB+1, 300 KB with NULs), `Store.EmptyFileSupported` | To run |
| T04 Replication | `t04_replication.sh` (`stat` + `sha256sum` inside each owner container) | — | To run |
| T05 Persistence | `t05_persistence.sh` (`down` without `-v`, `up`, `--force-recreate`) | `Store.AbandonedWriteIsInvisibleAndCleanedAtStartup` | To run |
| T06 Failover | `t06_failover.sh` (stop primary, then second owner) | — | To run |
| T07 Failed upload | `t07_failed_upload.sh` | `Store.IdempotentSameContentConflictOnDifferent` | To run |
| T08 Integrity | `t08_integrity.sh` (corrupt one copy, then all, then repair) | `Store.CorruptionDetectedAndRepairedByVerifiedRewrite`, `Store.MetadataKeyMismatchIsDataLoss`, `Stream.RejectsProtocolViolations` (wrong checksum) | To run |
| T09 Interrupted stream | `t09_interrupted.sh` (kill client; kill primary) | `Store.AbandonedWriteIsInvisibleAndCleanedAtStartup`, `Stream.RejectsProtocolViolations` (short stream) | To run |
| T10 Conflict/retry | `t10_conflict.sh` | `Store.IdempotentSameContentConflictOnDifferent`, `Store.CommitDetectsConflictEvenWithoutPrecheck` | To run |
| T11 Protocol defenses | `t11_protocol.sh` → `protocol-probe` (16 malformed-stream cases per node, checks status + nothing visible) | `Stream.RejectsProtocolViolations` (all 13 grammar cases), `Stream.SinkErrorPropagates` | To run |
| T12 Concurrent work | `t12_concurrency.sh` (6 parallel distinct-key uploads/downloads; same-key race) | `Store.ConcurrentDistinctAndSameKeyWrites` (8 distinct + 8 same-key writers, under TSan), `Concurrency.KeyLockSerializesSameKey`, `Concurrency.TransferLimiterBounds` | To run |
| T13 Failure visibility | `t13_failure_visibility.sh` (all owners down; 8 MiB tmpfs full disk via `compose.fulldisk.yaml`) | `Stream.SinkErrorPropagates` (disk-full status propagation), `Concurrency.SuspicionAfterThreeFailures` | To run |

## 3. Performance

Run `tests/perf/perf.sh` (host client measures peak RSS with `/usr/bin/time`).
It writes `test-results/perf-<timestamp>.md`. Paste the table here:

| Size | Operation | Median time (s) | Throughput (MiB/s) | Client peak RSS (MiB) |
|---:|---|---:|---:|---:|
| 1 MiB | upload | | | |
| 1 MiB | download | | | |
| 10 MiB | upload | | | |
| 10 MiB | download | | | |
| 100 MiB | upload | | | |
| 100 MiB | download | | | |

Machine: ______ (CPU, RAM, disk, OS, Docker version)

What to check: client RSS should stay roughly constant from 1 to 100 MiB,
because all transfers use fixed 64 KiB buffers. Report the numbers you
measure rather than a target throughput.

## 4. Unimplemented / partial requirements

| Requirement | Status |
|---|---|
| AWS EC2 milestone | Runbook, per-node compose file and config template in `deploy/aws/`. Needs a cloud account to execute. |
| Optional extensions (scaling/migration, automatic repair, write failover, TLS, auth) | Not implemented (out of core scope). Manual repair is available via identical re-upload. |
| Cancelling in-flight replica transfers when the client cancels an upload | Not propagated. Replica transfers finish or hit their own deadline (harmless, since content is immutable). |
