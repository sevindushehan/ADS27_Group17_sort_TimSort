#!/usr/bin/env python3
"""Aggregate results/bench.csv (median over repetitions) and draw the plots.

Usage: python3 scripts/plot.py results/bench.csv results
Outputs (in the output directory):
  summary.csv                   median of every metric per (algorithm, distribution, n)
  summary.md                    the same at n = 1e6 and the largest n, as Markdown tables
  comparisons_normalized.png    comparisons / (n log2 n), one panel per distribution
  time_per_element.png          median ns per element, one panel per distribution
  time_largest_n.png            median time at the largest n, grouped bars
  galloping_ablation.png        comparisons and time of timsort vs timsort_nogallop
  sortperf_families.png         comparisons / (n log2 n) on the sortperf.py-style inputs
  kruns.png                     comparisons / n vs number of runs k at fixed n
"""
import csv
import math
import statistics
import sys
from collections import defaultdict

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

ALGOS = ["timsort", "timsort_nogallop", "std_stable_sort", "std_sort"]
LABELS = {
    "timsort": "TimSort (ours)",
    "timsort_nogallop": "TimSort, galloping off",
    "std_stable_sort": "std::stable_sort",
    "std_sort": "std::sort",
}
# Fixed categorical order (entity -> colour never changes between plots).
COLORS = {
    "timsort": "#257de0",
    "timsort_nogallop": "#f47230",
    "std_stable_sort": "#00b894",
    "std_sort": "#6a4ce2",
}
MARKERS = {"timsort": "o", "timsort_nogallop": "s", "std_stable_sort": "^", "std_sort": "D"}
DISTS = ["random", "sorted", "reversed", "almost_sorted", "sawtooth", "many_equal"]
SORTPERF = ["asc_3swaps", "asc_plus10", "asc_1pct", "dup4", "all_equal", "random"]
SORTPERF_NAMES = {"asc_3swaps": "3sort: sorted + 3 swaps", "asc_plus10": "+sort: sorted + 10 random at end",
                  "asc_1pct": "%sort: sorted, 1% replaced", "dup4": "~sort: 4 distinct values",
                  "all_equal": "=sort: all equal", "random": "*sort: random"}
METRICS = ["comparisons", "element_swaps", "buffer_moves", "alloc_count", "peak_aux_bytes", "elapsed_us"]
TEXT, GRID = "#191919", "#e4e4e4"

plt.rcParams.update({
    "font.size": 9, "axes.edgecolor": "#9c9c9c", "axes.labelcolor": TEXT, "text.color": TEXT,
    "xtick.color": "#666666", "ytick.color": "#666666", "axes.grid": True, "grid.color": GRID,
    "grid.linewidth": 0.6, "axes.spines.top": False, "axes.spines.right": False,
    "lines.linewidth": 2, "lines.markersize": 4.5, "figure.dpi": 150,
})


def load(path):
    """Returns (med, kmed): medians keyed by (algo, dist, n), and for the
    kruns family keyed by (algo, k, n)."""
    runs = defaultdict(lambda: defaultdict(list))
    kruns = defaultdict(lambda: defaultdict(list))
    with open(path) as f:
        for row in csv.DictReader(f):
            if row["distribution"] == "kruns":
                key, store = (row["algorithm"], int(row["k"]), int(row["n"])), kruns
            else:
                key, store = (row["algorithm"], row["distribution"], int(row["n"])), runs
            for m in METRICS:
                store[key][m].append(float(row[m]))

    def agg(r):
        return {k: {m: statistics.median(v) for m, v in d.items()} | {"reps": len(d["comparisons"])}
                for k, d in r.items()}
    return agg(runs), agg(kruns)


def series(med, algo, dist, fn):
    ns = sorted(n for (a, d, n) in med if a == algo and d == dist)
    return ns, [fn(med[(algo, dist, n)], n) for n in ns]


