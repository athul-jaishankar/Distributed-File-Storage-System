# Team contribution summary

Fill this in honestly. It's part of the required submission. List each
student's code, reviews, tests and design responsibilities. Link commits or PRs
where you can (`git shortlog -sn`, `git log --author=...`).

| Student | Code (files / features) | Reviews done | Tests written / run | Design responsibilities |
|---|---|---|---|---|
| _Name 1_ | | | | |
| _Name 2_ | | | | |
| _Name 3_ | | | | |
| _Name 4_ | | | | |

A suggested split for a team of four, matching the code layout:

| Area | Files |
|---|---|
| Placement & config | `src/common/ring.*`, `hashing.*`, `config.*`, `tests/reference/`, T02 |
| Storage & integrity | `src/common/object_store.*`, `fsutil.*`, `stream.*`, T04, T05, T08, T09 |
| RPC server & replication | `proto/`, `src/server/`, `tests/tools/protocol_probe.cpp`, T07, T11, T12 |
| Client, packaging & docs | `src/client/`, `Dockerfile`, `compose.yaml`, `deploy/aws/`, README, T01, T03, T06, T13, perf |

## Milestone log

| Week | Gate (from spec) | Date met | Evidence |
|---|---|---|---|
| 1 Contract | CLI, proto, key rules, ring settings, tests agreed; Health client/server pair | | |
| 2 Single node | streamed upload/download, metadata, SHA-256, limits, atomic persistence, empty files | | |
| 3 Placement | shared ring + `locate`; deterministic placement tests pass | | |
| 4 Replication | three nodes, distinct owners, idempotent retry, all-three ack | | |
| 5 Failures | read failover, deadlines, health probes, cancellation cleanup, failure tests | | |
| 6 Delivery | Compose, acceptance suite, measurements, cloud milestone (if assigned), demo | | |
