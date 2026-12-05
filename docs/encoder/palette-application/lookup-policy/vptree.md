# Lookup policy: `vptree`

This page describes the `vptree` value of `-~` / `--lookup-policy`. It is part of the [lookup policy](README.md) reference, which owns the shared contract, distance metric, guarantee levels, cost variables, and test coverage that this page relies on.

## Purpose and intuition

A vantage-point tree organizes a metric space by distance from a chosen pivot. Each node stores one palette color and a median radius. Colors inside that radius go to one subtree; colors outside it go to the other.

```text
                         pivot p
                    median radius mu
                       /          \
              d(c,p) < mu      d(c,p) >= mu
                 near              far
               subtree           subtree
```

A query visits the side containing its distance from the pivot first. The triangle inequality determines whether the current best-radius ball intersects the other side. If not, that entire subtree is skipped.

## Method

### Float bulk lookup

The float32 bulk memo uses all 96 bits of the three native float coordinates as its key. A hash only selects a slot; a hit compares the entire key. Positive and negative zero may occupy different entries. Nonfinite queries bypass the memo and SIMD. No input lattice is assumed: promoted byte values, one-ulp offsets, transformed perceptual coordinates, 16-bit inputs and extended negative or above-one values may occur in the same row. The working palette remains float32. Palettes larger than 256 entries and missing scratch retain scalar search.

Each dither band owns a zeroed, direct-mapped table of 32,768 entries (512 KiB), allocated through the dither allocator. Collisions replace complete entries locally, so workers need no locks, atomic multiword publication or shared mutable history. Allocation failure is an optional acceleration miss. The lookup interface owns the scratch-size contract; dither code does not depend on a backend-specific table layout.

When the build establishes noncontracting scalar arithmetic, AArch64 NEON and SSE2 map eight cold finite queries against palettes of at most 64 colors using double lanes. Larger palettes keep hinted neighbor refinement after memo misses: exhaustive double scans become more expensive as the palette grows, while spatial hints often need only a few candidates. Each channel first subtracts the widened palette value and squares the double difference, then separately multiplies by the widened weight and accumulates in channel order. No reassociation, float-distance narrowing or palette rounding is permitted. SIMD and scalar distances must be bit-identical within each build. Strict improvement in palette order retains the lowest index at ties, including duplicate colors. Incomplete batches and platforms without eligible double SIMD use the exact scalar search.

The scalar distance uses its native C expression, without explicit `fma()` or file-level contraction pragmas. Compiler names and C dialects do not establish whether that expression contracts. Both build systems probe `-ffp-contract=off`; they enable the isolated SIMD kernel only if the existing compiler arguments explicitly select that mode, or the target is x86-64 without FMA, FMA4 or AVX512F. Fast-math builds and targets with excess intermediate precision do not enable the kernel. Eligible split builds apply `-ffp-contract=off` and `SIXEL_FLOAT_LOOKUP_EXACT_SIMD=1` only to `lookup-vptree-float32.c` and `lookup-delaunay-float32.c` (and their private kernel tests), never to the whole library. Other builds keep the original compiler arithmetic and exact memo plus scalar search. In particular, default AArch64 builds conservatively retain scalar misses even when the compiler accepts the flag: silently disabling native contraction could change palette decisions at boundaries. Amalgamation never defines the gate or adds the per-file flag, so it cannot leak an arithmetic setting into subsequent sources. Existing user-supplied global compiler flags remain the user's build policy.

### Tree construction

For the current set of palette indices, libsixel chooses the last index as the pivot, computes every remaining distance to it, sorts those distances, and splits at the median:

```text
distances from pivot:  2  4  5 | 8  9  13
                                 ^
                           median radius
```

Recursive median splits tend to balance the number of nodes, although search work still depends on metric geometry. The current builder allocates and sorts each recursive subset rather than using a globally optimal construction.

### Branch-and-bound mathematics

