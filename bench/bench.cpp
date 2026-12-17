// Benchmark driver. For every (distribution, size, repetition) it generates one
// input (seeded, so reproducible), then sorts a fresh copy of it with each
// algorithm and prints one CSV row per run on stdout.
//
// Algorithms:
//   timsort          our implementation, faithful configuration (heritage::sort)
//   timsort_nogallop ablation: galloping mode disabled inside merges
//   std_stable_sort  libstdc++ std::stable_sort (adaptive merge sort)
//   std_sort         libstdc++ std::sort (introsort, not stable)
// Comparisons for the std algorithms are counted with a counting comparator,
// so every algorithm pays the same counting overhead in the timings.
//
// Usage: bench [--sizes 1000,10000] [--dists random,sorted] [--algos timsort,std_sort]
//              [--reps N] [--seed S] [--k 1,2,4]
// With --k, the distribution "kruns" is run once per value of k, and the k
// used is written in the "k" column (it is 0 for every other distribution).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "generators.hpp"
#include "metrics.hpp"
#include "sort_buffer.hpp"
#include "timsort.hpp"

using heritage::ScopedTimer;
using heritage::SortBuffer;
using heritage::SortMetrics;

namespace {

enum class Algo { TimSort, TimSortNoGallop, StdStableSort, StdSort, Count };

const char* algo_name(Algo a) {
    switch (a) {
        case Algo::TimSort: return "timsort";
        case Algo::TimSortNoGallop: return "timsort_nogallop";
        case Algo::StdStableSort: return "std_stable_sort";
        case Algo::StdSort: return "std_sort";
        default: return "?";
    }
}

struct IntLess {
    bool operator()(int a, int b) const noexcept { return a < b; }
};

void run_one(Algo algo, SortBuffer& buf, SortMetrics& m) {
    m.reset();  // ScopedTimer accumulates: always start from zero
    switch (algo) {
        case Algo::TimSort:
            heritage::sort(buf, m);
            break;
        case Algo::TimSortNoGallop: {
            heritage::timsort::Config cfg;
            cfg.galloping = false;
            heritage::timsort::Diagnostics d;
            ScopedTimer t(m.elapsed_us);
            heritage::timsort::sort(buf.begin(), buf.end(), IntLess{}, m, cfg, d);
            break;
        }
        case Algo::StdStableSort: {
            std::uint64_t c = 0;
            ScopedTimer t(m.elapsed_us);
            std::stable_sort(buf.begin(), buf.end(), [&c](int a, int b) { ++c; return a < b; });
            m.comparisons = c;
            break;
        }
        case Algo::StdSort: {
            std::uint64_t c = 0;
            ScopedTimer t(m.elapsed_us);
            std::sort(buf.begin(), buf.end(), [&c](int a, int b) { ++c; return a < b; });
            m.comparisons = c;
            break;
        }
        default:
            break;
    }
}

// Parse a comma-separated list into a raw array (no std::vector by choice).
std::size_t parse_list(const char* s, const char** items, std::size_t cap, char* storage) {
    std::strcpy(storage, s);
    std::size_t k = 0;
    for (char* tok = std::strtok(storage, ","); tok && k < cap; tok = std::strtok(nullptr, ","))
        items[k++] = tok;
    return k;
}

} // namespace

int main(int argc, char** argv) {
    const char* sizes_arg = "1000,10000,100000,1000000";
    const char* dists_arg = "random,sorted,reversed,almost_sorted,sawtooth,many_equal";
    const char* algos_arg = "timsort,timsort_nogallop,std_stable_sort,std_sort";
    int reps = 5;
    std::uint64_t seed = 20021;
    const char* k_arg = "1";
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--sizes")) sizes_arg = argv[i + 1];
        else if (!std::strcmp(argv[i], "--dists")) dists_arg = argv[i + 1];
        else if (!std::strcmp(argv[i], "--algos")) algos_arg = argv[i + 1];
        else if (!std::strcmp(argv[i], "--reps")) reps = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--k")) k_arg = argv[i + 1];
        else if (!std::strcmp(argv[i], "--seed")) seed = std::strtoull(argv[i + 1], nullptr, 10);
        else {
            std::fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        }
    }

    static char s1[4096], s2[4096], s3[4096], s4[4096];
    const char* k_items[64];
    const std::size_t nk = parse_list(k_arg, k_items, 64, s4);
    const char* size_items[64];
    const char* dist_items[16];
    const char* algo_items[16];
    const std::size_t ns = parse_list(sizes_arg, size_items, 64, s1);
    const std::size_t nd = parse_list(dists_arg, dist_items, 16, s2);
    const std::size_t na = parse_list(algos_arg, algo_items, 16, s3);

    Algo algos[16];
    for (std::size_t i = 0; i < na; ++i) {
        bool found = false;
        for (int a = 0; a < static_cast<int>(Algo::Count); ++a)
            if (!std::strcmp(algo_items[i], algo_name(static_cast<Algo>(a)))) {
                algos[i] = static_cast<Algo>(a);
                found = true;
            }
        if (!found) {
            std::fprintf(stderr, "unknown algorithm %s\n", algo_items[i]);
            return 2;
        }
    }

    std::printf("algorithm,distribution,k,n,rep,comparisons,element_swaps,buffer_moves,"
                "alloc_count,peak_aux_bytes,elapsed_us\n");
    for (std::size_t di = 0; di < nd; ++di) {
        gen::Dist dist;
        if (!gen::parse(dist_items[di], dist)) {
            std::fprintf(stderr, "unknown distribution %s\n", dist_items[di]);
            return 2;
        }
        const std::size_t kcount = dist == gen::Dist::KRuns ? nk : 1;
        for (std::size_t ki = 0; ki < kcount; ++ki) {
        const std::size_t k = dist == gen::Dist::KRuns ? std::strtoull(k_items[ki], nullptr, 10) : 0;
        for (std::size_t si = 0; si < ns; ++si) {
            const std::size_t n = std::strtoull(size_items[si], nullptr, 10);
            SortBuffer input(n);
            SortBuffer work(n);
            for (int r = 0; r < reps; ++r) {
                gen::fill(input.begin(), n, dist, seed + 1000003ull * di + 7919ull * n + static_cast<std::uint64_t>(r) + 31ull * k, k);
                for (std::size_t ai = 0; ai < na; ++ai) {
                    std::copy(input.begin(), input.end(), work.begin());
                    SortMetrics m;
                    run_one(algos[ai], work, m);
                    if (!std::is_sorted(work.begin(), work.end())) {
                        std::fprintf(stderr, "NOT SORTED: %s %s n=%zu\n", algo_name(algos[ai]),
                                     dist_items[di], n);
                        return 1;
                    }
                    std::printf("%s,%s,%zu,%zu,%d,%llu,%llu,%llu,%zu,%zu,%.3f\n", algo_name(algos[ai]),
                                dist_items[di], k, n, r, static_cast<unsigned long long>(m.comparisons),
                                static_cast<unsigned long long>(m.element_swaps),
                                static_cast<unsigned long long>(m.buffer_moves), m.alloc_count,
                                m.peak_aux_bytes, m.elapsed_us);
                }
            }
            std::fflush(stdout);
            std::fprintf(stderr, "done %s k=%zu n=%zu\n", dist_items[di], k, n);
        }
        }
    }
    return 0;
}
