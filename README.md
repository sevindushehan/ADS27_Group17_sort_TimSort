# ADS27 Group 17: TimSort

Algorithms and Data Structures, Part I (University of Trento, 2026/27), Algorithmic Heritage project.
Algorithm: **TimSort** (Tim Peters, 2002), reconstructed from Peters' design note `listsort.txt`
and the CPython code it documents, including the 2015 fix of `merge_collapse` by de Gouw et al.

The analysis (history, pseudocode, complexity, experiments, legacy) is in [REPORT.md](REPORT.md).

## Requirements

* g++ 12 or newer (tested with g++ 13.3.0), GNU make
* Python 3 with matplotlib, only for the plots (`pip install matplotlib`)

All code builds with `-std=c++20 -O2 -Wall -Wextra -Werror` and zero warnings.

## Build and test

```sh
make            # builds build/test_timsort and build/bench
make test       # correctness tests (about 2 s)
make asan       # the same tests under AddressSanitizer + LeakSanitizer + UBSan (about 10 s)
```

Both test targets print one line per test group and exit with a non-zero status on any failure,
leak, or memory error. Expected output ends with `237 checks, 0 failures`.

## Benchmarks

```sh
make bench-quick   # small grid, a few seconds -> results/quick/ (CSV + plots, not committed)
make bench         # full grid used in REPORT.md (about 15 min) -> results/bench.csv + plots
make plots         # redraw the plots from an existing results/bench.csv
```

`scripts/run_benchmarks.sh` records the machine in `results/env.txt`, runs `build/bench` over the grid
and calls `scripts/plot.py`. All inputs come from a seeded `std::mt19937_64`, so runs are reproducible.
To run a single configuration by hand:

```sh
./build/bench --sizes 1000000 --dists random,sawtooth --algos timsort,std_sort --reps 5
./build/bench --sizes 1000000 --dists kruns --k 1,16,256 --reps 5
```

**Algorithms compared:** `timsort` (ours), `timsort_nogallop` (ours with galloping mode disabled, an ablation),
`std_stable_sort` and `std_sort` (libstdc++). The std algorithms count comparisons through a counting comparator,
so all four pay the same counting overhead.

**Input families** (`bench/generators.hpp`):

| name | description |
|---|---|
| `random` | uniform 32-bit integers |
| `sorted` / `reversed` | ascending / strictly descending |
| `almost_sorted` | sorted, then n/100 random pairs swapped |
| `sawtooth` | 32 ascending teeth of equal length |
| `many_equal` | uniform values in [0, 16) |
| `asc_3swaps`, `asc_plus10`, `asc_1pct`, `dup4`, `all_equal` | modelled on Peters' `sortperf.py`: 3sort, +sort, %sort, ~sort, =sort |
| `kruns` | k ascending runs of sorted random values (sweep over k at n = 10^6) |

Sizes: 10^3 to 10^7 in half-decade steps (5 repetitions up to 10^6, 3 above). One CSV row per run:
`algorithm, distribution, k, n, rep, comparisons, element_swaps, buffer_moves, alloc_count, peak_aux_bytes, elapsed_us`.
`results/summary.csv` holds the medians, `results/summary.md` the tables used in the report.

## Repository layout

```
include/metrics.hpp       provided course header (unchanged)
include/sort_buffer.hpp   SortBuffer: the required raw-pointer container
include/timsort.hpp       the algorithm (template core), every choice tagged
src/sort_buffer.cpp       SortBuffer implementation (rule of five)
src/timsort.cpp           void heritage::sort(SortBuffer&, SortMetrics&)
tests/test_timsort.cpp    correctness tests
bench/bench.cpp           benchmark driver (CSV on stdout)
bench/generators.hpp      seeded input generators
scripts/run_benchmarks.sh full benchmark pipeline
scripts/plot.py           medians, Markdown tables, plots
results/                  CSV, environment, plots used in REPORT.md
```

## Implementation notes

* Required interface: `heritage::SortBuffer` (raw `int* data`, `size_t size`, `explicit SortBuffer(size_t)`,
  destructor, `begin()`, `end()`) and `void heritage::sort(SortBuffer&, SortMetrics&)`.
  `sort` adds its cost to the metrics, including `elapsed_us` via `ScopedTimer`, so call `m.reset()` before each run.
* No standard containers anywhere in the algorithm. The pending-run stack is a fixed array of 85 entries;
  the merge scratch area is one raw `new T[]` array grown on demand (at most n/2 elements) and freed by
  the merge state's destructor.
* Every line of `include/timsort.hpp` that encodes a design decision is tagged `[listsort.txt]`,
  `[de Gouw 2015]` or `[our choice]`, so the reader can tell what came from the source and what came from us.
* Metrics: `comparisons` counts every call to the comparator; `element_swaps` counts swaps made while reversing
  descending runs; `buffer_moves` counts every other element assignment (copies to and from the scratch array,
  binary insertion shifts, moves inside merges); `alloc_count` and `peak_aux_bytes` describe the scratch array.
* `timsort::Config` exists only for the tests and the ablation: `galloping = false` disables galloping mode,
  `fixed_collapse = false` restores the original 2002 `merge_collapse`, `check_invariant = true` verifies the
  run-stack invariant after every collapse.

## What the tests cover

* `SortBuffer`: empty buffer, value initialisation, deep copy, move, self-assignment.
* Edge cases: n = 0, 1, 2, all equal, alternating values, `INT_MIN`/`INT_MAX`, sizes around 64 and minrun.
* `compute_minrun`: exact values from `listsort.txt` and the range and power-of-two property up to 2^20.
* Every size 0 to 700 and sizes up to 10^6, on all input families, compared element by element with `std::stable_sort`.
* Stability: (key, original index) records on many duplicate-heavy and run-structured inputs, compared with `std::stable_sort`.
* Galloping: inputs that force galloping in both `merge_lo` and `merge_hi`, and the no-galloping ablation.
* Metrics in closed form: sorted input costs exactly n-1 comparisons and no allocation; strictly reversed input costs
  n-1 comparisons and n/2 swaps; scratch memory never exceeds n/2 elements.
* The 2015 bug: de Gouw et al.'s run lengths (120, 80, 25, 20, 30, scaled by 10) break the stack invariant with the
  original rule and not with the fixed one; 200 fuzzed inputs never break it with the fixed rule.

We checked that the tests have teeth: swapping `gallop_right` for `gallop_left` in `merge_lo`, making descending runs
non-strict, removing the 2015 check, or making binary insertion non-stable each makes the suite fail, and removing
the scratch `delete[]` makes `make asan` report the leak.

## Effort division

| Member (name surname, ID) | Contribution |
|---|---|
| Hihara Hewage Sevindu Shehan Nethsara (265149) | **Code:** `SortBuffer` (rule of five), run detection, `minrun`, binary insertion sort and the run-stack / `merge_collapse` logic including the 2015 fix; benchmark driver, input generators and `run_benchmarks.sh`. **Report:** primary sources and historical context (§1 to §3), complexity analysis (§7). |
| Warushavitharana Thineth Wathsuka (261172) | **Code:** galloping search, `merge_lo` / `merge_hi`, scratch-buffer management and metrics counting; the correctness test suite and ASan checks; `plot.py`. **Report:** reconstruction, pseudocode and ambiguities (§4 to §6), experimental evaluation (§8), legacy (§9). |

Both members reviewed each other's code and report sections, and the work was split evenly between the two.