Let `t = d(x,p)` be query-to-pivot distance, `mu` the node radius, and `tau` the best distance found so far.

If `t < mu`, the near side is searched first. The far side can contain a better point only if:

```text
mu - t <= tau
```

If `t >= mu`, the far side is searched first and the near side is necessary only if:

```text
t - mu <= tau
```

These are consequences of the triangle inequality. The implementation stores squared full distances but takes square roots where it compares them with the node radius.

### Safe radius

Let `c[i]` be a palette color and let:

```text
s[i] = min_(j != i) d(c[i], c[j])
```

If a query satisfies:

```text
d(x, c[i]) <= s[i] / 2
```

then for every other `c[j]`:

```text
d(x, c[j]) >= d(c[i], c[j]) - d(x, c[i])
             >= s[i] - s[i]/2
             >= d(x, c[i])
```

So `c[i]` is a nearest color. In squared-distance storage the threshold is:

```text
safe_dist2[i] = nearest_palette_dist2[i] / 4
```

The tree search applies this test to the pivots it visits. It is a proof radius, not an approximation tolerance.

### Previous-color refinement

Dither queries arrive in scan order, and adjacent queries usually map to the same or a neighboring color. The dither loops therefore pass the index they mapped for the previous pixel as the `hint` of the lookup contract's `map_pixel_hint()` ([`include/6cells.idl`](../../../../include/6cells.idl)), and `vptree` refines that start with Orchard's neighbor-list method. Without a usable hint, as for the first pixel of a band or a plain `map_pixel()` call, the tree search supplies the start.

