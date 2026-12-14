# Phase 3 — fixed-leader, asynchronous full replication

The implementation is deliberately availability-limited: one configured leader
accepts mutations; named followers accept reads but reject PUT, DELETE and FLUSH
with READ_ONLY. There is **no automatic election or sharding**. Operator
configuration must identify a single leader for the cluster. A heartbeat timeout
never promotes a follower. No Raft, quorum commit or linearizable follower reads
are claimed. The ring is an advisory placement module, not active routing.

```mermaid
flowchart LR
 C[Client writes] --> L[Fixed leader]
 L --> H[Synced retained history]
 H --> S[Leader LSM]
 F1[Follower 2] -->|fetch next sequence + offset / ack| L
 F2[Follower 3] -->|fetch next sequence + offset / ack| L
 L -->|checksummed record| F1
 L -->|checksummed record| F2
 F1 --> A[Follower 2 synced history + LSM]
 F2 --> B[Follower 3 synced history + LSM]
```

## Start and use
```sh
./scripts/start_cluster.sh
./build/db-cli 127.0.0.1 7101  # write
./build/db-cli 127.0.0.1 7102  # follower read; may be stale
./scripts/stop_cluster.sh
```

Three configs define identity, leader, members, separate data directories and
ports. The cluster role and leader identity are persisted in a marker within
the exclusive-locked storage directory; existing standalone data cannot be
silently repurposed as a cluster. Node discovery is static configuration, with
registration and status from valid polling requests from configured members.

```
db> PUT username Alok
OK
db> REPLICATE
cluster=local-demo
node_id=1
role=leader
leader_id=1
...
db> ROUTE username
2
```
The ROUTE example ID is illustrative; actual mapping is deterministic for
configured membership and key. Writes always go to leader 7101.

## History and replication
Cluster mode retains an append-only full `history.log` in WAL v1 format.
Unlike standalone WAL rotation, this history is authoritative, synced before
mutation publication, and never discarded. It is replayed in contiguous
sequence order on leader or follower startup and checked against persisted L1.
An incomplete tail can be truncated, but a complete corrupt record fails
startup. LSM compaction safely checkpoints persistent state without deleting
history. Initial synchronization is replay from sequence zero rather than a
snapshot transfer. Incremental synchronization uses the follower's durable
last sequence and byte offset (logs contain the same canonical record bytes).
No extra replication metadata is needed for restart of the identical prefix.

Followers connect to the configured leader and pull the next checksummed record
with internal REPL_FETCH. Leader responds with its current sequence and next raw
record, or the sequence only when caught up. Follower verifies CRC, sequence and
operation, fdatasyncs its own history, and applies the mutation. The next request
acknowledges that exact durable prefix. Leader checks configured node ID,
cluster ID, next sequence and offset; this is **not authentication**. Transfer
is bounded by maximum wire record size, with 500 ms socket deadlines and
reconnect. Empty fetch polls every 100 ms; failed polls retry after 200 ms.
Heartbeat status is healthy (contact in last 1 s), suspected (1–3 s), or
unreachable (>3 s or never seen). None proves a crashed node versus partition.
Leader and follower REPLICATE/INFO show observed sequence, lag, and status.
Lag is measured relative to the last observed leader sequence, not a guarantee.

## Safety boundaries
Single-leader local acknowledgement is durable only on that leader's storage.
Follower reads are eventual and can be stale; acknowledged writes not yet
replicated may be lost if the leader's disk is destroyed. A follower recovery
does not automatically promote it. Manual promotion is not supported: identity
markers reject using an existing follower directory as leader. The operator
would need an external fencing, reconciliation, and promotion procedure.
No automatic failover, term election, majority replication or split-brain
prevention under arbitrary misconfiguration. Keep one authoritative leader.
Untrusted networks require authentication/TLS/authorization not implemented here.
Bind localhost or strictly isolated test networks.

## Consistent hashing
Each configured node has 128 deterministic virtual positions on a 64-bit ring.
Lookup chooses the first clockwise position, wrapping at the end. ROUTE returns
the advisory owner ID; order-independent membership, addition and removal are
tested. Full replication means there is no need to transfer key partitions in
this version. Actual routing to per-shard leaders, placement migration and
membership epochs are future work; do not advertise distributed sharding.
The ring test uses 10,000 keys and verifies that adding a fourth node moves
only keys whose new owner is that node; 2,144 keys moved in the measured test.

## Tests
```sh
make cluster-test
```
Three real processes; initial follower join after data exists; binary history
sync; follower writes rejected; route consistency; follower kill, lag, reconnect
and catch-up; leader kill, heartbeat unreachable, no promotion, restart;
FLUSH, durable follower restart and identical history bytes.
History growth, static membership, full replication and no automatic election
are intentional current limitations. Future log retention needs a safe snapshot
transfer plus offset/epoch agreement before pruning history.

Source: `include/cluster.h` and `src/distributed/cluster.c` (peer config,
pull thread, registration and health); `include/consistent_hash.h` and
`src/distributed/consistent_hash.c` (ring); durable history in
`src/storage/lsm_tree.c` and `src/storage/wal.c`; new opcodes in
`src/network/protocol.c`. Use make cluster-test; if a follower stays
unreachable, inspect the leader's bind address/port, cluster ID and membership,
follower logs and durable sequence. Do not delete a history log to repair a
divergent cluster. Diagnose and reconcile before replacing any data.