def panels(med, fn, ylabel, fname, outdir, title, ref=None, logy=False, dists=DISTS, names=None):
    fig, axes = plt.subplots(2, 3, figsize=(11, 6.2), sharex=True)
    for ax, dist in zip(axes.flat, dists):
        for algo in ALGOS:
            ns, ys = series(med, algo, dist, fn)
            if ns:
                ax.plot(ns, ys, marker=MARKERS[algo], color=COLORS[algo], label=LABELS[algo])
        if ref:
            ns = sorted({n for (_, d, n) in med if d == dist})
            ax.plot(ns, [ref(n) for n in ns], color="#9c9c9c", linestyle="--", linewidth=1.2,
                    label="log2(n!) / (n log2 n)  (lower bound)")
        ax.set_xscale("log")
        if logy:
            ax.set_yscale("log")
        ax.set_title((names or {}).get(dist, dist.replace("_", " ")), fontsize=10, loc="left")
        ax.set_ylim(bottom=0 if not logy else None)
    for ax in axes[1]:
        ax.set_xlabel("n (log scale)")
    for ax in axes[:, 0]:
        ax.set_ylabel(ylabel)
    handles, labels = axes.flat[0].get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper center", ncol=5, frameon=False, bbox_to_anchor=(0.5, 0.995))
    fig.suptitle(title, y=0.935, fontsize=11)
    fig.tight_layout(rect=(0, 0, 1, 0.9))
    fig.savefig(f"{outdir}/{fname}")
    plt.close(fig)


def log2_factorial(n):
    return math.lgamma(n + 1) / math.log(2)


