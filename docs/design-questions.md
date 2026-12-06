# Design questions (spec section 11)

**Why must all participants use the same ring and stable hash definition?**
Placement is computed independently by the client (to pick the primary and
the download order) and by every server (to accept uploads only as primary and
replicas only as owners). With a different hash, token count, tie-break or
node set, they disagree: uploads are rejected with `FAILED_PRECONDITION`, or a
download asks the wrong nodes and reports a stored file as missing.
`std::hash` is not stable across builds or platforms, so we use the first 8
bytes of SHA-256, and the ring version is checked on every request.

**Why does a heartbeat failure not prove that a node is dead?**
A probe can time out because the node is slow (GC, disk stall, CPU
starvation), because the network between *these two* hosts is partitioned
while others still reach it, or because the prober itself is overloaded. The
node may still be serving other clients. So we only mark it *suspect*, and
reads still try it. The actual RPC outcome is the authority.

**Why can an upload time out even though copies were successfully stored?**
The deadline can expire after all three owners have fsynced and published but
before the `OK` reply reaches the client (slow replica ack, network delay,
client pause). The client can't tell "not stored" from "stored but reply
lost", so a timeout means *outcome unknown*. Retrying the same key and bytes is
safe because writes are idempotent for identical content.

**What happens if a replica acknowledges before its data reaches disk?**
The "three copies" guarantee becomes false. A power loss or crash after the
ack can lose that copy (or leave a torn file), while the client believes three
durable copies exist. Combined with a later primary failure, the file can be
lost entirely. That is why every node fsyncs file data, metadata and the
directories before renaming and acknowledging.

**How does immutable content simplify retry and read consistency?**
A key maps to exactly one byte sequence forever. Retries are idempotent (same
bytes → OK, different → `ALREADY_EXISTS`). Any verified replica is as good as
any other, so reads need no version comparison, quorum or read-repair
ordering, and a partially failed upload can be completed by repeating it.
There are no lost-update or stale-read anomalies to reason about. The
remaining failure modes are "missing" and "corrupt", which checksums detect.

**Why do three containers on one laptop demonstrate service failure, but not independent machine failure?**
All three share one kernel, disk, power supply, network stack and clock.
Stopping a container shows that the software tolerates a process
disappearing, but a laptop crash, disk failure or power cut takes all three
"nodes" down at once, and correlated failures are what replication is meant to
survive. The EC2 milestone, with separate instances and separate EBS volumes,
gets closer (ideally across availability zones).
