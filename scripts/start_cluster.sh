#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")/.."
make all
mkdir -p data/cluster-pids
for n in 1 2 3; do
  f="data/cluster-pids/node$n.pid"
  if [ -f "$f" ] && kill -0 "$(cat "$f")" 2>/dev/null; then
    echo "Node $n PID already running; stop existing cluster first" >&2; exit 1
  fi
done
for n in 1 2 3; do
  "$(pwd)/build/distributed-db" --config "$(pwd)/configs/cluster-node$n.conf" >"data/cluster-pids/node$n.log" 2>&1 &
  echo "$!" > "data/cluster-pids/node$n.pid"
done
for n in 1 2 3; do
  attempts=0
  until python3 -c 'import subprocess,sys
try:
    p=subprocess.run(["./build/db-cli","127.0.0.1",sys.argv[1]],input=b"PING\nQUIT\n",stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=1)
    sys.exit(0 if p.returncode==0 and b"PONG" in p.stdout.splitlines() else 1)
except (OSError,subprocess.TimeoutExpired):
    sys.exit(1)' "$((7100+n))"; do
    attempts=$((attempts+1))
    if [ "$attempts" -ge 50 ]; then
      echo "Node $n failed readiness; check data/cluster-pids/node$n.log" >&2
      ./scripts/stop_cluster.sh
      exit 1
    fi
    sleep 0.1
  done
done
echo "Ready: fixed leader port 7101; follower ports 7102, 7103. Inspect REPLICATE for catch-up status."
