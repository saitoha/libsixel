# Lookup policy: `blockcull`

This page describes `--lookup-policy=blockcull` for CLI users and library contributors. The [lookup policy reference](README.md) owns the shared interface, metric and guarantee terminology. `auto` continues to select `vptree`.

## Purpose and intuition

Neighboring pixels usually have similar colors. A group of samples therefore occupies a small axis-aligned box in color space, and most palette colors cannot be the nearest color of any point in that box. `blockcull` removes those colors once per group and scans only the survivors for each sample.

```text
group of samples ──> bounding box [low, high]
                            │
palette ──> far(c): largest distance from c to the box ──> U = min far(c)
        └─> near(c): smallest distance from c to the box ──> keep c if near(c) <= U
                            │
each sample ──> palette-order scan over the kept colors ──> first minimum
```

The method relies on spatial coherence in the image, not on a search structure built from the palette. Its main use is the GPU palette-application path, where a block of pixels shares one culling pass; the CPU implementation is a reference for the same result.

## Method

For a box with per-channel bounds `low[d]` and `high[d]` and the policy distance `D(x, c) = sum_d w[d] * (x[d] - c[d])^2`:

```text
far(c)  = sum_d w[d] * max(c[d] - low[d], high[d] - c[d])^2
near(c) = sum_d w[d] * max(low[d] - c[d], c[d] - high[d], 0)^2
U       = min_c far(c)
```

Every sample `x` in the box satisfies `D(x, c) <= far(c)` and `D(x, c) >= near(c)`. Let `u` be a color with `far(u) = U`. If `near(c) > U`, then `D(x, c) > U >= D(x, u)` for every sample in the box, so `c` is strictly farther than `u` and can neither win nor tie the minimum. Survivors keep palette order, so the strict first-minimum scan over them returns the exhaustive scan's index, including the lowest index among equal distances. The color attaining `U` always survives, so the survivor list is never empty.

The CPU bulk path forms groups of up to 32 consecutive samples in the order the caller supplies them, in either scan direction. A single-sample lookup has no group to cull over and scans the whole palette. Error diffusion changes each sample after the previous decision, so diffusion paths use single-sample lookup; `blockcull` then performs the same palette-order scan as an exhaustive search.

The RGB8 bulk path fills a one-survivor block with its palette index. With at least four samples and four candidates, AArch64 I8MM scores two pairs of samples against the same candidate pair. It uses the palette-color norm minus twice the RGB dot product, dropping the query norm that is common to all candidates. Compatible builds without I8MM use unsigned byte DotProd to sum the squared RGB differences. Both scans compare the palette index after the integer score to preserve the lowest-index tie rule.

| Representation | Distance | Culling test |
| --- | --- | --- |
| 8bit | Unweighted integer squared RGB distance | Exact integer comparison `near(c) <= U` |
| float32 | The VP-tree float metric: `w[d] = 1 / range[d]^2`, double differences, channel order, accumulated from zero | `near(c) <= U * (1 + 1e-9)` |

The float slack exceeds the relative rounding error of the computed distances, so a skipped color is strictly farther in the computed metric as well. A group containing a nonfinite sample, a nonfinite bound, or a palette or weight that is not finite skips culling and scans the whole palette. Palettes larger than 256 entries are rejected at preparation.

## Metal palette application

On the 8-bit Metal palette-application path, one SIMD group handles an 8-by-8 pixel block. Each lane forms 8, 4, or 2 queries at widths of 8, 16, or 32, respectively, after positional dither noise, transparency and 6delta keeps. Finished pixels do not widen the box. The lanes compute `U` and the ordered survivors cooperatively.
Native matrix hardware packs the surviving columns into threadgroup tiles. The portable path reads the same score coefficients directly from the palette matrix. Both evaluate the same `|c|^2 - 2 q·c` scores as the [exhaustive Metal kernel](none.md). Byte coordinates keep every score exact in FP32.

