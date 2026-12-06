# Architecture

## Components

| Component | Code | Responsibility |
|---|---|---|
| CLI client | `src/client/` | Parse/validate arguments, hash the input (SHA-256, streamed), compute owners, upload to the primary, download from owners in order with verification and atomic publish. |
| Shared placement library | `src/common/ring.*`, `hashing.*`, `config.*` | Build the identical ring from the cluster config on every participant; select three distinct physical nodes. |
| Storage service | `src/server/storage_service.*` | `Upload`, `Replicate`, `Download`, `Stat`, `Health`. Validate streams, persist atomically, replicate, log. |
| Object store | `src/common/object_store.*`, `fsutil.*` | Crash-safe local layout, per-key publication lock, immutability/conflict rules, verification, temp cleanup. |
| Stream grammar | `src/common/stream.*` | One state machine used by servers (Upload/Replicate) **and** the client (Download). |
| Heartbeat | `src/server/health_monitor.*` | Probe peers; suspect after 3 failures; diagnostic only. |
| Deployment | `Dockerfile`, `compose.yaml`, `deploy/aws/` | One image; three containers locally with separate volumes; one per EC2 instance in the cloud. |

Responsibility boundaries: Protocol Buffers defines messages; gRPC carries
calls and streams; the C++ application chooses nodes, stores bytes and
replicates; Docker packages and runs services and replicates nothing.

The core library (`dfs_common`) has no gRPC dependency, using its own `Status`
whose codes mirror gRPC's. That keeps placement, storage and the stream
grammar unit-testable without a network, and leaves `rpc_util` as the only
translation layer.

## Placement

```
H(text)  = first 8 bytes of SHA-256(UTF-8 text), big-endian uint64
tokens   = { H("node:" + id + ":" + i) | node in config, i = 0..63 }
           sorted by (position, node id, index)
position = H("file:" + key)
start    = lower_bound(tokens, position)  (first token >= position; wrap to 0)
owners   = walk clockwise, skip tokens of already-chosen nodes, stop at 3
           owners[0] = primary, owners[1..2] = replicas
```

* Endpoints are never hashed, so host and container configs agree.
* Node order in the config file doesn't matter (tokens are sorted).
* Config validation rejects < 3 unique nodes, duplicate IDs/endpoints,
  replication factor ≠ 3 and unknown fields (typo protection).
* Health never changes placement. Timeouts only make a node "suspect" in the
  logs, and the client still tries every owner in order.
* Verified three ways: hard-coded vectors in `tests/unit`, an independent
  Python implementation (`tests/reference/ring_reference.py`) checked by
  CTest, and T02 comparing `file-client locate` with the Python output.

## Wire protocol and stream grammar

`proto/storage.proto` (from the specification). For `Upload`, `Replicate`
and `Download`:

```
stream := meta data*
meta   := FileMeta{key, size, sha256 (64 lowercase hex), ring_version}
data   := bytes, 1 .. max_chunk_bytes, total == meta.size
```

| Violation | Status |
|---|---|
| data before meta, second meta, empty chunk, no meta, short stream, extra bytes, bad key, malformed checksum text, chunk with neither field | `INVALID_ARGUMENT` |
| chunk > 64 KiB, declared size > 100 MiB (checked **before** accepting bytes), too many concurrent transfers, disk full | `RESOURCE_EXHAUSTED` |
| ring version mismatch, upload to non-primary, replicate to non-owner | `FAILED_PRECONDITION` |
| final digest ≠ declared digest; stored object corrupt | `DATA_LOSS` |
| same key, different content | `ALREADY_EXISTS` |
| key not stored locally | `NOT_FOUND` |
| replicas unreachable | `UNAVAILABLE` |
| unexpected storage error | `INTERNAL` |

## Upload flow

1. The CLI validates the key/config, hashes the file (64 KiB buffer), computes owners and prints them.
2. It streams meta + chunks to the primary with a 60 s deadline.
3. The primary checks that its ring version matches, that it is the primary, and that the key has no
   conflicting content, all before it accepts a data byte. It then streams into
   `/data/tmp/<random-id>/data.bin`, hashing on the fly. Any violation deletes the temp directory.
4. It fsyncs `data.bin` and `metadata.json`, fsyncs the temp directory, takes the per-key lock,
   re-checks conflicts, `rename()`s the directory to `/data/objects/<sha256(key)>/` and fsyncs `objects/`.
5. It streams the **stored** bytes to both replicas in parallel via `Replicate`. Replicas run the same
   validation and persistence code (role = replica) and **never forward**. Each returns only its own ID.
