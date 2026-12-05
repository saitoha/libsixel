# Lookup policy: `gridlut`

This page describes `--lookup-policy=gridlut`, abbreviated `--lookup-policy=g`, for CLI users and contributors. The [lookup policy reference](README.md) owns the interface, metric and guarantee terminology. `auto` continues to select `vptree`.

## Purpose and intuition

`gridlut` partitions the byte RGB cube into 4096 fixed cells. Each cell stores a conservative list of palette colors that could be nearest to a query anywhere inside it. Spatially distant pixels with similar colors share that list. This differs from [`blockcull`](blockcull.md), which derives a box from each group of neighboring image pixels.

```text
palette + fixed 16x16x16 RGB cells --> conservative candidate lists
                                                |
source --> transparency / delta keep --> dither --> cell address
                                                |
                         exact distances to candidates, in palette order
                                                |
                                    lowest-index nearest color
```

The cell address selects candidates, not a quantized query or a cached answer. The final distances use the original post-dither byte coordinates.

## Method

Each channel's cell coordinate is `q >> 4`. Its closed integer bounds are `low = coordinate * 16` and `high = low + 15`. For each palette color, the constructor computes the nearest and farthest squared distances to that box using the [block-culling bounds](blockcull.md#method). It retains every color whose nearest distance is no greater than the minimum farthest distance over all colors. Strictly excluded colors cannot win or tie anywhere in the cell.

| Cell result | Query operation |
| --- | --- |
| One candidate | Return its index |
| Two to 64 candidates | Scan their exact integer squared RGB distances in palette order |
| More than 64 candidates | Scan the whole palette; no candidates are truncated |

The byte CPU instance owns its palette and candidate table. Preparation reuses the table only when the palette size and every channel value match; a changed palette replaces it even when its size is unchanged. Queries are read-only and require no per-frame error buffer. Palettes above 256 colors are rejected.

The float component owns a 16x16x16 grid spanning its palette's native coordinate bounds. Stored cell edges drive both candidate construction and query addressing. Weighted double box bounds with relative slack preserve every possible winner; original float queries determine final distances. Queries outside the palette box, nonfinite inputs and overflowing lists use this policy's exhaustive scan. Float queries are never rounded to bytes.

## Metal palette application

Metal builds the candidate table on the GPU before applying a changed palette. For RGB888, the builder bounds the distance difference from the cell-center winner with integer arithmetic and keeps each candidate that can tie or beat it within the cell. Separate compute encoders in the same command buffer establish the table's write/read dependency without a CPU wait between construction and lookup. The cache compares palette bytes and size independently of the ordinary palette-upload cache and publishes its identity only after successful execution. A failed rebuild invalidates that identity.

The RGB888 table occupies `4096 * 65 = 266240` bytes: one count and 64 byte indexes per cell. A zero count denotes the exhaustive overflow path. The cache is shared under the existing Metal dispatch lock. Unchanged palettes reuse it; alternating palettes rebuild it. No simdgroup matrix support is required.

Plain, opaque RGB888 frames use a dedicated kernel that can borrow complete pages of aligned input on unified-memory devices and stage any remaining bytes. File encoding can prepare its Metal pipelines while input is loading. RGB888 lookup runs after positional or blue-noise dither, using the same transparency, delta keep and retained-plane update stages as other GPU policies. A kept pixel performs no candidate lookup. GPU admission otherwise follows the byte RGB palette-application rules; unsupported shapes use the CPU path under GPU `auto`. With `SIXEL_TRACE_TOPIC=gpu_contract`, the selected path reports `LSXGPU2|consumer=palette-apply|kernel=gridlut`. RGBFLOAT32 supports plain mapping, A-dither, X-dither, blue-noise dither, and four-phase spatial diffusion through a separate Metal grid. Equally sized frames with the same palette reuse the candidate table. Positional queries use a conservative bound for their rounding uncertainty. Plain and positional mapping resolve ambiguous distances in double precision to preserve the CPU index and tie guarantee. Spatial diffusion searches each feedback query inside the four-phase Metal dispatch using the same FP32 distance and register order as the corresponding exhaustive path.

