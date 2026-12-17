// Correctness tests for our TimSort. No external framework: each check that
// fails prints file:line and the test binary exits with status 1.
//
// Oracles used:
//   * std::stable_sort (trusted reference, also defines the stable order);
//   * independently checked small cases and closed-form metric values;
//   * property / invariant checks (sortedness, permutation, run-stack invariant).

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <random>

#include "../bench/generators.hpp"
#include "sort_buffer.hpp"
#include "timsort.hpp"

using heritage::SortBuffer;
using heritage::SortMetrics;
namespace ts = heritage::timsort;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

struct IntLess {
    bool operator()(int a, int b) const noexcept { return a < b; }
};

// A record whose order only depends on `key`; `idx` remembers the original
// position so that stability can be observed.
struct Rec {
    int key;
    int idx;
};
struct RecLess {
    bool operator()(const Rec& a, const Rec& b) const noexcept { return a.key < b.key; }
};

// Raw-array owner for test data (no std::vector anywhere, by choice).
template <class T>
struct Arr {
    explicit Arr(std::size_t n) : p(n ? new T[n]() : nullptr), n(n) {}
    ~Arr() { delete[] p; }
    Arr(const Arr&) = delete;
    Arr& operator=(const Arr&) = delete;
    T* p;
    std::size_t n;
};

// Sort a copy of a[0..n) with TimSort and with std::stable_sort; true if equal.
static bool same_as_stable_sort(const int* a, std::size_t n, const ts::Config& cfg = {}) {
    Arr<int> x(n), y(n);
    std::copy(a, a + n, x.p);
    std::copy(a, a + n, y.p);
    SortMetrics m;
    ts::Diagnostics d;
    ts::sort(x.p, x.p + n, IntLess{}, m, cfg, d);
    std::stable_sort(y.p, y.p + n);
    return std::equal(x.p, x.p + n, y.p);
}

static bool stable_records_ok(const int* keys, std::size_t n, const ts::Config& cfg = {}) {
    Arr<Rec> x(n), y(n);
    for (std::size_t i = 0; i < n; ++i) x.p[i] = y.p[i] = Rec{keys[i], static_cast<int>(i)};
    SortMetrics m;
    ts::Diagnostics d;
    ts::sort(x.p, x.p + n, RecLess{}, m, cfg, d);
    std::stable_sort(y.p, y.p + n, RecLess{});
    for (std::size_t i = 0; i < n; ++i)
        if (x.p[i].key != y.p[i].key || x.p[i].idx != y.p[i].idx) return false;
    for (std::size_t i = 1; i < n; ++i)
        if (x.p[i - 1].key == x.p[i].key && x.p[i - 1].idx > x.p[i].idx) return false;
    return true;
}

// ---------------------------------------------------------------------------

static void test_sort_buffer() {
    SortBuffer empty(0);
    CHECK(empty.begin() == empty.end());
    CHECK(empty.length() == 0);

    SortBuffer b(5);
    CHECK(b.end() - b.begin() == 5);
    for (int i = 0; i < 5; ++i) CHECK(b[static_cast<std::size_t>(i)] == 0);  // value-initialised
    for (int i = 0; i < 5; ++i) b[static_cast<std::size_t>(i)] = 5 - i;

    SortBuffer c(b);  // deep copy
    CHECK(c.begin() != b.begin());
    CHECK(std::equal(b.begin(), b.end(), c.begin()));
    c[0] = 42;
    CHECK(b[0] == 5);

    SortBuffer d(std::move(c));
    CHECK(d.length() == 5 && d[0] == 42);
    CHECK(c.length() == 0 && c.begin() == nullptr);  // NOLINT: moved-from state is specified

    SortBuffer e(1);
    e = b;
    CHECK(e.length() == 5 && e[4] == 1);
    e = std::move(d);
    CHECK(e[0] == 42);
    SortBuffer& alias = e;
    e = alias;  // self-assignment must be harmless
    CHECK(e[0] == 42);
}

static void test_required_interface() {
    SortBuffer b(10);
    const int in[10] = {5, 3, 9, 1, 1, 0, -7, 8, 2, 4};
    const int out[10] = {-7, 0, 1, 1, 2, 3, 4, 5, 8, 9};
    std::copy(in, in + 10, b.begin());
    SortMetrics m;
    heritage::sort(b, m);
    CHECK(std::equal(b.begin(), b.end(), out));
    CHECK(m.comparisons > 0);
    CHECK(m.elapsed_us >= 0.0);

    SortBuffer z(0);
    SortMetrics mz;
    heritage::sort(z, mz);
    CHECK(mz.comparisons == 0);
}

