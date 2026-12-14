# Distributed High-Performance Key-Value Database Engine (C)

A modular systems programming project in C17, developed in independently tested
milestones. Inspired by in-memory KV and log-structured storage architectures,
not a clone of any existing product.

**Implemented:** Phase 1, a volatile single-node engine; Phase 2, a persistent
two-level LSM storage engine; Phase 3 fixed-leader asynchronous replication,
heartbeat monitoring, catch-up, and advisory consistent hash ring. The
cluster is fully replicated, not sharded, and does not implement automatic election.
Phase 4 includes repeatable throughput/latency tests, process-resource profiling
and live-interruption stress tests; hardware-counter and full leak profiling
were unavailable in this environment. Do not deploy this on untrusted networks.

## Architecture

```mermaid
flowchart LR
  A[CLI / C benchmark] -->|TCP binary protocol| B[Listener]
  B -->|bounded dispatch queues| C[epoll or poll pthread workers]
  C --> D[Command dispatcher]
  D --> E[64-shard hash table]
  E --> F[Aligned object pool]
  E --> G[Sorted scan / arena]
  D -->|storage=lsm| H[LSM + WAL + SSTables]
  H -->|cluster mode| I[Fixed-leader full replication]
```

Socket-affine workers own connection memory; sharded rwlocks protect storage.
Binary framing is incremental and length checked, with scatter/gather I/O and
backpressure. GET copies output before releasing its shard lock. SCAN acquires
all shards in consistent lock order for a stable sorted snapshot. Phase 1
operations are single-node, in-memory and linearizable; stats are approximate.
Phase 2 uses a separate serialized, durable storage backend.

## Build and run (Linux and macOS)

Requirements: GCC or Clang with C17, pthreads, Make, Python 3.9+ for tests;
optional CMake 3.16+. Linux uses epoll/eventfd/signalfd by default. macOS
uses the portable poll/pipe backend automatically, POSIX signal handling,
fcntl-based descriptor setup and fsync for data synchronization.

On macOS, install Apple's Command Line Tools if `cc` is missing:
```sh
xcode-select --install
```
Run from the directory containing the Makefile. Use `make clean` before
rebuilding an older checkout. If the 1,000-connection test reports a low
file descriptor limit, try `ulimit -n 4096` within the current shell.
The portable backend was regression-tested on Linux (`make portable-test`);
a native macOS CI job is included but not yet run. Linux benchmark numbers
below are historical measurements, not macOS results.



```sh
make -j
make test
./build/distributed-db --config configs/node1.conf
# In another terminal:
./build/db-cli 127.0.0.1 7001
```

CMake alternative:
```sh
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake -j
ctest --test-dir build-cmake --output-on-failure
```

CLI example:
```
db> PUT username Alok
OK
db> GET username
Alok
db> EXISTS username
1
db> DELETE username
OK
db> GET username
NOT_FOUND
```

## Enable persistence
```sh
./build/distributed-db --config configs/persistent.conf
# Use db-cli as above; SAVE checkpoints the LSM.
```
Use a distinct port and data directory per process. All successful persistent
mutations are WAL synchronized (Linux fdatasync, portable fsync) before acknowledgement; restart recovers the data.
The data directory is exclusively locked. Run `make storage-test` for storage
and crash-recovery tests.

## Commands
| Command | Meaning |
|---|---|
| PUT key value | Insert/update (binary wire supports empty values) |
| GET key | Retrieve value or NOT_FOUND |
| DELETE key | Delete or NOT_FOUND |
| SCAN start end | Inclusive sorted range (1 MiB limit, no pagination yet) |
| EXISTS key | 1 or 0 |
| COUNT | Exact live key count |
| FLUSH | Remove all records |
| PING | PONG |
| INFO | Engine and durability mode |
| STATS | Request, key, connection and pool metrics |
| SAVE | Checkpoint persistent store; UNSUPPORTED in memory mode |
| REPLICATE | Cluster status; UNSUPPORTED standalone |
| ROUTE key | Advisory hash-ring owner; not active sharding |

Wire format and exact responses: [protocol](docs/networking.md). Interactive
CLI accepts textual keys; binary clients use arbitrary byte strings.
Standalone node configs on ports 7001–7003 are independent. Use the distinct
cluster-node configs below for actual replication.

## Tests and troubleshooting
```sh
make test
make sanitize
# Only if LeakSanitizer is blocked by the host environment:
ASAN_OPTIONS=detect_leaks=0 make sanitize
```
Expected results and per-module implementation notes: [Phase 1 guide](docs/phase1.md).
Port conflicts: edit config port; resource exhaustion: check file-descriptor
limits; malformed headers: connection closed; large scans: narrow range.
The server logs readiness/shutdown to stderr; SIGTERM/SIGINT closes all clients
and joins workers. Memory-mode shutdown does not persist data; persistent-mode shutdown retains WAL.

