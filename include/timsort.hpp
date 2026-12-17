#pragma once
// TimSort, reconstructed from Tim Peters' design note "listsort.txt" (CPython,
// 2002) and the C code it documents (Objects/listobject.c), including the
// 2015 correction of merge_collapse found by de Gouw, Rot, de Boer, Bubel and
// Hähnle ("OpenJDK's java.utils.Collection.sort() is broken", CAV 2015).
//
// Every design decision below is tagged:
//   [listsort.txt]  the choice is taken from Tim Peters' note / CPython code;
//   [de Gouw 2015]  the choice comes from the 2015 correctness fix;
//   [our choice]    the choice is ours (C++ interface, metrics, memory rules).
//
// The core is a template over the element type T and a strict-weak-order
// comparator "less", so that the very same code can sort plain ints (the
// required interface) and (key, original index) records (stability tests).
// Only raw pointers and raw heap arrays are used, as the brief requires.

#include <cstddef>
#include <cstdint>

#include "metrics.hpp"
#include "sort_buffer.hpp"

namespace heritage {

/// Required interface (brief, slide 10). Sorts buf in non-descending order,
/// stably, and ADDS the cost of this call to m (call m.reset() first for a
/// clean measurement; ScopedTimer accumulates too).
void sort(SortBuffer& buf, SortMetrics& m);

namespace timsort {

// [listsort.txt] Arrays shorter than this are sorted by a single binary
// insertion sort; it is also the upper bound used by compute_minrun.
inline constexpr std::ptrdiff_t MIN_MERGE = 64;

// [listsort.txt] Initial threshold for entering galloping mode.
inline constexpr std::ptrdiff_t MIN_GALLOP = 7;

// [listsort.txt] + [de Gouw 2015] With the corrected invariant run lengths grow
// at least like Fibonacci numbers, so 85 pending runs are enough for any array
// whose length fits in 64 bits (CPython's MAX_MERGE_PENDING on 64-bit builds).
inline constexpr int MAX_MERGE_PENDING = 85;

/// [our choice] Knobs used ONLY by the tests and the ablation benchmarks.
/// The defaults are the faithful algorithm; heritage::sort always uses them.
struct Config {
    bool galloping = true;          // false: never enter galloping mode inside merges
    bool fixed_collapse = true;     // false: the original 2002 merge_collapse rule
    bool check_invariant = false;   // true: verify the run-stack invariant after every collapse
};

/// [our choice] Extra diagnostics that do not fit in SortMetrics.
struct Diagnostics {
    std::uint64_t runs_found = 0;           // natural runs pushed on the stack
    std::uint64_t merges = 0;               // merge_at calls
    std::uint64_t gallop_entries = 0;       // times a merge entered galloping mode
    std::uint64_t invariant_violations = 0; // collapses that left the invariant broken
    int max_stack_depth = 0;                // deepest run stack observed
    std::ptrdiff_t minrun = 0;
};

/// [listsort.txt] "Computing minrun": take the six most significant bits of n,
/// and add 1 if any of the remaining bits is set. Result is in [32, 64] for
/// n >= 64, and n / minrun is a power of two or slightly less than one.
inline std::ptrdiff_t compute_minrun(std::ptrdiff_t n) noexcept {
    std::ptrdiff_t r = 0;
    while (n >= MIN_MERGE) {
        r |= n & 1;
        n >>= 1;
    }
    return n + r;
}

namespace detail {

struct Run {
    std::ptrdiff_t base;
    std::ptrdiff_t len;
};

template <class T, class Less>
class MergeState {
public:
    MergeState(T* a, Less less, SortMetrics& m, const Config& cfg, Diagnostics& d) noexcept
        : a_(a), less_(less), m_(m), cfg_(cfg), d_(d) {}

    ~MergeState() { delete[] tmp_; }
    MergeState(const MergeState&) = delete;
    MergeState& operator=(const MergeState&) = delete;