static void test_edge_cases() {
    const int one[1] = {7};
    CHECK(same_as_stable_sort(one, 1));
    const int two_a[2] = {1, 2}, two_b[2] = {2, 1}, two_c[2] = {3, 3};
    CHECK(same_as_stable_sort(two_a, 2));
    CHECK(same_as_stable_sort(two_b, 2));
    CHECK(same_as_stable_sort(two_c, 2));

    const int extremes[8] = {INT_MAX, INT_MIN, 0, -1, INT_MAX, INT_MIN, 1, 0};
    CHECK(same_as_stable_sort(extremes, 8));

    for (std::size_t n : {63u, 64u, 65u, 127u, 128u, 129u, 1000u, 4096u}) {
        Arr<int> a(n);
        std::fill(a.p, a.p + n, 3);  // all equal
        CHECK(same_as_stable_sort(a.p, n));
        for (std::size_t i = 0; i < n; ++i) a.p[i] = static_cast<int>(i & 1);  // 0 1 0 1 ...
        CHECK(same_as_stable_sort(a.p, n));
        for (std::size_t i = 0; i < n; ++i) a.p[i] = static_cast<int>(n - i) / 2;  // descending with pairs
        CHECK(same_as_stable_sort(a.p, n));
        CHECK(stable_records_ok(a.p, n));
    }
}

static void test_minrun() {
    for (std::ptrdiff_t n = 0; n < 64; ++n) CHECK(ts::compute_minrun(n) == n);
    CHECK(ts::compute_minrun(64) == 32);
    CHECK(ts::compute_minrun(65) == 33);
    CHECK(ts::compute_minrun(127) == 64);
    CHECK(ts::compute_minrun(128) == 32);
    CHECK(ts::compute_minrun(2112) == 33);  // listsort.txt example: 2112 = 64 * 33
    bool range_ok = true, power_ok = true;
    for (std::ptrdiff_t n = 64; n <= 1 << 20; ++n) {
        const std::ptrdiff_t r = ts::compute_minrun(n);
        if (r < 32 || r > 64) range_ok = false;
        // listsort.txt: n / minrun is a power of 2, or close to but strictly less than one.
        const std::ptrdiff_t q = (n + r - 1) / r;
        if (q & (q - 1)) {  // not a power of two: must be below the next one
            std::ptrdiff_t p = 1;
            while (p < q) p <<= 1;
            if (n > p * r) power_ok = false;
        }
    }
    CHECK(range_ok);
    CHECK(power_ok);
}

static void test_against_stable_sort_all_sizes() {
    // Every size 0..700 across all distributions: covers n < 64 (pure binary
    // insertion), the minrun boundary, and small multi-run merges.
    bool ok = true;
    for (int d = 0; d < static_cast<int>(gen::Dist::Count); ++d) {
        for (std::size_t n = 0; n <= 700; ++n) {
            Arr<int> a(n);
            gen::fill(a.p, n, static_cast<gen::Dist>(d), 1000 + n);
            if (!same_as_stable_sort(a.p, n)) ok = false;
        }
    }
    CHECK(ok);
}

static void test_against_stable_sort_large() {
    const std::size_t sizes[] = {1000, 4097, 10000, 65536, 100003, 1000000};
    for (std::size_t n : sizes) {
        for (int d = 0; d < static_cast<int>(gen::Dist::Count); ++d) {
            Arr<int> a(n);
            gen::fill(a.p, n, static_cast<gen::Dist>(d), 7 * n + static_cast<std::size_t>(d));
            CHECK(same_as_stable_sort(a.p, n));
        }
    }
}

// Patterns that stress run detection and merging: random-length runs that are
// randomly ascending or descending, organ pipe, interleaved blocks.
static void fill_random_runs(int* a, std::size_t n, std::mt19937_64& rng, int maxlen, int keyrange) {
    std::size_t i = 0;
    std::uniform_int_distribution<int> len(1, maxlen), key(0, keyrange), coin(0, 1);
    while (i < n) {
        std::size_t L = static_cast<std::size_t>(len(rng));
        if (L > n - i) L = n - i;
        Arr<int> run(L);
        for (std::size_t k = 0; k < L; ++k) run.p[k] = key(rng);
        std::sort(run.p, run.p + L);
        if (coin(rng)) std::reverse(run.p, run.p + L);
        std::copy(run.p, run.p + L, a + i);
        i += L;
    }
}