## Run a three-node cluster
```sh
./scripts/start_cluster.sh
./build/db-cli 127.0.0.1 7101  # leader: PUT/GET
./build/db-cli 127.0.0.1 7102  # follower: reads and REPLICATE
./scripts/stop_cluster.sh
make cluster-test
```
Leader writes are acknowledged after local file synchronization. Followers asynchronously
fetch records, durably apply them, and report their applied sequence. Follower
reads may be stale; follower PUT/DELETE/FLUSH return READ_ONLY. Automatic
election is deliberately disabled; the cluster cannot accept writes while the
leader is unavailable. Each log is retained for initial/incremental replay.

## Storage and replication
[Storage engine](docs/storage_engine.md) documents the implemented skip-list
MemTable, WAL, checksummed indexed and Bloom-filter SSTables, background
L0-to-L1 compaction, and recovery. [Architecture](docs/architecture.md) includes
the long-term design, beyond the two-level implementation.
[Replication design](docs/replication.md) explains the implemented fixed-leader
replication, heartbeat statuses, log catch-up and advisory hash ring. No quorum,
automatic failover, dynamic membership or active sharding is implemented.

## Reproduce benchmarks
```sh
./scripts/run_benchmarks.sh
```
Uses custom C timing clients, fresh stores, 3 repetitions per workload and
concurrency, result JSON in `benchmarks/results.json`. See [methodology](docs/benchmarking.md).

## Actual Phase 1 performance (measured, not targets)

Run at 2026-12-14T17:14:08Z on AMD EPYC 9V74 80-Core Processor (9 logical CPUs available),
Linux-6.18.64-x86_64-with-glibc2.41; cc (Debian 14.2.0-19) 14.2.0; Make default release: -O2 -g -std=c17 -pthread.
Four server workers, IPv4 loopback, 13-byte keys, 64-byte values, 1 outstanding
request per client, 1,500 timed operations/client, three randomized trials per
cell (seed 2026), fresh server per trial. GET/DELETE/SCAN/mixed preload
1,510 keys/client; PUT starts empty. SCAN returns ten 64-byte records.
Mixed is 70% GET and 30% PUT. Each line is the median of trial-level metrics.
Latency is round-trip microseconds. Max column is worst observation across trials.

| Operation | Clients | Ops/s | Avg µs | P50 µs | P95 µs | P99 µs | Max µs | RSS KiB after run* |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| PUT | 1 | 35,982 | 27.7 | 25.2 | 37.1 | 75.0 | 3659.3 | 1,116 |
| PUT | 4 | 105,103 | 33.3 | 29.8 | 53.7 | 97.5 | 6119.9 | 1,824 |
| PUT | 16 | 228,923 | 55.7 | 44.5 | 124.6 | 236.6 | 6663.0 | 4,804 |
| GET | 1 | 55,070 | 18.0 | 16.4 | 18.3 | 64.0 | 436.6 | 1,128 |
| GET | 4 | 124,427 | 25.7 | 20.9 | 37.6 | 68.7 | 3968.1 | 1,848 |
| GET | 16 | 298,627 | 45.1 | 36.8 | 86.8 | 137.5 | 3510.1 | 4,844 |
| DELETE | 1 | 49,954 | 19.8 | 16.0 | 24.1 | 48.0 | 1686.5 | 1,128 |
| DELETE | 4 | 156,986 | 24.4 | 21.3 | 36.6 | 58.7 | 901.6 | 1,852 |
| DELETE | 16 | 283,904 | 42.0 | 35.1 | 92.5 | 139.0 | 4468.8 | 4,840 |
| SCAN | 1 | 20,965 | 47.5 | 43.7 | 70.3 | 119.5 | 364.5 | 1,132 |
| SCAN | 4 | 22,796 | 150.3 | 148.6 | 213.4 | 301.7 | 5291.4 | 1,876 |
| SCAN | 16 | 3,990 | 3559.3 | 2981.5 | 6241.9 | 7306.5 | 27748.6 | 4,872 |
| MIXED | 1 | 54,602 | 18.1 | 16.2 | 21.1 | 70.0 | 236.2 | 1,124 |
| MIXED | 4 | 120,114 | 24.2 | 20.9 | 35.0 | 75.1 | 535.4 | 1,848 |
| MIXED | 16 | 253,409 | 45.3 | 36.0 | 96.3 | 152.3 | 3977.3 | 4,836 |

* RSS is a post-workload process snapshot, not peak or per-client memory.

### I/O comparison — median operations/s

| Workload | Clients | Vectored (writev) | Contiguous (copy + send) |
|---|---:|---:|---:|
| GET | 1 | 55,070 | 40,357 |
| GET | 4 | 124,427 | 126,739 |
| GET | 16 | 298,627 | 274,857 |
| SCAN | 1 | 20,965 | 17,977 |
| SCAN | 4 | 22,796 | 24,422 |
| SCAN | 16 | 3,990 | 3,802 |

