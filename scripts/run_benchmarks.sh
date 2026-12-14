#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")/.."
make all benchmarks
exec python3 benchmarks/run.py "$@"
