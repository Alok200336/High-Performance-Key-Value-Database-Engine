# Verification record — 14 December 2026

Environment: Linux x86_64, GCC 14.2.0, GNU Make, Python 3; 9 logical CPUs
available, AMD EPYC 9V74. Normal builds use -O2 -g, C17, pthread and strict
-Wall -Wextra -Wpedantic -Werror. All tests use actual processes and temporary
data directories where relevant.

| Command / test | Observed result |
|---|---|
| make test | PASS core, protocol, allocator, concurrent hash, binary TCP and CLI in both I/O modes, 1,000 simultaneous connections |
| make storage-test | PASS skip list, Bloom, WAL checksum and torn tail, indexed SSTable, compaction, process-kill recovery, corrupt file rejection, disk-output error |
| make cluster-test | PASS three-node fixed-leader replication, follower read-only, late join, catch-up, heartbeat, leader/follower restart; hash placement test (2,144 of 10,000 keys moved only to fourth added node) |
| make stress-test | PASS 1,280 acknowledged idempotent PUTs, 80 reconnect/retries, 3 nodes converged in 0.722s |
| ASAN_OPTIONS=detect_leaks=0 make sanitize | PASS regular suite under ASan/UBSan |
| ASAN_OPTIONS=detect_leaks=0 python3 tests/stress/test_interruption.py build-san/distributed-db | PASS 1,280 acknowledged PUTs, 86 retries, convergence in 0.765s |
| GCC -fanalyzer server/CLI | Compiled without diagnostics after explicit skip-list level-zero linking |
| Phase 1 TSan core | PASS with TSAN_OPTIONS=detect_deadlocks=0; default deadlock graph checker hit internal 64-lock limit |
| Phase 1 benchmark | 63 network trials, 6 allocator trials, raw JSON and README summary |
| Phase 2 benchmark | 30 persistent trials, raw JSON and README summary |
| Phase 4 profile | 23 rounds, 1,472,000 timed ops, server resource snapshots, no server request errors |

Not verified: full leak-detection (LeakSanitizer failed due environment);
whole-server/cluster TSan, physical power-loss tests, automatic consensus,
active sharding, arbitrary membership migration, hardware cache/cycle
profiling, perf, Valgrind, Clang, CMake execution and remote GitHub Actions.
The CMake targets and CI workflow are provided for a normal Linux runner.
No proof of no races/leaks/deadlocks is claimed.

The original attached requirements were broader than this verified release.
Implemented cluster is static, fully replicated, fixed-leader with unbounded
history and no automatic election. The ring is advisory only. Storage compacts
all L0 into a single L1; no deeper levels or snapshot-based replication/log
pruning. The full production hardening and lengthy stress campaign remain future work.

## macOS compatibility update

The original Linux-only socket, readiness and signal APIs caused compile
errors on macOS. The revised build retains the Linux fast path and defaults
to a portable POSIX backend on macOS. The fallback is selected on Linux for
testing via `make portable-test`; it uses poll/pipe, accept/fcntl, POSIX signals
and fsync instead of Linux-specific interfaces.

Observed after implementing the portability changes:

| Command | Observed result |
|---|---|
| make -j4 all benchmarks | PASS, original Linux backend |
| make -j4 BUILD=build-portable PORTABLE=1 all benchmarks | PASS, portable backend on Linux |
| make -j4 test stress-test | PASS, unit, both TCP I/O modes including 1,000 simultaneous connections, persistent recovery, three-node replication and interruption stress |
| make -j4 portable-test | PASS, equivalent unit, TCP, recovery, replication and interruption stress tests using the portable backend |

The Mac-specific compilation and execution branch has **not** been run on
physical macOS hardware in this workspace. The macOS GitHub Actions job is
configured but has not been executed. The original Linux measurements are
retained verbatim; no macOS performance claims are made. Linux-only procfs
profiling remains Linux-only. The storage engine still fails closed on
directory or file sync errors; native Apple filesystem durability is not
independently verified.