    void run(std::ptrdiff_t n);

private:
    // ---- counted primitives ------------------------------------------------
    // [our choice] All comparisons go through lt() so they are counted exactly.
    bool lt(const T& x, const T& y) {
        ++m_.comparisons;
        return less_(x, y);
    }
    // [our choice] buffer_moves counts every element assignment the algorithm
    // performs other than swaps: copies to/from the scratch array, the shifts of
    // binary insertion sort, and in-place moves during merges.
    void put(T& dst, const T& src) {
        ++m_.buffer_moves;
        dst = src;
    }
    void copy_fwd(T* dst, const T* src, std::ptrdiff_t k) {   // safe when dst <= src
        for (std::ptrdiff_t i = 0; i < k; ++i) dst[i] = src[i];
        m_.buffer_moves += static_cast<std::uint64_t>(k);
    }
    void copy_bwd(T* dst, const T* src, std::ptrdiff_t k) {   // safe when dst >= src
        for (std::ptrdiff_t i = k - 1; i >= 0; --i) dst[i] = src[i];
        m_.buffer_moves += static_cast<std::uint64_t>(k);
    }

    // ---- the algorithm, in the order listsort.txt describes it -------------
    std::ptrdiff_t count_run(T* lo, T* hi, bool& descending);
    void reverse(T* lo, T* hi);
    void binary_insertion_sort(T* lo, T* hi, T* start);
    std::ptrdiff_t gallop_left(const T& key, const T* a, std::ptrdiff_t n, std::ptrdiff_t hint);
    std::ptrdiff_t gallop_right(const T& key, const T* a, std::ptrdiff_t n, std::ptrdiff_t hint);
    T* get_mem(std::ptrdiff_t need);
    void merge_lo(T* pa, std::ptrdiff_t na, T* pb, std::ptrdiff_t nb);
    void merge_hi(T* pa, std::ptrdiff_t na, T* pb, std::ptrdiff_t nb);
    void merge_at(int i);
    void merge_collapse();
    void merge_force_collapse();
    void check_invariant();

    T* a_;
    Less less_;
    SortMetrics& m_;
    const Config& cfg_;
    Diagnostics& d_;

    // [listsort.txt] min_gallop is adaptive and lives for the whole sort.
    std::ptrdiff_t min_gallop_ = MIN_GALLOP;

    // [listsort.txt] One scratch area, grown on demand, never larger than n/2.
    // [our choice] It is a raw heap array (new[]), not CPython's 256-slot
    // stack-allocated preamble, because the brief requires heap scratchpads.
    T* tmp_ = nullptr;
    std::ptrdiff_t tmp_cap_ = 0;