Fractional GPU diffusion queries use an independent provider in [`lookup-policy-gridlut-metal-8bit.c`](../../../../src/lookup-policy-gridlut-metal-8bit.c) and [`lookup-policy-gridlut-metal-8bit-fractional.metal`](../../../../src/lookup-policy-gridlut-metal-8bit-fractional.metal). Each cell's closed upper bound is `min(low+16,255)`, covering the fractional strip above the last integer. Integer box-distance bounds retain every possible winner, the 64-entry overflow path scans the full palette, and final distances keep the original fractional query. Palette order breaks ties. Byte execution retains its byte-cell bounds. The [Vulkan](../../../../src/lookup-policy-gridlut-vulkan-8bit.glsl) and [WebGPU](../../../../src/lookup-policy-gridlut-webgpu-8bit.wgsl) programs implement both queries using the same candidate lists. Vulkan uses the native byte layout and a builder constant to select the cell bounds. WebGPU uses 68 bytes per cell, with a count word and four consecutive byte indexes per word, and selects a builder entry for the query precision. Plans key precision independently and lease their workspace through completion. Metal retains one completed fractional candidate table for reuse across plans with the same device and palette bytes.

## Guarantee

Byte lookup is scan-index exact: it returns the same palette index as `none` for the same working palette and query, including the lowest index at a tie. Integer bounds preserve every possible winner, and overflow returns to an exhaustive scan. Float selection retains normalized double-distance comparisons and lowest-index ties. Nonfinite distances never win, and an all-nonfinite scan returns index zero.

