# Decoding Pipeline

## Mental model

SIXEL decoding is not encoding run backward. A SIXEL body is a small stateful paint program: controls move a cursor, select or redefine color registers, declare a raster, repeat the next paint operation, and paint six vertical bits at the current column. The decoder must preserve the result of executing those operations before it can choose an API or file representation.

<picture>
  <source media="(max-width: 640px)" srcset="figures/decoding-pipeline-mobile.svg">
  <img alt="SIXEL bytes pass through a stateful parser and canvas painter. Decoded image state then passes through representation and output policy before becoming caller pixels or PNG output." src="figures/decoding-pipeline-wide.svg">
</picture>

*Figure 1. Introductory decoding model. Blue marks protocol and control flow, teal marks paint and safe parallel work, magenta marks palette and representation decisions, and amber marks downstream policy. Labels, line routes, and placement duplicate the color encoding. This is an architecture schematic, not a measured execution timeline.*

The decisive boundary is between **what the stream painted** and **how the consumer wants to receive it**. Parsing, cursor movement, raster growth, palette history, and the paint mask belong to the first question. Indexed versus direct pixels, packed channel order, dequantization, resizing, and PNG writing belong to the second.

For the wire syntax itself, start with the [SIXEL format guide](../../sixel-format/README.md). For the opposite direction, see the [Encoding Pipeline](../../encoder/pipeline/README.md). This document follows the decoder from wire bytes to its library and `sixel2png` outputs.

The separate [multi-pass still-image decoding reference](../multi-pass.md) owns explicit composition of a baseline plus repair images for the stateful decoder, `lsqa` and `sixel2png`. The stateless single-image entry points described here retain their existing behavior.

## Entry points and ownership

The repository exposes several decoder entry points because no single representation is best for every consumer.

| Entry point | Input boundary | Output boundary | Intended use |
| --- | --- | --- | --- |
| `sixel_decode_raw()` | Complete SIXEL byte sequence | One-byte indexes, final RGB palette, dimensions, and color count | Compatibility and consumers that want the compact stable-palette representation |
| `sixel_decode_direct()` | Complete SIXEL byte sequence | RGBA8888 pixels and dimensions | Consumers that need paint-time colors, including streams that redefine palette registers |
| `sixel_decode_pixels()` | Complete in-memory SIXEL byte sequence | Caller-selected packed RGB, BGR, RGBA, ARGB, BGRA, ABGR, or X-channel layout plus stride and result flags | New code that wants an explicit packed-pixel contract |
| `sixel_decode_pixels_body()` | DECSIXEL body plus normalized DCS `q` parameters already extracted by the caller | Same result contract as `sixel_decode_pixels()` | Terminal parsers that already own DCS framing and must not reconstruct an artificial envelope |
| `sixel_decoder_decode_pixels()` | In-memory SIXEL bytes plus state configured on `sixel_decoder_t` | Packed pixels after optional reconstruction policy | Embedders that need decoder options such as dequantization |
| `sixel_decoder_decode()` | File, standard input, or configured platform input | PNG, standard output, file, or configured platform output | The stateful path used by `sixel2png` |

Returned buffers use the allocator supplied to the API or the decoder object's allocator. The caller must release those buffers through the matching allocator. The stateful decoder retains option state, but it does not transfer ownership of a returned `sixel_decode_result_t` buffer back to itself.

The deprecated `sixel_decode()` entry point remains layered on the indexed raw contract. Compatibility does not make it a direct-color API: an unpainted value is still a sentinel and must not be used as a palette index.

## Wire framing and parser state

The complete-stream APIs recognize the DCS envelope, its `q` final byte and parameters, the DECSIXEL body, and the string terminator. The body API deliberately begins after the caller has consumed those elements. The two entry routes then share the same body parsing and painting semantics.

![SIXEL parser controls update shared cursor, repeat, palette, raster, and canvas state](figures/decoder-parser.svg)

*Figure 2. Simplified control-state map. The actual parser also validates numeric ranges, control ordering, allocation bounds, and termination. Dashed returns emphasize that each control rejoins shared decoder state rather than forming an independent image-processing stage.*

The main body controls have distinct effects:

- `"` records raster attributes, including declared width and height;
- `#` selects a color register or defines its RGB value;
- `!` applies a validated repeat count to the following SIXEL character;
- `?` through `~` supply the six vertical paint bits for the current column;
- `$` returns to column zero in the current six-row band;
- `-` returns to column zero and advances by six rows.

The active color register and cursor position are therefore part of decoding state, not metadata that can be interpreted after the pixel plane has been built. A palette redefinition after paint is particularly important: earlier pixels used the old register value, while later pixels use the new value.

## Ordinary-mode band columns

The ordinary serial parser accumulates overwrite paint in [`decoder-columns.h`](../../../src/decoder-columns.h). Each six-row band has one `uint64_t` per column: byte lanes 0 through 5 hold color-register indexes, byte 6 holds the six painted-row bits, and byte 7 is unused. This is an internal working representation; public APIs still return their documented row-major pixel formats.

For each data character, a constant 64-entry table supplies the byte mask of its selected rows. One masked word replacement overwrites those indexes and ORs in coverage. Register selection prepares the six replicated color bytes once. Repeats update consecutive column words, while adjacent unrepeated data characters stay in an inner loop until a control or the raster edge requires the general parser. Register zero is a painted color when its coverage bit is set, so it cannot be confused with an untouched column.

`image_buffer_finalize_normal_bands(image, first, end)` materializes the half-open band range `[first, end)` as sequential output rows, including a partial last band. It selects byte-index, wide-index or RGBA loops outside the pixel loop. RGBA resolves through the current mapped palette. Unpainted samples preserve the initialized destination value; optional paint masks come from the coverage bits. Asking for a mask does not change pixels. The function does not update shared parser state, allowing a caller to assign independent band ranges. Raster growth and final cropping copy complete column words alongside the destination's initialized background and mask state.

