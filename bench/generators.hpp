#pragma once
// Input generators shared by the tests and the benchmarks. All of them are
// deterministic given a seed (std::mt19937_64), so every run is reproducible.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>

namespace gen {

inline void sort_block(int* b, int* e) { std::sort(b, e); }

enum class Dist {
    // core families
    Random, Sorted, Reversed, AlmostSorted, Sawtooth, ManyEqual,
    // families modelled on Tim Peters' Lib/test/sortperf.py (2002)
    Asc3, AscPlus10, AscPct1, Dup4, AllEqual,
    // k ascending runs (k given separately)
    KRuns,
    Count
};

inline const char* name(Dist d) {
    switch (d) {
        case Dist::Random: return "random";
        case Dist::Sorted: return "sorted";
        case Dist::Reversed: return "reversed";
        case Dist::AlmostSorted: return "almost_sorted";
        case Dist::Sawtooth: return "sawtooth";
        case Dist::ManyEqual: return "many_equal";
        case Dist::Asc3: return "asc_3swaps";
        case Dist::AscPlus10: return "asc_plus10";
        case Dist::AscPct1: return "asc_1pct";
        case Dist::Dup4: return "dup4";
        case Dist::AllEqual: return "all_equal";
        case Dist::KRuns: return "kruns";
        default: return "?";
    }
}

inline bool parse(const char* s, Dist& out) {
    for (int i = 0; i < static_cast<int>(Dist::Count); ++i) {
        if (std::strcmp(s, name(static_cast<Dist>(i))) == 0) {
            out = static_cast<Dist>(i);
            return true;
        }
    }
    return false;
}

// Fill a[0..n) with the requested distribution.
//  random        : uniform 32-bit integers.
//  sorted        : 0, 1, ..., n-1.
//  reversed      : n-1, ..., 0 (strictly descending, one run for TimSort).
//  almost_sorted : sorted, then n/100 random pairs swapped (1% disorder).
//  sawtooth      : 32 ascending "teeth" of equal length (32 natural runs).
//  many_equal    : uniform values in [0, 16) (lots of duplicates).
// sortperf.py-style families (names there: 3sort, +sort, %sort, ~sort, =sort):
//  asc_3swaps    : sorted, then 3 random pairs exchanged          ("3sort")
//  asc_plus10    : sorted, then the last 10 replaced by random    ("+sort")
//  asc_1pct      : sorted, then 1% of positions replaced by random ("%sort")
//  dup4          : uniform values in [0, 4) (many duplicates)      ("~sort", approximated)
//  all_equal     : every element equal                             ("=sort")
//  kruns         : k ascending runs of n/k sorted random values (k = parameter)
inline void fill(int* a, std::size_t n, Dist d, std::uint64_t seed, std::size_t k = 1) {
    std::mt19937_64 rng(seed);
    auto rnd = [&rng]() { return static_cast<int>(static_cast<std::uint32_t>(rng())); };
    switch (d) {
        case Dist::Random:
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(static_cast<std::uint32_t>(rng()));
            break;
        case Dist::Sorted:
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i);
            break;
        case Dist::Reversed:
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(n - 1 - i);
            break;
        case Dist::AlmostSorted: {
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i);
            if (n < 2) break;
            const std::size_t swaps = n / 100 ? n / 100 : 1;
            std::uniform_int_distribution<std::size_t> pick(0, n - 1);
            for (std::size_t s = 0; s < swaps; ++s) {
                const std::size_t i = pick(rng), j = pick(rng);
                const int t = a[i];
                a[i] = a[j];
                a[j] = t;
            }
            break;
        }
        case Dist::Sawtooth: {
            const std::size_t teeth = 32;
            const std::size_t len = n / teeth ? n / teeth : 1;
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i % len);
            break;
        }
        case Dist::ManyEqual: {
            std::uniform_int_distribution<int> v(0, 15);
            for (std::size_t i = 0; i < n; ++i) a[i] = v(rng);
            break;
        }
        case Dist::Asc3: {
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i);
            if (n < 2) break;
            std::uniform_int_distribution<std::size_t> pick(0, n - 1);
            for (int s = 0; s < 3; ++s) {
                const std::size_t i = pick(rng), j = pick(rng);
                const int t = a[i];
                a[i] = a[j];
                a[j] = t;
            }
            break;
        }
        case Dist::AscPlus10:
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i);
            for (std::size_t i = n > 10 ? n - 10 : 0; i < n; ++i) a[i] = rnd();
            break;
        case Dist::AscPct1: {
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<int>(i);
            if (n == 0) break;
            std::uniform_int_distribution<std::size_t> pick(0, n - 1);
            std::uniform_int_distribution<int> val(0, static_cast<int>(n - 1));
            for (std::size_t s = 0; s < (n / 100 ? n / 100 : 1); ++s) a[pick(rng)] = val(rng);
            break;
        }
        case Dist::Dup4: {
            std::uniform_int_distribution<int> v(0, 3);
            for (std::size_t i = 0; i < n; ++i) a[i] = v(rng);
            break;
        }
        case Dist::AllEqual:
            for (std::size_t i = 0; i < n; ++i) a[i] = 7;
            break;
        case Dist::KRuns: {
            if (k == 0) k = 1;
            const std::size_t len = n / k ? n / k : 1;
            for (std::size_t i = 0; i < n; ++i) a[i] = rnd();
            for (std::size_t b = 0; b < n; b += len) {
                std::size_t e = b + len < n ? b + len : n;
                // generator only (not measured): std::sort makes the block one ascending run
                sort_block(a + b, a + e);
            }
            break;
        }
        default:
            break;
    }
}

} // namespace gen
