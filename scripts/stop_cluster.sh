#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")/.."
for n in 1 2 3; do
  f="data/cluster-pids/node$n.pid"
  [ -f "$f" ] || continue
  pid=$(cat "$f")
  # Verify command line before sending a signal; stale PID can be reused.
  if [ -r "/proc/$pid/cmdline" ] && [ "$(readlink "/proc/$pid/cwd" 2>/dev/null || true)" = "$(pwd)" ] && tr '\000' ' ' < "/proc/$pid/cmdline" | grep -Fq "distributed-db --config configs/cluster-node$n.conf"; then
    kill -TERM "$pid"
  fi
  rm -f "$f"
done
