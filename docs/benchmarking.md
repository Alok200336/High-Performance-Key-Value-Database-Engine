# Benchmark methodology
Use release optimization, monotonic timing, warmed data, deterministic workloads
and independent client connections. Report total successful operations / wall
time and average, p50/p95/p99/max round-trip latency. Record workload, dataset,
client count, bytes, OS, compiler, CPU, build and seed. Local loopback measures
client + server, not network deployment. Compare allocator and scatter/gather
with identical workloads; do not invent measurements or infer causality from
one noisy run. Record unavailable tooling.

## Implemented suite
- `benchmarks/benchmark.c`: closed-loop C client threads, monotonic nanosecond
  time, validates every status and response size, emits average/P50/P95/P99/max.
- `benchmarks/run.py`: randomized 63 network trials, fresh volatile stores,
  1/4/16 clients, all five workloads and vectored/contiguous comparison.
- `benchmarks/allocator_bench.c`: 2,048,000 allocation/free pairs per trial,
  compares aligned object pool with malloc; reports observed ns/pair.
- `benchmarks/run_storage.py`: 30 durable-mode trials with fdatasync and 64 KiB
  memtable; reports compactions and exact workload parameters.
- `benchmarks/profile.py`: Linux /proc RSS, VmHWM, process CPU and thread
  context switches, open descriptor count, pool slack, 1,000 idle sockets,
  configurable sustained rounds with 64 clients by default.
- `benchmarks/chart.py`: reproducible SVG from the original measured JSON.
- `tests/stress/test_interruption.py`: 1,280 idempotent writes during real
  follower and leader kills/restarts, validates converged values.

Run `make profile` or `python3 benchmarks/profile.py --duration 60 --clients 64
--ops 3000` after compilation. Resource limits and memory settings should match
your hardware; 1,000 idle connections is tested separately from 64 active clients.
The suite does not claim sustained throughput with 1,000 active clients.
The process CPU profile is coarse; no hardware cache counter, hottest-function,
system-call or lock-contention measurements were possible here. Perf, Valgrind,
Clang and CMake were absent. Example commands to run on a normal Linux machine
with these tools (start a server first and supply its PID, replace PID literally):
```sh
perf stat -p PID -e task-clock,context-switches,cycles,instructions,cache-misses -- sleep 10
perf record -g -p PID -- sleep 10
perf report
valgrind --leak-check=full --show-leak-kinds=all ./build/distributed-db
```
Attach actual tool outputs when available; do not infer hardware counters from
RSS or syscall behavior. ASan/UBSan passed (LeakSanitizer blocked by restricted
host), TSan core passed with its deadlock detector disabled. GCC -fanalyzer
server/CLI build was clean after making level-zero skip-list insertion explicit.

Optimization choices informed by measurements: preserve vectored framing
without claiming zero copy; retain simple mutex/eventfd dispatch; avoid a
lock-free freelist whose reclamation is unverified. Pool microbenchmark
was slower than malloc, so pool is for reuse and introspection. Memory SCAN
visits all shards and sorts, and durable SCAN merges from disk under the mutex;
both are the main measured throughput bottlenecks. Finer range indexes, disk
iterator seek via sparse index, and independent I/O/storage execution are the
next engineering targets. No unsupported speedup claim is made.