Preparation stores, for every palette color, all palette colors sorted by distance from it. For RGB888 palettes of up to 256 colors, preparation shares the [ordered lookup's stable radix sort](ordered.md#cpu-and-gpu-construction) and takes each safe radius from the nearest non-self entry in the sorted row. For a query `x` and current center `c`, any color `p` at least as close to `x` as `c` satisfies:

```text
d(c, p) <= d(c, x) + d(x, p) <= 2 d(c, x)
```

The scan of `c`'s list therefore stops at the first neighbor with `d(c,p)^2 > 4 d(c,x)^2`. When it finds a color strictly closer than `c`, that color becomes the center and the scan restarts from its list. Each restart strictly decreases the center distance, so the walk terminates. When a scan completes without a move, `c` is at the minimum distance and every color at that distance has been examined.

Among equally near colors the refinement returns the lowest index. The result is thus a function of the query alone: the start, and hence the previous pixel, affects only the work, never the answer. The hint is owned by the caller's scan loop, so the prepared tree keeps no scan history and one instance can serve concurrent bands.

The float32 neighbor distances are stored rounded toward zero and the float32 scan bound carries a relative slack far above the rounding error of the double query distances. Both adjustments can only lengthen a scan, never end it before a color that could win. The 8-bit backend uses exact integer distances. On targets with AArch64 DotProd, RGB888 palettes with at most 256 colors store squared bounds and packed RGB colors with their original indexes in separate contiguous arrays for each sorted row. Each row excludes its already scored center. The scan evaluates four candidates at a time within the bound and resumes from the first candidate that strictly improves the distance.

## Guarantee

`vptree` is nearest-distance exact in its policy metric. Among equally near colors it returns the lowest palette index, the same choice as a first-index exhaustive scan in the same metric, independent of scan order, previous results, and band partitioning.

Earlier revisions kept the previous result inside the lookup object, returned whichever equally near color the tree traversal or that cache reached first, and disabled the cache in parallel dithering. Outputs can therefore differ from those revisions only at exact distance ties.

For float32 unequal-range formats, this exactness is relative to the range-normalized metric, not the unnormalized metric used by `none`.

## Cost

Computing `s[i]` and sorting the neighbor lists compare every palette pair and dominate preparation:

```text
safe-radius preparation     Theta(K^2)
neighbor-list preparation   Theta(K^2 log K)
tree construction           at least Theta(K log K), with recursive allocation
first query (tree)          O(log K) typical, Theta(K) worst
refined query               proportional to the neighbors inside 2 d(c,x),
                            plus one list scan per center move
extra space                 Theta(K^2)
```

With `K = 256` the neighbor lists occupy 512 KiB per prepared instance. The 8-bit backend also keeps an exact-result memo of 2^18 one-word entries (1 MiB per prepared instance) keyed by the full RGB value: dithered byte queries repeat often, and a hit skips the search. Each entry is a single relaxed atomic word holding the query's nearest index, so the memo is safe for concurrent callers and never changes a result. The byte row mapper groups eight misses for an exhaustive SIMD scan. On compatible AArch64 builds, the scan uses unsigned byte dot products to sum the squared RGB differences, with the palette index as the tie breaker. A refined query is cheap when consecutive pixels are close in color, which error diffusion and natural images usually provide; a query far from its hint pays for the moves toward its nearest color. Calling the lookup logarithmic or constant without qualification would be misleading.

The memo is initialized while the new table is private, before configuration returns and readers can use it. [`sixel_atomic_init_i32()`](../../../../src/sixel_atomic.h) initializes each word without a synchronization operation; the C11 backend uses `atomic_init`. This avoids 262,144 mutex operations per palette on compilers using the atomic fallback. Published memo reads and writes still use relaxed atomic operations. The [OpenVMS compatibility coverage](../../../misc/platforms/openvms.md#test-coverage) guards this construction boundary and exercises complete playback histories with the default lookup.

## Metal RGB8 execution

The GPU implementation uses VP-tree's exact neighbor-list bound rather than traversing a divergent tree per pixel. It constructs distance-sorted palette rows and a seed grid on the GPU. RGB888 point queries use a 32x32x32 grid. The grid supplies a starting palette index. When Metal proves that the nearest color at the cell center is closer than every other color throughout the entire byte cell, it returns that index. Otherwise, every candidate that improves or ties the seed lies within twice the seed distance. One complete bounded row scan with integer distances then returns the same lowest-index minimum as exhaustive byte lookup. Four-lane tails repeat valid entries, including short palettes and duplicate coordinates.

[`lookup-policy-vptree-metal-8bit.c`](../../../../src/lookup-policy-vptree-metal-8bit.c) owns preparation and cache lifetime. The [Metal](../../../../src/lookup-policy-vptree-metal-8bit.metal), [Vulkan](../../../../src/lookup-policy-vptree-vulkan-8bit.glsl) and [WebGPU](../../../../src/lookup-policy-vptree-webgpu-8bit.wgsl) programs use distance rows, packed RGB rows and a seed grid. The `vptree` and `ordered` components own their shaders independently. Each retained plan uses 640 KiB of GPU workspace. A preparer reuses its last unchanged palette on the same device; separately live plans pin separate storage. Completion, unsupported-capability fallback and fused execution follow the [injected lookup contract](../../execution-map/README.md#lookup-preparation-is-policy-specific).

The RGB888 GPU program handles 1–256 searchable colors, independent NONE, A, X or blue-noise dithering, and fractional GPU diffusion execution. Metal precompiles the positional program while the input loads. Opaque A-dither, X-dither, and blue-noise frames with shared Metal input and index storage use a two-dimensional launch that obtains the dither coordinates directly. Transparency and delta keeps precede lookup in the general kernel. Emitted-color comparison follows lookup. For plain, A-dither, X-dither, and blue-noise mapping of opaque RGBFLOAT32 frames, Metal selects [a separate FP32 component](../../../../src/lookup-policy-vptree-metal-float32.m) with distance-sorted rows, a palette-sized seed grid and double-precision repair of ambiguous distances. Positional consumers account for query rounding before accepting a GPU index. For Floyd–Steinberg, Atkinson, Jarvis–Judice–Ninke, Stucki, Burkes, Sierra 1, 2, and 3, and LSO2, the Metal FP32 component supplies nearest-register selection to two rounds of four spatial phases. Each round uses the exhaustive phase kernel’s FP32 distance order and lowest-register tie rule before updating its residuals. With `SIXEL_TRACE_TOPIC=gpu_contract`, RGB888 reports `kernel=vptree` and the table state. FP32 reports `lookup=vptree` with the rebuild flag, CPU repair count, uploaded input bytes and copied index bytes.

The same provider also serves [GPU diffusion](../dithering/README.md) through a separate fractional entry over its own sorted rows and seed grid. Metal builds a 16x16x16 grid and evaluates four candidates at a time. It accepts the seed directly only for in-range queries in cells with a unique nearest color throughout. Distance comparisons otherwise use the unrounded query. The row cutoff is `4 * seed_distance_squared + 1`, with one squared code-value unit of conservative pruning slack. It preserves the complete candidate bound without quantizing the winner. Fractional precision and cache identity follow the [parent reference](README.md).

## Test coverage

<!-- test-coverage: enforced -->

Each case selects one fixed palette size, diffusion and retention configuration. The reference performs independent exhaustive integer selection on the resulting byte query. These tests establish indexes and delta behavior, not video throughput or perceptual quality.

| ID | Contract | Owning test |
| --- | --- | --- |
| VPG-01 | NONE, 1 color produces exact indexes. | [tests/lookup/vptree/0045_gpu_exact_0_0_1.t](../../../../tests/lookup/vptree/0045_gpu_exact_0_0_1.t), [tests/lookup/vptree/0045_gpu_exact_0_0_1.c](../../../../tests/lookup/vptree/0045_gpu_exact_0_0_1.c) |
| VPG-02 | NONE, 2 colors produces exact indexes. | [tests/lookup/vptree/0046_gpu_exact_0_0_2.t](../../../../tests/lookup/vptree/0046_gpu_exact_0_0_2.t), [tests/lookup/vptree/0046_gpu_exact_0_0_2.c](../../../../tests/lookup/vptree/0046_gpu_exact_0_0_2.c) |
| VPG-03 | NONE, 7 colors produces exact indexes. | [tests/lookup/vptree/0047_gpu_exact_0_0_7.t](../../../../tests/lookup/vptree/0047_gpu_exact_0_0_7.t), [tests/lookup/vptree/0047_gpu_exact_0_0_7.c](../../../../tests/lookup/vptree/0047_gpu_exact_0_0_7.c) |
| VPG-04 | NONE, 33 colors produces exact indexes. | [tests/lookup/vptree/0048_gpu_exact_0_0_33.t](../../../../tests/lookup/vptree/0048_gpu_exact_0_0_33.t), [tests/lookup/vptree/0048_gpu_exact_0_0_33.c](../../../../tests/lookup/vptree/0048_gpu_exact_0_0_33.c) |
| VPG-05 | NONE, 256 colors produces exact indexes. | [tests/lookup/vptree/0049_gpu_exact_0_0_256.t](../../../../tests/lookup/vptree/0049_gpu_exact_0_0_256.t), [tests/lookup/vptree/0049_gpu_exact_0_0_256.c](../../../../tests/lookup/vptree/0049_gpu_exact_0_0_256.c) |
| VPG-06 | Blue noise, 64 colors produces exact indexes. | [tests/lookup/vptree/0050_gpu_exact_1_0_64.t](../../../../tests/lookup/vptree/0050_gpu_exact_1_0_64.t), [tests/lookup/vptree/0050_gpu_exact_1_0_64.c](../../../../tests/lookup/vptree/0050_gpu_exact_1_0_64.c) |
| VPG-07 | X dither, 33 colors produces exact indexes. | [tests/lookup/vptree/0051_gpu_exact_2_0_33.t](../../../../tests/lookup/vptree/0051_gpu_exact_2_0_33.t), [tests/lookup/vptree/0051_gpu_exact_2_0_33.c](../../../../tests/lookup/vptree/0051_gpu_exact_2_0_33.c) |
| VPG-08 | A dither, 33 colors produces exact indexes. | [tests/lookup/vptree/0052_gpu_exact_4_0_33.t](../../../../tests/lookup/vptree/0052_gpu_exact_4_0_33.t), [tests/lookup/vptree/0052_gpu_exact_4_0_33.c](../../../../tests/lookup/vptree/0052_gpu_exact_4_0_33.c) |
| VPG-09 | NONE with delta retention, 33 colors produces exact indexes. | [tests/lookup/vptree/0053_gpu_exact_0_1_33.t](../../../../tests/lookup/vptree/0053_gpu_exact_0_1_33.t), [tests/lookup/vptree/0053_gpu_exact_0_1_33.c](../../../../tests/lookup/vptree/0053_gpu_exact_0_1_33.c) |
| VPG-10 | Blue noise with delta retention, 33 colors produces exact indexes. | [tests/lookup/vptree/0054_gpu_exact_1_1_33.t](../../../../tests/lookup/vptree/0054_gpu_exact_1_1_33.t), [tests/lookup/vptree/0054_gpu_exact_1_1_33.c](../../../../tests/lookup/vptree/0054_gpu_exact_1_1_33.c) |

### Fractional GPU queries

These cases use the [fractional GPU oracle and verification limits](README.md#fractional-gpu-lookup-verification).

| ID | Contract | Owning test |
| --- | --- | --- |
| VPTREEF-01 | Fractional candidate selection agrees with the independent nearest-color oracle. | [tests/lookup/vptree/0055_gpu_vptree_fractional_exact.t](../../../../tests/lookup/vptree/0055_gpu_vptree_fractional_exact.t) |
| VPTREEF-02 | Equal-distance queries and duplicate colors retain the lowest index. | [tests/lookup/vptree/0056_gpu_vptree_fractional_ties.t](../../../../tests/lookup/vptree/0056_gpu_vptree_fractional_ties.t) |
| VPTREEF-03 | Changing query precision creates a separate plan without mutating the held byte plan. | [tests/lookup/vptree/0057_gpu_vptree_fractional_cache.t](../../../../tests/lookup/vptree/0057_gpu_vptree_fractional_cache.t) |

## Name and sources

`vptree` means vantage-point tree. Peter N. Yianilos introduced the name and algorithms in [“Data Structures and Algorithms for Nearest Neighbor Search in General Metric Spaces”](https://citeseerx.ist.psu.edu/document?doi=ef5f36cb8ed5a1bdd2f564d65b87ce88e0536c1a&repid=rep1&type=pdf).

The neighbor-list refinement follows Michael T. Orchard's “A fast nearest-neighbor search algorithm” (ICASSP 1991). The previous-index design was informed by libimagequant's [VP-tree nearest-color search and nearest-other-color radius](https://github.com/ImageOptim/libimagequant/blob/2883dbd955fe9007bf33d7b64f6eafaf9fec4d6a/nearest.c#L128-L225) and its [remapping loop, which passes the previous result as a guess](https://github.com/ImageOptim/libimagequant/blob/2883dbd955fe9007bf33d7b64f6eafaf9fec4d6a/remap.c#L165-L220). libsixel's exact threshold and lifecycle remain its own implementation contract.

The policy entered libsixel in the [`vp-tree` implementation commit](https://github.com/saitoha/libsixel/commit/e980610a9ee86ae7638d0375d37c0871ce6e1ab7). The wrapper is [`lookup-policy-vptree-cpu-8bit.c`](../../../../src/lookup-policy-vptree-cpu-8bit.c), with 8-bit and float32 backends in the corresponding `src/lookup-vptree-*.c` files.