6. It returns `OK` with the three owner IDs only if both replicas acknowledged with the matching checksum.
   Otherwise it returns `UNAVAILABLE` (or `ALREADY_EXISTS` if a replica holds different bytes).
7. The CLI prints success only for `OK` with exactly the three expected IDs and the same checksum.
   A deadline means "outcome unknown": retry with the same key and bytes.

There is no cluster-wide transaction. A failed upload can leave valid copies on
some owners, and an identical retry completes the rest (idempotent at every node).

## Download flow

For each owner in order (primary, replica 1, replica 2): open a fresh channel to
that endpoint with a fresh context and deadline, write into
`.<name>.dfs-<random>.part` beside the target, and validate the key, ring
version, grammar, byte count and SHA-256 with the shared `StreamReceiver`. On
any failure (unreachable, deadline, `NOT_FOUND`, interrupted stream, checksum)
the client deletes that attempt's file and moves on, so it never appends one
replica onto another. On success it fsyncs, then publishes with `link()`+`unlink()`
(which refuses to overwrite) or `rename()` (`--force`). If every owner fails,
it prints each node's outcome and exits 5 (any corrupt copy), 6 (all
`NOT_FOUND`) or 4.

The server re-hashes while streaming and ends with `DATA_LOSS` if the stored
bytes don't match their metadata. The client also verifies independently.

## Storage layout

```
/data/objects/<sha256(key) hex>/data.bin
/data/objects/<sha256(key) hex>/metadata.json   {"format":1,"key":...,"size":...,"sha256":...,"ring_version":...,"stored_at_unix_ms":...}
/data/tmp/<transfer-id>/{data.bin,metadata.json}
```

* Readers see a complete object or nothing, because publication is a single directory `rename()`.
* On lookup the stored `key` must equal the requested key. Otherwise the result is `DATA_LOSS`, and nothing is overwritten.
* At startup, everything left in `tmp/` is removed and counted in the startup log line (`abandoned_tmp_removed=`).
* Identical re-write over a **corrupt** existing copy: the corrupt directory is
  renamed aside, the verified copy is renamed in, and the old one is deleted.
  This is the only repair path, and it runs only when the user re-uploads.

## Concurrency

* gRPC sync server: one thread per active RPC.
* `TransferLimiter`: at most `max_concurrent_transfers` (16) streaming receives/sends per node. Excess calls get `RESOURCE_EXHAUSTED` immediately rather than queueing without bound.
* `KeyLockTable`: per-key mutex around the conflict check + publication only. No lock is held during network I/O or while receiving bytes, so distinct keys proceed in parallel. Same-key writers are serialized at publication: one wins, and the others get `ALREADY_EXISTS` (different bytes) or idempotent `OK` (same bytes).
* Config and ring are immutable after start-up (thread-safe without locks). Peer stubs are created once and shared (gRPC stubs are thread-safe).
* Memory is bounded: 64 KiB buffers everywhere, and no buffer grows with file size.

## Failure handling summary

| Situation | Behaviour |
|---|---|
| Primary down at upload | Upload fails (`UNAVAILABLE`, exit 4). No write failover in the core. |
| One replica down at upload | Primary keeps its copy, returns `UNAVAILABLE`. Identical retry completes. |
| One or two owners down at download | Next owner serves. |
| Corrupt copy | Server `DATA_LOSS` + client checksum. Next owner serves. `stat` reports it. |
| Client killed mid-upload | Server sees cancellation / short stream and deletes its temp dir. Nothing is published. |
| Server killed mid-upload | Temp dir removed at its next start. Nothing is published. |
| Disk full | `ENOSPC` → `RESOURCE_EXHAUSTED`, temp dir removed. |
| Slow node | Heartbeat may mark it suspect (logged). Reads still try it, and the RPC outcome decides. |

## Known limitations

* Static membership: adding or removing nodes needs the migration procedure from the specification's extensions. It isn't implemented.
* No automatic repair. Redundancy can decline after disk loss until the same content is re-uploaded.
* No write failover. Uploads need the primary and both replicas up.
* Plaintext, unauthenticated gRPC. Only for an isolated network (see `deploy/aws/README.md`).
* `Stat` re-hashes the whole object, which costs about the same as reading it (deliberate: "verified" metadata).
* Three containers on one laptop demonstrate service failure, not independent machine or disk failure.
* A replica that is cancelled by the primary's deadline after it has published keeps its copy, which is harmless because content is immutable.
* If an existing object's `metadata.json` is unreadable, an incoming verified copy for the same key replaces it. The original contents can't be checked in that case, so this trades strict immutability for recoverability.