| Condition | Kernel |
| --- | --- |
| More than 32 colors, survivors within the 128-color capacity | Block culling, then matrix products over the survivor tiles |
| More than 128 survivors in a block | The same kernel scans the full palette tiles |
| At most 32 colors | The exhaustive matrix-product kernel, which costs less than culling at that size |
| Device without simdgroup matrices | The exhaustive per-pixel scan |

All four byte kernels return the same indexes. Their RGB888 path admits plain, positional, and blue-noise application. The FP32 path admits dense opaque gamma RGBFLOAT32 with `-d none`, `-d a_dither`, `-d x_dither`, `-d bluenoise`, or four-phase spatial diffusion (`fs`, `atkinson`, `jajuni`, `stucki`, `burkes`, all three `sierra` variants, and `lso2`). Plain and positional application compute conservative bounds across each tile of effective queries and resolve overlapping distance bounds on the CPU in double precision. A SIMD group handles an 8×2, 8×4, or 8×8 tile with 8, 16, or 32 lanes, respectively. Spatial diffusion groups nearby corrected queries within each phase and resolves ties within FP32 so the residual stays on the GPU. Palettes with up to 32 colors use a direct scan, merging independent minima by palette index. For FS, Burkes, LSO2, Stucki, and Sierra variants 1 and 2, each phase position encodes which sender taps have already run in the current cycle. The shader uses this mask to select the residual generation for each tap. With `SIXEL_TRACE_TOPIC=gpu_contract`, `LSXGPU2|consumer=palette-apply|kernel=...` names the kernel that ran.

For 8-bit GPU diffusion, the independent fractional provider supports the [tile-batch ABI](../../execution-map/README.md) and an inline entry for 8-, 16-, and 32-lane Metal SIMD groups. Each group includes only active corrected queries. Their outward-rounded integer box gives conservative integer culling bounds. Final squared distances use the original fractional coordinates, and survivors remain in palette order. In the standalone tile-batch path, an 8×8 tile with more than 64 candidates selects a full scan. This path does not rely on integer-exact matrix scores, which would not establish the same property for fractional queries.

The fractional tile dispatch uses 32 threads, which can span several hardware SIMD groups. Tile bounds, survivor counts and candidate offsets must cover all 32 threads, and candidate publication uses a threadgroup barrier. A 32-wide SIMD group retains the collective fast path; narrower groups use shared-memory reductions and an ordered prefix scan. Partial and transparent tiles make the same group-wide decision before returning. The existing batch equivalence cases compare complete indexed frames with the independent exhaustive point path; native execution on a narrow-SIMD GPU is required to exercise the cross-group branch.

The dither owns query generation and residual updates; the lookup receives neither original pixels nor retained history. Partial tiles and fully inactive tiles remain valid. On Metal devices supporting the inline entry, initialization and each spatial phase combine query generation, block culling, and residual updates in one dispatch. Each SIMD group searches its active fractional queries and keeps up to 256 candidates in threadgroup storage. Palettes of up to 32 colors use a direct scan. The standalone Metal tile-batch path uses intermediate query and index planes. Vulkan uses the same culling bounds and ordered 64-candidate list in a fused 32-thread workgroup for both byte and fractional queries; its shared-memory reductions cover the whole tile regardless of hardware subgroup width. Queries and indexes stay in private shader storage across the collective call. The provider is [`lookup-policy-blockcull-vulkan-8bit.glsl`](../../../../src/lookup-policy-blockcull-vulkan-8bit.glsl); it scans all colors only when the candidate list overflows. [`lookup-policy-blockcull-metal-8bit.c`](../../../../src/lookup-policy-blockcull-metal-8bit.c) and [`lookup-policy-blockcull-metal-8bit-fractional.metal`](../../../../src/lookup-policy-blockcull-metal-8bit-fractional.metal) own this program independently of byte matrix execution.

## Guarantee

`blockcull` is scan-index exact in its representation's metric. The 8-bit class returns the same index as the `none` 8-bit scan, and the float32 class returns the same index as an exhaustive scan in the VP-tree float metric. Float arithmetic follows the [isolated noncontracting build gate](vptree.md#float-bulk-lookup) in split builds; amalgamation retains native scalar arithmetic.