static void test_structured_patterns() {
    std::mt19937_64 rng(2026);
    bool ok = true, stable = true;
    for (int trial = 0; trial < 300; ++trial) {
        const std::size_t n = 1 + rng() % 20000;
        Arr<int> a(n);
        const int maxlen = 1 + static_cast<int>(rng() % 3000);
        const int keyrange = (trial % 3 == 0) ? 8 : 1 << 30;
        fill_random_runs(a.p, n, rng, maxlen, keyrange);
        if (!same_as_stable_sort(a.p, n)) ok = false;
        if (!stable_records_ok(a.p, n)) stable = false;
    }
    CHECK(ok);
    CHECK(stable);

    // organ pipe: 0 1 2 ... k ... 2 1 0
    for (std::size_t n : {100u, 1001u, 50000u}) {
        Arr<int> a(n);
        for (std::size_t i = 0; i < n; ++i) a.p[i] = static_cast<int>(i < n / 2 ? i : n - i);
        CHECK(same_as_stable_sort(a.p, n));
        CHECK(stable_records_ok(a.p, n));
    }
}

// Inputs designed so that one run keeps "winning": galloping mode must be
// entered, and both merge_lo (small left run) and merge_hi (small right run)
// must be exercised.
static void test_galloping() {
    const std::size_t big = 20000, small = 300;
    Arr<int> a(big + small);
    // merge_hi: big ascending run, then a short run whose values land in a few clusters.
    for (std::size_t i = 0; i < big; ++i) a.p[i] = static_cast<int>(2 * i);
    for (std::size_t i = 0; i < small; ++i) a.p[big + i] = static_cast<int>(i < small / 2 ? 5000 : 30001);
    SortMetrics m;
    ts::Diagnostics d;
    Arr<int> x(big + small);
    std::copy(a.p, a.p + big + small, x.p);
    ts::sort(x.p, x.p + big + small, IntLess{}, m, ts::Config{}, d);
    CHECK(std::is_sorted(x.p, x.p + big + small));
    CHECK(same_as_stable_sort(a.p, big + small));
    CHECK(d.gallop_entries > 0);

    // merge_lo: short run first, then a big run.
    for (std::size_t i = 0; i < small; ++i) a.p[i] = static_cast<int>(i < small / 2 ? 100 : 39000);
    for (std::size_t i = 0; i < big; ++i) a.p[small + i] = static_cast<int>(2 * i);
    CHECK(same_as_stable_sort(a.p, big + small));
    CHECK(stable_records_ok(a.p, big + small));

    // Galloping on duplicates is where stability bugs hide.
    for (std::size_t i = 0; i < big + small; ++i) a.p[i] = static_cast<int>((i * 7919) % 5);
    CHECK(stable_records_ok(a.p, big + small));

    // Ablation: galloping off must give exactly the same result.
    ts::Config nog;
    nog.galloping = false;
    std::mt19937_64 rng(5);
    bool ok = true;
    for (int t = 0; t < 50; ++t) {
        const std::size_t n = 1 + rng() % 30000;
        Arr<int> r(n);
        fill_random_runs(r.p, n, rng, 2000, t % 2 ? 4 : 1 << 20);
        if (!same_as_stable_sort(r.p, n, nog) || !stable_records_ok(r.p, n, nog)) ok = false;
    }
    CHECK(ok);
}

