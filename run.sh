#!/bin/bash
set -e

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$DIR"

echo "=== Building Uprobe Benchmark Suite ==="
make -j$(nproc)

echo "=== Running Benchmark Suite ==="
sudo python3 run_benchmark.py