Equal lookup results do not make end-to-end output identical to `--lookup-policy=none`. `none` also changes stages outside lookup, such as the [Heckbert histogram resolution](README.md#precedence-and-interactions), while `blockcull` behaves there like the other accelerated policies.

Prepared state is an immutable palette copy. Preparation does not consume reuse hints, and each worker owns its instance.

## Cost

Preparation copies the palette: `Theta(K)` time and space. A single lookup is `Theta(K)`. A group of `S` samples costs `Theta(K)` for the bounds plus `Theta(S V)` for the scans, where `V` is the number of survivors. `V` depends on the group's color spread: smooth regions keep few colors, while noise can keep the whole palette, in which case culling adds work to an exhaustive scan.

The CPU bulk path groups samples along a row only, which limits how small the boxes become. Exact tree and graph policies such as [`vptree`](vptree.md) and [`delaunay`](delaunay.md) are generally faster on the CPU. The square 8-by-8 blocks of the Metal kernel are more coherent, and culling reduces the number of distance evaluations for large palettes. No checked-in measurement covers `blockcull` yet.

## Implementation map

[`lookup-policy-blockcull-cpu-8bit.c`](../../../../src/lookup-policy-blockcull-cpu-8bit.c) owns preparation and the CPU classes `lookup/blockcull.8bit` and `lookup/blockcull.float32`. [`lookup-blockcull-float32.c`](../../../../src/lookup-blockcull-float32.c) owns the float bounds and scans inside the float lookup build gate. The Metal byte kernels belong to [`lookup-policy-blockcull-metal-8bit.metal`](../../../../src/lookup-policy-blockcull-metal-8bit.metal) and its scalar and short-palette companions. The [8-bit host fragment](../../../../src/lookup-policy-blockcull-metal-8bit-host.inc.h) prepares and dispatches those kernels. The [Metal FP32 component](../../../../src/lookup-policy-blockcull-metal-float32.m) dispatches a [standalone shader](../../../../src/lookup-policy-blockcull-metal-float32.metal) for plain application and provides a [query fragment](../../../../src/lookup-policy-blockcull-metal-float32-query.metal) for the FP32 positional and spatial diffusion components.

## Test coverage

<!-- test-coverage: enforced -->

| ID | Contract | Owning test |
| --- | --- | --- |
| BC-01 | Byte bulk lookup equals an independent palette-order integer scan for palettes of 1 to 256 colors with duplicates and equidistant midpoints, every run length up to 70 and a long run, in both scan directions. | [tests/lookup/blockcull/0002_blockcull_byte_exact.t](../../../../tests/lookup/blockcull/0002_blockcull_byte_exact.t), [tests/_support/processing/lookup/0035_blockcull_exact.c](../../../../tests/_support/processing/lookup/0035_blockcull_exact.c) |
| BC-02 | Float bulk lookup equals an independent double-distance scan, including runs with NaN, infinite and far out-of-range samples, and equals the VP-tree float metric's index for finite samples. | [tests/lookup/blockcull/0003_blockcull_float_exact.t](../../../../tests/lookup/blockcull/0003_blockcull_float_exact.t) |
| BC-03 | Both classes satisfy the shared bulk contract: ordered results equal independent point lookups for cold and repeated calls, partial runs and reverse traversal. | [tests/lookup/dispatch/0012_lookup_batch_contract.c](../../../../tests/lookup/dispatch/0012_lookup_batch_contract.c) |
| BC-04 | GPU blockcull returns the exhaustive index and the CPU keep mask for partial 8-by-8 blocks, smooth and noisy rows that exceed the survivor capacity, duplicate and equidistant colors and interleaved 6delta keeps, and requires the size-appropriate Metal matrix kernel when supported (GEMM for at most 32 colors), the Metal direct kernel otherwise, or the Vulkan collective program executor. | [tests/lookup/blockcull/0001_exact_none_p2_keep0.t](../../../../tests/lookup/blockcull/0001_exact_none_p2_keep0.t), [tests/lookup/blockcull/0050_exact_none_p2_keep1.t](../../../../tests/lookup/blockcull/0050_exact_none_p2_keep1.t), [tests/lookup/blockcull/0051_exact_none_p33_keep0.t](../../../../tests/lookup/blockcull/0051_exact_none_p33_keep0.t), [tests/lookup/blockcull/0052_exact_none_p33_keep1.t](../../../../tests/lookup/blockcull/0052_exact_none_p33_keep1.t), [tests/lookup/blockcull/0053_exact_none_p64_keep0.t](../../../../tests/lookup/blockcull/0053_exact_none_p64_keep0.t), [tests/lookup/blockcull/0054_exact_none_p64_keep1.t](../../../../tests/lookup/blockcull/0054_exact_none_p64_keep1.t), [tests/lookup/blockcull/0055_exact_none_p129_keep0.t](../../../../tests/lookup/blockcull/0055_exact_none_p129_keep0.t), [tests/lookup/blockcull/0056_exact_none_p129_keep1.t](../../../../tests/lookup/blockcull/0056_exact_none_p129_keep1.t), [tests/lookup/blockcull/0057_exact_none_p200_keep0.t](../../../../tests/lookup/blockcull/0057_exact_none_p200_keep0.t), [tests/lookup/blockcull/0058_exact_none_p200_keep1.t](../../../../tests/lookup/blockcull/0058_exact_none_p200_keep1.t), [tests/lookup/blockcull/0059_exact_none_p255_keep0.t](../../../../tests/lookup/blockcull/0059_exact_none_p255_keep0.t), [tests/lookup/blockcull/0060_exact_none_p255_keep1.t](../../../../tests/lookup/blockcull/0060_exact_none_p255_keep1.t), [tests/_support/processing/gpu-palette/cull_exact_common.c](../../../../tests/_support/processing/gpu-palette/cull_exact_common.c) |
| BC-05 | Native gamma float lookup retains extended coordinates. | [tests/lookup/blockcull/0004_blockcull_gamma_range.t](../../../../tests/lookup/blockcull/0004_blockcull_gamma_range.t) |
| BC-06 | Native linear float lookup retains extended coordinates. | [tests/lookup/blockcull/0005_blockcull_linear_range.t](../../../../tests/lookup/blockcull/0005_blockcull_linear_range.t) |
| BC-07 | Native oklab float lookup retains extended coordinates. | [tests/lookup/blockcull/0006_blockcull_oklab_range.t](../../../../tests/lookup/blockcull/0006_blockcull_oklab_range.t) |
| BC-08 | Native cielab float lookup retains extended coordinates. | [tests/lookup/blockcull/0007_blockcull_cielab_range.t](../../../../tests/lookup/blockcull/0007_blockcull_cielab_range.t) |
| BC-09 | Native din99d float lookup retains extended coordinates. | [tests/lookup/blockcull/0008_blockcull_din99d_range.t](../../../../tests/lookup/blockcull/0008_blockcull_din99d_range.t) |
| BC-10 | Native gamma float lookup distinguishes fractional samples. | [tests/lookup/blockcull/0009_blockcull_gamma_fraction.t](../../../../tests/lookup/blockcull/0009_blockcull_gamma_fraction.t) |
| BC-11 | Native linear float lookup distinguishes fractional samples. | [tests/lookup/blockcull/0010_blockcull_linear_fraction.t](../../../../tests/lookup/blockcull/0010_blockcull_linear_fraction.t) |
| BC-12 | Native oklab float lookup distinguishes fractional samples. | [tests/lookup/blockcull/0011_blockcull_oklab_fraction.t](../../../../tests/lookup/blockcull/0011_blockcull_oklab_fraction.t) |
| BC-13 | Native cielab float lookup distinguishes fractional samples. | [tests/lookup/blockcull/0012_blockcull_cielab_fraction.t](../../../../tests/lookup/blockcull/0012_blockcull_cielab_fraction.t) |
| BC-14 | Native din99d float lookup distinguishes fractional samples. | [tests/lookup/blockcull/0013_blockcull_din99d_fraction.t](../../../../tests/lookup/blockcull/0013_blockcull_din99d_fraction.t) |
| BC-15 | Native gamma float lookup matches the independent metric oracle. | [tests/lookup/blockcull/0014_blockcull_gamma_oracle.t](../../../../tests/lookup/blockcull/0014_blockcull_gamma_oracle.t) |
| BC-16 | Native linear float lookup matches the independent metric oracle. | [tests/lookup/blockcull/0015_blockcull_linear_oracle.t](../../../../tests/lookup/blockcull/0015_blockcull_linear_oracle.t) |
| BC-17 | Native oklab float lookup matches the independent metric oracle. | [tests/lookup/blockcull/0016_blockcull_oklab_oracle.t](../../../../tests/lookup/blockcull/0016_blockcull_oklab_oracle.t) |
| BC-18 | Native cielab float lookup matches the independent metric oracle. | [tests/lookup/blockcull/0017_blockcull_cielab_oracle.t](../../../../tests/lookup/blockcull/0017_blockcull_cielab_oracle.t) |
| BC-19 | Native din99d float lookup matches the independent metric oracle. | [tests/lookup/blockcull/0018_blockcull_din99d_oracle.t](../../../../tests/lookup/blockcull/0018_blockcull_din99d_oracle.t) |
| BC-20 | Large gamma palettes match the independent metric oracle. | [tests/lookup/blockcull/0019_blockcull_gamma_oracle_large.t](../../../../tests/lookup/blockcull/0019_blockcull_gamma_oracle_large.t) |
| BC-21 | Large linear palettes match the independent metric oracle. | [tests/lookup/blockcull/0020_blockcull_linear_oracle_large.t](../../../../tests/lookup/blockcull/0020_blockcull_linear_oracle_large.t) |
| BC-22 | Large oklab palettes match the independent metric oracle. | [tests/lookup/blockcull/0021_blockcull_oklab_oracle_large.t](../../../../tests/lookup/blockcull/0021_blockcull_oklab_oracle_large.t) |
| BC-23 | Large cielab palettes match the independent metric oracle. | [tests/lookup/blockcull/0022_blockcull_cielab_oracle_large.t](../../../../tests/lookup/blockcull/0022_blockcull_cielab_oracle_large.t) |
| BC-24 | Large din99d palettes match the independent metric oracle. | [tests/lookup/blockcull/0023_blockcull_din99d_oracle_large.t](../../../../tests/lookup/blockcull/0023_blockcull_din99d_oracle_large.t) |
| BC-25 | Small gamma palettes match the independent metric oracle. | [tests/lookup/blockcull/0024_blockcull_gamma_oracle_small.t](../../../../tests/lookup/blockcull/0024_blockcull_gamma_oracle_small.t) |
| BC-26 | Small linear palettes match the independent metric oracle. | [tests/lookup/blockcull/0025_blockcull_linear_oracle_small.t](../../../../tests/lookup/blockcull/0025_blockcull_linear_oracle_small.t) |
| BC-27 | Small oklab palettes match the independent metric oracle. | [tests/lookup/blockcull/0026_blockcull_oklab_oracle_small.t](../../../../tests/lookup/blockcull/0026_blockcull_oklab_oracle_small.t) |
| BC-28 | Small cielab palettes match the independent metric oracle. | [tests/lookup/blockcull/0027_blockcull_cielab_oracle_small.t](../../../../tests/lookup/blockcull/0027_blockcull_cielab_oracle_small.t) |
| BC-29 | Small din99d palettes match the independent metric oracle. | [tests/lookup/blockcull/0028_blockcull_din99d_oracle_small.t](../../../../tests/lookup/blockcull/0028_blockcull_din99d_oracle_small.t) |
| BC-30 | Mixed-range gamma palettes match the independent metric oracle. | [tests/lookup/blockcull/0029_blockcull_gamma_oracle_mixed.t](../../../../tests/lookup/blockcull/0029_blockcull_gamma_oracle_mixed.t) |
| BC-31 | Mixed-range linear palettes match the independent metric oracle. | [tests/lookup/blockcull/0030_blockcull_linear_oracle_mixed.t](../../../../tests/lookup/blockcull/0030_blockcull_linear_oracle_mixed.t) |
| BC-32 | Mixed-range oklab palettes match the independent metric oracle. | [tests/lookup/blockcull/0031_blockcull_oklab_oracle_mixed.t](../../../../tests/lookup/blockcull/0031_blockcull_oklab_oracle_mixed.t) |
| BC-33 | Mixed-range cielab palettes match the independent metric oracle. | [tests/lookup/blockcull/0032_blockcull_cielab_oracle_mixed.t](../../../../tests/lookup/blockcull/0032_blockcull_cielab_oracle_mixed.t) |
| BC-34 | Mixed-range din99d palettes match the independent metric oracle. | [tests/lookup/blockcull/0033_blockcull_din99d_oracle_mixed.t](../../../../tests/lookup/blockcull/0033_blockcull_din99d_oracle_mixed.t) |
| BC-35 | cielab decisions follow the normalized channel metric. | [tests/lookup/blockcull/0034_blockcull_cielab_metric.t](../../../../tests/lookup/blockcull/0034_blockcull_cielab_metric.t) |
| BC-36 | din99d decisions follow the normalized channel metric. | [tests/lookup/blockcull/0035_blockcull_din99d_metric.t](../../../../tests/lookup/blockcull/0035_blockcull_din99d_metric.t) |
| BC-37 | Preparing one float lookup instance does not change another. | [tests/lookup/blockcull/0036_blockcull_instance_isolation.t](../../../../tests/lookup/blockcull/0036_blockcull_instance_isolation.t) |

BC-04 skips when the blockcull GPU provider is unavailable. The tests establish index equality, not speed; they do not cover the per-call cost or the crossover between culling and exhaustive scans.

The native-float cases below the byte contracts cover five colorspaces, fractional and extended coordinates, several palette sizes, independent metric decisions and instance isolation. The byte Metal tests require the matrix route on available devices and check the output against CPU exhaustive lookup.

The fractional cases use bounded fixtures at fixed settings. Approximate-policy references check their documented rule rather than exhaustive-nearest equivalence. Batch equivalence cases run on Metal and Vulkan and skip when the blockcull provider is unavailable; Metal shader-injection probes remain Metal-only. These checks do not rank perceived quality or establish throughput.

| ID | Contract | Owning test |
| --- | --- | --- |
| FRAC-01 | Partial tiles preserve exhaustive indexes across every dispatched thread, including narrow hardware SIMD groups. | [tests/lookup/blockcull/0037_blockcull_batch_partial_tiles.t](../../../../tests/lookup/blockcull/0037_blockcull_batch_partial_tiles.t) |
| FRAC-02 | Blockcull batch overflow. | [tests/lookup/blockcull/0038_blockcull_batch_overflow.t](../../../../tests/lookup/blockcull/0038_blockcull_batch_overflow.t) |
| FRAC-03 | Blockcull batch transparent. | [tests/lookup/blockcull/0039_blockcull_batch_transparent.t](../../../../tests/lookup/blockcull/0039_blockcull_batch_transparent.t) |
| FRAC-04 | Blockcull batch all inactive. | [tests/lookup/blockcull/0040_blockcull_batch_all_inactive.t](../../../../tests/lookup/blockcull/0040_blockcull_batch_all_inactive.t) |
| FRAC-05 | Blockcull batch deferred. | [tests/lookup/blockcull/0041_blockcull_batch_deferred.t](../../../../tests/lookup/blockcull/0041_blockcull_batch_deferred.t) |
| FRAC-06 | Blockcull batch refresh. | [tests/lookup/blockcull/0042_blockcull_batch_refresh.t](../../../../tests/lookup/blockcull/0042_blockcull_batch_refresh.t) |
| FRAC-07 | Blockcull batch deferred refresh. | [tests/lookup/blockcull/0043_blockcull_batch_deferred_refresh.t](../../../../tests/lookup/blockcull/0043_blockcull_batch_deferred_refresh.t) |
| FRAC-08 | Blockcull fractional cache. | [tests/lookup/blockcull/0044_blockcull_fractional_cache.t](../../../../tests/lookup/blockcull/0044_blockcull_fractional_cache.t) |
