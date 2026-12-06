# Distributed File Storage System

A command-line application that uploads and retrieves binary files from a
cluster of three storage services. Placement uses consistent hashing with 64
virtual nodes per server; every file is stored on three distinct nodes; a
download falls back to a replica when the primary is unavailable or corrupt.

C++17 · gRPC · Protocol Buffers · OpenSSL SHA-256 · Docker Compose · (AWS EC2 milestone)

```
Laptop CLI --Upload-->  primary storage service --Replicate--> replica 1
                                                \--Replicate--> replica 2
Laptop CLI --Download--> primary, then replicas on failure
```

Contents: [Prerequisites](#prerequisites) · [Build](#build) · [Run the cluster](#run-the-cluster) ·
[CLI](#cli) · [Failure demo](#failure-demo) · [Exit codes](#exit-codes) · [Limits](#limits) ·
[Tests](#tests) · [Troubleshooting](#troubleshooting) · [Layout](#repository-layout) ·
docs: [architecture](docs/architecture.md), [decisions](docs/decisions.md),
[test report](docs/test-report.md), [design questions](docs/design-questions.md),
[team contributions](docs/team-contributions.md), [AWS](deploy/aws/README.md)

---

## Prerequisites

Pinned toolchain (what the Dockerfile uses — Ubuntu 24.04 "noble" packages):

| Dependency | Version | Ubuntu package |
|---|---|---|
| GCC | 13.x (any C++17 compiler) | `build-essential` |
| CMake | ≥ 3.16 (3.28 in image) | `cmake` |
| gRPC C++ + `grpc_cpp_plugin` | 1.51.x | `libgrpc++-dev`, `protobuf-compiler-grpc` |
| Protobuf + `protoc` | 3.21.x | `libprotobuf-dev`, `protobuf-compiler` |
| OpenSSL (EVP SHA-256) | 3.0.x | `libssl-dev` |
| Python 3 (reference ring + tests) | ≥ 3.8 | `python3` |
| Docker Engine + Compose v2 | ≥ 24 / ≥ 2.20 | docker.com |

The JSON parser and the unit-test harness are small in-tree files
(`src/common/json.*`, `tests/unit/mini_test.h`), so nothing is downloaded at
build time.

```bash
# Ubuntu 24.04 host
sudo apt-get install -y build-essential cmake pkg-config python3 libssl-dev \
  libgrpc++-dev libprotobuf-dev protobuf-compiler protobuf-compiler-grpc
# macOS (Homebrew): brew install cmake grpc protobuf openssl@3
#   then: cmake -S . -B build -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
```

You do **not** need gRPC on the host if you only use Docker: the image builds
everything, and `CLIENT_MODE=docker` runs the CLI inside the Compose network.

## Build

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Generated code (`storage.pb.*`, `storage.grpc.pb.*`) is produced by CMake into
`build/generated/` from `proto/storage.proto`; it is never committed or edited.

Without gRPC installed, CMake prints a warning and builds only the core
library and its unit tests (ring, hashing, stream grammar, storage, CLI
parsing). Pass `-DDFS_REQUIRE_GRPC=ON` to make a missing gRPC a hard error.

Outputs: `build/file-server`, `build/file-client`, `build/protocol-probe`,
`build/unit_tests`.

## Run the cluster

```bash
docker compose up --build -d        # node-a, node-b, node-c on host ports 50051-50053
docker compose logs -f
docker compose stop node-a          # simulate a failure
docker compose start node-a
docker compose down                 # containers removed, data kept in named volumes
# docker compose down -v            # DELETES all stored data (never in a persistence test)
```

Each node runs as uid 10001 with its own named volume at `/data`. Two configs
share IDs and `ring_version` but differ in addresses:

* `config/cluster.host.json` (also copied to `./cluster.json`): `localhost:50051-50053`, for a CLI on the host.
* `config/cluster.container.json`: `node-a:50051`… for peers inside Compose (baked into the image as `/etc/dfs/cluster.json`).

Placement hashes node **IDs**, never endpoints, so both configs place every key identically.

## CLI

```bash
./build/file-client upload ./report.pdf --key reports/report.pdf --config cluster.json
./build/file-client download reports/report.pdf --output ./copy.pdf --config cluster.json [--force]
./build/file-client locate reports/report.pdf --config cluster.json
./build/file-client stat reports/report.pdf --config cluster.json     # extra: verify all 3 copies
./build/file-client health --config cluster.json
./build/file-client --help
```

Without host gRPC: `mkdir -p work && cp report.pdf work/` and then
`docker compose run --rm --user "$(id -u):$(id -g)" client upload /work/report.pdf --key reports/report.pdf --config /etc/dfs/cluster.json`.

Example output (format; your sizes, checksums and timings differ):

```text
$ file-client upload ./report.pdf --key reports/report.pdf --config cluster.json
key: reports/report.pdf
owners: B (primary), C, A
size: 482113
sha256: 3f0c...e91a
acknowledged replicas: 3 (B,C,A)
transfer: 0.041 s, 11.21 MiB/s
result: OK

$ file-client download reports/report.pdf --output ./copy.pdf --config cluster.json   # with node B stopped
key: reports/report.pdf
owners: B (primary), C, A
attempt B: UNAVAILABLE: failed to connect to all addresses; ...
attempt C: OK
served by: C
size: 482113
sha256: 3f0c...e91a
transfer: 0.019 s, 24.10 MiB/s
output: ./copy.pdf
result: OK

$ file-client locate reports/report.pdf --config cluster.json
key: reports/report.pdf
ring_version: v1
position: 0x8758ae54a82c0249
object_id: <sha256 of the key = on-disk directory name>
owners: B (primary), C, A
primary: B
  primary B localhost:50052
  replica C localhost:50053
  replica A localhost:50051
result: OK

$ file-client health --config cluster.json
node A localhost:50051: OK ring_version=v1 (1.2 ms)
node B localhost:50052: OK ring_version=v1 (0.9 ms)
node C localhost:50053: OK ring_version=v1 (0.8 ms)
healthy: 3/3
result: OK
```

The CLI never prints file contents. Download refuses to overwrite an existing
output unless `--force` is given, writes to a hidden temp file beside the
target, verifies size + SHA-256, and only then publishes atomically.

## Failure demo

`scripts/demo.sh` walks through the whole demo interactively. By hand:

```bash
docker compose up --build -d
head -c 5M /dev/urandom > demo.bin
./build/file-client upload demo.bin --key demo/x.bin --config cluster.json
./build/file-client locate demo/x.bin --config cluster.json          # note the primary, e.g. B
./build/file-client stat demo/x.bin --config cluster.json            # three verified copies
docker compose stop node-b                                           # stop the primary
./build/file-client download demo/x.bin --output out.bin --config cluster.json   # served by a replica
docker compose start node-b
# corruption: overwrite bytes of B's copy, then download again -> "attempt B: DATA_LOSS", replica serves
docker compose exec node-b sh -c "printf XXXX | dd of=/data/objects/$(printf %s demo/x.bin | sha256sum | cut -c1-64)/data.bin bs=1 seek=10 conv=notrunc"
./build/file-client download demo/x.bin --output out.bin --config cluster.json --force
./build/file-client upload demo.bin --key demo/x.bin --config cluster.json   # identical re-upload repairs B
docker compose down && docker compose up -d                          # persistence across restart
./build/file-client download demo/x.bin --output out2.bin --config cluster.json && cmp demo.bin out2.bin
```

## Exit codes

| Code | Meaning |
|---:|---|
| 0 | success |
| 2 | usage or configuration error (bad arguments, config, key, ring-version mismatch, file over the size limit) |
| 3 | local I/O (unreadable input, existing output without `--force`, missing output directory, local write failure) |
| 4 | RPC or replication failure (unreachable nodes, insufficient replicas, deadline exceeded, server resource limits) |
| 5 | integrity failure (checksum mismatch; every copy corrupt) |
| 6 | key not found on any owner |
| 7 | conflicting contents (same key already stored with different bytes) |

## Limits

All configurable in the `limits` block of the cluster config (defaults shown):

| Setting | Default |
|---|---|
| `max_chunk_bytes` | 65536 (64 KiB) |
| `max_file_bytes` | 104857600 (100 MiB); zero-byte files are supported |
| `transfer_deadline_ms` | 60000 |
| `health_deadline_ms` / `health_interval_ms` | 2000 / 2000 |
| `suspect_after_failures` | 3 consecutive failed probes |
| `max_key_bytes` | 512 (hard cap 512) |
| `max_concurrent_transfers` | 16 per node |
| `max_metadata_bytes` | 4096 |

Keys: UTF-8, case-sensitive, 1–512 bytes, no control characters, not absolute,
no `.` or `..` segments. Keys are identifiers, never disk paths — objects are
stored under the SHA-256 of the key. Keys are immutable: a new version needs a
new key.

Guarantees: a confirmed upload has three acknowledged, fsynced copies; reads
tolerate two unavailable owners; new uploads need all three owners (no write
failover); there is no automatic repair (an identical re-upload repairs
missing or corrupt copies).

## Tests

| Layer | Command | Needs |
|---|---|---|
| Unit tests (ring vectors, wraparound, exact-token match, keys, config, JSON, stream grammar, atomic storage, conflicts, corruption repair, temp cleanup, concurrency, CLI parsing) | `ctest --test-dir build --output-on-failure` | compiler + OpenSSL |
| Cross-implementation placement check (Python reference vs C++ vectors) | part of `ctest` | python3 |
| Acceptance suite T01–T13 against the Compose cluster | `tests/integration/run_all.sh` | Docker + `build/` (or `CLIENT_MODE=docker`) |
| Single acceptance test | `tests/integration/run_all.sh t08` | as above |
| Protocol defenses (T11) | `build/protocol-probe --config config/cluster.host.json --node A` | running cluster |
| Performance (1/10/100 MiB) | `tests/perf/perf.sh` | running cluster |

Logs, exit codes and a summary go to `test-results/<timestamp>/`
(`test-results/latest` points at the newest run). Map them to T01–T13 in
[docs/test-report.md](docs/test-report.md).

## Troubleshooting

| Symptom | Fix |
|---|---|
| CMake: "gRPC not found: building the core library only" | Install the packages above, or build with Docker. On macOS pass `-DCMAKE_PREFIX_PATH=$(brew --prefix)`. |
| `UNAVAILABLE: failed to connect` for every node | `docker compose ps`; are ports 50051–50053 free? Using the host config from the host and the container config inside Compose? |
| `FAILED_PRECONDITION: ring version mismatch` / `not the primary` | Client and servers use different configs. IDs and `ring_version` must match exactly; rebuild the image after editing `config/cluster.container.json`. |
| `ALREADY_EXISTS` (exit 7) | The key holds different bytes. Keys are immutable: upload under a new key. |
| Upload exit 4 with `UNAVAILABLE ... insufficient replicas` | A replica is down. Start it and repeat the *same* upload; it completes the missing copies. |
| `DEADLINE_EXCEEDED` on upload | Outcome unknown — copies may exist. Retry with the same key and bytes (idempotent). Raise `transfer_deadline_ms` for slow machines. |
| Permission denied writing `/data` | Volumes must be writable by uid 10001. A fresh named volume inherits the right owner; for bind mounts `chown 10001:10001`. |
| Data disappeared after a test | `docker compose down -v` deletes volumes. Use `down` without `-v`. |
| `docker compose run client` cannot write to `/work` | Pass `--user "$(id -u):$(id -g)"` and create `./work` first. |

## Repository layout

```
CMakeLists.txt            build: core lib, unit tests, proto generation, binaries
proto/storage.proto       wire contract (generated code goes to build/generated/)
src/common/               ring, hashing, config, keys, JSON, stream grammar, object store, fs helpers, logging, rpc glue
src/server/               gRPC handlers, replica sender, heartbeat monitor, main
src/client/               CLI parsing, upload/download/failover, locate/stat/health
tests/unit/               unit tests + tiny test harness
tests/reference/          independent Python placement implementation
tests/tools/              protocol-probe (malformed-stream client for T11)
tests/integration/        T01-T13 acceptance scripts + run_all.sh
tests/perf/               performance measurement script
config/                   host and container cluster configs
deploy/aws/               EC2 milestone: per-node compose file, config template, runbook
scripts/demo.sh           interactive 5-10 minute demo
docs/                     architecture, decisions, test report, design questions, contributions
Dockerfile, compose.yaml  multi-stage image; three-node local cluster (+ compose.fulldisk.yaml for T13)
```