def main():
    src, outdir = sys.argv[1], sys.argv[2]
    med, kmed = load(src)
    all_n = sorted({n for (_, _, n) in med})
    nmax = all_n[-1]

    with open(f"{outdir}/summary.csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["algorithm", "distribution", "n", "reps"] + [f"median_{m}" for m in METRICS]
                   + ["comparisons_over_nlog2n", "ns_per_element"])
        order = DISTS + [d for d in SORTPERF if d not in DISTS]
        for (a, d, n) in sorted(med, key=lambda k: (order.index(k[1]) if k[1] in order else 99, k[1], k[2], ALGOS.index(k[0]))):
            v = med[(a, d, n)]
            w.writerow([a, d, n, v["reps"]] + [f"{v[m]:.3f}" if m == "elapsed_us" else int(v[m]) for m in METRICS]
                       + [f"{v['comparisons'] / (n * math.log2(n)):.4f}", f"{v['elapsed_us'] * 1000 / n:.3f}"])

    with open(f"{outdir}/summary.md", "w") as f:
        for n in sorted({x for x in (1000000, nmax) if x in all_n}):
            f.write(f"### n = {n:,}  (median of repetitions; comparisons / (n log2 n), time in ms)\n\n")
            f.write("| distribution | " + " | ".join(f"{LABELS[a]} cmp" for a in ALGOS) + " | "
                    + " | ".join(f"{LABELS[a]} ms" for a in ALGOS) + " |\n")
            f.write("|---" * (1 + 2 * len(ALGOS)) + "|\n")
            for d in DISTS + [d for d in SORTPERF if d not in DISTS]:
                if not any((a, d, n) in med for a in ALGOS):
                    continue
                cells = []
                for a in ALGOS:
                    v = med.get((a, d, n))
                    cells.append(f"{v['comparisons'] / (n * math.log2(n)):.3f}" if v else "-")
                for a in ALGOS:
                    v = med.get((a, d, n))
                    cells.append(f"{v['elapsed_us'] / 1000:.1f}" if v else "-")
                f.write(f"| {d} | " + " | ".join(cells) + " |\n")
            f.write("\n")

    panels(med, lambda v, n: v["comparisons"] / (n * math.log2(n)), "comparisons / (n log2 n)",
           "comparisons_normalized.png", outdir,
           "Comparisons normalised by n log2 n (1.0 = n log2 n; flat line = Θ(n log n), falling = adaptive)",
           ref=lambda n: log2_factorial(n) / (n * math.log2(n)))
    panels(med, lambda v, n: v["elapsed_us"] * 1000 / n, "ns per element", "time_per_element.png", outdir,
           "Median wall-clock time per element (g++ -O2)")

    # Grouped bars at the largest n.
    fig, ax = plt.subplots(figsize=(10, 4))
    width = 0.2
    for i, algo in enumerate(ALGOS):
        xs = [j + (i - 1.5) * width for j in range(len(DISTS))]
        ys = [med[(algo, d, nmax)]["elapsed_us"] / 1000 if (algo, d, nmax) in med else 0 for d in DISTS]
        ax.bar(xs, ys, width * 0.92, color=COLORS[algo], label=LABELS[algo])
    ax.set_xticks(range(len(DISTS)), [d.replace("_", " ") for d in DISTS])
    ax.set_ylabel("median time (ms)")
    ax.grid(axis="x", visible=False)
    ax.set_title(f"Sorting time at n = {nmax:,}", loc="left", fontsize=11)
    ax.legend(frameon=False, ncol=4, loc="upper right")
    fig.tight_layout()
    fig.savefig(f"{outdir}/time_largest_n.png")
    plt.close(fig)

    # Galloping ablation: ratio nogallop / gallop, comparisons and time.
    fig, (a1, a2) = plt.subplots(1, 2, figsize=(10, 3.8))
    ab_colors = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#6a4ce2"]
    for dist, c in zip(DISTS, ab_colors):
        ns = [n for n in all_n if ("timsort", dist, n) in med and ("timsort_nogallop", dist, n) in med]
        if not ns:
            continue
        rc = [med[("timsort_nogallop", dist, n)]["comparisons"] / med[("timsort", dist, n)]["comparisons"] for n in ns]
        rt = [med[("timsort_nogallop", dist, n)]["elapsed_us"] / med[("timsort", dist, n)]["elapsed_us"] for n in ns]
        a1.plot(ns, rc, marker="o", color=c, label=dist.replace("_", " "))
        a2.plot(ns, rt, marker="o", color=c, label=dist.replace("_", " "))
    for ax, t in ((a1, "comparisons: galloping off / on"), (a2, "time: galloping off / on")):
        ax.axhline(1.0, color="#9c9c9c", linestyle="--", linewidth=1)
        ax.set_xscale("log")
        ax.set_xlabel("n (log scale)")
        ax.set_title(t, loc="left", fontsize=10)
    a1.set_ylabel("ratio (>1 means galloping helps)")
    a2.legend(frameon=False, fontsize=8, loc="best")
    fig.tight_layout()
    fig.savefig(f"{outdir}/galloping_ablation.png")
    plt.close(fig)

    panels(med, lambda v, n: v["comparisons"] / (n * math.log2(n)), "comparisons / (n log2 n)",
           "sortperf_families.png", outdir,
           "Inputs modelled on Tim Peters' sortperf.py: comparisons / (n log2 n)",
           dists=SORTPERF, names=SORTPERF_NAMES)

    if kmed:
        with open(f"{outdir}/summary_kruns.csv", "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["algorithm", "k", "n", "reps", "median_comparisons", "median_elapsed_us",
                        "comparisons_over_n", "log2_k"])
            for (a, k, n) in sorted(kmed, key=lambda x: (ALGOS.index(x[0]), x[1])):
                v = kmed[(a, k, n)]
                w.writerow([a, k, n, v["reps"], int(v["comparisons"]), f"{v['elapsed_us']:.3f}",
                            f"{v['comparisons'] / n:.4f}", f"{math.log2(k):.3f}"])
        fig, (a1, a2) = plt.subplots(1, 2, figsize=(10, 3.9))
        n0 = max(n for (_, _, n) in kmed)
        for algo in ALGOS:
            ks = sorted(k for (a, k, n) in kmed if a == algo and n == n0)
            if not ks:
                continue
            a1.plot(ks, [kmed[(algo, k, n0)]["comparisons"] / n0 for k in ks], marker=MARKERS[algo],
                    color=COLORS[algo], label=LABELS[algo])
            a2.plot(ks, [kmed[(algo, k, n0)]["elapsed_us"] * 1000 / n0 for k in ks], marker=MARKERS[algo],
                    color=COLORS[algo], label=LABELS[algo])
        ks = sorted({k for (_, k, _) in kmed})
        a1.plot(ks, [math.log2(k) + 1 for k in ks], color="#9c9c9c", linestyle="--", linewidth=1.2,
                label="log2 k + 1")
        a1.axhline(math.log2(n0), color="#9c9c9c", linestyle=":", linewidth=1.2, label="log2 n")
        for ax in (a1, a2):
            ax.set_xscale("log", base=2)
            ax.set_xlabel("number of ascending runs k (log scale)")
            ax.set_ylim(bottom=0)
        a1.set_ylabel("comparisons / n")
        a2.set_ylabel("ns per element")
        a1.set_title(f"Comparisons per element, n = {n0:,}", loc="left", fontsize=10)
        a2.set_title("Time per element", loc="left", fontsize=10)
        a1.legend(frameon=False, fontsize=7.5)
        fig.tight_layout()
        fig.savefig(f"{outdir}/kruns.png")
        plt.close(fig)


if __name__ == "__main__":
    main()