Both modes use readv on request bodies. This compares response framing only;
results are workload- and host-dependent, not proof of a zero-copy advantage.

### Allocator comparison

Single-threaded batches of 4,096 live 64-byte objects; 500 batches per trial;
2,048,000 allocation/free pairs, initialize and read each object. Median of 3 trials.

| Allocator | ns per alloc/free pair |
|---|---:|
| malloc | 11.34 |
| pool | 14.98 |

The pool pays mutex overhead even in this single-threaded case. Its reason
for inclusion is bounded-slot reuse and observability, not an established speedup.
Raw 63 network and 6 allocator trials: [results.json](benchmarks/results.json).
The 1,000-connection functional test passed; this is separate from throughput.
SCAN is expensive because it locks and visits every shard, then sorts results.
Shared VM CPU scheduling and client CPU influence measurements; not production SLA.

## Known limitations and future improvements

- Memory mode is volatile; persistent mode is available via storage=lsm, with
  two-level full-overlap compaction. Cluster mode retains an unbounded history.
- Fixed worker pool, bounded handoff and 4,096 active connections per worker;
  no global dataset memory quota or per-client total request deadline.
- IPv4 only, unauthenticated protocol, no TLS; localhost is the default.
- Full asynchronous replication, static membership, no voting/election or
  automatic failover; no per-shard routing/data redistribution.
- SCAN full scan/no pagination; memory mode locks all shards, LSM mode holds its
  storage mutex. Large scans can stall writes.
- No lock-free queue: safe mutex and eventfd/pipe handoff were chosen deliberately.
- ASan/UBSan passed with leak detection disabled; TSan core passed with the
  unsupported deadlock checker disabled. No full race/leak proof. CMake, perf,
  Valgrind and Clang unavailable in this environment. CI configuration not yet run.
- Persistent mode serializes file synchronization and disk reads; compaction rewrites all
  L1 at each flush. No power-cut or hardware durability proof.
- Select a distribution license before redistribution; LICENSE records that no grant
  has been selected. See [roadmap](docs/architecture.md) for later milestones.

## Actual Phase 2 persistent performance (measured)

Run at 2026-12-14T17:22:56Z on AMD EPYC 9V74 80-Core Processor, 9 available CPUs, Linux-6.18.64-x86_64-with-glibc2.41; cc (Debian 14.2.0-19) 14.2.0; -O2 -g -std=c17 -pthread.
Strict fdatasync on every persistent mutation, 64 KiB MemTable limit, four
workers, localhost TCP, 13-byte keys and 64-byte values. 300 timed ops/client
and three fresh-store trials per cell; PUT begins empty, others preload 310
keys/client. SCAN returns ten records. Mixed 70% GET, 30% PUT. Median trial
metrics (worst max across all trials); SAVE after measurement, not timed.
GET/SCAN may read a combination of MemTable and disk, not a disk-only workload.

| Operation | Clients | Ops/s | Avg µs | P50 µs | P95 µs | P99 µs | Max µs | Compactions after SAVE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| PUT | 1 | 31,729 | 31.0 | 26.7 | 52.5 | 116.3 | 311.5 | 2 |
| PUT | 4 | 76,999 | 43.8 | 35.2 | 96.9 | 162.2 | 1407.2 | 5 |
| GET | 1 | 26,496 | 37.2 | 31.9 | 63.5 | 171.1 | 1465.9 | 2 |
| GET | 4 | 28,799 | 132.3 | 116.3 | 241.8 | 388.9 | 4658.4 | 5 |
| DELETE | 1 | 26,384 | 37.7 | 33.0 | 63.2 | 87.2 | 386.7 | 2 |
| DELETE | 4 | 28,682 | 135.9 | 134.5 | 258.2 | 356.6 | 1269.2 | 8 |
| SCAN | 1 | 4,752 | 209.7 | 225.1 | 385.1 | 411.5 | 511.7 | 2 |
| SCAN | 4 | 1,240 | 3200.7 | 3179.5 | 3968.5 | 5652.3 | 29146.0 | 5 |
| MIXED | 1 | 25,210 | 39.0 | 35.5 | 60.4 | 101.3 | 1323.8 | 2 |
| MIXED | 4 | 29,166 | 135.7 | 135.5 | 238.7 | 338.0 | 2829.1 | 6 |

Raw results: [storage_results.json](benchmarks/storage_results.json). Reproduce
with `make all benchmarks && python3 benchmarks/run_storage.py`.
Storage results are not directly comparable with volatile benchmarks because
dataset size and durability differ. Environment sync performance may not
match physical disks; no production SLA is inferred.

## Phase 4: process profiling and sustained stress (measured)