The parser uses the ordinary pixel painter for these cases:

| Condition | Transition and reason |
| --- | --- |
| A register of 256 or greater is selected | Materialize accumulated columns before subsequent paint, then keep the ordinary painter. A byte lane cannot represent a wide register, even when a later selection returns to the byte range. |
| RGBA receives a palette definition after data characters | Materialize with the palette in effect before the definition and then keep paint-time RGBA stores. Indexed output can retain columns because its contract returns indexes and the final palette. |
| A late raster declaration enables a parallel attempt after column accumulation | Materialize before handing the destination to the parallel gather. A declined attempt continues with the ordinary painter so earlier published pixels remain authoritative. |
| Explicit sequence composition | Keep the ordinary painter from the start. Its untouched samples belong to the retained canvas from previous packets rather than a fresh single-image decode. |

The first parallel attempt normally precedes serial paint. Successful parallel decoding uses worker-local column storage instead of serial canvas columns; a clean decline can use band columns. OR mode retains its separate plane representation and final-palette semantics. Entering OR mode discards ordinary columns because the OR plane canvas replaces the complete returned image. Normal indexed columns are materialized before any undither or other reconstruction consumer reads the raster.

Dimension, repeat and cursor overflow checks still guard the general paint path. The contiguous loop runs only within an allocated complete band; the general path owns partial bands, trusted-raster clipping and growth. A column allocation checks the rounded band-count product independently of the output allocation, and allocation failures release all owned buffers without publishing partial output.

## Band-run token fast lane

A typical encoder output alternates short literal runs with register selections and repeats: the measured Full HD stream averages about eight data characters per run, with one selection or repeat after nearly every run. Routing each of those tokens back through the state switch costs several state transitions and the general paint checks per token, so the band runs in [`fromsixel.c`](../../../src/fromsixel.c) consume the following tokens in place and continue the run:

| Token | Consumed when | Otherwise |
| --- | --- | --- |
| `#Pc` | The selection is complete, has no further parameters, is not abandoned by ESC, and names a byte register. | Definitions, wide registers and an abandoned selection return to the general parser. |
| `!Pn` followed by a data character | The repeat is complete and fits before the run width; `!0` and `!1` paint one cell as in the general parser. | Repeats crossing the width, followed by a control, or larger than the general limit return to the general parser. |
| `$` | Always; paint extents of the finished pass are folded in first. | |

Band changes, raster attributes, ESC and every token cut by the end of the input remain with the general parser. The lane reads at most five digits and declines longer numbers, which leaves overflow diagnostics to the general path. Because reading a number has no side effects, declining after looking ahead is always safe. A run is entered only after the general parser has handled a data character for the band, which already settled the parallel-start decision; nothing consumed in the lane can change that decision before a raster attribute reaches the general parser again.

## Vector band-word paths

[`decoder-simd.h`](../../../src/decoder-simd.h) holds vector forms of the band-word updates. Each helper reproduces the scalar update in [`decoder-columns.h`](../../../src/decoder-columns.h) or [`decoder-ormode.h`](../../../src/decoder-ormode.h) for sixteen consecutive columns, and the scalar loops remain both the reference and the fallback. Output is byte-identical at every SIMD level; the vector paths change speed only.

The shared NEON path uses ARM intrinsics available to GCC, Clang and MSVC, including the last-nonzero-lane reduction. GNU-only scalar builtins are excluded from this header: accepting `_M_ARM64` while calling `__builtin_clzll` can leave an unresolved external on MSVC. The source-only portability check protects this compiler boundary; vector/scalar execution tests establish the lane results.

The parser records at context initialization whether `sixel_cpu_simd_level()` reports NEON, so `SIXEL_SIMD_LEVEL=none` (or a CPU without the extension) selects the scalar loops in the same binary. The first phase covers AArch64 NEON on little-endian targets:

| Stage | Vector form | Scalar condition retained |
| --- | --- | --- |
| OR literal runs | Sixteen data characters are validated with one range test and ORed into the selected plane lanes of sixteen column words. | Fewer than sixteen bytes or columns remain, any byte is not a data character, or the register is 256 or greater. |
| OR materialization | Row bits of sixteen plane words are gathered into sixteen indexes with pairwise adds, then stored as indexes or looked up as RGBA. | The tail of a row narrower than sixteen columns. |
| Ordinary materialization | Table lookups extract the row indexes and coverage bits of sixteen column words; RGBA blends painted columns over the initialized destination. Sixteen columns without paint in a row are not written. | Wide-index output and the row tail. |

