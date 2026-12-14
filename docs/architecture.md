# Architecture and implementation contract

This is a Linux-first C17 key-value engine. Milestones are independently buildable;
a proposed component is not a claim of implementation. The design separates wire,
execution, storage and cluster policy so later durability and routing do not leak
into the protocol parser.

```mermaid
flowchart LR
  C[CLI / load client] -->|TCP binary frames| A[Acceptor + signalfd]
  A -->|bounded dispatch + eventfd| W[Socket-affine epoll workers]
  W --> P[Protocol + command dispatcher]
  P --> S[Storage API]
  S --> H[Phase 1: sharded hash table]
  H --> M[Pool + temporary arena]
  S -. Phase 2 .-> L[Ordered MemTable]
  L -.-> WAL[Checksummed WAL]
  L -.-> I[Immutable MemTable]
  I -.-> T[SSTables: block/index/Bloom]
  T -.-> B[Background compaction]
  P -. Phase 3 .-> R[Routing + hash ring]
  R -.-> N[Fixed-leader replication]
  N -.-> F[Follower storage]
  N -.-> Q[Heartbeat / peer state]
```

## Request lifecycle and concurrency
Acceptor owns the listener and signal descriptor and round-robins accepted
nonblocking sockets into bounded worker queues. An eventfd wakes each worker.
After handoff a single worker owns the connection, parser state, response and
epoll registration for its entire life. Workers use level-triggered epoll and
incremental header and body state; only one request is processed per readiness
callback; subsequent pipelined requests remain in the socket. Workers toggle
EPOLLOUT for responses, preserve partial I/O progress and close idle or malformed
connections. Shutdown stops acceptance, wakes and joins workers, then frees storage.
Each worker has its own epoll instance, reducing shared readiness contention.
Disk sync in Phase 2 can block execution; isolate/block or serialize it until
measurements justify a bounded storage executor. Backpressure and bounded frame
sizes prevent unbounded request queues; global connection/data limits are
separate resource-control concerns.

Phase 1 storage uses sharded hash buckets, one POSIX rwlock per shard, shared
fixed-object pool for entries. GET copies value under a read lock; caller owns
the copy. PUT allocates before modification and atomically replaces value under
write lock. DELETE unlinks before freeing. COUNT uses C11 atomic accounting.
SCAN acquires all shard read locks in ascending order, collects references in
temporary arena, sorts bytewise, encodes bounded results, and releases locks
before sending. FLUSH takes shard write locks in the same order. This provides
linearizable single-node operations and a consistent bounded scan snapshot.
Never perform socket I/O holding a store lock.

## Wire and memory
See networking.md for frame format and ownership. Use readv for key/value body
and writev for header/payload; partial progress is mandatory. This avoids a
user-space concatenation, not kernel-to-user copies; sendfile is not appropriate
for in-memory or framed records. Benchmark contiguous versus vectored framing.
Pool uses aligned slabs and a mutex-protected free list; no unsafe lock-free
reclamation. Pool reports live, reserved, peak and alignment/slab slack. Arena
is request-scoped, aligned, bulk freed; variable-length values use malloc.
Neither pool slack nor process RSS alone measures libc external fragmentation.

## Phase 2 storage design (original target)
See storage_engine.md for the implemented two-level variant and its deviations.
Use ordered active MemTable and at most one immutable MemTable being flushed.
Writes obtain monotonic sequence numbers, append checksummed length-delimited
WAL records, fdatasync before acknowledging (initial strict durability), then
publish in MemTable. Tombstones represent deletes. Recovery loads a durable
manifest of SSTables then replays valid newer WAL records; only incomplete
final records may be truncated, checksum errors fail closed. Do not publish a
table before its temporary file is fsynced, renamed and directory synced. Manifest
replacement is atomic and fsynced before rotating/truncating WAL. Sequence number
and manifest generation prevent replay of superseded writes. A failed sync is
an ambiguous commit: fail closed; clients may retry idempotent PUT/DELETE.