    // [listsort.txt] The pending-run stack is a fixed array, no allocation.
    Run pending_[MAX_MERGE_PENDING];
    int n_ = 0;
};

// [listsort.txt] count_run: a run is either non-descending (a0 <= a1 <= ...)
// or STRICTLY descending (a0 > a1 > ...). Strictness is what makes reversing
// the run in place safe for stability: no two equal elements can be swapped.
template <class T, class Less>
std::ptrdiff_t MergeState<T, Less>::count_run(T* lo, T* hi, bool& descending) {
    descending = false;
    T* p = lo + 1;
    if (p == hi) return 1;
    std::ptrdiff_t n = 2;
    if (lt(*p, *lo)) {
        descending = true;
        for (++p; p < hi; ++p, ++n)
            if (!lt(*p, *(p - 1))) break;
    } else {
        for (++p; p < hi; ++p, ++n)
            if (lt(*p, *(p - 1))) break;
    }
    return n;
}

template <class T, class Less>
void MergeState<T, Less>::reverse(T* lo, T* hi) {
    --hi;
    while (lo < hi) {
        T t = *lo;
        *lo = *hi;
        *hi = t;
        ++m_.element_swaps;
        ++lo;
        --hi;
    }
}

// [listsort.txt] binarysort: [lo, start) is already sorted; insert the
// elements of [start, hi) one by one, finding each position by binary search.
// Searching for the rightmost position (pivot < *p goes left) keeps it stable.
// Few comparisons (log2 k each) but O(k^2) moves: fine because k <= minrun.
template <class T, class Less>
void MergeState<T, Less>::binary_insertion_sort(T* lo, T* hi, T* start) {
    if (lo == start) ++start;
    for (; start < hi; ++start) {
        T pivot = *start;
        ++m_.buffer_moves;
        T* l = lo;
        T* r = start;
        while (l < r) {
            T* p = l + ((r - l) >> 1);
            if (lt(pivot, *p))
                r = p;
            else
                l = p + 1;
        }
        copy_bwd(l + 1, l, start - l);
        put(*l, pivot);
    }
}

// [listsort.txt] gallop_left: locate the leftmost position k in the sorted
// array a[0..n) where key belongs, i.e. a[k-1] < key <= a[k]. Starts at a[hint]
// and probes at offsets 1, 3, 7, 15, ... (exponential search), then finishes
// with a binary search over the last bracket.
template <class T, class Less>
std::ptrdiff_t MergeState<T, Less>::gallop_left(const T& key, const T* a, std::ptrdiff_t n,
                                                std::ptrdiff_t hint) {
    std::ptrdiff_t ofs = 1, lastofs = 0, k;
    a += hint;
    if (lt(*a, key)) {
        // a[hint] < key: gallop right until a[hint+lastofs] < key <= a[hint+ofs]
        const std::ptrdiff_t maxofs = n - hint;
        while (ofs < maxofs) {
            if (lt(a[ofs], key)) {
                lastofs = ofs;
                ofs = (ofs << 1) + 1;
                if (ofs <= 0) ofs = maxofs;  // overflow guard [listsort.txt]
            } else {
                break;
            }
        }
        if (ofs > maxofs) ofs = maxofs;
        lastofs += hint;
        ofs += hint;
    } else {
        // key <= a[hint]: gallop left until a[hint-ofs] < key <= a[hint-lastofs]
        const std::ptrdiff_t maxofs = hint + 1;
        while (ofs < maxofs) {
            if (lt(*(a - ofs), key)) break;
            lastofs = ofs;
            ofs = (ofs << 1) + 1;
            if (ofs <= 0) ofs = maxofs;
        }
        if (ofs > maxofs) ofs = maxofs;
        k = lastofs;
        lastofs = hint - ofs;
        ofs = hint - k;
    }
    a -= hint;
    // Now a[lastofs] < key <= a[ofs] (lastofs may be -1): binary search.
    ++lastofs;
    while (lastofs < ofs) {
        const std::ptrdiff_t mid = lastofs + ((ofs - lastofs) >> 1);
        if (lt(a[mid], key))
            lastofs = mid + 1;
        else
            ofs = mid;
    }
    return ofs;
}

// [listsort.txt] gallop_right: like gallop_left but returns the rightmost
// position, a[k-1] <= key < a[k]. Using "right" for elements of the left run
// and "left" for elements of the right run is what keeps merges stable.
template <class T, class Less>
std::ptrdiff_t MergeState<T, Less>::gallop_right(const T& key, const T* a, std::ptrdiff_t n,
                                                 std::ptrdiff_t hint) {
    std::ptrdiff_t ofs = 1, lastofs = 0, k;
    a += hint;
    if (lt(key, *a)) {
        // key < a[hint]: gallop left until a[hint-ofs] <= key < a[hint-lastofs]
        const std::ptrdiff_t maxofs = hint + 1;
        while (ofs < maxofs) {
            if (lt(key, *(a - ofs))) {
                lastofs = ofs;
                ofs = (ofs << 1) + 1;
                if (ofs <= 0) ofs = maxofs;
            } else {
                break;
            }
        }
        if (ofs > maxofs) ofs = maxofs;
        k = lastofs;
        lastofs = hint - ofs;
        ofs = hint - k;
    } else {
        // a[hint] <= key: gallop right until a[hint+lastofs] <= key < a[hint+ofs]
        const std::ptrdiff_t maxofs = n - hint;
        while (ofs < maxofs) {
            if (lt(key, a[ofs])) break;
            lastofs = ofs;
            ofs = (ofs << 1) + 1;
            if (ofs <= 0) ofs = maxofs;
        }
        if (ofs > maxofs) ofs = maxofs;
        lastofs += hint;
        ofs += hint;
    }
    a -= hint;
    ++lastofs;
    while (lastofs < ofs) {
        const std::ptrdiff_t mid = lastofs + ((ofs - lastofs) >> 1);
        if (lt(key, a[mid]))
            ofs = mid;
        else
            lastofs = mid + 1;
    }
    return ofs;
}

// [listsort.txt] merge_getmem: ensure the scratch area holds `need` elements.
// Like CPython we free the old block and allocate exactly `need` (the old
// contents are never needed). [our choice] counts allocations and peak bytes.
template <class T, class Less>
T* MergeState<T, Less>::get_mem(std::ptrdiff_t need) {
    if (need <= tmp_cap_) return tmp_;
    delete[] tmp_;
    tmp_ = nullptr;
    tmp_ = new T[static_cast<std::size_t>(need)];
    tmp_cap_ = need;
    ++m_.alloc_count;
    const std::size_t bytes = static_cast<std::size_t>(need) * sizeof(T);
    if (bytes > m_.peak_aux_bytes) m_.peak_aux_bytes = bytes;
    return tmp_;
}

// [listsort.txt] merge_lo: merge the adjacent runs A = pa[0..na) and
// B = pb[0..nb), with na <= nb. A is copied to the scratch array and the merge
// proceeds left to right into the hole A left behind. Preconditions (ensured
// by merge_at): pa + na == pb, pb[0] < pa[0], and pa[na-1] > pb[nb-1].
template <class T, class Less>
void MergeState<T, Less>::merge_lo(T* pa, std::ptrdiff_t na, T* pb, std::ptrdiff_t nb) {
    T* dest = pa;
    T* ta = get_mem(na);
    copy_fwd(ta, pa, na);
    pa = ta;

    // [listsort.txt] pb[0] is known to be the smallest element: move it now.
    put(*dest++, *pb++);
    --nb;
    if (nb == 0) goto succeed;
    if (na == 1) goto copy_b;

    {
        // [our choice] "galloping off" for the ablation = an unreachable threshold.
        std::ptrdiff_t min_gallop = cfg_.galloping ? min_gallop_ : PTRDIFF_MAX / 2;
        for (;;) {
            std::ptrdiff_t acount = 0;  // times A won in a row
            std::ptrdiff_t bcount = 0;  // times B won in a row

            // [listsort.txt] One-pair-at-a-time mode, until one run "wins"
            // min_gallop times in a row.
            for (;;) {
                if (lt(*pb, *pa)) {
                    put(*dest++, *pb++);
                    ++bcount;
                    acount = 0;
                    --nb;
                    if (nb == 0) goto succeed;
                    if (bcount >= min_gallop) break;
                } else {
                    put(*dest++, *pa++);
                    ++acount;
                    bcount = 0;
                    --na;
                    if (na == 1) goto copy_b;
                    if (acount >= min_gallop) break;
                }
            }

            // [listsort.txt] Galloping mode: search where the next element of
            // one run goes in the other and move the whole stretch at once.
            // Stay while either side keeps winning by >= MIN_GALLOP elements.
            ++d_.gallop_entries;
            ++min_gallop;
            do {
                // [listsort.txt] Each round spent galloping makes re-entry cheaper.
                min_gallop -= min_gallop > 1;
                min_gallop_ = min_gallop;

                std::ptrdiff_t k = gallop_right(*pb, pa, na, 0);
                acount = k;
                if (k) {
                    copy_fwd(dest, pa, k);
                    dest += k;
                    pa += k;
                    na -= k;
                    if (na == 1) goto copy_b;
                    // [listsort.txt] na == 0 is impossible for a consistent
                    // comparator; CPython still handles it, and so do we.
                    if (na == 0) goto succeed;
                }
                put(*dest++, *pb++);
                --nb;
                if (nb == 0) goto succeed;

                k = gallop_left(*pa, pb, nb, 0);
                bcount = k;
                if (k) {
                    copy_fwd(dest, pb, k);  // dest < pb: forward copy is overlap-safe
                    dest += k;
                    pb += k;
                    nb -= k;
                    if (nb == 0) goto succeed;
                }
                put(*dest++, *pa++);
                --na;
                if (na == 1) goto copy_b;
            } while (acount >= MIN_GALLOP || bcount >= MIN_GALLOP);
            // [listsort.txt] Leaving galloping mode costs a penalty.
            ++min_gallop;
            min_gallop_ = min_gallop;
            if (!cfg_.galloping) min_gallop_ = MIN_GALLOP;
        }
    }
succeed:
    if (na) copy_fwd(dest, pa, na);
    return;
copy_b:
    // [listsort.txt] Only the last (largest) element of A is left: the rest of B
    // goes first, then that element.
    copy_fwd(dest, pb, nb);
    put(dest[nb], *pa);
}

// [listsort.txt] merge_hi: mirror image of merge_lo for na >= nb. B is copied
// to the scratch array and the merge runs right to left.
template <class T, class Less>
void MergeState<T, Less>::merge_hi(T* pa, std::ptrdiff_t na, T* pb, std::ptrdiff_t nb) {
    T* dest = pb + nb - 1;
    T* tb = get_mem(nb);
    copy_fwd(tb, pb, nb);
    T* basea = pa;
    T* baseb = tb;
    pb = tb + nb - 1;
    pa += na - 1;

    // [listsort.txt] pa[na-1] is known to be the largest element: move it now.
    put(*dest--, *pa--);
    --na;
    if (na == 0) goto succeed;
    if (nb == 1) goto copy_a;

    {
        std::ptrdiff_t min_gallop = cfg_.galloping ? min_gallop_ : PTRDIFF_MAX / 2;
        for (;;) {
            std::ptrdiff_t acount = 0;
            std::ptrdiff_t bcount = 0;
            for (;;) {
                if (lt(*pb, *pa)) {
                    put(*dest--, *pa--);
                    ++acount;
                    bcount = 0;
                    --na;
                    if (na == 0) goto succeed;
                    if (acount >= min_gallop) break;
                } else {
                    put(*dest--, *pb--);
                    ++bcount;
                    acount = 0;
                    --nb;
                    if (nb == 1) goto copy_a;
                    if (bcount >= min_gallop) break;
                }
            }

            ++d_.gallop_entries;
            ++min_gallop;
            do {
                min_gallop -= min_gallop > 1;
                min_gallop_ = min_gallop;

                std::ptrdiff_t k = gallop_right(*pb, basea, na, na - 1);
                k = na - k;
                acount = k;
                if (k) {
                    dest -= k;
                    pa -= k;
                    copy_bwd(dest + 1, pa + 1, k);  // dest > pa: backward copy is overlap-safe
                    na -= k;
                    if (na == 0) goto succeed;
                }
                put(*dest--, *pb--);
                --nb;
                if (nb == 1) goto copy_a;

                k = gallop_left(*pa, baseb, nb, nb - 1);
                k = nb - k;
                bcount = k;
                if (k) {
                    dest -= k;
                    pb -= k;
                    copy_fwd(dest + 1, pb + 1, k);  // different arrays: no overlap
                    nb -= k;
                    if (nb == 1) goto copy_a;
                    // [listsort.txt] impossible for a consistent comparator.
                    if (nb == 0) goto succeed;
                }
                put(*dest--, *pa--);
                --na;
                if (na == 0) goto succeed;
            } while (acount >= MIN_GALLOP || bcount >= MIN_GALLOP);
            ++min_gallop;
            min_gallop_ = min_gallop;
            if (!cfg_.galloping) min_gallop_ = MIN_GALLOP;
        }
    }
succeed:
    if (nb) copy_fwd(dest - (nb - 1), baseb, nb);
    return;
copy_a:
    // [listsort.txt] Only the first (smallest) element of B is left: shift the
    // rest of A right, then drop that element in front of it.
    dest -= na;
    pa -= na;
    copy_bwd(dest + 1, pa + 1, na);
    put(*dest, *pb);
}

// [listsort.txt] merge_at: merge the runs at stack positions i and i+1.
// Before merging, two gallops trim elements that are already in place:
// the prefix of A that is <= B[0] and the suffix of B that is >= A[last].
// Then the smaller run goes to the scratch area (merge_lo or merge_hi), so the
// extra memory is min(na, nb) <= n/2.
template <class T, class Less>
void MergeState<T, Less>::merge_at(int i) {
    ++d_.merges;
    T* pa = a_ + pending_[i].base;
    std::ptrdiff_t na = pending_[i].len;
    T* pb = a_ + pending_[i + 1].base;
    std::ptrdiff_t nb = pending_[i + 1].len;

    pending_[i].len = na + nb;
    if (i == n_ - 3) pending_[i + 1] = pending_[i + 2];
    --n_;

    // Where does B[0] go in A? Elements of A before that are already in place.
    const std::ptrdiff_t k = gallop_right(*pb, pa, na, 0);
    pa += k;
    na -= k;
    if (na == 0) return;

    // Where does A[last] go in B? Elements of B after that are already in place.
    nb = gallop_left(pa[na - 1], pb, nb, nb - 1);
    if (nb == 0) return;

    if (na <= nb)
        merge_lo(pa, na, pb, nb);
    else
        merge_hi(pa, na, pb, nb);
}

// [listsort.txt] + [de Gouw 2015] merge_collapse. The stack of run lengths
// must satisfy, for the top runs ... W, X, Y, Z (Z on top):
//     (1) Y > Z            (2) X > Y + Z            (and, after the fix,
//     (3) W > X + Y for the entry below, which the original code forgot).
// Tim Peters' 2002 code only checked the TOP three runs; de Gouw et al. showed
// that this can leave the invariant broken deeper in the stack, which breaks
// the proof that 85 stack slots are enough. The fix (CPython 3.4.4 / 3.5,
// issue 23515) also checks the fourth run from the top.
template <class T, class Less>
void MergeState<T, Less>::merge_collapse() {
    Run* p = pending_;
    while (n_ > 1) {
        int n = n_ - 2;
        const bool break_xyz = n > 0 && p[n - 1].len <= p[n].len + p[n + 1].len;
        const bool break_wxy =
            cfg_.fixed_collapse && n > 1 && p[n - 2].len <= p[n - 1].len + p[n].len;
        if (break_xyz || break_wxy) {
            // [listsort.txt] merge Y with the smaller of X and Z (balanced merges).
            if (p[n - 1].len < p[n + 1].len) --n;
            merge_at(n);
        } else if (p[n].len <= p[n + 1].len) {
            merge_at(n);
        } else {
            break;
        }
    }
    if (cfg_.check_invariant) check_invariant();
}

// [our choice] Verify the invariant on the WHOLE stack (test instrumentation).
template <class T, class Less>
void MergeState<T, Less>::check_invariant() {
    bool ok = true;
    for (int i = 0; i + 1 < n_; ++i)
        if (pending_[i].len <= pending_[i + 1].len) ok = false;
    for (int i = 0; i + 2 < n_; ++i)
        if (pending_[i].len <= pending_[i + 1].len + pending_[i + 2].len) ok = false;
    if (!ok) ++d_.invariant_violations;
}

// [listsort.txt] merge_force_collapse: at the end, merge everything left,
// still preferring to merge with the smaller neighbour.
template <class T, class Less>
void MergeState<T, Less>::merge_force_collapse() {
    Run* p = pending_;
    while (n_ > 1) {
        int n = n_ - 2;
        if (n > 0 && p[n - 1].len < p[n + 1].len) --n;
        merge_at(n);
    }
}

// [listsort.txt] Main loop: walk the array left to right, find the next
// natural run, extend it to minrun with binary insertion sort if it is short,
// push it, and restore the stack invariant.
template <class T, class Less>
void MergeState<T, Less>::run(std::ptrdiff_t nremaining) {
    if (nremaining < 2) return;
    const std::ptrdiff_t minrun = compute_minrun(nremaining);
    d_.minrun = minrun;
    T* lo = a_;
    T* const hi = a_ + nremaining;
    do {
        bool descending = false;
        std::ptrdiff_t n = count_run(lo, hi, descending);
        if (descending) reverse(lo, lo + n);
        if (n < minrun) {
            const std::ptrdiff_t force = nremaining <= minrun ? nremaining : minrun;
            binary_insertion_sort(lo, lo + force, lo + n);
            n = force;
        }
        // [our choice] The bound 85 is proved for the fixed rule; with the
        // original 2002 rule (ablation only) we refuse to overflow instead.
        if (n_ >= MAX_MERGE_PENDING) merge_force_collapse();
        pending_[n_].base = lo - a_;
        pending_[n_].len = n;
        ++n_;
        ++d_.runs_found;
        if (n_ > d_.max_stack_depth) d_.max_stack_depth = n_;
        merge_collapse();
        lo += n;
        nremaining -= n;
    } while (nremaining);
    merge_force_collapse();
}

} // namespace detail

/// Generic entry point used by heritage::sort, the tests and the benchmarks.
/// Sorts [first, last) stably according to `less`, adding costs to m.
template <class T, class Less>
void sort(T* first, T* last, Less less, SortMetrics& m, const Config& cfg, Diagnostics& diag) {
    detail::MergeState<T, Less> ms(first, less, m, cfg, diag);
    ms.run(last - first);
}

template <class T, class Less>
void sort(T* first, T* last, Less less, SortMetrics& m) {
    const Config cfg{};
    Diagnostics diag{};
    sort(first, last, less, m, cfg, diag);
}

} // namespace timsort
} // namespace heritage
