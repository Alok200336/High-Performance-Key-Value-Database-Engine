# Phase 1 implementation and verification guide

## Modules
| File | Responsibilities |
|---|---|
| include/protocol.h, src/network/protocol.c | Big-endian frame header, bounds and semantic validation |
| include/allocator.h, src/memory/allocator.c | Aligned reusable object slabs and request arenas |
| include/hash_table.h, src/indexing/hash_table.c | Sharded hash buckets, resize, binary key/value ownership, consistent range scan |
| include/commands.h, src/commands/commands.c | Command dispatch, status values and approximate metrics |
| include/connection.h, src/server/connection.c | Incremental reads, readv/writev, response lifetime, idle timer |
| include/thread_pool.h, src/concurrency/thread_pool.c | Bounded dispatch, worker epoll loops, eventfd wakeup, connection ownership |
| include/network.h, src/network/tcp.c | IPv4 TCP listener and blocking CLI connect |
| include/server.h, src/server/server.c, src/main.c | Signal handling, acceptance, orderly shutdown |
| src/utils/config.c | Strict text configuration parsing (future-phase keys reserved) |
| src/network/client.c | Interactive CLI and binary response decoding |
| tests/unit/test_core.c | Protocol, allocator, table and concurrent mutation tests |
| tests/integration/test_server.py | Live TCP, 1000 sockets, client, malformed and partial frames |
| benchmarks/benchmark.c, allocator_bench.c, run.py | C clients, latency collection, allocator test, randomized repeated runs |

## Build/test
Linux with GCC or Clang, POSIX pthreads, Make and Python 3. CMake is supplied
as an alternative; CI configuration checks it on a normal Linux runner.

```bash
make -j
make test
make sanitize
# On ptrace-restricted environments only:
ASAN_OPTIONS=detect_leaks=0 make sanitize
./scripts/run_benchmarks.sh
```

Expected test output starts with PASS core and then PASS integration for each I/O
mode. The benchmark produces raw JSON and prints measured operations/s.
No external database dependencies.

## Troubleshooting
* Address already in use: choose an unused port in the node config.
* Connection refused: confirm server is running and host/port match.
* Too many open files for 1000-client test: increase soft fd limit on your
  development machine (e.g. ulimit -n 4096, subject to hard limit).
* LIMIT on SCAN: use narrower key ranges (1 MiB response limit).
* Broken pipe or timeout: client is disconnected; reconnect and retry only
  idempotent mutations if outcome might be unknown.
* LeakSanitizer can fail under ptrace/container restrictions: use a normal Linux
  runner for full leak checking; detect_leaks=0 tests ASan/UBSan only.
* CMakelist and Makefile use strict compiler warnings. CMake must be installed.
  GCC's static analyzer can run with make BUILD=build-analyze
  CFLAGS='-O0 -g -std=c17 -Wall -Wextra -Wpedantic -pthread -fanalyzer' all.

## Verification notes
Normal integration/unit tests pass both vectored and contiguous modes. GCC
-fanalyzer builds the server and CLI with no diagnostics. ASan/UBSan tests pass
with leak detection disabled (LeakSanitizer itself fails in the execution
environment). TSan unit test passes with detect_deadlocks=0; its built-in lock
graph checker errors at 64 simultaneous locks, so this is not a deadlock or
whole-server race proof. Phase 1 uses ascending shard lock order and no
socket I/O under storage locks. Valgrind, perf, Clang and CMake were not installed
in this environment; CI workflow is provided but not executed here.
