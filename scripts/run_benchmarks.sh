#!/usr/bin/env bash
# Runs the whole benchmark grid and produces results/bench.csv, results/env.txt
# and the plots in results/. Usage: ./scripts/run_benchmarks.sh  (QUICK=1 for a short run)
set -euo pipefail
cd "$(dirname "$0")/.."
make -s build/bench
mkdir -p results
OUT=results/bench.csv
PLOTDIR=results
if [[ "${QUICK:-0}" == "1" ]]; then
  # Quick runs go to their own folder so they never overwrite the figures used in REPORT.md.
  OUT=results/quick/bench_quick.csv
  PLOTDIR=results/quick
  mkdir -p "$PLOTDIR"
fi

{
  echo "date: $(date -u +%Y-%m-%dT%H:%MZ)"
  echo "compiler: $(g++ --version | head -1)"
  echo "flags: -std=c++20 -O2 -Wall -Wextra -Werror"
  echo "cpu: $(lscpu 2>/dev/null | grep 'Model name' | sed 's/.*: *//' || echo unknown)"
  echo "cores: $(nproc)"
  echo "kernel: $(uname -sr)"
  echo "memory: $(free -h 2>/dev/null | awk '/Mem:/{print $2}')"
} > "$PLOTDIR/env.txt"

# Core families + the sortperf.py-style families (see bench/generators.hpp).
DISTS=random,sorted,reversed,almost_sorted,sawtooth,many_equal,asc_3swaps,asc_plus10,asc_1pct,dup4,all_equal
KS=1,2,4,8,16,32,64,128,256,512,1024,2048,4096,8192,16384,32768
if [[ "${QUICK:-0}" == "1" ]]; then
  ./build/bench --sizes 1000,10000,100000 --dists $DISTS --reps 3 > "$OUT"
  ./build/bench --sizes 100000 --dists kruns --k 1,4,16,64,256,1024 --reps 3 | tail -n +2 >> "$OUT"
else
  # 5 repetitions up to 1e6, 3 for the two largest sizes (time budget).
  ./build/bench --sizes 1000,3162,10000,31623,100000,316228,1000000 --dists $DISTS --reps 5 > "$OUT"
  ./build/bench --sizes 3162278,10000000 --dists $DISTS --reps 3 | tail -n +2 >> "$OUT"
  # k-runs sweep at n = 1e6: TimSort should cost about n log2 k comparisons.
  ./build/bench --sizes 1000000 --dists kruns --k $KS --reps 5 | tail -n +2 >> "$OUT"
fi
python3 scripts/plot.py "$OUT" "$PLOTDIR"
echo "wrote $OUT, $PLOTDIR/summary.csv and plots in $PLOTDIR/"
