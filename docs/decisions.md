# Design decisions

Short records of the choices the specification left open.

| # | Decision | Alternatives | Why |
|---|---|---|---|
| D1 | The core library has its own `Status` (codes mirror gRPC) and no gRPC dependency. | Use `grpc::Status` everywhere. | Placement, storage and stream rules are unit-testable without a network or gRPC installed. Mapping is 1:1 in `rpc_util`. |
| D2 | One `StreamReceiver` state machine for server receive **and** client download. | Separate validation code. | One implementation of the grammar means one set of tests (T11 core) and no drift between client and server rules. |
| D3 | In-tree JSON parser and test harness. | nlohmann/json, GoogleTest via FetchContent. | Reproducible offline builds with no version pinning of extra libraries. Both are small and covered by tests. Swapping in GoogleTest is easy if the course requires it. |
| D4 | Object directory = SHA-256(key) hex, with the original key in `metadata.json`. | Use the key as a path. | Keys are identifiers, not paths, and this avoids traversal, case and length problems. Lookup verifies the stored key. |
| D5 | Publish by renaming a whole temp **directory** (data + metadata) into `objects/`. | Rename two files separately. | A single atomic step: readers never see data without metadata, or the reverse. |
| D6 | The primary replicates the bytes **as stored on its disk**, not the incoming stream. | Tee the incoming stream to replicas. | Replicas get exactly what the primary verified and published. Simpler failure handling, at the cost of one extra local read. |
| D7 | Replicate to both replicas **in parallel**. | Sequential. | Roughly halves replication latency. Each replica has its own context and deadline. |
| D8 | Conflict check at metadata time and again at commit. | Commit-time only. | Fails fast on `ALREADY_EXISTS` before 100 MiB is transferred. The commit-time check under the key lock is the one that guarantees correctness. |
| D9 | Identical re-write over a corrupt copy replaces it. | Reject. | Gives users a manual repair path (re-upload) without breaking immutability, because the contents are the same declared bytes and the new copy is verified. |
| D10 | `TryAcquire` limiter that rejects with `RESOURCE_EXHAUSTED`. | Blocking queue. | Bounded resources with immediate, visible failure. The spec maps the concurrency limit to `RESOURCE_EXHAUSTED`. |
| D11 | The client publishes downloads with `link()` (no overwrite) or `rename()` (`--force`). | Check-then-rename. | No race window in which a file created after the check gets clobbered. |
| D12 | Exit-code mapping: `FAILED_PRECONDITION` → 2 (config mismatch). Server `RESOURCE_EXHAUSTED`/`INVALID_ARGUMENT` → 4. Client-side size limit → 2. | | Exit 2 covers problems the user fixes in their arguments or config. Server-side refusals count as RPC failures. |
| D13 | Extra `stat` CLI command. | None. | Makes T04/T07/T08 evidence a single command. It doesn't change the required contract. |
| D14 | Heartbeat lives in each server and only logs. The client doesn't consult it. | Client-side suspicion list that reorders reads. | The spec says health must never suppress reads and RPC outcomes are authoritative. Logging keeps it purely diagnostic. |
| D15 | Ubuntu 24.04 packages pin gRPC 1.51 / Protobuf 3.21. | Build gRPC from source. | Minutes instead of about an hour to build the image. Versions are fixed by the base image tag. |
| D16 | The runtime image copies the binaries plus their `ldd` closure (minus glibc) from the builder. | Install runtime packages via apt. | Satisfies "copy executable and needed runtime libraries", and no package-name drift. |