This does not promise identical complete encodes to `none`: `none` also selects a different [Heckbert histogram resolution](README.md#precedence-and-interactions). `gridlut` uses the ordinary accelerated-policy histogram, like `blockcull`. Comparisons of lookup exactness must hold the palette fixed; comparisons of complete pipelines must also account for palette construction, encoded bytes and presentation timing.

## Cost

For `K` colors and `C = 4096` cells, a changed palette costs `Theta(C K)` to prepare. Comparing an unchanged palette costs `Theta(K)`. A lookup costs `Theta(V)` for the cell's retained candidates, or `Theta(K)` on overflow. CPU byte and float components each own a fixed candidate table and palette arrays; the float component also stores 51 double cell edges. Float preparation costs `Theta(C K)` on each preparation.

The GPU construction cost is paid once per palette change, even if delta keeps most pixels. Candidate-list loads and divergent list lengths can outweigh saved distances. Small images, tiny palettes, frequently changing palettes or many overflow cells can favor another policy. A shorter lookup stage alone does not establish a playback improvement: measure the complete pipeline and output size as well.

## Implementation map

[`lookup-policy-gridlut-cpu-8bit.c`](../../../../src/lookup-policy-gridlut-cpu-8bit.c) owns CPU byte preparation and lookup, and [`lookup-policy-gridlut-cpu-float32.c`](../../../../src/lookup-policy-gridlut-cpu-float32.c) owns the native CPU float grid. [`lookup-policy-gridlut-metal-float32.m`](../../../../src/lookup-policy-gridlut-metal-float32.m) and its [shader](../../../../src/lookup-policy-gridlut-metal-float32.metal) own FP32 Metal mapping. [`lookup-policy-gridlut-metal-8bit-host.inc.h`](../../../../src/lookup-policy-gridlut-metal-8bit-host.inc.h) owns Metal byte construction, cache identity, lookup and dispatch; [`lookup-policy-gridlut-metal-8bit.c`](../../../../src/lookup-policy-gridlut-metal-8bit.c) owns Metal fractional and Vulkan byte and fractional plans. [`options-registry.c`](../../../../src/options-registry.c) registers the unique `g` prefix.

## Test coverage

<!-- test-coverage: enforced -->

| ID | Contract | Owning test |
| --- | --- | --- |
| GL-01 | Byte queries equal an independent exhaustive scan at every grid-cell corner, on random and palette-hit queries, duplicate colors, overflow, reverse traversal and re-preparation with a changed palette of equal size. | [tests/lookup/gridlut/0005_gridlut_byte_exact.t](../../../../tests/lookup/gridlut/0005_gridlut_byte_exact.t), [tests/_support/processing/lookup/0037_gridlut_exact.c](../../../../tests/_support/processing/lookup/0037_gridlut_exact.c) |
| GL-40 | The float factory returns its own policy kind. | [tests/lookup/gridlut/0044_float_policy_identity.t](../../../../tests/lookup/gridlut/0044_float_policy_identity.t) |
| GL-02 | Native float lookup matches an independent double-distance scan, nonfinite handling and finite VP-tree metric results. Metal FP32 indexes match the CPU grid on supported devices, including same-size palette changes. | [tests/lookup/gridlut/0006_gridlut_float_exact.t](../../../../tests/lookup/gridlut/0006_gridlut_float_exact.t) |
| GL-03 | GPU indexes and delta keep masks equal CPU exhaustive lookup with none, bluenoise and positional dithering, candidate overflow, repeated palettes and changed palettes of equal size; the gridlut kernel is selected. | [tests/lookup/gridlut/0001_exact_none_p2_keep0.t](../../../../tests/lookup/gridlut/0001_exact_none_p2_keep0.t), [tests/lookup/gridlut/0045_exact_none_p2_keep1.t](../../../../tests/lookup/gridlut/0045_exact_none_p2_keep1.t), [tests/lookup/gridlut/0046_exact_none_p33_keep0.t](../../../../tests/lookup/gridlut/0046_exact_none_p33_keep0.t), [tests/lookup/gridlut/0047_exact_none_p33_keep1.t](../../../../tests/lookup/gridlut/0047_exact_none_p33_keep1.t), [tests/lookup/gridlut/0048_exact_none_p64_keep0.t](../../../../tests/lookup/gridlut/0048_exact_none_p64_keep0.t), [tests/lookup/gridlut/0049_exact_none_p64_keep1.t](../../../../tests/lookup/gridlut/0049_exact_none_p64_keep1.t), [tests/lookup/gridlut/0050_exact_none_p129_keep0.t](../../../../tests/lookup/gridlut/0050_exact_none_p129_keep0.t), [tests/lookup/gridlut/0051_exact_none_p129_keep1.t](../../../../tests/lookup/gridlut/0051_exact_none_p129_keep1.t), [tests/lookup/gridlut/0052_exact_none_p200_keep0.t](../../../../tests/lookup/gridlut/0052_exact_none_p200_keep0.t), [tests/lookup/gridlut/0053_exact_none_p200_keep1.t](../../../../tests/lookup/gridlut/0053_exact_none_p200_keep1.t), [tests/lookup/gridlut/0054_exact_none_p255_keep0.t](../../../../tests/lookup/gridlut/0054_exact_none_p255_keep0.t), [tests/lookup/gridlut/0055_exact_none_p255_keep1.t](../../../../tests/lookup/gridlut/0055_exact_none_p255_keep1.t), [tests/lookup/gridlut/0056_exact_bluenoise_p2_keep0.t](../../../../tests/lookup/gridlut/0056_exact_bluenoise_p2_keep0.t), [tests/lookup/gridlut/0057_exact_bluenoise_p2_keep1.t](../../../../tests/lookup/gridlut/0057_exact_bluenoise_p2_keep1.t), [tests/lookup/gridlut/0058_exact_bluenoise_p33_keep0.t](../../../../tests/lookup/gridlut/0058_exact_bluenoise_p33_keep0.t), [tests/lookup/gridlut/0059_exact_bluenoise_p33_keep1.t](../../../../tests/lookup/gridlut/0059_exact_bluenoise_p33_keep1.t), [tests/lookup/gridlut/0060_exact_bluenoise_p64_keep0.t](../../../../tests/lookup/gridlut/0060_exact_bluenoise_p64_keep0.t), [tests/lookup/gridlut/0061_exact_bluenoise_p64_keep1.t](../../../../tests/lookup/gridlut/0061_exact_bluenoise_p64_keep1.t), [tests/lookup/gridlut/0062_exact_bluenoise_p129_keep0.t](../../../../tests/lookup/gridlut/0062_exact_bluenoise_p129_keep0.t), [tests/lookup/gridlut/0063_exact_bluenoise_p129_keep1.t](../../../../tests/lookup/gridlut/0063_exact_bluenoise_p129_keep1.t), [tests/lookup/gridlut/0064_exact_bluenoise_p200_keep0.t](../../../../tests/lookup/gridlut/0064_exact_bluenoise_p200_keep0.t), [tests/lookup/gridlut/0065_exact_bluenoise_p200_keep1.t](../../../../tests/lookup/gridlut/0065_exact_bluenoise_p200_keep1.t), [tests/lookup/gridlut/0066_exact_bluenoise_p255_keep0.t](../../../../tests/lookup/gridlut/0066_exact_bluenoise_p255_keep0.t), [tests/lookup/gridlut/0067_exact_bluenoise_p255_keep1.t](../../../../tests/lookup/gridlut/0067_exact_bluenoise_p255_keep1.t), [tests/lookup/gridlut/0068_exact_x_p2_keep0.t](../../../../tests/lookup/gridlut/0068_exact_x_p2_keep0.t), [tests/lookup/gridlut/0069_exact_x_p2_keep1.t](../../../../tests/lookup/gridlut/0069_exact_x_p2_keep1.t), [tests/lookup/gridlut/0070_exact_x_p33_keep0.t](../../../../tests/lookup/gridlut/0070_exact_x_p33_keep0.t), [tests/lookup/gridlut/0071_exact_x_p33_keep1.t](../../../../tests/lookup/gridlut/0071_exact_x_p33_keep1.t), [tests/lookup/gridlut/0072_exact_x_p64_keep0.t](../../../../tests/lookup/gridlut/0072_exact_x_p64_keep0.t), [tests/lookup/gridlut/0073_exact_x_p64_keep1.t](../../../../tests/lookup/gridlut/0073_exact_x_p64_keep1.t), [tests/lookup/gridlut/0074_exact_x_p129_keep0.t](../../../../tests/lookup/gridlut/0074_exact_x_p129_keep0.t), [tests/lookup/gridlut/0075_exact_x_p129_keep1.t](../../../../tests/lookup/gridlut/0075_exact_x_p129_keep1.t), [tests/lookup/gridlut/0076_exact_x_p200_keep0.t](../../../../tests/lookup/gridlut/0076_exact_x_p200_keep0.t), [tests/lookup/gridlut/0077_exact_x_p200_keep1.t](../../../../tests/lookup/gridlut/0077_exact_x_p200_keep1.t), [tests/lookup/gridlut/0078_exact_x_p255_keep0.t](../../../../tests/lookup/gridlut/0078_exact_x_p255_keep0.t), [tests/lookup/gridlut/0079_exact_x_p255_keep1.t](../../../../tests/lookup/gridlut/0079_exact_x_p255_keep1.t), [tests/_support/processing/gpu-palette/grid_exact_common.c](../../../../tests/_support/processing/gpu-palette/grid_exact_common.c) |
| GL-04 | gridlut allocation failure falls back and rebuilds. | [tests/lookup/gridlut/0002_gridlut_allocation_failure.t](../../../../tests/lookup/gridlut/0002_gridlut_allocation_failure.t) |
| GL-05 | gridlut encoder failure falls back and rebuilds. | [tests/lookup/gridlut/0003_gridlut_encoder_failure.t](../../../../tests/lookup/gridlut/0003_gridlut_encoder_failure.t) |
| GL-06 | gridlut completion failure falls back and rebuilds. | [tests/lookup/gridlut/0004_gridlut_completion_failure.t](../../../../tests/lookup/gridlut/0004_gridlut_completion_failure.t) |
| GL-07 | Native gamma float lookup retains extended coordinates. | [tests/lookup/gridlut/0007_gridlut_gamma_range.t](../../../../tests/lookup/gridlut/0007_gridlut_gamma_range.t) |
| GL-08 | Native linear float lookup retains extended coordinates. | [tests/lookup/gridlut/0008_gridlut_linear_range.t](../../../../tests/lookup/gridlut/0008_gridlut_linear_range.t) |
| GL-09 | Native oklab float lookup retains extended coordinates. | [tests/lookup/gridlut/0009_gridlut_oklab_range.t](../../../../tests/lookup/gridlut/0009_gridlut_oklab_range.t) |
| GL-10 | Native cielab float lookup retains extended coordinates. | [tests/lookup/gridlut/0010_gridlut_cielab_range.t](../../../../tests/lookup/gridlut/0010_gridlut_cielab_range.t) |
| GL-11 | Native din99d float lookup retains extended coordinates. | [tests/lookup/gridlut/0011_gridlut_din99d_range.t](../../../../tests/lookup/gridlut/0011_gridlut_din99d_range.t) |
| GL-12 | Native gamma float lookup distinguishes fractional samples. | [tests/lookup/gridlut/0012_gridlut_gamma_fraction.t](../../../../tests/lookup/gridlut/0012_gridlut_gamma_fraction.t) |
| GL-13 | Native linear float lookup distinguishes fractional samples. | [tests/lookup/gridlut/0013_gridlut_linear_fraction.t](../../../../tests/lookup/gridlut/0013_gridlut_linear_fraction.t) |
| GL-14 | Native oklab float lookup distinguishes fractional samples. | [tests/lookup/gridlut/0014_gridlut_oklab_fraction.t](../../../../tests/lookup/gridlut/0014_gridlut_oklab_fraction.t) |
| GL-15 | Native cielab float lookup distinguishes fractional samples. | [tests/lookup/gridlut/0015_gridlut_cielab_fraction.t](../../../../tests/lookup/gridlut/0015_gridlut_cielab_fraction.t) |
| GL-16 | Native din99d float lookup distinguishes fractional samples. | [tests/lookup/gridlut/0016_gridlut_din99d_fraction.t](../../../../tests/lookup/gridlut/0016_gridlut_din99d_fraction.t) |
| GL-17 | Native gamma float lookup matches the independent metric oracle. | [tests/lookup/gridlut/0017_gridlut_gamma_oracle.t](../../../../tests/lookup/gridlut/0017_gridlut_gamma_oracle.t) |
| GL-18 | Native linear float lookup matches the independent metric oracle. | [tests/lookup/gridlut/0018_gridlut_linear_oracle.t](../../../../tests/lookup/gridlut/0018_gridlut_linear_oracle.t) |
| GL-19 | Native oklab float lookup matches the independent metric oracle. | [tests/lookup/gridlut/0019_gridlut_oklab_oracle.t](../../../../tests/lookup/gridlut/0019_gridlut_oklab_oracle.t) |
| GL-20 | Native cielab float lookup matches the independent metric oracle. | [tests/lookup/gridlut/0020_gridlut_cielab_oracle.t](../../../../tests/lookup/gridlut/0020_gridlut_cielab_oracle.t) |
| GL-21 | Native din99d float lookup matches the independent metric oracle. | [tests/lookup/gridlut/0021_gridlut_din99d_oracle.t](../../../../tests/lookup/gridlut/0021_gridlut_din99d_oracle.t) |
| GL-22 | Large gamma palettes match the independent metric oracle. | [tests/lookup/gridlut/0022_gridlut_gamma_oracle_large.t](../../../../tests/lookup/gridlut/0022_gridlut_gamma_oracle_large.t) |
| GL-23 | Large linear palettes match the independent metric oracle. | [tests/lookup/gridlut/0023_gridlut_linear_oracle_large.t](../../../../tests/lookup/gridlut/0023_gridlut_linear_oracle_large.t) |
| GL-24 | Large oklab palettes match the independent metric oracle. | [tests/lookup/gridlut/0024_gridlut_oklab_oracle_large.t](../../../../tests/lookup/gridlut/0024_gridlut_oklab_oracle_large.t) |
| GL-25 | Large cielab palettes match the independent metric oracle. | [tests/lookup/gridlut/0025_gridlut_cielab_oracle_large.t](../../../../tests/lookup/gridlut/0025_gridlut_cielab_oracle_large.t) |
| GL-26 | Large din99d palettes match the independent metric oracle. | [tests/lookup/gridlut/0026_gridlut_din99d_oracle_large.t](../../../../tests/lookup/gridlut/0026_gridlut_din99d_oracle_large.t) |
| GL-27 | Small gamma palettes match the independent metric oracle. | [tests/lookup/gridlut/0027_gridlut_gamma_oracle_small.t](../../../../tests/lookup/gridlut/0027_gridlut_gamma_oracle_small.t) |
| GL-28 | Small linear palettes match the independent metric oracle. | [tests/lookup/gridlut/0028_gridlut_linear_oracle_small.t](../../../../tests/lookup/gridlut/0028_gridlut_linear_oracle_small.t) |
| GL-29 | Small oklab palettes match the independent metric oracle. | [tests/lookup/gridlut/0029_gridlut_oklab_oracle_small.t](../../../../tests/lookup/gridlut/0029_gridlut_oklab_oracle_small.t) |
| GL-30 | Small cielab palettes match the independent metric oracle. | [tests/lookup/gridlut/0030_gridlut_cielab_oracle_small.t](../../../../tests/lookup/gridlut/0030_gridlut_cielab_oracle_small.t) |
| GL-31 | Small din99d palettes match the independent metric oracle. | [tests/lookup/gridlut/0031_gridlut_din99d_oracle_small.t](../../../../tests/lookup/gridlut/0031_gridlut_din99d_oracle_small.t) |
| GL-32 | Mixed-range gamma palettes match the independent metric oracle. | [tests/lookup/gridlut/0032_gridlut_gamma_oracle_mixed.t](../../../../tests/lookup/gridlut/0032_gridlut_gamma_oracle_mixed.t) |
| GL-33 | Mixed-range linear palettes match the independent metric oracle. | [tests/lookup/gridlut/0033_gridlut_linear_oracle_mixed.t](../../../../tests/lookup/gridlut/0033_gridlut_linear_oracle_mixed.t) |
| GL-34 | Mixed-range oklab palettes match the independent metric oracle. | [tests/lookup/gridlut/0034_gridlut_oklab_oracle_mixed.t](../../../../tests/lookup/gridlut/0034_gridlut_oklab_oracle_mixed.t) |
| GL-35 | Mixed-range cielab palettes match the independent metric oracle. | [tests/lookup/gridlut/0035_gridlut_cielab_oracle_mixed.t](../../../../tests/lookup/gridlut/0035_gridlut_cielab_oracle_mixed.t) |
| GL-36 | Mixed-range din99d palettes match the independent metric oracle. | [tests/lookup/gridlut/0036_gridlut_din99d_oracle_mixed.t](../../../../tests/lookup/gridlut/0036_gridlut_din99d_oracle_mixed.t) |
| GL-37 | cielab decisions follow the normalized channel metric. | [tests/lookup/gridlut/0037_gridlut_cielab_metric.t](../../../../tests/lookup/gridlut/0037_gridlut_cielab_metric.t) |
| GL-38 | din99d decisions follow the normalized channel metric. | [tests/lookup/gridlut/0038_gridlut_din99d_metric.t](../../../../tests/lookup/gridlut/0038_gridlut_din99d_metric.t) |
| GL-39 | Preparing one float lookup instance does not change another. | [tests/lookup/gridlut/0039_gridlut_instance_isolation.t](../../../../tests/lookup/gridlut/0039_gridlut_instance_isolation.t) |

GL-03 through GL-06 require a GPU device that carries the gridlut program, Metal or Vulkan. The shared [CLI prefix contract](../../../cli/prefix-matching.md) checks that every registered lookup policy has a unique initial. These tests establish selection and exactness, not performance or perceived quality.

The native-float matrix covers five colorspaces, fractional and extended coordinates, palette sizes and instance isolation. GPU failure cases inject allocation, encoder-creation and post-completion errors around real backend execution, then require AUTO CPU fallback, cache rebuilding and later reuse. They do not simulate a device reset or an operating-system allocation failure.

The fractional cases use bounded fixtures at fixed settings and the [fractional GPU oracle and verification limits](README.md#fractional-gpu-lookup-verification). These checks do not rank perceived quality or establish throughput.

| ID | Contract | Owning test |
| --- | --- | --- |
| FRAC-01 | Gridlut fractional reference. | [tests/lookup/gridlut/0040_gridlut_fractional_reference.t](../../../../tests/lookup/gridlut/0040_gridlut_fractional_reference.t) |
| FRAC-02 | Gridlut fractional ties. | [tests/lookup/gridlut/0041_gridlut_fractional_ties.t](../../../../tests/lookup/gridlut/0041_gridlut_fractional_ties.t) |
| FRAC-03 | Gridlut fractional cache. | [tests/lookup/gridlut/0042_gridlut_fractional_cache.t](../../../../tests/lookup/gridlut/0042_gridlut_fractional_cache.t) |
