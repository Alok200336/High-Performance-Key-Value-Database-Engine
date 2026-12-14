# Benchmark methodology
Use release optimization, monotonic timing, warmed data, deterministic workloads
and independent client connections. Report total successful operations / wall
time and average, p50/p95/p99/max round-trip latency. Record workload, dataset,
client count, bytes, OS, compiler, CPU, build and seed. Local loopback measures
client + server, not network deployment. Compare allocator and scatter/gather
with identical workloads; do not invent measurements or infer causality from
one noisy run. Record unavailable tooling.