SSTable format: versioned header, sorted blocks of length-prefixed binary
records with sequence/tombstone and CRC, sparse index (first key + block offset),
Bloom filter, checked metadata/footer. GET merges newest active/immutable/table
version; Bloom filters only skip tables with definite absence. SCAN merges
ordered sources and drops tombstones. Background compaction merges L0 runs into
L1 and eventually deeper levels, preserving newest version; tombstones removed
only when no older overlapping run remains. Readers hold references or lock
while compaction publishes new manifest; old files deleted only after readers
release. Limit memory/compaction backlog and document write stalls.

## Phase 3 cluster design (original target)
See replication.md for the implemented fixed-leader full-replication subset.
Static peer configuration establishes identity; peer registration/handshake
validates cluster identity. Virtual-node consistent hashing assigns each key a
stable shard owner with successor replicas. Membership changes require explicit
epoch and redistribution; never silently remap on heartbeat timeout. For an
initial availability-limited deployment use a static leader per shard, durable
sequence-numbered replication stream, acknowledgement and catch-up from retained
log or snapshot + replay. Followers do not accept user writes. Heartbeats report
healthy/suspected/unreachable, not proof of death. Asynchronous acknowledgement
permits loss of acknowledged writes if leader disk is lost and stale follower
reads. Single-leader consistency does not imply consensus.

Automatic election is a separate milestone requiring an actual consensus
protocol: persistent current term and vote, majority elections, log matching,
majority commit in the current term, term rejection, log recovery, membership
transition and leader fencing. Until those rules are implemented and tested,
no automatic failover or strong cluster consistency is claimed. Manual failover
requires operational fencing and reconciliation. Network partitions must not
permit competing writers. Replication traffic must eventually be authenticated
and separated from public client traffic.

## Interfaces and ownership
| Module | Contract |
|---|---|
| protocol | Validate version/opcode/lengths, encode/decode fixed header; binary bytes |
| network | TCP listener/connect, nonblocking lifecycle and vectored transfer |
| thread pool | bounded accept handoff and socket-affine pthread workers |
| allocator | aligned fixed object pool; lock-protected stats; single-owner arena |
| hash_table | copy-in/copy-out store; sorted bounded snapshot |
| commands | map validated op to storage response and status |
| storage | later WAL, MemTable, SSTable, Bloom and compaction behind storage interface |
| distributed | later routing, peer state, replication, heartbeats; separate authority |
| benchmarks/tests | deterministic verification and monotonic measured latency |

## Milestones and gates
1. Architecture, directory skeleton, build and compatibility contracts.
2. Phase 1: protocol, allocator, hash table, TCP pool, CLI; unit/integration,
   concurrency and sanitizer tests; measured operations and allocator comparison.
3. Phase 2: WAL + restart tests, then ordered MemTable and durable SSTable,
   Bloom/index and compaction; kill/restart/corruption/disk-error tests.
4. Phase 3: static cluster and hash ring, replication and reconnect,
   failure detection, explicit safe failover or consensus as a separate gate.
5. Phase 4: concurrent throughput/latency, allocator and I/O comparisons,
   resource and stress tests, profiler evidence. Report environment and limits.

## Risks
Hot keys and pool mutex contention; scan holding all shards; per-client buffers
and slow peers; fsync latency and write amplification; incomplete write/rename
ordering; unbounded replication log; split brain, clock/partition ambiguity;
benchmark client saturation and shared virtual CPU. Measure before replacing
locks with lock-free algorithms. No security, TLS, authentication or quotas are
implied by production-oriented design; do not expose an untrusted network.

## Platform portability update
The Linux epoll/eventfd/signalfd fast path described above remains the default on
Linux. On macOS a worker polls a snapshot of its own sockets and a nonblocking
wake-up pipe, the acceptor uses POSIX signal handlers, and fcntl configures
nonblocking/close-on-exec descriptors. SO_NOSIGPIPE is applied when available;
Linux continues to use MSG_NOSIGNAL. Poll scans are O(n), unlike epoll readiness
queues. The portable storage path uses fsync instead of fdatasync and still
fails closed on synchronization errors. Linux-only measurement tooling remains
unmodified.
