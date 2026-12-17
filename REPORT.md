# TimSort: from a Python mailing list to the standard libraries of the world

**ADS 2026–2027, Algorithmic Heritage Initiative, Group 17 (sort line)**
Repository: `ADS27_Group17_sort_TimSort`
Members: Hihara Hewage Sevindu Shehan Nethsara (265149), Warushavitharana Thineth Wathsuka (261172)

> Notation used throughout: `lg x` is the base 2 logarithm, arrays are 0-indexed, ranges are half-open (`[lo, hi)`), and `n` is the number of elements. When we quote the primary source we keep Tim Peters' own spelling and names (`merge_lo`, `min_gallop`, `count_run`, ...).

---

## Contents

1. [The primary source](#1-the-primary-source)
2. [Historical context: why TimSort was needed](#2-historical-context-why-timsort-was-needed)
3. [Notes and curiosities](#3-notes-and-curiosities)
4. [Reconstruction and pseudocode](#4-reconstruction-and-pseudocode)
5. [Ambiguities in the source, and how we resolved them](#5-ambiguities-in-the-source-and-how-we-resolved-them)
6. [From the paper to C++20](#6-from-the-paper-to-c20)
7. [Complexity analysis](#7-complexity-analysis)
8. [Experimental evaluation](#8-experimental-evaluation)
9. [Reality check: legacy and evolution](#9-reality-check-legacy-and-evolution)
10. [Answers to the nine project questions](#10-answers-to-the-nine-project-questions)
11. [References](#11-references)

---

## 1. The primary source

Most algorithms on the course list were born in a journal paper. TimSort was not. Its "original paper" is a plain-text design note written by its author, Tim Peters, and checked into the CPython source tree next to the C code it describes:

> **[P1]** Tim Peters, *listsort.txt*, `Objects/listsort.txt` in the CPython source distribution, written July 2002, first released with Python 2.3 (29 July 2003).
> Version we reconstruct from (Python 2.3 release candidate, identical in substance to the 2002 text): <https://github.com/python/cpython/blob/v2.3c1/Objects/listsort.txt>
> Current version (rewritten merge policy, see §9): <https://github.com/python/cpython/blob/main/Objects/listsort.txt>

We treat [P1] as the primary source, and we read it together with two contemporary documents by the same author that fix the date and the context:

* **[P2]** Tim Peters, "Sorting", message to the *python-dev* mailing list, 20 July 2002. <https://mail.python.org/pipermail/python-dev/2002-July/026837.html>. This is the first public description of the algorithm. Peters calls it a "non-recursive adaptive stable natural mergesort / binary insertion sort hybrid" and claims "It has no bad cases (O(N log N) is worst case; N-1 compares is best)".
* **[P3]** SourceForge patch #587076, "Adaptive stable mergesort", opened by Tim Peters on 26 July 2002, accepted by Guido van Rossum ("Go for it.") and closed by Peters on 31 July 2002 with "This is checked in now". <https://mail.python.org/pipermail/patches/2002-July/009000.html>, <https://mail.python.org/pipermail/patches/2002-August/009102.html>. The patch first added the sort as a separate method `list.msort()`, so that it could be benchmarked against the existing `list.sort()` before replacing it.
* **[P4]** The C implementation that [P1] documents: `Objects/listobject.c` in Python 2.3 (`count_run`, `binarysort`, `gallop_left/right`, `merge_lo/hi`, `merge_at`, `merge_collapse`, `merge_compute_minrun`, `listsort`). <https://github.com/python/cpython/blob/v2.3c1/Objects/listobject.c>. We use [P4] only where [P1] is silent or ambiguous, and we say so every time (§5).

**Why this counts as a historical primary source.** [P1] is not a later textbook summary. It is the author's own record of the design, written while the algorithm was being tuned, and it includes the raw comparison counts, the memory high-water marks, and the benchmark program he used. It also records the false starts (for example, that `minrun = 32` was a mistake for non-powers of two, §3). CLRS [S10] does not cover TimSort at all, so it serves us only as a reference for standard merge sort and insertion sort.

**Supporting sources** (full list in §11). The two works Peters himself cites as the origin of galloping: McIlroy (1993) [S1] and Demaine, López-Ortiz and Munro (2000) [S2], plus Bentley and Yao (1976) [S3], whom he credits with "probably" the earliest form. For the correctness story: de Gouw et al. (2015) [S4]. For the complexity story: Auger, Jugé, Nicaud and Pivoteau (2018) [S5] and Munro and Wild (2018) [S6]. For adoption: the OpenJDK ticket [S7], the V8 blog [S8], and the Swift and Rust sources [S11–S13].

---

## 2. Historical context: why TimSort was needed

### 2.1 The motivating problem

In 2002 Python's `list.sort()` was a "highly tuned samplesort hybrid" [P1], also written by Peters. Samplesort (Frazer and McKellar, 1970 [S9]) is a quicksort generalisation that picks many pivots from a random sample. It was fast on random data, and Peters had bolted special cases onto it for some common orderings (an already sorted prefix, many equal keys). It had two weaknesses, however:

1. **It was not stable.** Equal elements could come out in a different order. Users kept asking for a stable sort, because stability lets you sort records by several keys in successive passes. A sort that was stable *by accident of implementation* could not be promised in the documentation.
2. **It only knew the patterns it had been taught.** Each new kind of partial order needed its own special case. Peters writes that the new algorithm "naturally cover[s] every case where someone has suggested 'and it would be cool if list.sort() had a special case for this too ... and for that ...'" [P1].

The design goal, in Peters' words, was a sort that is "as fast as Python's previous highly tuned samplesort hybrid on random arrays" and has "supernatural performance on many kinds of partially ordered arrays (less than lg(N!) comparisons needed, and as few as N-1)" [P1]. His underlying belief is stated explicitly: "lists very often do have exploitable partial order in real life, and this is the strongest argument in favor of timsort" [P1].

### 2.2 The cost model of the time: comparisons are expensive, moves are cheap

The single most important fact behind every design choice in TimSort is the CPython cost model. A Python list is an array of `PyObject*` pointers. *Moving* an element is copying one machine word. *Comparing* two elements, on the other hand, goes through the full dynamic dispatch of the interpreter (what is the type of each operand, do they need coercion, which comparison routine applies) and can even run arbitrary user code (`__lt__`, or a `cmp` function passed to `sort`). The later "BINSORT" note in [P1] puts it this way: "in CPython's case, comparisons are extraordinarily expensive compared to moving data".

This explains the three "unusual" choices that a modern C++ programmer might question:

* **Binary insertion sort** for short runs. It does Θ(k²) moves for k elements but only about lg(k!) comparisons. Most textbooks say the binary search "is not worth the bother"; in CPython it is.
* **Galloping** (exponential search) inside merges, which trades a little bookkeeping for far fewer comparisons on clustered data.
* **The pre-merge trimming searches** in `merge_at` (§4.7), which the source admits "can be expected *not* to repay their cost if the data is random" but "can win huge" when there is structure. Peters summarises the philosophy as: "we're willing to gamble a little to win a lot, even though the net expectation is negative for random data" [P1].

A second constraint is memory. In 2002 most machines were 32-bit, and Peters accepts a worst-case temporary array of `N//2` pointers, "2*N extra bytes on 32-bit boxes", arguing that "compared to the size of an object, 2 temp bytes worst-case ... doesn't scare me much" [P1]. He contrasts this with Perl's then-new stable mergesort, which "appears always to require a temp array with room for at least N pointers" [P1]. The third constraint is the memory hierarchy: merging should happen "as soon as possible to exploit that the run just found is still high in the memory hierarchy" [P1].

### 2.3 Earlier approaches TimSort builds on

| Idea | Earlier work | What TimSort takes from it |
|---|---|---|
| Natural merge sort (merge pre-existing runs instead of fixed-size blocks) | Classical; Knuth, *TAOCP* Vol. 3 §5.2.4 [S10] | The overall structure: find runs, merge adjacent runs |
| Exponential ("galloping") search | Bentley and Yao 1976 [S3] | Search for an insertion point in O(log i) where i is the distance from the start |
| Galloping inside a merge | McIlroy 1993, "Optimistic Sorting and Information Theoretic Complexity" [S1]; Demaine, López-Ortiz and Munro 2000 [S2] | Switch from one-pair-at-a-time merging to galloping when one run keeps winning. Peters says he "first learned about the galloping strategy" from [S2] and that the McIlroy paper "has good analysis of a mergesort that's probably strongly related to this one" [P1] |
| Binary insertion sort | Classical (Knuth Vol. 3 §5.2.1) | Sorting the short blocks that pad runs up to `minrun` |
| Samplesort | Frazer and McKellar 1970 [S9] | The *baseline to beat*; all measurements in [P1] are relative to it |

What is new in TimSort is not any single ingredient. It is the engineering combination: run detection with reversal, `minrun` padding chosen so that merges stay balanced, a stack discipline that keeps merges balanced *without knowing future runs*, and an adaptive galloping threshold.

### 2.4 Author and publication context

Tim Peters was a long-time core developer of CPython (he is also the author of "The Zen of Python", PEP 20). TimSort was developed in public, on the python-dev list, in July 2002 [P2], merged at the end of that month [P3], and shipped in Python 2.3 on 29 July 2003. The "What's New in Python 2.3" document records that "The `sort()` method of list objects has been extensively rewritten by Tim Peters, and the implementation is significantly faster" [S14]. TimSort's stability was later made part of the language guarantee for `list.sort()` (the Python documentation states that "The sort() method is guaranteed to be stable").

The publication form matters historically. Because [P1] is a design note rather than a peer-reviewed paper, TimSort spent more than a decade without a formal analysis. Its worst-case bound was not proved in print until 2018 [S5], and its main invariant was shown to be broken in 2015 by a group trying to *verify* it [S4] (§3, §9).

---

## 3. Notes and curiosities

* **The name.** [P1] opens: "This describes an adaptive, stable, natural mergesort, modestly called timsort (hey, I earned it <wink>)".
* **The benchmark suite has names that read like emoticons.** Peters' `sortperf.py` used input families named `*sort` (random), `\sort` (descending), `/sort` (ascending), `3sort` (ascending, then 3 random exchanges), `+sort` (ascending, then 10 random at the end), `%sort` (ascending, then 1% of elements replaced at random), `~sort` (many duplicates), `=sort` (all equal) and `!sort` ("worst case scenario") [P1]. We reuse these families in §8 so our results can be compared with his.
* **An accidental win.** The `!sort` data "was crafted as a worst case for a previous quicksort implementation. That timsort nails it came as a surprise to me (although it's obvious in retrospect)" [P1]. On it, TimSort did 65,534 comparisons for n = 32,768, against 469,141 for samplesort [P1].
* **An unexplained cross-platform mystery.** On `~sort` (four distinct values) TimSort did *more* comparisons than samplesort, yet "on several platforms ~sort runs highly significantly slower under timsort, on other platforms ~sort runs highly significantly faster ... we don't have an explanation for it" [P1]. Peters guesses at "catastrophic cache effects in samplesort". This is an early, honest example of the theory-vs-practice gap the course asks us to discuss.
* **The bug in `minrun = 32`.** The first version used a fixed `minrun` of 32. "Because sortperf.py only tries powers of 2, it took a long time to notice that 32 isn't a good choice for the general case!" [P1] With n = 2112 = 66·32 there would be 64 balanced merges and then a very lopsided merge of 2048 with 64 elements. The fix was to pick `minrun` in [32, 64] so that n/minrun is a power of two or just below one (for n = 2112, `minrun` = 33 and n/minrun = 64 exactly). This is a nice example of a benchmark design flaw hiding a performance bug.
* **A sorting algorithm cited for a formal-methods result.** In 2015 Stijn de Gouw and colleagues at CWI were trying to prove the Java port of TimSort correct with the KeY verifier. The proof failed because the invariant written in [P1] ("A > B+C and B > C" on the top three runs) is *not* actually maintained by `merge_collapse`, which only checks the top three entries [S4]. Peters' later comment in the current [P1] is characteristically candid: the original merge policy "used the first thing I made up that didn't obviously suck ;-) ... it was subtle enough that the intended invariants weren't actually preserved". The consequence differed by language (§9.2): Python's fixed-size run stack of 85 entries was large enough to be safe in practice, while Java's smaller, tighter stack could overflow with `ArrayIndexOutOfBoundsException`.
* **"Ridiculously large enough".** The C code sizes the run stack at 85 entries, "enough to sort arrays of size up to about 32 * phi ** MAX_MERGE_PENDING ... good for an array with 2**64 elements" [P4]. The Fibonacci growth of run lengths is what makes a constant-size stack possible.
* **"Galloping with a broken leg".** One section of [P1] carries this title. It explains that galloping is not always a win: it loses at distances 2 and 4 and only starts winning from distance 6, which is why it is not used from the start of every merge.

---

## 4. Reconstruction and pseudocode

Each block below is tagged with where it comes from:

* **[P1]** the behaviour is described in the text of listsort.txt;
* **[P4]** the text is silent or vague, and the detail comes from the 2003 C code;
* **[OURS]** a decision we made, explained in §5 and §6.

We sort an array `a[0..n)` of keys in non-decreasing order. The only operation on keys is `LESS(x, y)`, meaning x < y. CPython uses only `<`, and stability depends on using it in exactly the right direction in each place.

### 4.1 Overview [P1]

> "the main routine marches over the array once, left to right, alternately identifying the next run, then merging it into the previous runs 'intelligently'. Everything else is complication for speed" [P1].

The state is a stack `runs` of pending runs (base index, length) and a merge threshold `min_gallop`.

```text
TIMSORT(a, n):                                            [P1, P4]
    if n < 2: return
    runs      ← empty stack                               # at most MAX_PENDING = 85 entries  [P4]
    min_gallop ← MIN_GALLOP                               # MIN_GALLOP = 7                     [P1]
    minrun    ← COMPUTE_MINRUN(n)
    lo ← 0
    while lo < n:
        (len, descending) ← COUNT_RUN(a, lo, n)
        if descending: REVERSE(a, lo, lo + len)
        if len < minrun:                                  # boost short run
            force ← min(minrun, n − lo)
            BINARY_INSERTION_SORT(a, lo, lo + force, lo + len)
            len ← force
        PUSH(runs, (lo, len))
        MERGE_COLLAPSE(a, runs)
        lo ← lo + len
    MERGE_FORCE_COLLAPSE(a, runs)                         # final clean-up: one run remains
```

### 4.2 Finding runs [P1]

A run is either ascending, meaning **non-decreasing** (`a0 <= a1 <= ...`), or descending, meaning **strictly decreasing** (`a0 > a1 > ...`). The strictness is essential: a descending run is reversed by swapping from both ends, which would reorder equal elements. "Using a strict definition of descending ensures that a descending run contains distinct elements" [P1].

```text
COUNT_RUN(a, lo, hi) → (len, descending):                 [P1, P4]
    if lo + 1 = hi: return (1, false)
    if LESS(a[lo+1], a[lo]):                              # strictly descending
        i ← lo + 2
        while i < hi and LESS(a[i], a[i−1]): i ← i + 1
        return (i − lo, true)
    else:                                                 # non-decreasing
        i ← lo + 2
        while i < hi and not LESS(a[i], a[i−1]): i ← i + 1
        return (i − lo, false)
```

A run found by `COUNT_RUN` therefore has length at least 2 unless it starts at the last element. Counting a run of length L costs exactly L − 1 comparisons, plus one more comparison to discover where it ends (unless it reaches the end of the array).

### 4.3 Computing `minrun` [P1]

> "take the first 6 bits of N, and add 1 if any of the remaining bits are set" [P1].

```text
COMPUTE_MINRUN(n):                                        [P1, P4]
    r ← 0
    while n ≥ 64:
        r ← r OR (n AND 1)
        n ← n >> 1
    return n + r                                          # n itself if n < 64, else in [32, 64]
```

Examples: `COMPUTE_MINRUN(2112) = 33` (2112/33 = 64 = 2⁶); `COMPUTE_MINRUN(1 000 000) = 62` (10⁶/62 ≈ 16 129, just below 2¹⁴ = 16 384); `COMPUTE_MINRUN(63) = 63`, so any array shorter than 64 is handled entirely by binary insertion sort.

### 4.4 Binary insertion sort [P1, P4]

`a[lo..start)` is already sorted (it is the natural run). Each later element is inserted by binary search. The search finds the position *after* all elements equal to the pivot, which is what makes it stable.

```text
BINARY_INSERTION_SORT(a, lo, hi, start):                  [P4]
    if start = lo: start ← start + 1
    for s from start to hi − 1:
        pivot ← a[s]
        l ← lo ; r ← s                                    # invariant: a[lo..l) ≤ pivot < a[r..s)
        while l < r:
            m ← l + (r − l) / 2
            if LESS(pivot, a[m]): r ← m
            else:                 l ← m + 1
        shift a[l..s) one place right
        a[l] ← pivot
```

### 4.5 The merge pattern (original 2002 policy) [P1]

Only **adjacent** runs may be merged, otherwise stability breaks: with runs A, B, C we may compute (A+B)+C or A+(B+C), never A+C first [P1]. Peters wants two invariants on the lengths of the three topmost runs, written in [P1] as A, B, C with C on top:

1. **A > B + C**
2. **B > C**

> "If A <= B+C, the smaller of A and C is merged with B (ties favor C, for the freshness-in-cache reason) ... merge_collapse() goes on to continue merging runs until both invariants are satisfied" [P1].

Invariant 2 makes the stack lengths decrease toward the top. Invariant 1 makes them grow at least as fast as the Fibonacci numbers when read from top to bottom, so the stack holds at most about log_φ(n) entries [P1].

The 2002 code [P4] is the following. `len[k]` is the length of the k-th run from the bottom, and `t` is the index of the top run.

```text
MERGE_COLLAPSE_2002(a, runs):                             [P4]
    while |runs| > 1:
        k ← |runs| − 2                                     # B = runs[k], C = runs[k+1]
        if k > 0 and len[k−1] ≤ len[k] + len[k+1]:         # invariant 1 violated
            if len[k−1] < len[k+1]: k ← k − 1              # A is smaller: merge A with B
            MERGE_AT(a, runs, k)                           # else merge B with C (ties favour C)
        else if len[k] ≤ len[k+1]:                         # invariant 2 violated
            MERGE_AT(a, runs, k)
        else: break
```

As shown in 2015 [S4], checking only the top three entries is **not enough** to restore invariant 1 for *every* triple in the stack, because a merge can create a violation one level deeper. The fix adopted by CPython (it is in the code from 2015 until 3.10; we read it in the 3.10 source [P5]) adds a fourth-entry check:

```text
MERGE_COLLAPSE(a, runs):                                  [P5, OURS: we use this version]
    while |runs| > 1:
        k ← |runs| − 2
        if (k > 0 and len[k−1] ≤ len[k] + len[k+1]) or
           (k > 1 and len[k−2] ≤ len[k−1] + len[k]):
            if len[k−1] < len[k+1]: k ← k − 1
            MERGE_AT(a, runs, k)
        else if len[k] ≤ len[k+1]:
            MERGE_AT(a, runs, k)
        else: break

MERGE_FORCE_COLLAPSE(a, runs):                            [P4]
    while |runs| > 1:
        k ← |runs| − 2
        if k > 0 and len[k−1] < len[k+1]: k ← k − 1
        MERGE_AT(a, runs, k)
```

### 4.6 Galloping search [P1]

`GALLOP_LEFT(key, b, n, hint)` returns the k in [0, n] with `b[k−1] < key ≤ b[k]`: the position *before* any elements equal to `key`. `GALLOP_RIGHT` returns the k with `b[k−1] ≤ key < b[k]`: the position *after* equal elements. When merging A (left) with B (right), A's elements must precede equal B elements. So we search B for an A element with `GALLOP_LEFT`, and search A for a B element with `GALLOP_RIGHT` [P1, note "LEFT OR RIGHT"].

The search starts at `hint` and probes at offsets 1, 3, 7, 15, …, (2ʲ − 1) from it, then finishes with a binary search inside the last gap [P1]. Below is `GALLOP_LEFT` for hint = 0 (the main case). The hint = n − 1 case used by `merge_hi` is the mirror image, galloping leftwards.

```text
GALLOP_LEFT(key, b, n, hint=0):                           [P1, P4]
    if not LESS(b[0], key): return 0                      # key ≤ b[0]
    last ← 0 ; ofs ← 1                                    # invariant: b[last] < key
    while ofs < n and LESS(b[ofs], key):
        last ← ofs
        ofs  ← 2·ofs + 1                                  # offsets 1, 3, 7, 15, ...
    ofs ← min(ofs, n)                                     # now b[last] < key ≤ b[ofs] (b[n] = +∞)
    l ← last + 1 ; r ← ofs                                # binary search in (last, ofs]
    while l < r:
        m ← l + (r − l) / 2
        if LESS(b[m], key): l ← m + 1
        else:               r ← m
    return l
```

`GALLOP_RIGHT` is identical with every test `LESS(b[x], key)` replaced by `not LESS(key, b[x])`.

[P1] gives the cost table: if the answer is index i, linear search needs i + 1 comparisons and galloping needs 2⌊lg i⌋ + 2 (for i ≥ 1). Galloping ties or loses for i < 6 and wins from i = 6 on, without bound as i grows.

### 4.7 Merging two adjacent runs [P1, P4]

```text
MERGE_AT(a, runs, k):                                     [P1, P4]
    (pa, na) ← runs[k] ; (pb, nb) ← runs[k+1]             # pa + na = pb
    runs[k] ← (pa, na + nb) ; remove runs[k+1] from stack
    # Trim: elements of A before B[0]'s place are already final
    s ← GALLOP_RIGHT(a[pb], a[pa..], na, hint=0)
    pa ← pa + s ; na ← na − s
    if na = 0: return
    # Trim: elements of B after A[last]'s place are already final
    nb ← GALLOP_LEFT(a[pa+na−1], a[pb..], nb, hint=nb−1)
    if nb = 0: return
    if na ≤ nb: MERGE_LO(a, pa, na, pb, nb)               # temp memory = na
    else:       MERGE_HI(a, pa, na, pb, nb)               # temp memory = nb
```

After trimming, the first element of B belongs before A's first element and the last element of A belongs after B's last, so both `MERGE_LO` and `MERGE_HI` can move one element for free at the start [P4].

`MERGE_LO` copies the shorter run A into a temporary buffer and merges left to right into the space A used to occupy. "There's always a free area in the original area comprising a number of elements equal to the number not yet merged from the temp array" [P1], so B never has to be copied. `MERGE_HI` is the mirror image: it copies B and merges right to left.

```text
MERGE_LO(a, pa, na, pb, nb):                              [P1, P4]
    tmp[0..na) ← a[pa..pa+na) ; i ← 0 ; j ← pb ; d ← pa
    a[d] ← a[j]; d++; j++; nb−−                           # free move (see trimming)
    if nb = 0 or na = 1: goto FINISH
    loop:
        acount ← 0 ; bcount ← 0
        # --- one-pair-at-a-time mode ---
        repeat:
            if LESS(a[j], tmp[i]):                        # B wins (strict: ties go to A → stable)
                a[d++] ← a[j++] ; nb−− ; bcount++ ; acount ← 0
                if nb = 0: goto FINISH
            else:
                a[d++] ← tmp[i++] ; na−− ; acount++ ; bcount ← 0
                if na = 1: goto FINISH
        until acount ≥ min_gallop or bcount ≥ min_gallop
        # --- galloping mode ---
        min_gallop ← min_gallop + 1
        repeat:
            min_gallop ← max(1, min_gallop − 1)           # reward staying in gallop mode
            acount ← GALLOP_RIGHT(a[j], tmp[i..], na, 0)
            copy tmp[i..i+acount) to a[d..] ; advance i, d ; na −= acount
            if na ≤ 1: goto FINISH
            a[d++] ← a[j++] ; nb−−
            if nb = 0: goto FINISH
            bcount ← GALLOP_LEFT(tmp[i], a[j..], nb, 0)
            move a[j..j+bcount) to a[d..] ; advance j, d ; nb −= bcount
            if nb = 0: goto FINISH
            a[d++] ← tmp[i++] ; na−−
            if na = 1: goto FINISH
        while acount ≥ MIN_GALLOP or bcount ≥ MIN_GALLOP  # note: the constant, not min_gallop
        min_gallop ← min_gallop + 1                       # penalise leaving gallop mode
FINISH:
    if na = 1 and nb > 0:                                 # last A element goes after all of B
        move a[j..j+nb) to a[d..] ; a[d+nb] ← tmp[i]
    else:
        copy tmp[i..i+na) to a[d..]                       # remaining A elements
```

The adaptive threshold is the "refinement" of [P1]. For random data `min_gallop` drifts upward, so galloping is almost never entered. For data such as `~sort` it can fall to 1. In Peters' own judgement this is "a minor improvement over using a fixed MIN_GALLOP value" [P1]. `min_gallop` lives in the sort state and is carried from one merge to the next.

---

## 5. Ambiguities in the source, and how we resolved them

The brief asks us to state ambiguities rather than resolve them silently. These are the places where [P1] alone does not determine the algorithm.

| # | Ambiguity in [P1] | What the 2002 C code [P4] does | Our resolution |
|---|---|---|---|
| A1 | The text states invariants "A > B+C, B > C" as if `merge_collapse` maintained them for the whole stack. It does not say that only the top three entries are checked. | Checks only the top three. As [S4] shows, the invariant can fail deeper in the stack. | **[OURS]** We use the corrected four-entry check from later CPython ([P5], §4.5). It keeps the 2002 behaviour on all ordinary inputs, and it makes the Fibonacci stack bound actually true. We state this clearly because it is a deliberate departure from the 2002 code. |
| A2 | "We stay in galloping mode until both searches find slices to copy less than MIN_GALLOP elements long". Is this the constant 7 or the adaptive `min_gallop`? | The exit test uses the **constant** `MIN_GALLOP`. The entry test uses the **adaptive** `min_gallop`. | Follow [P4] exactly. |
| A3 | The text says `min_gallop` gets "smaller" the longer we gallop and grows by one "whenever the gallop loop doesn't pay", but gives no exact update rule. | +1 on entering gallop mode, then −1 (floor 1) on every gallop iteration, then +1 on leaving. Net: −(iterations − 1) + 1. | Follow [P4]. |
| A4 | "merge_lo deals with runs where A <= B, and merge_hi where A > B". Before or after trimming? | The choice is made **after** the two trimming searches, on the trimmed lengths. | Follow [P4]. |
| A5 | The text says `minrun` is chosen "in range(32, 65)" so that N/minrun is "close to, but strictly less than, a power of 2". When N/minrun is exactly a power of two, the phrase "strictly less" seems to contradict "exactly". | The bit trick (§4.3) produces an exact power of two when possible and the next value otherwise. | Follow the bit trick, which [P1] itself calls authoritative ("that rule covers every case"). |
| A6 | The definition of "descending" is strict in 2002. The current CPython text allows non-strict descending runs with an extra trick. | Strict. | Follow 2002 (strict). It is simpler and its stability argument is direct. |
| A7 | The text spends a lot of space on what happens when a comparison raises an exception. | `goto Fail` paths copy the temp buffer back. | **[OURS]** Not applicable: we sort `int` with the built-in `<`, which cannot throw. We keep the same "copy back what remains" exit path, because it is also the normal exit. |
| A8 | Galloping is described from `hint = 0`. The "Galloping Complication" section says `merge_hi` gallops from the right end. | `gallop_left/right` take an arbitrary hint, called with 0 or n−1. | Implement both directions with a hint parameter. |
| A9 | Temp memory "as many as N//2 pointers". The text does not say how the buffer is managed. | A 256-slot array embedded in `MergeState`, then `malloc` grown on demand, freed at the end. | **[OURS]** The brief requires raw heap arrays for scratch space. Like CPython's `merge_getmem`, when a merge needs more than the current capacity we free the old buffer and allocate exactly the size needed (never more than n/2), so `alloc_count` and `peak_aux_bytes` in `SortMetrics` reflect real allocations. See §6. |
| A10 | What counts as "a comparison" is never defined. Peters counts calls to the comparison function. | One `ISLT` = one comparison. | **[OURS]** Every evaluation of `LESS` increments `SortMetrics::comparisons`, including those inside `COUNT_RUN`, binary insertion and galloping. Every element assignment that is not part of a swap increments `buffer_moves`: copies to and from scratch, the shifts in binary insertion (including saving the pivot), and moves inside the array during merges. Reversal swaps increment `element_swaps`. |

---

## 6. From the paper to C++20

The course fixes the interface (`SortBuffer` with a raw `int* data`, and `void sort(SortBuffer&, SortMetrics&)`), the toolchain (g++ ≥ 12, `-std=c++20 -O2 -Wall -Wextra -Werror`, AddressSanitizer clean) and the rule that scratch buffers are raw heap arrays. The main decisions this forces, or that the different hardware suggests, are:

* **Elements are `int`, not pointers to objects.** The cost model of §2.2 is inverted. A comparison is now a single machine instruction, and moving an element costs about as much as comparing two. Binary insertion and galloping, which exist to save comparisons, therefore save less wall-clock time in C++ than in CPython. We keep them anyway, because the assignment is a faithful reconstruction, and §8 measures what they buy.
* **Pointers instead of `PyObject**`.** The C code already works with raw pointer arithmetic on the list's item array. Our implementation uses `int*` from `SortBuffer::begin()`/`end()` in the same way, so the translation is close to line by line.
* **Run stack.** A fixed array of `MAX_MERGE_PENDING = 85` `Run` entries, as in [P4]. Each entry stores the run's start as an index and its length (`std::ptrdiff_t base, len`) rather than a pointer, which keeps the stack valid for any element type of the template [our choice]. With the corrected `merge_collapse` (A1) this is provably enough for any `size_t` length.
* **Scratch buffer.** As in CPython's `merge_getmem`, when a merge needs more room than the buffer has, the old buffer is freed and `new T[need]` allocates exactly `need = min(na, nb)` elements (never more than n/2). The `MergeState` destructor releases it with `delete[]`, so nothing leaks even on early return. The brief forbids `std::vector` for core structures, and it is not used.
* **Generic core.** The algorithm is a template over the element type and the comparator, in `include/timsort.hpp`. `heritage::sort(SortBuffer&, SortMetrics&)` instantiates it for `int`. The tests instantiate it for (key, original index) records, which makes stability directly checkable. Each choice in the code is tagged `[listsort.txt]`, `[de Gouw 2015]` or `[our choice]`, matching the provenance tags in §4.
* **Counting.** `comparisons` counts every `LESS`. `buffer_moves` counts every element assignment that is not a swap (copies to and from scratch, binary insertion shifts including saving the pivot, and moves inside the array during merges). `element_swaps` counts the swaps in `REVERSE`. `heritage::ScopedTimer` wraps the body of `heritage::sort`.
* **Switches for experiments.** A `Config` struct can disable galloping (`galloping = false`, reported as `timsort_nogallop`) and restore the 2002 rule (`fixed_collapse = false`). A unit test replays the counterexample of de Gouw et al. [S4] (run lengths 120, 80, 25, 20, 30, scaled by 10). Under the 2002 rule the stack invariant ends up broken, and under the corrected rule it never does. The same check is fuzzed over 200 further inputs.
* **Metrics are part of the algorithm's interface.** `heritage::ScopedTimer` *adds* to `elapsed_us`, so the benchmark calls `m.reset()` before every run.

> *Build and test commands are in `README.md`.*

---

## 7. Complexity analysis

Let n be the array length and ρ the number of natural runs. Let r₁, …, r_ρ be their lengths and H = Σ (rᵢ/n)·lg(n/rᵢ) the entropy of the run-length distribution. Note that 0 ≤ H ≤ lg ρ ≤ lg n.

### 7.1 Best case: Θ(n)

If the input is already non-decreasing, `COUNT_RUN` finds one run of length n with exactly **n − 1 comparisons**, and nothing is merged. If it is strictly decreasing, it costs n − 1 comparisons plus ⌊n/2⌋ swaps for the reversal. Both match [P1]'s `/sort` and `\sort` rows (32,767 comparisons for n = 32,768). No algorithm that must verify sortedness can do better than n − 1 comparisons.

### 7.2 Worst case: O(n log n) comparisons and moves

* **Run formation.** Each forced run has length at most `minrun` ≤ 64, so binary insertion costs O(minrun · lg minrun) comparisons and O(minrun²) moves per block. That is O(n log minrun) = O(n) comparisons and O(n · minrun) = O(n) moves in total, because `minrun` is bounded by a constant.
* **Merging.** A merge of runs of lengths x and y costs at most x + y − 1 comparisons in pair mode. In gallop mode each search costs at most 2⌊lg i⌋ + 2 for a block of i elements that moves at once, which is O(i), so galloping never costs more than a constant factor over linear merging. What remains is to bound the total size of all merges (the "merge cost"). Peters claimed O(n log n) in 2002 [P2], but the first published proof is by Auger, Jugé, Nicaud and Pivoteau (2018), who give "a pedagogical and insightful proof that the Python version runs in O(n log n)" and also prove **O(n + n log ρ)** [S5].
* **Stack depth.** With the corrected invariant, the run lengths on the stack, read from the top, satisfy Lₖ > Lₖ₋₁ + Lₖ₋₂, so they grow at least like Fibonacci numbers scaled by `minrun`. The stack therefore has at most log_φ(n/minrun) + O(1) entries, and 85 entries suffice for n < 2⁶⁴ [P4].

Comparison-based sorting needs at least lg(n!) = n lg n − n lg e + O(log n) ≈ n lg n − 1.443 n comparisons in the worst case and on average, so the bound is optimal up to a constant factor.

### 7.3 Adaptive bound: O(n + n·H)

The O(n + n log ρ) bound already shows that TimSort adapts to the *number* of runs. The finer measure is the entropy H: an input with one huge run and a few tiny ones has large ρ but small H, and sorting it should be cheap. Munro and Wild [S6] study exactly this. They frame the optimal merge cost of a natural mergesort as about n·H, show that TimSort's merge policy is within a constant factor of it but not optimal, and introduce *powersort*, whose merge cost is provably within O(n) of the optimum while keeping TimSort's left-to-right, one-pass structure. This is the result that led CPython to replace the 2002 policy in 2021 (§9.1).

### 7.4 Average case on random data

For a random permutation, natural runs have expected length about 2, so almost every run is padded to `minrun`. The merges then form an almost perfectly balanced binary tree of n/minrun leaves, which is exactly what the choice of `minrun` (§4.3) is for. The comparison count is close to the information-theoretic limit. [P1] reports 448,885 comparisons for n = 32,768, against lg(n!) = 444,255, which is about 1% above the lower bound. For comparison, [P1] notes that random-pivot quicksort does about 39% more comparisons than lg(n!), and median-of-3 quicksort about 19% more.

### 7.5 Space

* **Scratch buffer.** `MERGE_LO`/`MERGE_HI` need min(na, nb) ≤ ⌊n/2⌋ elements, so auxiliary space is **O(n) worst case, at most n/2 elements**. For our `int` keys that is at most 2n bytes. It is reached on random data ([P1]: 16,384 slots for n = 32,768 on `*sort`). On sorted, reversed or all-equal input no scratch space is needed at all.
* **Run stack.** O(log n), and in practice a constant 85 entries.

### 7.6 Stability

TimSort is stable because (i) only adjacent runs are merged; (ii) descending runs are strictly descending, so reversing them cannot reorder equal keys; (iii) binary insertion inserts after equal keys; (iv) in a merge of A (left) and B (right), B wins only when strictly smaller (`LESS(b, a)`), and the gallop searches use `GALLOP_RIGHT` into A and `GALLOP_LEFT` into B so that equal keys from A always come first.

### 7.7 Summary

| Measure | Best | Average (random) | Worst |
|---|---|---|---|
| Comparisons | n − 1 | ≈ lg(n!) + O(n) | O(n log n); O(n + n log ρ) [S5] |
| Element moves | 0 (sorted) / ⌊n/2⌋ swaps (reversed) | Θ(n log n) | O(n log n) |
| Extra memory | O(1) | ≈ n/2 elements | ⌊n/2⌋ elements + O(log n) stack |
| Stable | yes | yes | yes |

### 7.8 Constant factors that matter in practice

* **Comparison vs move cost.** This sets the value of binary insertion and galloping (§2.2, §6).
* **`minrun`.** Peters found 16 to 128 "about equally well" on random data, with 256 hurt by insertion-sort moves and 8 by call overhead [P1]. The best range on a modern CPU with `int` keys may be different. We kept CPython's rule and did not vary `minrun` in our experiments.
* **Memory traffic.** Merging copies the shorter run once into scratch and writes each element back. The trimming searches reduce this when runs barely overlap.
* **Branch prediction.** On random data the pair-mode comparison is unpredictable. On structured data it is very predictable, which favours TimSort even more than comparison counts suggest.
* **Allocation.** One growing scratch buffer per sort instead of one per merge.

---

## 8. Experimental evaluation

All numbers in this section come from `bench/bench.cpp`, and every raw run is in `results/bench.csv`. The commands to reproduce them are in `README.md`. Medians are in `results/summary.csv` and `results/summary.md`, and the k-runs sweep is in `results/summary_kruns.csv`.

### 8.1 Method and environment

| Item | Value |
|---|---|
| CPU | Intel Xeon @ 2.30 GHz, 4 cores (cloud VM) |
| RAM | 15 GiB |
| OS | Linux 6.18 |
| Compiler and flags | g++ 13.3.0, `-std=c++20 -O2 -Wall -Wextra -Werror`. Timing builds have no sanitizers. The ASan/UBSan build is used only for the tests. |
| Sizes | n = 10³ to 10⁷ in half-decade steps (10³, 3.16·10³, 10⁴, …, 10⁷), plus a k-runs sweep at n = 10⁶ |
| Repetitions | 5 per point (3 for n > 10⁶). We report the **median**. `SortMetrics::reset()` is called before every run, and every run sorts a fresh copy of the same generated input. |
| Algorithms | our TimSort; our TimSort with galloping disabled (`timsort_nogallop`); `std::stable_sort` and `std::sort` from libstdc++ on the same data, as reference points |
| Measures | `comparisons`, `element_swaps`, `buffer_moves`, `alloc_count`, `peak_aux_bytes` from `SortMetrics`, plus wall-clock time from `heritage::ScopedTimer`. For the std algorithms we count comparisons with a counting comparator. |

We normalise comparison counts by n·lg n, so a flat line means Θ(n log n) and a value near 0 means near-linear work. For random inputs we also compare against the information-theoretic bound lg(n!).

**Input families.** The first six are the "core" families. The last five reproduce Peters' `sortperf.py` families [P1], so our results can sit next to his.

| Name in CSV | Peters' name | Description |
|---|---|---|
| `random` | `*sort` | uniform random `int`s |
| `sorted` | `/sort` | ascending |
| `reversed` | `\sort` | strictly descending |
| `almost_sorted` | n/a | ascending, then 1% random swaps |
| `sawtooth` | n/a | 32 ascending "teeth" |
| `many_equal` | n/a | 16 distinct values |
| `asc_3swaps` | `3sort` | ascending, then 3 random exchanges |
| `asc_plus10` | `+sort` | ascending, then 10 random values appended |
| `asc_1pct` | `%sort` | ascending, 1% of values replaced at random |
| `dup4` | `~sort` | 4 distinct values (our approximation of Peters' generator) |
| `all_equal` | `=sort` | all keys equal |
| `kruns` | n/a | k ascending runs of n/k sorted random values, k = 1 … 32 768 |

None of the sizes is a power of two, so the computed `minrun` of §4.3 is used throughout (for n = 10⁶, `minrun` = 62).

### 8.2 Random input: TimSort sits on the lg(n!) bound

| n | lg(n!) | TimSort comparisons | above lg(n!) | cmp / (n lg n) |
|---|---|---|---|---|
| 10³ | 8 529 | 8 631 | 1.19% | 0.866 |
| 10⁴ | 118 458 | 119 958 | 1.27% | 0.903 |
| 10⁵ | 1 516 704 | 1 529 113 | 0.82% | 0.921 |
| 10⁶ | 18 488 885 | 18 604 760 | 0.63% | 0.933 |
| 10⁷ | 218 108 029 | 219 571 482 | 0.67% | 0.944 |

The ratio to n·lg n rises slowly toward 1 because lg(n!) ≈ n lg n − 1.443 n, so the *bound itself* has that shape (lg(n!)/(n lg n) = 0.928 at 10⁶ and 0.938 at 10⁷). The important column is the middle one: **our TimSort stays within about 1% of the information-theoretic minimum at every size.** That is the same margin Peters reported in 2002 (448 885 against 444 255 for n = 32 768, which is 1.04% above) [P1]. At n = 10⁷, `std::stable_sort` needs 0.978 n lg n and `std::sort` needs 1.210 n lg n. The latter is consistent with the ~19% overhead of median-of-3 quicksort that [P1] mentions.

Galloping changes nothing on random data (0.944 with or without it). This confirms the "adaptive `min_gallop`" argument of §4.7: on random data the threshold drifts up and galloping is practically never entered.

**Time tells a different story.** At n = 10⁷ the medians are 1 046 ms for TimSort, 921 ms for `std::stable_sort` and 711 ms for `std::sort`. That is about 104, 92 and 71 ns per element. So TimSort does the *fewest* comparisons and is the *slowest* of the three on random `int`s. This is exactly the theory-vs-practice gap of §2.2 and §6. TimSort was tuned for a world where a comparison costs a dynamic dispatch and a move costs one pointer copy. For `int` keys a comparison is one instruction, so saving 3% of comparisons cannot pay for TimSort's extra bookkeeping: run detection, binary insertion shifts (`buffer_moves` = 3.8·10⁸ at 10⁷, about 38 per element) and the per-merge trimming searches. `std::sort` does 28% more comparisons but moves data much less and has a very tight inner loop. Time per element grows from 46 ns at 10³ to 105 ns at 10⁷, faster than lg n alone would predict. We attribute the extra growth to the cache hierarchy once the array and its n/2 scratch buffer no longer fit in cache, but we did not measure cache misses directly.

### 8.3 Structured input: where TimSort was meant to win

Comparisons / (n lg n) and time at n = 10⁷ (full tables at 10⁶ and 10⁷ in `results/summary.md`; plots `comparisons_normalized.png`, `sortperf_families.png`, `time_largest_n.png`):

| family | TimSort cmp | no-gallop cmp | stable_sort cmp | std::sort cmp | TimSort ms | stable_sort ms | std::sort ms |
|---|---|---|---|---|---|---|---|
| sorted | 0.043 | 0.043 | 0.531 | 1.361 | 4.7 | 124.6 | 98.9 |
| reversed | 0.043 | 0.043 | 0.468 | 0.955 | 13.5 | 168.1 | 91.3 |
| all_equal | 0.043 | 0.043 | 0.531 | 0.919 | 4.5 | 113.2 | 96.9 |
| asc_3swaps | 0.043 | 0.073 | 0.568 | 1.361 | 13.5 | 132.4 | 97.2 |
| asc_plus10 | 0.043 | 0.086 | 0.531 | 1.412 | 8.9 | 121.7 | 100.5 |
| asc_1pct | 0.074 | 0.695 | 0.855 | 1.584 | 101.2 | 160.6 | 240.0 |
| almost_sorted | 0.110 | 0.768 | 0.876 | 1.330 | 136.7 | 198.1 | 133.0 |
| sawtooth | 0.226 | 0.258 | 0.651 | 1.364 | 69.9 | 141.6 | 255.7 |
| dup4 | 0.240 | 0.673 | 0.881 | 0.920 | 319.5 | 237.7 | 155.2 |
| many_equal | 0.339 | 0.883 | 0.957 | 0.947 | 442.3 | 338.3 | 212.0 |

What the table shows, family by family:

* **Best case (§7.1).** On `sorted`, `reversed` and `all_equal`, 0.043 n lg n at n = 10⁷ is exactly (n − 1)/(n lg n), so TimSort does **n − 1 comparisons** as predicted. `reversed` also shows exactly n/2 = 5·10⁶ `element_swaps` from the reversal, and no scratch memory is allocated (`alloc_count` = 0, `peak_aux_bytes` = 0). TimSort is 7 to 27 times faster than the library sorts here (for example 4.7 ms against 124.6 ms and 98.9 ms on `sorted`). Note that `all_equal` counts as one *ascending* run because runs are non-decreasing (§4.2). This is the stability-preserving choice, and it is also the cheapest one.
* **Few disorders (`asc_3swaps`, `asc_plus10`).** These also take about n − 1 comparisons. On `asc_plus10` the merge of a 10⁷ run with a run of 10 elements needs only 28 bytes of scratch space. The trimming searches of `MERGE_AT` cut the problem down to a handful of elements, which matches [P1]'s remark that `+sort` "gets all the temp space it needs from the small temparray".
* **Galloping pays off on clustered data.** With galloping off, `asc_1pct` needs 9.4 times more comparisons (0.695 vs 0.074) and `almost_sorted` needs 7 times more (0.768 vs 0.110). That costs 64% and 43% more time respectively. On `many_equal` the ratio is 2.6x. This is the "huge win" of [P1]: long winning streaks are found in O(log i) instead of O(i). (`galloping_ablation.png`.)
* **Many duplicates: the `~sort` anomaly reappears.** On `dup4` and `many_equal`, TimSort does by far the fewest comparisons (0.24 vs 0.88 to 0.92 n lg n) and is still the **slowest** (320 ms vs 238 and 155 ms). Peters observed the same tension in 2002: on `~sort` timsort ran "highly significantly slower" on some platforms despite its advantage [P1]. In our case the explanation is simpler than his cache hypothesis. With only 4 to 16 distinct values, the natural runs are very short, so almost all the work is binary insertion over `minrun` blocks plus balanced merges, which is move-heavy. Introsort, meanwhile, handles equal keys cheaply through its partitioning, and comparisons are cheap for us.

### 8.4 Adaptivity: comparisons follow lg k

For `kruns` at n = 10⁶, the theory of §7.2 and §7.3 predicts about n·lg k comparisons for the merges (k equal runs, so H = lg k) plus about n for run detection. That is **comparisons / n ≈ lg k + 1**. The measurements (`summary_kruns.csv`, `kruns.png`):

| k | 1 | 2 | 16 | 128 | 1 024 | 8 192 | 16 384 | 32 768 |
|---|---|---|---|---|---|---|---|---|
| lg k + 1 | 1 | 2 | 5 | 8 | 11 | 14 | 15 | 16 |
| TimSort cmp / n | 1.000 | 2.000 | 5.000 | 8.001 | 11.005 | 13.993 | 17.126 | 18.071 |
| `std::stable_sort` cmp / n | 11.02 | 11.52 | 13.42 | 14.88 | 16.36 | 17.86 | 18.35 | 18.81 |
| `std::sort` cmp / n | 25.60 | 52.16 | 30.34 | 26.31 | 25.29 | 24.67 | 24.85 | 24.23 |

Up to k = 2¹³ the prediction holds to three decimals. This is the strongest experimental confirmation of the O(n + n log ρ) bound [S5] that we found, and it shows that on equal runs TimSort is essentially optimal (n·H + O(n)). The break at k = 2¹⁴ is also predicted by the algorithm. The natural runs become 10⁶/16 384 ≈ 61 elements long, which is less than `minrun` = 62, so binary insertion takes over. It extends each natural run to `minrun`, paying binary-insertion comparisons for every element it adds. `std::stable_sort` adapts only weakly: it does about 11 comparisons per element even when the input is a single run. `std::sort` does not adapt at all (24 to 52 per element, with its worst value at k = 2, two sorted halves).

One result we cannot fully explain yet: from k = 128 on, the no-gallop variant needs almost exactly one extra comparison per element (8.96 vs 8.00 at k = 128). Our guess, which we have not verified, is that with n/k not an integer the runs have slightly different lengths, a few merges become unbalanced, and galloping absorbs that imbalance.

### 8.5 Memory

`peak_aux_bytes` never exceeded the bound of §7.5 (⌊n/2⌋ · 4 bytes):

| family, n = 10⁷ | peak scratch | as a fraction of n/2 elements |
|---|---|---|
| random | 19 552 764 B | 0.98 |
| sawtooth | 19 999 936 B | 1.00 (final merge of two equal halves) |
| almost_sorted | 15 480 820 B | 0.77 |
| asc_3swaps | 12 097 660 B | 0.60 |
| asc_plus10 | 28 B | ≈ 0 |
| sorted, reversed, all_equal | 0 B | 0 |

This is the same pattern as Peters' high-water table [P1]: about n/2 for balanced merges, nothing for single-run inputs, and very little for one long run plus a short one. `alloc_count` stays between 0 and 27 even at n = 10⁷, because the buffer is reallocated only when a merge needs more than the current capacity (§6).

### Figures

![Comparisons normalised by n lg n](results/comparisons_normalized.png)
![Time per element](results/time_per_element.png)
![Galloping ablation](results/galloping_ablation.png)
![k-runs sweep](results/kruns.png)
![sortperf families](results/sortperf_families.png)

### 8.6 Do the measurements agree with the theory?

* **Yes, for every hardware-independent quantity.** We see n − 1 comparisons in the best case, about lg(n!) + 1% on random data, lg k + 1 comparisons per element on k runs, scratch ≤ n/2, and large savings from galloping on clustered data. All of this matches §7 and Peters' 2002 numbers [P1].
* **Only partly, for wall-clock time.** TimSort wins by an order of magnitude on presorted and nearly sorted data. It loses 14% to `std::stable_sort` and 47% to `std::sort` on random `int`s, and it also loses on low-cardinality data. The asymptotic analysis counts comparisons, while the running time of an `int` sort is dominated by moves, branches and memory traffic. This is why the experiment matters: it shows that TimSort's design is optimal *for the cost model it was designed under* (§2.2). It is also part of the reason later libraries, such as Rust's driftsort (§9.4), keep TimSort's run detection but switch to a quicksort-like method on random data.

**Limitations.** One machine (a shared cloud VM, so timings carry some noise, which the medians reduce); only `int` keys; 3 to 5 repetitions; `dup4` only approximates Peters' `~sort` generator; no hardware-counter measurements of cache misses or branch mispredictions. We did not measure a type with an expensive comparison. Doing so would be the natural experiment to show TimSort's time advantage on random data, which Peters reports for Python objects.

---

## 9. Reality check: legacy and evolution

### 9.1 Python (2003 to today)

TimSort has been `list.sort()` and `sorted()` in every CPython release since 2.3 (July 2003) [S14]. Two changes since then are worth recording:

* **2015: invariant fix.** After [S4], CPython added the fourth-entry check in `merge_collapse` (§4.5, [P5]).
* **2021: powersort merge policy.** Prompted by the research the 2015 bug "spurred" [P1], Tim Peters replaced `merge_collapse` with the powersort policy of Munro and Wild [S6] (bpo-34561, committed September 2021 [S15]), shipped in **Python 3.11** (October 2022) [S16]. Run detection, `minrun`, binary insertion, galloping and `merge_lo/hi` are unchanged. Only the decision of *when to merge* is new. The current [P1] still describes the rest of the algorithm in Peters' 2002 words.

### 9.2 Java and Android (2009 to today)

Joshua Bloch ported and tuned Peters' C implementation in Java. In OpenJDK it replaced the "modified mergesort" that Bloch himself had written in 1997 (ticket JDK-6804124), and the same code is used by Android's core library [S18]. The ticket notes that the new code "can run up to 25 times as fast" on highly ordered data [S7]. It became the algorithm behind `Arrays.sort(Object[])` and `Collections.sort` from **Java 7** on (primitive arrays use dual-pivot quicksort instead, because stability is meaningless for primitives).

The Java port exposed two things the Python original had hidden:

* **The invariant bug** of §3 actually crashed in Java, because Java sized its run stack tightly from a bound that assumed the invariant. de Gouw et al. constructed inputs that cause `ArrayIndexOutOfBoundsException` [S4]. The OpenJDK fix (JDK-8072909, February 2015) enlarged the stack instead of changing the merge rule [S17]. The CWI announcement reports that the bug "had already been known from 2013 but was never correctly resolved" [S18].
* **Inconsistent comparators.** Because TimSort trusts comparisons when galloping, a comparator that violates the contract can be detected, and Java throws `IllegalArgumentException("Comparison method violates its general contract!")`. This message became familiar to Java developers after the switch.

### 9.3 JavaScript: V8 (2018)

V8, the engine behind Chrome and Node.js, replaced its unstable quicksort for `Array.prototype.sort` with TimSort, written in V8's Torque language, in **V8 7.0 / Chrome 70** (2018). The motivation was stability ("we like that it's stable and offers some nice algorithmic guarantees") [S8]. This happened alongside the ECMAScript 2019 specification requiring `Array.prototype.sort` to be stable.

### 9.4 Swift (2018) and Rust (2015 to 2024)

* **Swift**: Swift 5's standard library switched "from an in-place introsort to use a modified timsort" (apple/swift PR #19717, merged October 2018) [S11]. Stability was formally documented in 2022 (SE-0372) [S12].
* **Rust**: `slice::sort` was documented for years as "an adaptive, iterative merge sort inspired by timsort". In 2024 it was replaced by *driftsort* (Orson Peters and Lukas Bergdoll, rust-lang/rust PR #124032), which keeps TimSort's run detection but combines it with a quicksort for random data [S13].

### 9.5 What changed, and what remains

| Era | System | Change to the original trade-off |
|---|---|---|
| 2002 | CPython | Original: comparison-frugal, run-adaptive, stable |
| 2009–2011 | Java 7 / Android | Same algorithm, objects with user comparators (still expensive comparisons) |
| 2015 | Python, Java | Invariant bug exposed by formal verification and fixed |
| 2018 | V8, Swift | Adopted mainly for **stability**, which language specifications began to require |
| 2021–2022 | CPython 3.11 | Merge policy replaced by provably near-optimal powersort |
| 2024 | Rust | TimSort-style run detection kept, combined with quicksort in driftsort |

The ideas that survive unchanged after two decades are (1) **detect and exploit natural runs in one left-to-right pass**, (2) **merge only adjacent runs, guided by a small stack**, and (3) **gallop when one side keeps winning**. The parts that were replaced are the ones Peters himself called improvised: the 2002 stack rule ("the first thing I made up that didn't obviously suck") and, in some libraries, the use of a pure merge sort on random data.

---

## 10. Answers to the nine project questions

| # | Question | Short answer (section) |
|---|---|---|
| 1 | Where did the algorithm come from? | Tim Peters, CPython, July 2002; documented in listsort.txt [P1], announced on python-dev [P2] (§1, §2.4) |
| 2 | What problem was it designed to solve? | A stable sort, as fast as samplesort on random data and much faster on partially ordered real-world data, where comparisons are expensive (§2.1–2.2) |
| 3 | How did the original source describe it? | As an engineering note with measurements, not a formal paper: runs, minrun, merge pattern, merge memory, galloping (§1, §4) |
| 4 | How can it be implemented faithfully today? | Following [P1] and the 2002 C code, with the stated corrections and C++ decisions (§4–§6) |
| 5 | What are its theoretical costs? | n − 1 best, O(n log n) worst, O(n + n log ρ) adaptive, ≤ n/2 extra elements (§7) |
| 6 | Which constant factors matter? | Comparison vs move cost, minrun, memory traffic, branch prediction (§7.8) |
| 7 | Do measurements agree with theory? | Yes for comparisons, memory and adaptivity (n − 1 best case, lg(n!) + 1% on random data, lg k + 1 on k runs). For time, only on structured data: on random `int`s TimSort is slower than `std::sort` (§8.6) |
| 8 | Was it used in real systems? | Python, Java, Android, V8 (Chrome/Node.js), Swift, Rust (§9) |
| 9 | How did it evolve, what remains? | Invariant fix (2015), powersort (2022), driftsort (2024); run detection, adjacent merging and galloping remain (§9.5) |

---

## 11. References

**Primary sources**

* **[P1]** T. Peters. *listsort.txt*. CPython source tree, `Objects/listsort.txt`, 2002. Python 2.3 version: <https://github.com/python/cpython/blob/v2.3c1/Objects/listsort.txt>. Current version: <https://github.com/python/cpython/blob/main/Objects/listsort.txt>
* **[P2]** T. Peters. "Sorting". *python-dev* mailing list, 20 July 2002. <https://mail.python.org/pipermail/python-dev/2002-July/026837.html>
* **[P3]** T. Peters. SourceForge patch #587076, "Adaptive stable mergesort", 26–31 July 2002. <https://mail.python.org/pipermail/patches/2002-July/009000.html> and <https://mail.python.org/pipermail/patches/2002-August/009102.html>
* **[P4]** CPython 2.3, `Objects/listobject.c` (functions `count_run`, `binarysort`, `gallop_left`, `gallop_right`, `merge_lo`, `merge_hi`, `merge_at`, `merge_collapse`, `merge_force_collapse`, `merge_compute_minrun`, `listsort`). <https://github.com/python/cpython/blob/v2.3c1/Objects/listobject.c>
* **[P5]** CPython 3.10, `Objects/listobject.c` (corrected `merge_collapse`). <https://github.com/python/cpython/blob/v3.10.0/Objects/listobject.c>

**Secondary sources**

* **[S1]** P. McIlroy. "Optimistic Sorting and Information Theoretic Complexity". *Proceedings of the 4th Annual ACM-SIAM Symposium on Discrete Algorithms (SODA)*, Austin, Texas, 25–27 January 1993, pp. 467–474. (Citation as given in [P1].)
* **[S2]** E. D. Demaine, A. López-Ortiz, J. I. Munro. "Adaptive Set Intersections, Unions, and Differences". *Proceedings of the 11th Annual ACM-SIAM Symposium on Discrete Algorithms (SODA)*, 2000. (Cited in [P1].)
* **[S3]** J. L. Bentley, A. C. Yao. "An almost optimal algorithm for unbounded searching". *Information Processing Letters* 5(3):82–87, 1976. doi:[10.1016/0020-0190(76)90071-5](https://doi.org/10.1016/0020-0190(76)90071-5)
* **[S4]** S. de Gouw, J. Rot, F. S. de Boer, R. Bubel, R. Hähnle. "OpenJDK's java.utils.Collection.sort() is broken: The good, the bad and the worst case". *Computer Aided Verification (CAV 2015)*, LNCS 9206, pp. 273–289, Springer, 2015. Open-access copy: <https://ir.cwi.nl/pub/23712/23712A.pdf>
* **[S5]** N. Auger, V. Jugé, C. Nicaud, C. Pivoteau. "On the Worst-Case Complexity of TimSort". *26th European Symposium on Algorithms (ESA 2018)*, LIPIcs 112, article 4. doi:[10.4230/LIPIcs.ESA.2018.4](https://doi.org/10.4230/LIPIcs.ESA.2018.4). arXiv:[1805.08612](https://arxiv.org/abs/1805.08612)
* **[S6]** J. I. Munro, S. Wild. "Nearly-Optimal Mergesorts: Fast, Practical Sorting Methods That Optimally Adapt to Existing Runs". *26th European Symposium on Algorithms (ESA 2018)*, LIPIcs 112, 63:1–63:16. doi:[10.4230/LIPIcs.ESA.2018.63](https://doi.org/10.4230/LIPIcs.ESA.2018.63). arXiv:[1805.04154](https://arxiv.org/abs/1805.04154)
* **[S7]** OpenJDK bug tracker, JDK-6804124, "Replace 'modified mergesort' in java.util.Arrays.sort with timsort". <https://bugs.openjdk.org/browse/JDK-6804124>
* **[S8]** S. Zünd. "Getting things sorted in V8". V8 blog, 28 September 2018. <https://v8.dev/blog/array-sort>
* **[S9]** W. D. Frazer, A. C. McKellar. "Samplesort: A Sampling Approach to Minimal Storage Tree Sorting". *Journal of the ACM* 17(3):496–507, 1970.
* **[S10]** D. E. Knuth. *The Art of Computer Programming, Vol. 3: Sorting and Searching*, 2nd ed., Addison-Wesley, 1998, §5.2.1 and §5.2.4. T. H. Cormen et al., *Introduction to Algorithms*, 4th ed., MIT Press, 2022 (technical reference only).
* **[S11]** Swift Forums, "Is sort() stable in Swift 5?", March 2019, quoting apple/swift PR #19717. <https://forums.swift.org/t/is-sort-stable-in-swift-5/21297>
* **[S12]** Swift Evolution, SE-0372 "Document Sorting as Stable", accepted 21 September 2022. <https://forums.swift.org/t/se-0372-document-sorting-as-stable/60165>
* **[S13]** rust-lang/rust PR #124032, "Replace sort implementations" (driftsort and ipnsort). <https://github.com/rust-lang/rust/pull/124032>. Current documentation: <https://doc.rust-lang.org/src/alloc/slice.rs.html>
* **[S14]** A. M. Kuchling. "What's New in Python 2.3". <https://docs.python.org/3/whatsnew/2.3.html>
* **[S15]** python-checkins, "bpo-34561: Switch to Munro & Wild 'powersort' merge strategy. (#28108)", September 2021. <https://www.python.org/pipermail/python-checkins/2021-September/172195.html>
* **[S16]** University of Liverpool news, "Liverpool computer scientists improve Python sorting function", 12 December 2022. <https://news.liverpool.ac.uk/2022/12/12/liverpool-computer-scientists-improve-python-sorting-function/>
* **[S17]** OpenJDK bug tracker, JDK-8072909, "TimSort fails with ArrayIndexOutOfBoundsException on worst case long arrays". <https://bugs.openjdk.org/browse/JDK-8072909>
* **[S18]** CWI news, "Java bug fixed with formal methods", 23 February 2015. <https://www.cwi.nl/en/news/java-bug-fixed-formal-methods-cwi/>