![Measured volatile throughput by client count](benchmarks/throughput.svg)

The chart is generated from the original Phase 1 raw results by
`python3 benchmarks/chart.py`. All prior benchmarks are historical baseline
measurements at their corresponding milestone (not reruns of the final build).

Phase 4 resource run: 2026-12-14T17:30:18Z on AMD EPYC 9V74 80-Core Processor, 9 logical
CPUs available, Linux-6.18.64-x86_64-with-glibc2.41, cc (Debian 14.2.0-19) 14.2.0,
-O2 -g -std=c17 -pthread. Four workers; 64 clients; 1,000 operations/client/round; 70% GET,
30% PUT; 64-byte values; 13-byte keys; preload 1,010 keys/client each round.
Minimum 10 seconds sustained, new connections per round.

| Metric | Measured result |
|---|---:|
| Timed operations | 1,472,000 |
| Wall time including preload & reconnect | 10.245 s |
| Rounds | 23 |
| Median round throughput (timed operations only) | 316,240 ops/s |
| Median round P99 | 483.9 µs |
| Worst round P99 | 746.8 µs |
| Server process CPU utilization (one-core = 100%) | 304.0% |
| Voluntary thread context switches (delta) | 40,765 |
| Involuntary thread context switches (delta) | 312,934 |
| Final process RSS | 11,464 KiB |
| Process high-water RSS (VmHWM) | 11,464 KiB |
| Final live keys | 64,640 |
| Pool live/reserved slots | 64,640 / 64,768 |
| Pool unused slot bytes | 6,144 |
| 1,000 open sockets: process RSS baseline → after | 896 → 1,068 KiB |
| 1,000 open sockets: process fd count baseline → after | 13 → 1,013 |
| Server request errors | 0 |

CPU and RSS come from /proc (server only), not hardware counters. The CPU and
context-switch deltas include preloads; throughput and latency exclude them.
RSS change excludes kernel socket memory and is a coarse snapshot, not a true
per-connection memory estimate. Pool slack covers its own slots only; libc heap
fragmentation is not measured. Raw data: [profile_results.json](benchmarks/profile_results.json).

Interruption stress: 8 writers, 1,280 idempotent PUTs acknowledged, 80
reconnect/retries, killed one follower and the fixed leader while writes were
in progress, then restarted; all three nodes converged in 0.722 seconds in
this measured run. Retrying identical puts preserves the intended state;
this is not exactly-once execution or automatic failover.

```sh
make stress-test
make profile
# Longer sustained load (bounded by your resources):
python3 benchmarks/profile.py --duration 60 --clients 64 --ops 3000
python3 benchmarks/chart.py
```

Detailed [profiling methodology and limits](docs/benchmarking.md).

## Verification record and Git history

See [verification](docs/verification.md) for the actual test outcomes and
remaining limitations. Each milestone was committed locally in order and can be
restored from the Git bundle distributed with the project. GitHub repository
Alok200336/New-Project was reachable but its integration returned HTTP 403 on
file and blob creation; remote publication could not be verified. The local
history and tags were preserved without collapsing milestones.

### macOS benchmark note
The C benchmark clients build on both paths. Process profiling and the Python
benchmark report collectors that read Linux `/proc` remain Linux-only. Preserve
the provided Linux measurements; do not represent them as Mac performance.

## Apple M2 Performance Benchmarks

### Test Environment

- Device: MacBook Air
- Processor: Apple M2 (8 CPU cores)
- RAM: 8 GB
- OS: macOS 26.6.2
- Network backend: POSIX poll()
- Storage mode: In-memory

### Benchmark Results

| Workload | Clients | Operations/sec | Avg Latency | P99 Latency |
|---|---:|---:|---:|---:|
| PUT | 16 | 177,312 | 84.70 us | 213 us |
| GET | 16 | 178,951 | 83.06 us | 205 us |
| DELETE | 16 | 187,687 | 79.29 us | 190 us |
| SCAN | 16 | 6,190 | 2120.19 us | 3997 us |
| Mixed | 16 | 187,052 | 80.31 us | 203 us |
| Mixed | 64 | 204,658 | 285.50 us | 758 us |

### Memory Allocator Performance

| Allocator | Time per allocation/free pair |
|---|---:|
| Standard malloc/free | 34.36 ns |
| Custom memory pool | 17.43 ns |

The custom memory pool achieved a 1.97x speedup
in this microbenchmark.

### macOS Verification

- AddressSanitizer and UndefinedBehaviorSanitizer: Passed
- 1,000 simultaneous connections: Passed
- Distributed interruption stress test: Passed
- Acknowledged PUT operations: 1,280
- Three-node convergence time: 0.942 seconds

Raw benchmark outputs are available in the results/ directory.

These are measured single-run results. Repeated trials
and operation-status validation remain necessary for
rigorous performance comparisons.

