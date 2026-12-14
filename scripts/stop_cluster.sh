#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")/.."
for n in 1 2 3; do
  f="data/cluster-pids/node$n.pid"
  [ -f "$f" ] || continue
  pid=$(cat "$f")
  case "$pid" in ''|*[!0-9]*) echo "Invalid PID in $f" >&2; continue;; esac
  [ "$pid" -gt 1 ] || continue
  expected="$(pwd)/build/distributed-db --config $(pwd)/configs/cluster-node$n.conf"
  # New launches use absolute paths. Preserve the original Linux relative-path
  # check for users who still have nodes running from an older version.
  actual=$(ps -ww -p "$pid" -o command= 2>/dev/null || true)
  if [ "$actual" = "$expected" ] ||
     { [ -r "/proc/$pid/cmdline" ] && [ "$(readlink "/proc/$pid/cwd" 2>/dev/null || true)" = "$(pwd)" ] && tr '\000' ' ' < "/proc/$pid/cmdline" | grep -Fq "distributed-db --config configs/cluster-node$n.conf"; }; then
    kill -TERM "$pid"
  elif kill -0 "$pid" 2>/dev/null; then
    echo "Refusing to signal PID $pid: command does not match node $n" >&2
    continue
  fi
  rm -f "$f"
done
