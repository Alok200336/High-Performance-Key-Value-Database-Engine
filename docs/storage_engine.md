# Phase 2: persistent LSM engine
Enable with `storage=lsm` (see configs/persistent.conf). Memory mode remains the
Phase 1 default. A directory is owned by one process using an exclusive flock.
This implementation is a two-level LSM, not a RocksDB clone.

```mermaid
flowchart LR
 W[PUT / DELETE / FLUSH] --> L[WAL append + fdatasync]
 L --> A[Active skip list]
 A -->|size or SAVE| I[Immutable skip list]
 I --> T[L0 temporary SSTable]
 T --> C[Merge with prior Level 1]
 D[Current Level 1] --> C
 C --> N[Validated new Level 1]
 N -->|fdatasync, rename, fsync directory| D
 D --> X[Remove frozen WAL]
 R[GET / SCAN] --> A
 R --> I
 R --> D
```

## Durability and ordering
Every successful mutation is acknowledged only after appending a length-delimited
CRC32 WAL record and fdatasync. Each write, successful delete or FLUSH consumes
a monotonically increasing 64-bit sequence. DELETE of absent key is NOT_FOUND and
does not consume a sequence. FLUSH logs a clear marker, suppressing older sources.
A sync or allocation error may leave an ambiguous durable mutation: the engine
fails closed and refuses further storage operations until restarted. Retrying
PUT/DELETE on reconnect is safe for idempotent application semantics, not exactly
once. Never assume power-loss durability on storage that ignores sync semantics.

Active skip list receives concurrent commands under a single storage mutex.
Rotation freezes the active table, renames wal.log to wal.frozen, fsyncs the
directory, creates a new WAL and fsyncs the directory again, then swaps active
and immutable tables. An independent pthread builds a temporary Level 0 run,
merges the whole L0 with the current L1, validates the output, and atomically
renames level1.tmp to level1.sst. The directory is synced before dropping
wal.frozen and old in-memory state. The old L1 file descriptor stays live until
readers no longer use it (publication is mutex protected); rename removes the
old file name, and closing the old descriptor reclaims its inode. The stable
canonical level1.sst filename and embedded max sequence are the manifest for
this two-level variant. No separate multi-file manifest is necessary.

WAL replay loads and validates L1 then checks both frozen and current WAL in
sequence order, ignoring mutations already included in L1. A short final
header/body is treated as torn and truncated; complete malformed or
checksum-invalid records fail startup. Recovery compacts replayed mutations
before safely removing old WALs. Stale temporary outputs are never authoritative.
SAVE synchronously waits for immutable flush and compaction. Graceful shutdown
joins the background thread; active writes may remain in the synced WAL.

## WAL v1 format
32-byte header: magic WAL1, op byte (1 PUT, 2 DELETE, 3 CLEAR), three reserved
bytes, u32 key length, u32 value length, u64 sequence, u32 CRC32, four reserved
bytes. Network byte order. CRC over header with CRC zeroed plus key/value.
Record bytes follow the header. All lengths validated before allocation.

## SSTable v1 format
48-byte header: magic DKVSST1/NUL, u32 version, u32 level (0 or 1), u64 record
count, u64 maximum sequence, u64 clear sequence, u32 header CRC32, u32 reserved.
Data records sorted by bytewise keys. Record header 24 bytes: u32 key length,
u32 value length, u64 sequence, u32 tombstone flag, u32 CRC32 of header prefix
and payload. Variable key/value bytes follow. The sparse index identifies
logical data blocks of 32 records (u64 offset, u32 first-key length, key).
A persisted double-hash Bloom filter uses seven probes. Footer 40 bytes:
magic DKVEND1/NUL, u64 index offset, u64 Bloom offset, u32 Bloom byte length,
u32 index entries, u32 metadata CRC, u32 footer CRC. Checksums, sorted order,
block offsets and Bloom membership are validated at open.

GET probes active, immutable, then L1. Disk lookup skips by Bloom and binary
search of sparse index then reads at most one block via pread. SCAN does
ordered three-way merge under the mutex, honors tombstones and clear markers,
and returns an inclusive snapshot bounded by the same 1 MiB frame limit.
Disk iteration currently starts at the beginning, so wide datasets and range
scans can stall other operations. Sparse search is used for point lookup.

## Compaction and limitations
L0 is a transient immutable flush run; the old canonical L1 is merged into a
new full-range L1 for every flush. The full overlap makes removal of tombstones
safe. This deliberately favors crash-order correctness over write amplification:
there are no multiple retained L0 runs, range partitioned L1 or deeper levels.
The active limit is configurable, with at most one immutable table and
backpressure when the active table exceeds the limit. A single large mutation
can overshoot the limit. CRC validation at startup and full-table compaction
can be expensive. Data directory filesystem errors cause fail-closed status,
not silent data loss. No fsync batching, cache, compression, direct I/O, or
production power-failure validation. Benchmarks are from the present VM only.

## Tests
```sh
make storage-test
make test
ASAN_OPTIONS=detect_leaks=0 make sanitize   # only on restricted environment
```
Storage unit tests cover Bloom, ordered skip list, WAL checksums and torn tails,
SSTable point lookup and merge. Integration tests exercise actual TCP
PUT/GET/SCAN/DELETE/COUNT/SAVE/FLUSH, concurrent writers, background compaction,
repeat SIGKILL during threshold flushes, WAL-only crash, recovery, checksum
corruption of both formats and injected compaction-output failure.

## Source map
`include/lsm_tree.h`, `src/storage/lsm_tree.c`: backend, mutex, WAL rotation,
background compaction and read merge. `include/memtable.h`,
`src/storage/memtable.c`: ordered skip list. `include/wal.h`,
`src/storage/wal.c`: CRC-framed log and recovery. `include/sstable.h`,
`src/storage/sstable.c`: validated file format, sparse index, point lookup,
iterator and merge. `src/storage/bloom_filter.c`: Bloom probes.
`src/utils/checksum.c`: CRC and portable endian/file I/O. See each complete
source file in the repository. Storage tests use a temporary directory and need
no server dependencies outside the Linux C17/Python toolchain.