Ordinary literal runs stay scalar in the serial parser. Their mean length in measured streams is under ten characters and the scalar masked replacement already costs about 1.4 cycles per column, so per-run vector setup did not pay for itself there. Workers of the [parallel decoder](../../threading/decoder.md#parallel-direct-path) use a NEON block instead, compiled in on little-endian AArch64 rather than chosen by `SIXEL_SIMD_LEVEL`: while at least sixteen bytes and columns remain, it finds the first non-data lane with one reduction and writes the run's prefix of sixteen column words without a branch per column, leaving the rest of the run to the scalar loop. Repeats and runs share two scalar shortcuts: an empty data character leaves its columns untouched, and a character that paints all six rows replaces the word without reading it.

Numeric parameters of repeat and color introducers are consumed in one inner loop rather than one digit per parser state transition; each digit keeps its overflow check. Parallel workers read a number of at most three digits from one four-byte load without a branch per digit; longer numbers keep the checked loop.

SSE2, AVX2 and WebAssembly SIMD forms are planned as a second phase using the same helper boundaries.

## Raster declaration versus observed paint

Raster attributes are useful allocation evidence, but a real stream can paint outside its declared rectangle. This can happen naturally when a height is not a multiple of SIXEL's six-row unit, and malformed or producer-specific streams can disagree in either dimension.

![A four-by-five declared raster is compared with a six-row paint result under preserve and trust-raster policies](figures/decoder-raster-policy.svg)

*Figure 3. The default preserves observed paint and may grow beyond the declared raster. `SIXEL_DECODE_PIXELS_OPTION_TRUST_RASTER_SIZE` clips to the declaration. In both cases result flags retain evidence that paint addressed pixels outside the raster.*

Without `SIXEL_DECODE_PIXELS_OPTION_TRUST_RASTER_SIZE`, the declared raster seeds the canvas but does not erase contradictory paint evidence. The result can be larger than the declaration and reports `SIXEL_DECODE_PIXELS_RESULT_PAINT_OUTSIDE_RASTER`.

With the trust option, the declaration becomes a caller-authorized clipping boundary. Out-of-raster paint is discarded and the result reports both `PAINT_OUTSIDE_RASTER` and `CLIPPED_TO_RASTER`. This is an optimization for callers that already trust the producer, not a safe default for arbitrary input: it can intentionally remove pixels that the stream actually paints.

## Output representations

![Indexed plus palette, direct RGBA, and packed caller-pixel representations](figures/decoder-representations.svg)

*Figure 4. The three output families answer different consumer needs. They are not interchangeable aliases.*

### Indexed pixels and a palette

The compact raw path stores one byte per pixel and returns a final RGB palette. Values in `[0, ncolors)` are palette indexes. A value greater than or equal to `ncolors` means transparent or unpainted and must never index the palette.

This representation exactly preserves a stable register assignment, but one index plane plus one final palette cannot reproduce a stream that changes a register after painting with it. `SIXEL_DECODE_PIXELS_RESULT_PALETTE_REDEFINED` exposes that history to newer callers.

### Direct RGBA

The direct painter stores the RGB value in effect when each pixel was painted. Unpainted pixels retain alpha zero, so palette redefinition and sparse paint remain representable. The cost is four bytes per pixel before any additional work buffers, rather than the indexed plane's one byte per pixel plus palette and mask data.

### Packed caller formats

`sixel_decode_pixels()` accepts all documented 24-bit RGB/BGR and 32-bit RGBA/ARGB/BGRA/ABGR/XRGB/RGBX/XBGR/BGRX layouts. Alpha-bearing formats preserve decoded alpha. RGB and X-channel formats cannot express transparency, so the decoder composites over `options->bgcolor`; every X byte is set to `0xff`. `SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE` tells a caller when the result can be used through an opaque fast path. The decoder's final pass writes every RGBA pixel of the ordinary column painter, serial or gathered by parallel workers, so it establishes this flag as it writes them; a separate alpha scan runs only for results that pass did not produce, such as OR mode.

The returned stride is part of the contract. Consumers must not infer it from width alone, even though current packed results are tightly laid out.

The broader distinction among memory layout, alpha, palette, and color interpretation is defined in [Pixel Formats and Alpha Representation](../../concepts/pixelformat.md).

### Mapping palette colors before painting

The `sixel_decode_pixels_mapped()`, `sixel_decode_pixels_body_mapped()`, and `sixel_decoder_decode_mapped()` entry points accept a call-scoped `sixel_palette_transform_t`. They preserve the existing options/result layouts and expose `SIXEL_HAVE_PALETTE_TRANSFORM` for compile-time detection. Passing a null transform retains the original API's behavior. A nonnull transform with a null `map_rgb` callback returns `SIXEL_BAD_ARGUMENT`.

The callback receives RGB8 source coordinates and `is_default`: `1` for the initial palette and `0` for a valid explicit RGB or HLS definition. It replaces those coordinates with RGB8 values in a caller-selected output basis before the decoder paints with them. A terminal can therefore map default sRGB entries into Display P3 while leaving explicitly supplied P3 entries unchanged, even when the original numeric values are identical. The direct decoder initializes the same default palette as the indexed decoder, including higher registers that default to white.

Register selection consumes the stored mapped color without mapping it again. Later definitions start from their new source values and preserve pixels painted with earlier definitions. OR-mode keeps its existing index-composition and final-palette resolution semantics, using the mapped palette at that resolution point. Parallel workers borrow mapped palette values; they do not repeat the transformation of stored entries. A transform must be deterministic and reentrant because independent decode calls, retries, and reconstruction fallback can evaluate the same source definition more than once. Callback invocation counts and ordering are not an API guarantee. The decoder borrows the transform and its context only until the call and its workers finish.

Mapping leaves alpha, paint masks, raster policy, and result flags unchanged. The caller supplies `options->bgcolor` directly in the output RGB basis; the callback does not process that background. No CMS, gamut mapping, or color-distance model is supplied by this interface. CPU/GPU reconstruction evaluates similarity and interpolation on the mapped RGB values. Mapping after reconstruction is a different operation and is not guaranteed to produce the same samples. Returning RGB8 adds the output-basis rounding inherent in that representation but does not re-encode colors through SIXEL's percentage palette syntax.

### Band-column output

A caller that expands or composites decoded pixels itself, for example on a GPU, can ask the mapped entry points for the decoder's own band columns with `preferred_pixelformat = SIXEL_PIXELFORMAT_BANDCOLUMNS`; `SIXEL_HAVE_DECODE_BANDCOLUMNS` marks the support. The buffer begins with 256 RGBA palette entries (`SIXEL_BANDCOLUMNS_PALETTE_BYTES`), already mapped by any palette transform, followed by `ceil(height / 6)` bands of `width` host-order 64-bit words; the stride is `width * 8`. Word `x` of band `b` holds the palette index of row `6b + r` in bits `8r` to `8r + 7` and sets bit `48 + r` when that pixel was painted. Unpainted pixels, and rows of the last band below `height`, are transparent, so `SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE` carries the same meaning as for RGBA8888.

The decoder keeps the columns only when a threaded gather or the device parser has produced every word from an untouched canvas: no OR-mode, no aspect scaling, no paint before parallel work starts, and no raster growth after the column block was sized. Otherwise it returns RGBA8888, so a caller must read `result->pixelformat`. `sixel_bandcolumns_to_rgba()` expands a column buffer on the CPU into caller-owned rows; with `keep_unpainted` it leaves the destination bytes of unpainted pixels unchanged, which is a source-over fold of the frame.

On Metal builds, a decoder whose GPU policy is not `off` can parse a kept column block on the device. The host splits the body at `$` and `-`, cuts long segments into chunks so that their parses overlap, and one device thread parses each chunk into the same words the gather would write. The device is tried for bodies of at least 64 KiB under `auto` and for any body under `force`. Undithering, capture, a column block that does not match the raster, malformed or unusual input, and a parser already busy in another call return the body to the CPU workers, so the output does not depend on which path ran.

## Stateful reconstruction, resize, and PNG output

The stateful decoder used by `sixel2png` adds output policy after protocol parsing. These stages can change memory representation or image samples; they do not retroactively change what the SIXEL parser observed.

![Decoded state branches to stable indexed, direct, or reconstructed output before optional resize and PNG writing](figures/decoder-output-policy.svg)

*Figure 5. Output-policy branches in the stateful decoder. The figure describes ownership and correctness choices, not a promise that every temporary allocation is present in every build or invocation.*

The normal stable-palette path can remain `PAL8` through the writer. `-D` requests direct RGBA. The `-d` family enables optional reconstruction such as k-undither or selective blur, producing RGB or RGBA samples intended to reduce visible palette-pattern artifacts. Reconstruction is heuristic: it cannot recover source colors that the SIXEL stream never encoded, and it should not be described as a lossless inverse of dithering.

See [Dequantization](../dequantization/README.md) for reconstruction algorithms, decoder controls, transparency, acceleration conditions, and focused coverage. The [PNG input interpretation option](../../writers/png/README.md#decoded-input-interpretation-option) defines `-T`, color metadata, and interpretation of these postprocessing stages.

When the stream redefines a palette register after paint, the stateful path bypasses indexed dequantization and uses direct paint-time colors. That bypass protects correctness because a final palette would reinterpret earlier pixels with the newest register value.

`sixel2png -s SIZE` sets the longer output edge to `SIZE` pixels, rounds the other dimension while preserving aspect ratio, clamps it to at least one pixel, and uses the shared bilinear frame resize. A resize promotes the writer input to the frame's direct representation when necessary. Resampling changes pixels and can soften or sharpen artifacts; it is an explicit presentation choice after decoding, not part of the SIXEL grammar.

The final writer accepts indexed, RGB, or RGBA input. A libpng-enabled build uses libpng, while a build without libpng uses the builtin PNG writer. Backend choice can change compressed bytes and speed but not the documented PNG color-class contract. See the [PNG Writer](../../writers/png/README.md) for backend details and its own reciprocal test inventory.

## Parallel decoder path

An arbitrary byte offset cannot be mapped to an output row without parsing the controls before it. The parallel decoder therefore starts with a serial anchor, divides only the remaining bytes, parses each owned band once into worker-local column words, derives absolute rows from band-count prefix sums, and gathers pixels concurrently after validating raster extents.

![Parallel local parsing and prefix sums precede an all-ready barrier and disjoint column gather](figures/decoder-parallel.svg)

*Figure 6. Safety structure of the normal parallel direct path. Local parsing retains the paint result; gather does not interpret the stream again. Serial fallback remains a normal correctness path.*

All gather workers wait behind one release barrier. If a worker cannot be created, workers already created are joined while still blocked so no partial paint reaches the shared image. Converging byte boundaries leave empty spans rather than duplicate bands. Palette changes, wide registers, repeat overflow or allocation failure select a clean serial fallback before shared publication.

For well-formed supported streams, parallelism preserves the same observable image as serial decoding. Malformed trailing-data compatibility is checked at the same worker budget because legacy parallel parsing can already differ from serial parsing. It is a performance policy, not a quality policy. The complete worker-budget semantics, row-range proof, fallback conditions, and reproducible measurements are in [Decoder Threading](../../threading/decoder.md).

![Measured eight-worker Full HD decoder timeline with parallel parse, column gather, and downstream PNG output](../../threading/measurements/decoder-thread8-timeline.png)

*Figure 7. Checked-in `sixel2png` measurement from the threading study. Decoder parse and gather are followed by PNG serialization; the PNG interval is end-to-end CLI context, not decoder worker time. Consult the threading document for host, sample count, worker budget, and measurement method.*

## Performance and memory model

Let `B` be the input byte count and `P = width × height` the returned pixel count. A serial decode is usefully accounted for as `parse_and_paint(B) + materialize(P)`. Optional reconstruction and resize add further pixel-proportional passes; PNG compression adds a separate writer cost whose constant factors depend on backend and image content.

The indexed path uses approximately one byte per pixel plus palette and paint-state storage. Direct RGBA uses four output bytes per pixel. Ordinary serial band columns additionally use eight bytes per column per six-row band, or approximately 4/3 bytes per pixel before rounding; that storage is released at materialization. Ordinary parallel workers use the same eight-byte column representation in private, geometrically grown buffers; allocated capacity can exceed the used bands and is capped at the raster height per worker. Peak parallel storage therefore includes these private capacities until gather completes. Packed conversion may require both an intermediate RGBA image and the requested destination buffer. Dequantization and resizing introduce their own source, destination, mask, or work buffers, so peak memory must be evaluated by execution path rather than by final file size.

Parallel decoding adds worker-local columns, prefix resolution, worker setup and synchronization before gather. Those fixed costs can make small inputs slower than the serial path. On sufficiently large inputs, disjoint band parsing and gather can amortize scheduling costs. The checked-in threading measurements deliberately separate decoder intervals from PNG serialization so a slow writer is not misreported as a decoder scaling failure.

`TRUST_RASTER_SIZE` permits the literal-run fast path when the full six-row band fits the declared height (or no positive height is declared). Runs stop at the smaller of the allocated width and a positive declared width; partial bands and bytes beyond that edge retain checked clipping and result-flag accounting.

`TRUST_RASTER_SIZE` can bound growth and avoid preserving contradictory out-of-raster paint, but its performance value does not override its semantic tradeoff. Callers should choose it from producer trust, not from an assumption that every SIXEL file obeys its declaration.

## Quality and user experience

The decoder's first quality obligation is faithful paint execution. Stable-palette indexed output, direct paint-time output, result flags, and a transparent paint mask preserve different parts of that evidence. Silently forcing every stream through one final palette would make high-color images wrong; silently clipping every stream to raster attributes would make producer disagreements invisible.

The second obligation is an explicit presentation choice. Dequantization may make a displayed image look smoother, and resize may make it fit a downstream use, but both alter samples. Defaults and diagnostics should keep those changes distinguishable from parsing. For automated consumers, packed byte order, stride, alpha behavior, dimensions, status, and ownership are more important than visual plausibility.

`sixel2png` does not require a SIXEL-capable terminal: it consumes control bytes and writes PNG to standard output, a path, or an enabled platform destination. This makes it suitable for pipes and offline inspection. A failure returns a status and diagnostic rather than a partially declared successful result. Applications embedding the library should propagate the formatted status and additional message while retaining their own input provenance.

## Build and platform guidance

The decoding APIs are part of the library build. The `sixel2png` utility is enabled by default but can be omitted with Autotools `--disable-sixel2png` or the Meson `-Dsixel2png=disabled` feature setting. Tests that require the utility report a skip when it is not built.

Thread support is selected independently. Autotools `--disable-threads` or Meson `-Dthreads=disabled` leaves the serial decoder available. When a supported thread backend is enabled, `--threading-policy=greedy:global_budget=N` supplies a decoder worker budget; it is not a process-wide operating-system thread limit. The platform and compiler matrix is maintained in [Build, Runtime, and Platform Support](../../platform-support.md), while [Threading Overview](../../threading/overview.md) defines the worker-budget vocabulary.

PNG output does not require an external libpng because the repository includes a builtin writer. Clipboard and other platform destinations do depend on their configured backend. Windows binary-mode handling, WebAssembly launch arrangements, OpenVMS command execution, and optional platform services belong to the platform layer; they do not define different SIXEL paint semantics.

## Implementation map

| Boundary | Principal implementation | Responsibility |
| --- | --- | --- |
| Public contracts | [`include/sixel.h.in`](../../../include/sixel.h.in) | Raw, direct, packed, body, stateful, option, flag, allocator, and ownership declarations |
| Parser and painter | [`src/fromsixel.c`](../../../src/fromsixel.c) | DCS/body states, numeric controls, cursor movement, palette registers, canvas growth, masks, raster-policy flags, raw indexes, and direct RGBA |
| Packed conversion | [`src/sixel_decode_pixels.c`](../../../src/sixel_decode_pixels.c) | Preferred layout validation, alpha/background handling, channel packing, stride, and result publication |
| Stateful policy | [`src/decoder.c`](../../../src/decoder.c) | Input acquisition, decoder options, reconstruction, palette-redefinition bypass, resize, destination selection, and writer invocation |
| Vector band words | [`src/decoder-simd.h`](../../../src/decoder-simd.h) | NEON forms of OR plane updates and ordinary and OR row materialization, each matching its scalar update |
| Parallel execution | [`src/decoder-parallel.c`](../../../src/decoder-parallel.c) | Local column parsing, prefix resolution, barrier, parallel gather, halo reconstruction, and clean fallback |
| PNG boundary | [`src/writer.c`](../../../src/writer.c) | Indexed, RGB, and RGBA PNG serialization through libpng or builtin code |
| CLI frontend | [`converters/sixel2png.c`](../../../converters/sixel2png.c) | Process arguments, environment and diagnostic policy, stateful decoder setup, exit status, and user-facing help |

## Figure provenance

Figures 1 through 6 are deterministic architecture diagrams generated by [`tools/plot_decoding_pipeline_figures.py`](../../../tools/plot_decoding_pipeline_figures.py). Their machine-readable role and color metadata is recorded in [`decoding-pipeline-figures.json`](figures/decoding-pipeline-figures.json). Regenerate or verify them with:

```sh
tools/reproduce_decoding_pipeline_figures.sh
tools/reproduce_decoding_pipeline_figures.sh --check
```

Figure 7 belongs to the measured threading suite and is regenerated through the workflow documented in [Decoder Threading](../../threading/decoder.md).

## Coverage audit

The audit followed the pipeline rather than counting test filenames. It checked wire entry, paint semantics, raster policy, representation, transparency and palette history, reconstruction, resize, PNG handoff, parallel equivalence, failure fallback, and platform-conditioned execution.

| Area | Current assessment | Evidence or remaining gap |
| --- | --- | --- |
| Complete stream versus body entry | Focused | DP-06 compares complete and body APIs for dimensions, pixels, format, stride, and flags. |
| Core paint operations | Focused for color selection, overlay, repeat, carriage/band split interactions | DP-01 through DP-04 and DP-13 cover raw, direct, legacy, repeat, and split behavior. There is no single table-driven test that enumerates every accepted numeric/control syntax. |
| Raster disagreement | Focused | DP-07 covers preserve versus trusted clipping and both result flags. |
| Packed output layouts | Focused | DP-05 now enumerates every format accepted by `sixel_decode_pixels()`, including the formerly untested 24-bit and alpha-bearing layouts. |
| Transparency and mask propagation | Focused for packed, dequantized, and sparse direct output | DP-08, DP-10, and DP-14 cover alpha opacity, transparent neighbors, and sparse paint. The raw indexed `index >= ncolors` sentinel is a documented public contract but still lacks a dedicated one-observation regression test. |
| Palette redefinition | Focused | DP-11 proves the result flag and direct bypass for high-color-style paint history. |
| Reconstruction | Focused across representative algorithms and parallel equivalence | DP-08 through DP-12 cover defaults, thresholds, transparency, opacity, and scalar/parallel agreement. They do not constitute a perceptual claim that reconstruction recovers the unknown source image. |
| Resize | Focused at the CLI geometry boundary | DP-16 observes the `-s` longer-edge and aspect-ratio behavior. Filter-level resize quality and alpha-mask behavior remain owned by the frame/scale suites. |
| PNG handoff | Focused by output class | DP-17 through DP-19 reuse the writer policy's indexed, RGB, and RGBA IHDR observations. Compression identity across backends is intentionally outside the contract. |
| Parallel correctness and fallback | Strong focused coverage | DP-13 through DP-15 and DP-20 through DP-25 cover split boundaries, serial equivalence, sparse paint, repeat overflow, converging band boundaries, worker-creation failure, the all-ready barrier, and paired timeline spans. |
| Malformed input and resource ceilings | Broad elsewhere, not exhaustively mapped here | Security regressions and fuzz targets exercise parser hardening, but this pipeline document does not claim a complete grammar-by-failure inventory. Exact maximum dimensions, every allocation site, all terminator variants, and every integer boundary remain candidates for a separate adversarial decoder contract. |
| Platform-conditioned behavior | Structural plus matrix coverage | The same library tests run across configured targets; CLI and thread tests skip when their required build feature is absent. This document does not treat a skipped case as evidence for that platform configuration. |

The two concrete gaps found during this audit were actionable and bounded: supported packed output formats were only partially enumerated, and stateful `sixel2png -s` geometry had no focused test. DP-05 and DP-16 close those gaps. The raw indexed sentinel and a systematic 7-bit/8-bit envelope-and-terminator matrix remain the highest-value focused follow-ups; malformed-stream completeness should be designed together with the security and fuzz inventories rather than represented by a long, manually duplicated list here.

## Test coverage

<!-- test-coverage: enforced -->

Each row is one independently reportable observation. Every owning test links back to this document through a `Policy:` comment, and `staticcheck-doc-test-links` verifies both directions.

| ID | Pipeline contract | Owning test |
| --- | --- | --- |
| DP-01 | Raw indexed decoding executes color-register selection and OR-mode overlay. | [tests/decoder/parser/0004_decoder_ormode_raw_overlay.t](../../../tests/decoder/parser/0004_decoder_ormode_raw_overlay.t) |
| DP-02 | Direct decoding preserves the paint result as RGBA through OR-mode overlay. | [tests/decoder/parser/0006_decoder_ormode_direct_overlay.t](../../../tests/decoder/parser/0006_decoder_ormode_direct_overlay.t) |
| DP-03 | Repeat controls apply the requested overlay run. | [tests/decoder/parser/0007_decoder_ormode_repeat_overlay.t](../../../tests/decoder/parser/0007_decoder_ormode_repeat_overlay.t) |
| DP-04 | The deprecated compatibility API retains the raw indexed paint contract. | [tests/decoder/parser/0008_decoder_ormode_legacy_api.t](../../../tests/decoder/parser/0008_decoder_ormode_legacy_api.t) |
| DP-05 | Every packed format accepted by `sixel_decode_pixels()` returns the requested channel order and stride, with opaque-result signaling. | [tests/decoder/parser/0010_decoder_pixels_output_formats.t](../../../tests/decoder/parser/0010_decoder_pixels_output_formats.t) |
| DP-06 | Complete-stream and body-only entry points return the same dimensions, pixels, format, stride, and flags. | [tests/decoder/parser/0022_decoder_pixels_body_api.t](../../../tests/decoder/parser/0022_decoder_pixels_body_api.t) |
| DP-07 | Default raster policy preserves out-of-raster paint while trust-raster policy clips and reports both conditions. | [tests/decoder/parser/0011_decoder_pixels_trust_raster_clip.t](../../../tests/decoder/parser/0011_decoder_pixels_trust_raster_clip.t) |
| DP-08 | Packed output and every supported reconstruction method preserve alpha, ignore transparent neighbors, and report opacity correctly. | [tests/decoder/parser/0010_decoder_pixels_output_formats.t](../../../tests/decoder/parser/0010_decoder_pixels_output_formats.t) |
| DP-09 | Stateful k-undither resolves to its documented default policy. | [tests/decoder/parser/0012_decoder_kundither_default.t](../../../tests/decoder/parser/0012_decoder_kundither_default.t) |
| DP-10 | OR-mode selective-blur reconstruction returns an opaque direct result. | [tests/decoder/parser/0024_ormode_selective_blur_opaque.t](../../../tests/decoder/parser/0024_ormode_selective_blur_opaque.t) |
| DP-11 | Palette redefinition is reported and bypasses indexed dequantization in favor of direct paint-time colors. | [tests/decoder/parser/0025_decoder_high_color_dequantize_bypass.t](../../../tests/decoder/parser/0025_decoder_high_color_dequantize_bypass.t) |
| DP-12 | Selective-blur threshold policy changes the reconstructed result at the expected boundary. | [tests/decoder/parser/0023_decoder_selective_blur_threshold.t](../../../tests/decoder/parser/0023_decoder_selective_blur_threshold.t) |
| DP-13 | A parallel split immediately after a next-band control preserves the serial result. | [tests/decoder/parser/0003_decoder_parallel_split_after_newline.t](../../../tests/decoder/parser/0003_decoder_parallel_split_after_newline.t) |
| DP-14 | Sparse direct parallel painting preserves unpainted alpha. | [tests/decoder/parser/0020_decoder_parallel_direct_sparse_preserves_unpainted.t](../../../tests/decoder/parser/0020_decoder_parallel_direct_sparse_preserves_unpainted.t) |
| DP-15 | Sparse parallel decoding is byte-equivalent to serial decoding. | [tests/decoder/parser/0019_decoder_parallel_sparse_split_matches_serial.t](../../../tests/decoder/parser/0019_decoder_parallel_sparse_split_matches_serial.t) |
| DP-16 | `sixel2png -s` sets the longer edge and rounds the other dimension while preserving aspect ratio. | [tests/cli/sixel2png/0014_size_preserves_aspect_ratio.t](../../../tests/cli/sixel2png/0014_size_preserves_aspect_ratio.t) |
| DP-17 | Stable-palette decoder output reaches the PNG writer as indexed 8-bit data. | [tests/writer/png/0004_indexed8_ihdr.t](../../../tests/writer/png/0004_indexed8_ihdr.t) |
| DP-18 | Reconstructed decoder output reaches the PNG writer as direct RGB8 data. | [tests/writer/png/0005_rgb8_ihdr.t](../../../tests/writer/png/0005_rgb8_ihdr.t) |
| DP-19 | Direct decoder output reaches the PNG writer as RGBA8 data. | [tests/writer/png/0006_rgba8_ihdr.t](../../../tests/writer/png/0006_rgba8_ihdr.t) |
| DP-20 | Parallel setup failure leaves the image clean for serial fallback. | [tests/decoder/parser/0018_decoder_parallel_fallback_keeps_image_clean.t](../../../tests/decoder/parser/0018_decoder_parallel_fallback_keeps_image_clean.t) |
| DP-21 | Partial gather-worker creation failure joins blocked workers and preserves clean fallback state. | [tests/decoder/parser/0027_decoder_paint_create_failure_clean.t](../../../tests/decoder/parser/0027_decoder_paint_create_failure_clean.t) |
| DP-22 | Converging byte-span boundaries produce disjoint band publication with exact sparse pixels. | [tests/decoder/parser/0028_parallel_converging_bands.t](../../../tests/decoder/parser/0028_parallel_converging_bands.t) |
| DP-23 | Every gather worker reaches the release barrier before publication begins. | [tests/cli/sixel2png/0013_parallel_gather_barrier.t](../../../tests/cli/sixel2png/0013_parallel_gather_barrier.t) |
| DP-24 | Parallel decoder parse and gather timeline spans have paired start and finish events. | [tests/cli/sixel2png/0012_parallel_timeline_spans_paired.t](../../../tests/cli/sixel2png/0012_parallel_timeline_spans_paired.t) |
| DP-25 | A repeat that crosses a parallel span boundary falls back without retaining partial direct paint. | [tests/decoder/parser/0021_decoder_parallel_direct_repeat_overflow_fallback.t](../../../tests/decoder/parser/0021_decoder_parallel_direct_repeat_overflow_fallback.t) |
| DP-26 | Default palette entries are initialized identically for direct, packed full/body, and decoder-object output. | [tests/decoder/parser/0044_default_palette_direct.t](../../../tests/decoder/parser/0044_default_palette_direct.t) |
| DP-27 | RGB/HLS definitions are mapped from source values while selection reuses the stored color. | [tests/decoder/parser/0045_palette_map_definitions.t](../../../tests/decoder/parser/0045_palette_map_definitions.t) |
| DP-28 | Register redefinition preserves the mapped colors of earlier paint and high-color reconstruction fallback. | [tests/decoder/parser/0046_palette_map_redefinition.t](../../../tests/decoder/parser/0046_palette_map_redefinition.t) |
| DP-29 | OR-mode resolves composed indexes through the mapped final palette. | [tests/decoder/parser/0047_palette_map_ormode.t](../../../tests/decoder/parser/0047_palette_map_ormode.t) |
| DP-30 | Mapped default and explicit entries retain exact colors across parallel bands. | [tests/decoder/parser/0048_palette_map_parallel.t](../../../tests/decoder/parser/0048_palette_map_parallel.t) |
| DP-31 | CPU reconstruction consumes mapped palette values for each supported reconstruction method. | [tests/decoder/parser/0049_palette_map_dequant.t](../../../tests/decoder/parser/0049_palette_map_dequant.t) |
| DP-32 | All mapped public routes reject a nonnull transform without a callback. | [tests/decoder/parser/0050_palette_map_invalid.t](../../../tests/decoder/parser/0050_palette_map_invalid.t) |
| DP-33 | Mapping preserves raster clipping flags and alpha/background semantics in the caller-selected output basis. | [tests/decoder/parser/0051_palette_map_clip_background.t](../../../tests/decoder/parser/0051_palette_map_clip_background.t) |
| DP-34 | Identity and null mapping preserve the original packed decode contract. | [tests/decoder/parser/0052_palette_map_identity.t](../../../tests/decoder/parser/0052_palette_map_identity.t) |
| DP-35 | GPU fast4 reconstruction uses mapped pixels and palette on available backends. | [tests/decoder/parser/0053_palette_map_gpu.t](../../../tests/decoder/parser/0053_palette_map_gpu.t) |
| DP-36 | A later palette definition selects clean parallel fallback without losing or remapping stored colors. | [tests/decoder/parser/0054_palette_map_parallel_fallback.t](../../../tests/decoder/parser/0054_palette_map_parallel_fallback.t) |
| DP-37 | Overwrite order, all six-bit patterns, painted register zero and sparse coverage remain identical with or without a paint mask. | [tests/decoder/parser/0104_normal_columns_patterns.t](../../../tests/decoder/parser/0104_normal_columns_patterns.t) |
| DP-38 | Palette redefinition preserves direct paint-time colors while indexed output retains the final palette. | [tests/decoder/parser/0105_normal_columns_palette_history.t](../../../tests/decoder/parser/0105_normal_columns_palette_history.t) |
| DP-39 | Selecting a wide register preserves earlier byte-index paint and the existing output-depth conversion. | [tests/decoder/parser/0106_normal_columns_wide_fallback.t](../../../tests/decoder/parser/0106_normal_columns_wide_fallback.t) |
| DP-40 | Band storage preserves paint and coverage across raster growth, final cropping and trusted clipping. | [tests/decoder/parser/0107_normal_columns_growth_clip.t](../../../tests/decoder/parser/0107_normal_columns_growth_clip.t) |
| DP-41 | Materializing a band range changes only its rows, including a partial final band, at every output depth. | [tests/decoder/parser/0108_normal_columns_band_ranges.t](../../../tests/decoder/parser/0108_normal_columns_band_ranges.t) |
| DP-42 | Failure at any normal-column allocation or growth step releases owned buffers and publishes no partial output. | [tests/decoder/parser/0109_normal_columns_allocation_failure.t](../../../tests/decoder/parser/0109_normal_columns_allocation_failure.t) |
| DP-43 | Trusted literal runs retain exact paint and clipping flags at horizontal and partial-band raster edges, in ordinary and OR mode. | [tests/decoder/parser/0110_trusted_literal_run_edges.t](../../../tests/decoder/parser/0110_trusted_literal_run_edges.t) |
| DP-44 | Every vector band-word helper matches its scalar update on random words, registers, rows, coverage and data bytes, and rejects blocks containing non-data bytes without writing. | [tests/decoder/parser/0114_simd_band_words.t](../../../tests/decoder/parser/0114_simd_band_words.t) |
| DP-45 | An ordinary stream with a partial final sixteen-column block decodes serially to byte-identical indexed PNGs with SIMD disabled and at the detected level. | [tests/decoder/parser/0115_simd_level_ordinary_serial.t](../../../tests/decoder/parser/0115_simd_level_ordinary_serial.t) |
| DP-46 | The same ordinary stream decodes identically at both SIMD levels when workers materialize their band ranges. | [tests/decoder/parser/0116_simd_level_ordinary_parallel.t](../../../tests/decoder/parser/0116_simd_level_ordinary_parallel.t) |
| DP-47 | An OR-mode stream decodes identically at both SIMD levels, covering vector plane updates and row gathering. | [tests/decoder/parser/0117_simd_level_ormode.t](../../../tests/decoder/parser/0117_simd_level_ormode.t) |
| DP-48 | RGBA output of a transparent stream whose runs cover sixteen-column blocks partially, fully and not at all is identical at both SIMD levels. | [tests/decoder/parser/0118_simd_level_transparent.t](../../../tests/decoder/parser/0118_simd_level_transparent.t) |
| DP-49 | Selections, repeats and carriage returns consumed inside band runs decode as the general parser decodes them, including abandoned selections, wide registers, width edges, trusted clipping, extents and tokens cut by the end of input, in ordinary and OR mode. | [tests/decoder/parser/0119_token_fast_lane.t](../../../tests/decoder/parser/0119_token_fast_lane.t) |
| DP-50 | The shared NEON helper header excludes GNU-only scalar builtins. | [tests/_static/sh/staticcheck-decoder-neon-portability.sh](../../../tests/_static/sh/staticcheck-decoder-neon-portability.sh) |
| DP-51 | The opaque flag the final pass establishes agrees with the returned alpha bytes for full and partial bands, holes inside and past a SIMD block, carriage returns, grown canvases and trusted clipping, serially and with threaded gathers. | [tests/decoder/parser/0123_final_pass_alpha_serial.t](../../../tests/decoder/parser/0123_final_pass_alpha_serial.t) and [tests/decoder/parser/0125_final_pass_alpha_threaded.t](../../../tests/decoder/parser/0125_final_pass_alpha_threaded.t) |
| DP-52 | Band-column output expands to the RGBA8888 decode of the same stream through both mapped entries, with and without a palette transform, for opaque and transparent images and a trusted raster that cuts the last band short; serial decodes and an untrusted raster the paint outgrows return RGBA8888, and `keep_unpainted` leaves unpainted destination bytes alone. | [tests/decoder/parser/0126_band_columns.t](../../../tests/decoder/parser/0126_band_columns.t) |
| DP-53 | Column groups without paint keep their pixels and coverage at every output depth, and their alpha still decides the opaque result, at both SIMD levels. | [tests/decoder/parser/0127_unpainted_groups.t](../../../tests/decoder/parser/0127_unpainted_groups.t) |

### Coverage boundary

This inventory covers the stable behavior described by the pipeline and names residual gaps in the audit above. It does not make every internal buffer, heuristic intermediate, debug event, exact allocation ceiling, compressed PNG byte sequence, or scheduler timing a public compatibility surface. Fuzzing and security regression suites complement these positive and equivalence tests; passing either class alone is not evidence that the other class is complete.