// Exact operation counts on inputs where they are known in closed form.
static void test_metrics() {
    const std::size_t n = 100000;
    SortBuffer b(n);

    gen::fill(b.begin(), n, gen::Dist::Sorted, 0);
    SortMetrics m;
    heritage::sort(b, m);
    CHECK(m.comparisons == n - 1);  // one run, detected with n-1 comparisons
    CHECK(m.alloc_count == 0);
    CHECK(m.buffer_moves == 0);
    CHECK(m.element_swaps == 0);

    gen::fill(b.begin(), n, gen::Dist::Reversed, 0);
    m.reset();
    heritage::sort(b, m);
    CHECK(m.comparisons == n - 1);    // one strictly descending run
    CHECK(m.element_swaps == n / 2);  // reversed in place
    CHECK(m.alloc_count == 0);
    CHECK(std::is_sorted(b.begin(), b.end()));

    gen::fill(b.begin(), n, gen::Dist::Random, 1);
    m.reset();
    heritage::sort(b, m);
    CHECK(std::is_sorted(b.begin(), b.end()));
    CHECK(m.peak_aux_bytes <= (n / 2) * sizeof(int));  // scratch never exceeds n/2 elements
    CHECK(m.alloc_count >= 1);
    // Upper bound on comparisons: n*ceil(log2 n) is generous for random input.
    CHECK(m.comparisons < static_cast<std::uint64_t>(n) * 17);

    // n < 64: a single binary insertion sort, no scratch memory at all.
    SortBuffer s(63);
    gen::fill(s.begin(), 63, gen::Dist::Random, 3);
    m.reset();
    heritage::sort(s, m);
    CHECK(std::is_sorted(s.begin(), s.end()));
    CHECK(m.alloc_count == 0);
}

// The 2015 bug: with the original merge_collapse the run-stack invariant can
// be violated below the top three entries. Run lengths 1200, 800, 250, 200, 300
// (de Gouw et al.'s example 120, 80, 25, 20, 30, scaled by 10 so that every
// run is longer than minrun = 43) reproduce it.
static void test_stack_invariant() {
    const std::size_t lens[] = {1200, 800, 250, 200, 300};
    std::size_t n = 0;
    for (std::size_t L : lens) n += L;
    Arr<int> a(n);
    std::size_t pos = 0;
    for (std::size_t L : lens)
        for (std::size_t k = 0; k < L; ++k) a.p[pos++] = static_cast<int>(k);  // ascending runs 0..L-1

    ts::Config orig;
    orig.fixed_collapse = false;
    orig.check_invariant = true;
    ts::Config fixed;
    fixed.check_invariant = true;

    {
        Arr<int> x(n);
        std::copy(a.p, a.p + n, x.p);
        SortMetrics m;
        ts::Diagnostics d;
        ts::sort(x.p, x.p + n, IntLess{}, m, orig, d);
        CHECK(d.runs_found == 5);
        CHECK(d.invariant_violations > 0);  // the original rule breaks the invariant...
        CHECK(std::is_sorted(x.p, x.p + n));  // ...but still sorts (the bug is about stack size)
    }
    {
        Arr<int> x(n);
        std::copy(a.p, a.p + n, x.p);
        SortMetrics m;
        ts::Diagnostics d;
        ts::sort(x.p, x.p + n, IntLess{}, m, fixed, d);
        CHECK(d.invariant_violations == 0);  // the fixed rule keeps it everywhere
        CHECK(std::is_sorted(x.p, x.p + n));
    }

    // Fuzz: the fixed rule never violates the invariant, and the stack stays small.
    std::mt19937_64 rng(99);
    bool ok = true, depth_ok = true;
    for (int t = 0; t < 200; ++t) {
        const std::size_t len = 1 + rng() % 200000;
        Arr<int> x(len);
        fill_random_runs(x.p, len, rng, 1 + static_cast<int>(rng() % 5000), 1 << 30);
        SortMetrics m;
        ts::Diagnostics d;
        ts::sort(x.p, x.p + len, IntLess{}, m, fixed, d);
        if (d.invariant_violations != 0 || !std::is_sorted(x.p, x.p + len)) ok = false;
        if (d.max_stack_depth > 40) depth_ok = false;  // ~log_phi(n / minrun) + 2
    }
    CHECK(ok);
    CHECK(depth_ok);
}

int main() {
    struct {
        const char* name;
        void (*fn)();
    } tests[] = {
        {"sort_buffer", test_sort_buffer},
        {"required_interface", test_required_interface},
        {"edge_cases", test_edge_cases},
        {"minrun", test_minrun},
        {"all_sizes_0_700", test_against_stable_sort_all_sizes},
        {"large_inputs", test_against_stable_sort_large},
        {"structured_patterns_and_stability", test_structured_patterns},
        {"galloping", test_galloping},
        {"metrics", test_metrics},
        {"stack_invariant_2015_fix", test_stack_invariant},
    };
    for (auto& t : tests) {
        const int before = g_failures;
        t.fn();
        std::printf("[%s] %s\n", g_failures == before ? " OK " : "FAIL", t.name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
