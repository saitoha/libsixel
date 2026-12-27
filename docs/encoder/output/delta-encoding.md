# Delta Encoding (6delta)

6delta reduces repeated SIXEL painting by remembering the colors previously sent to a persistent display surface. For each new pixel, the encoder can either paint a palette color or leave the existing pixel untouched. An untouched pixel is represented through ordinary SIXEL transparency with `P2=1`; the receiver does not need a separate 6delta command or decoder.

This is useful for animation and applications that repeatedly repaint a surface, including remote desktops. It requires the encoder's retained image and the receiver's actual image to remain synchronized. A delta frame by itself is an incomplete image: decoding it on a blank canvas cannot reconstruct the pixels it deliberately omits.

See the [SIXEL format](../../sixel-format/README.md) for the wire syntax, [alpha policy](../../loader/alpha-policy/README.md) for `P2=1`, and the [encoding pipeline](../pipeline/README.md) for palette construction and application.

## Quick start

Select `--update-policy=delta` (short form `-Z delta`) to enable 6delta. The default policy is `full`. The delta policy defaults to `threshold=0:error=diffuse:compare=target`; zero controls the exact early-match gate, while the policy itself controls enablement.

```sh
img2sixel --update-policy=delta:threshold=0:error=diffuse \
  --precision-policy=8bit --working-colorspace=srgb --gpu-policy=off \
  --loop-control=disable animation.gif
```

Use an animated input supported by the selected loader and a SIXEL terminal that preserves unpainted pixels across frames at the same display position. `--loop-control=disable` plays the input once. The explicit precision, working-space, and GPU settings make this example use the CPU RGB888 path documented here. They are not additional enable flags for 6delta.

The first frame establishes history. Subsequent frames in the same encoder instance can reuse it. A fresh `img2sixel` process starts with no history, so invoking the command separately for each still image does not share delta state. A still image encoded once has no previous frame to reuse unless an application supplies an initial retained plane through the C API.

| Control | Meaning | Default |
| --- | --- | --- |
| `-Z POLICY`, `--update-policy=POLICY` | Select `full` or `delta[:threshold=N][:error=MODE]`. | `full`. |
| `delta:threshold=N` (short key `T`) | Set the early-keep tolerance, an integer from 0 through 255. | `0`. |
| `delta:compare=MODE` (short key `C`) | Choose `target` or `query` (unique value prefixes accepted) as the keep comparison sample. | `target`. |
| `delta:error=MODE` (short key `E`) | Choose `diffuse` or `skip` for kept-pixel error handling. | `diffuse`. |
| `delta:byte_weight=N` (short key `W`) | Charge a squared RGB distance per estimated output byte, 0 through 10000. | `0` (off). |
| `SIXEL_UPDATE_POLICY` | Select the initial base policy, `full` or `delta`, without suboptions. | Invalid values leave `full`. |
| `SIXEL_UPDATE_DELTA_THRESHOLD` | Set the delta threshold default without enabling delta. | Invalid values leave `0`. |
| `SIXEL_UPDATE_DELTA_BYTE_WEIGHT` | Set the byte weight default without enabling delta. | Invalid values leave `0`. |
| `SIXEL_UPDATE_DELTA_COMPARE` | Set the comparison default without enabling delta. | Invalid values leave `target`. |
| `SIXEL_UPDATE_DELTA_ERROR` | Set the delta error-mode default without enabling delta. | Invalid values leave `diffuse`. |
| `--alpha-policy=auto` | Resolve to `keep` for delta, requesting `P2=1`. | `auto`. |

An explicit policy overrides `SIXEL_UPDATE_POLICY`. Within delta, explicit suboptions override their environment defaults. Each policy selection resets its parameters to built-in defaults, then applies applicable environment defaults and explicit suboptions. Thus `-Z delta:T8:Eskip` followed by `-Z delta` restores environment/default tuning. Parameters remain on the encoder until the next selection.

`full` accepts no suboptions, disables temporal keeps, and invalidates retained history. It preserves source-alpha handling: source-transparent pixels can still be omitted under `alpha-policy=keep`. Selecting delta again starts with no retained history. Malformed arguments are rejected before changing the policy, parameters, or retained plane. Clearing history without selecting full only forces repainting until history is built again.

The canonical error-mode names are `diffuse` and `skip`; `carry` is rejected. Explicit `--alpha-policy=clear` or `--alpha-policy=composite` conflicts with 6delta and is rejected. A process-level alpha default does not prevent the feature from resolving to `keep`; see [alpha-policy precedence](../../loader/alpha-policy/README.md).

## Persistent residual threshold control

Use `img2sixel input.apng -p64 -dbluenoise -Zdelta:R1:T8` to reduce stale low-frequency color errors during ordinary delta updates. The encoder analyzes the difference between the current target and the displayed-color model, then lowers T locally. It uses the ordinary palette and emits one ordinary delta image per input; it does not generate extra repair packets, perform palette feedback, or continue working after the final input. The separate `progressive` option keeps its own meaning.

| Delta suboption | Compact key | Accepted values | Default |
| --- | --- | --- | --- |
| `residual` | R | 0 or 1 | 0 |
| `threshold_metric` | D | auto, max, rgb241 (value prefixes accepted) | auto |
| `residual_threshold` | H | finite number 0..255 | 1.5 |
| `residual_keep_threshold` | K | integer 0..255 | 0 |
| `residual_frames` | F | integer 1..255 | 3 |

The explicit profile is `-Zdelta:R1:T8:H1.5:K0:F3`. T retains its default zero: R1 alone does not silently increase it. H measures signed Gaussian-filtered residual with the same normalized 2:4:1 metric as the early gate. It is not Delta E, S-CIELAB, or a portable threshold for other working spaces. Filter each signed component before taking its magnitude, so fine alternating errors can cancel. The filter has sigma 4 pixels and radius 12, with support clipped and renormalized over valid history. Up to 64 by 64 screen cells are sampled at their centers. Strictly exceeding H (with a 1e-10 roundoff guard) for F consecutive observations selects the whole cell. This is screen-coordinate persistence, without motion compensation.

F counts successful encode observations, including zero-paint updates, rather than source indices, seconds or repair passes. Clients need not set frame numbers. Inputs dropped before encoding are not observations. Failed output cannot publish speculative age; potentially partial output invalidates history and age. Seeding/invalidation, geometry changes and effective residual-policy changes reset age; reapplying the same policy preserves it. Turning residual off clears age without discarding valid displayed colors.

The effective outside threshold is `min(T, runtime_limit)` and the inside threshold is `min(T, runtime_limit, K)`. A mask cannot relax the outside gate. Runtime limit zero remains authoritative and clears age after a successful observation; T0 still permits post-lookup keeps and is not a forced repaint.

R1 currently requires an opaque, full-plane gamma RGB8 target at origin zero, native sRGB RGB output, and none, a_dither, x_dither or bluenoise application. Alpha holes, partial updates, float targets and other working/output spaces are rejected before image output. Explicit rgb241 without a mask also requires gamma RGB8 and none/a_dither/x_dither/bluenoise, but does not require a full plane. R1 with max metric, progressive=1 or an attached progressive context is rejected. R0 retains the ordinary delta support boundaries. CPU analysis produces one immutable grid used by CPU and Metal application; AUTO/OFF provide the same residual semantics on CPU, while FORCE follows the GPU admission contract. CPU analysis is bounded by the grid rather than a full-resolution residual image. Verbose output reports the resolved residual profile and selected area; existing GPU diagnostics identify the application backend. The three-observation regression cases retain the exact zero/zero/full-plane painted-count expectation; failures report the observation number, age, selected area, grid mask and keep threshold so backend application can be distinguished from CPU residual selection.

Configure the C API with `sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY, "delta:residual=1:threshold=8")`, check its status, then use the existing encode/frame/byte calls. `SIXEL_HAVE_ENCODER_6DELTA_RESIDUAL` is 1. No new context or caller-owned mask is required: the encoder owns persistence and accumulation, and the client owns frame timing, ordered output, backpressure and external-paint invalidation. Existing painted-pixel and refinement queries retain their meanings; they do not certify convergence or an empty residual mask.

The associated environment variables are `SIXEL_UPDATE_DELTA_RESIDUAL`, `SIXEL_UPDATE_DELTA_THRESHOLD_METRIC`, `SIXEL_UPDATE_DELTA_RESIDUAL_THRESHOLD`, `SIXEL_UPDATE_DELTA_RESIDUAL_KEEP_THRESHOLD`, and `SIXEL_UPDATE_DELTA_RESIDUAL_FRAMES`. They do not select the delta base by themselves. Each update-policy selection resolves defaults, environment and explicit suffixes in that order; explicit values win. Invalid individual environment values preserve defaults, whereas invalid explicit values fail. Unsupported resolved combinations fail atomically, including later changes to dependent options.

An experimental periodic alternative is `-Zdelta:T8:refresh=5` (`:J5`). `refresh` accepts an integer count of encoded frames 0..10000, uses 0 (disabled) when G is off, and has environment default `SIXEL_UPDATE_DELTA_REFRESH`. It leaves T and the threshold metric unchanged and cannot combine with R1 or progressive repair.

For opaque gamma RGB8, every dither method consults the per-pixel threshold, so `refresh=1` with default modifiers produces the same bytes as T0. For opaque native FP32 with RGB101 output, CPU nonspatial refresh supports the native FP32 lookup and dither policies, including sRGB, linear sRGB, Oklab, CIELAB D65 and DIN99d working spaces.

Metal handles gamma sRGB with `none`, `a_dither`, `x_dither` and `bluenoise` across the explicit FP32 lookup policies. FHEDT uses its existing uniform-weight, cache-disabled Metal lookup before a separate retained comparison pass. Metal supports FS with ordered, VP-tree, 5bit, 6bit, gridlut and certlut lookup. Atkinson, Jarvis–Judice–Ninke, Stucki, Burkes and all three Sierra variants support ordered and VP-tree lookup. Serpentine LSO2 supports every explicit FP32 Metal lookup policy, including the tiled blockcull lookup and FHEDT with uniform weights and cache disabled. Two cycles of four spatial phases produce the palette indexes and corrected samples before the retained comparisons in the same Metal command. The retained thresholds change which pixels are emitted. The phase solver propagates errors from its own selected working palette colors. Both CPU and Metal use the max metric and apply the selected threshold divided by 255 to the unrounded comparison sample in output coordinates.

With explicit Vulkan FP32 offload or force, opaque frames in the five named working spaces can use the GPU for both mapping and temporal comparison. The comparison reads the retained canvas at the damage origin, resolves ambiguous point queries and writes the shared index and omission buffers in the same submission as palette application. The first frame has no history. The ordinary retained update publishes subsequent frames only after successful encoding. This path requires shaderFloat64 and cached coherent host memory.

Indexed and grayscale sources enter FP32 palette application when native refresh is selected. Refresh also accepts a rectangle inside a declared retained plane; residual analysis remains full-plane only. `SIXEL_HAVE_ENCODER_6DELTA_REFRESH` advertises partial-rectangle support. This is a scheduling experiment, not a perceptual quality preset; 5 frames is an example rather than a visibility guarantee. The period counts encoded frames rather than time, so libsixel needs no clock or frame-rate assumption and the same frame sequence always produces the same bytes with spatial adaptation disabled. A caller wanting a wall-clock period chooses the frame count from its own frame rate.

The optional `refresh_mask=bluenoise|horizontal8` selector (`:Bvalue`, environment `SIXEL_UPDATE_DELTA_REFRESH_MASK`) defaults to `bluenoise`. It does not enable refresh or change J, T, L or A. The public `sixel_encoder_set_6delta_refresh_mask()` accepts `SIXEL_REFRESH_MASK_BLUENOISE` or `SIXEL_REFRESH_MASK_HORIZONTAL8` before playback is attached. Invalid assignments preserve the previous configuration and history. Changing the effective mask restarts refresh age while preserving retained RGB, so the next rectangle is reevaluated at T0. Reapplying the same effective mask preserves age. Setting UPDATE_POLICY resets the mask to bluenoise before environment and explicit suboptions are applied.

Active horizontal8 refresh supports A0/A1 and option-selected J on CPU and supported Metal/Vulkan application paths. G1–G4 extend the grouped A1 deadlines using the activity map and the L4 floor. A group can cross an activity boundary, and the G4 luma gate applies per pixel. A2 and caller-selected period arrays are rejected before output. GPU AUTO and FORCE retain their normal admission rules and receive the selected host mask. Bluenoise retains all existing backend and modifier support. A dormant horizontal8 selector does not restrict application. Horizontal8 shares both A1 phases over the same absolute eight-pixel groups. Its fixed 64×64 base and cycle tables use `((x+37) mod 64, (y+17) mod 64)`; each row groups adjacent entries in blocks of eight. Rectangles clip and repeat the tile at pixel scale. The base and cycle tables each contain 64 pixels per phase and preserve the same per-pixel deadlines and nested opportunities. Horizontal8 changes spatial selection and may change retained errors as well as SIXEL bytes. Its output-size results on short CPU bluenoise examples do not establish the same benefit for other methods.

With default modifiers, periodic refresh distributes 64 deadline phases over individual pixels using a repeating 64x64 blue-noise tile. Phase p is due (p + 1) / 64 of a period after the schedule restarts, and each pixel lowers its early-keep threshold to zero on the first encoded frame at or after its deadline. Every pixel is therefore re-evaluated exactly once per period. The tile stays at pixel scale regardless of frame dimensions, uses absolute retained-plane coordinates, and is translated relative to the color-dither tile. Fixed phases avoid the starvation possible with independent per-frame random selection. Pixel-scale selection avoids coherent rectangular refresh boundaries on smooth fades, but can increase SIXEL output size by breaking runs. Inputs dropped before encoding do not advance the count. History invalidation, geometry changes and period changes restart it; restarting against valid history first selects the entire frame. No source-image scan or additional repair packet is needed. The ordinary post-lookup keep still applies, so a deadline guarantees re-evaluation, not repainting, convergence, or disappearance of visible error. Work occurs only when the caller submits a frame; processing, transport and receiver delays can extend actual on-screen residence.

A rectangle's frame count advances only after successful output. Consecutive submissions at the same origin and size share deadlines. Changing the origin or extent restarts the schedule and reevaluates the entire submitted rectangle at T0 against valid history. Alternating rectangles therefore favor exact reevaluation over independently cached clocks. Retained pixels outside the rectangle remain unchanged. This bounded schedule adds no per-pixel timestamps or error buffer, and never expands damage into a full-plane update. A region absent from submissions is not repaired; callers needing a clean static viewport must submit their own exact refinement after activity stops. Transparent holes remain unsupported, because a single rectangle schedule cannot track the different lifetimes of covered and uncovered pixels.

Two optional experimental modifiers change the deadlines without changing the configured T. `refresh_floor=0..255` (`L`, environment default `SIXEL_UPDATE_DELTA_REFRESH_FLOOR`) uses 0 when G is off and allows errors **at or below** the floor to remain early keeps, even when refresh is due. `refresh_curve=0|1|2` (`A`, environment default `SIXEL_UPDATE_DELTA_REFRESH_CURVE`) uses 0 (uniform) when G is off. Neither enables refresh or delta; `J0` leaves both dormant. Explicit values override environment defaults. For example, `-Zdelta:T48:J1:L8:A1` gives larger errors more frequent lookup opportunities while keeping errors at or below 8. This is an engineering tradeoff to measure for each workload, not a perceptually calibrated preset.

The following LUT gives periods in encoded frames for a constant comparison error above L. Errors at or below L remain governed by ordinary T and its runtime cap. The normal gate still acts on every frame, so errors above T need not wait for a deadline.

| Comparison error above L | A0: uniform | A1: inverse | A2: inverse square |
| --- | ---: | ---: | ---: |
| `0 < e <= 8` | J | 8J | 64J |
| `8 < e <= 16` | J | 4J | 16J |
| `16 < e <= 32` | J | 2J | 4J |
| `32 < e` | J | J | J |

Error uses the existing threshold metric and `compare` sample: maximum RGB component distance for `max`, or the equivalent weighted RGB distance for `rgb241`. It is not a luminance-only difference or a just-noticeable difference. With the default bluenoise mask, adaptive and spatial refresh use the normal CPU or GPU implementation of each RGB8 dither method, including error diffusion. Diffusion compares the corrected query against the retained color. A0/L0 gives the uniform schedule. A frame-rate change changes the wall-clock periods: at 60 encoded frames/s, A1/J1 gives 133, 67, 33 and 17 ms for the four rows, before caller, transport or display delays.

Library callers can set four periods in encoded frames with `sixel_encoder_set_6delta_refresh_periods`, ordered from the lowest error band to the highest. Each must be a multiple of the next and lie in 1..10000. Equal periods let adjacent bands share deadlines. Set the delta policy with J0:A0 first and configure the periods before attaching playback. L still applies. G requires L4 and scales the corresponding custom band periods by the same factors as for A1. A null array restores the option-selected schedule. Setting the update policy clears the custom periods. `SIXEL_HAVE_ENCODER_6DELTA_REFRESH >= 2` advertises this interface.

A second translated blue-noise phase staggers the coarse cycles. Nested deadlines ensure that a slower band's evaluation is already included in every faster band's schedule. The encoder prepares a fixed 4096-byte threshold tile plus the existing 512-byte selection mask; it needs neither a source-image analysis pass nor a per-pixel age buffer. Actual repainting can still be skipped after lookup. A changing error is tested against the currently due threshold, so the table bounds opportunities for a constant error, not the exact residence time of every transient. Both T and a caller's runtime threshold cap bound the result, even if L is higher. Changing L or A restarts the schedule, whereas reapplying their effective values preserves age. A restart against valid history always reevaluates the submitted rectangle at T0, including errors below L.

An opt-in spatial experiment, `refresh_spatial=0..4` (`G`, environment default `SIXEL_UPDATE_DELTA_REFRESH_SPATIAL`), defaults to 0. A nonzero G supplies J1, L4 and A1 for values omitted from both the option and environment. Use `-Zdelta:T48:G1` for this schedule and `J0` to disable it. Active spatial refresh requires a threaded build and L4. The fixed frame schedule uses A1 with J as the base period. In active regions G1 extends the error 5..8 period from 8J to 16J encoded frames, and G2 extends it to 32J. G3 and G4 use the G1 low-band period and extend errors 9..16 from 4J to 8J in active regions. G4 applies the middle-band extension when the signed RGB difference projected onto integer Rec.709 weights (54, 183, 19)/256 has magnitude at most four code values. It uses the same comparison sample as the delta gate. L4 still governs the smallest errors, and errors above 16 follow A1. Normal T and runtime limits still cap every local threshold. For example, `-Zdelta:T48:J5:L4:A1:G1` gives errors 5..8 a period of 80 frames in active regions and 40 elsewhere. These frame counts and activity thresholds are uncalibrated engineering settings, not visibility guarantees.

The spatial schedule supports RGB101 output from FP32 gamma sRGB, linear sRGB, OKLab, CIELAB D65, and DIN99d. Only the activity snapshot is projected to RGB8. The max-metric delta comparison and the G4 signed luma gate use the comparison sample transformed to sRGB before output rounding. Metal FP32 working-space playback uses the earlier middle-band deadline when FP32 conversion leaves the G4 luma boundary uncertain.

One background worker per participating encoder computes the activity map outside the queue lock. Every fourth encoded frame may replace the pending snapshot. The worker can retain a Metal-backed FP32 frame and run the activity analysis on Metal. The CPU implementation provides the same RGB8 activity operator for nonresident inputs. It forms an integer Rec.709 Y′ Sobel L1 magnitude, averages 4x4 samples, and applies separable 9-tap box averages at quarter resolution. A scaled 64x64 cell is active only when all covered quarter-resolution samples are at least 8. Completed activity bits occupy 512 bytes. A fixed pixel-scale deadline tile keeps the lower-band period finite; the spatial grid does not synchronize all pixels in a cell. Broad averaging can still spread an edge's activity into adjacent flat regions.

The encoder tries to acquire the publication lock once per frame and consumes an immutable snapshot without waiting for map computation. An absent map or one more than eight encoded frames old uses the unadjusted error-band schedule. History or geometry restarts drain the old producer before accepting new input; teardown also joins it. Normal frames perform no producer join. The Metal worker reads the resident input and returns a 512-byte bitset. CPU analysis may copy a source snapshot before converting it to output-sRGB codes. G0 retains the deterministic refresh schedule. With G1 through G4, worker completion timing can change which map is selected and therefore the output bytes. Scene changes and moving edges can temporarily use a previous frame's map; neither the age limit nor VMAF alone establishes perceptual safety.

For reproducibility tests, `_SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1` makes each frame after a submitted map wait for that map before applying the spatial schedule. It is read when the producer is created and has no effect with G0. Unset, `0`, and any other value retain the asynchronous default. This internal switch can add frame latency and is not a throughput setting.

For profiling tests, `_SIXEL_TEST_GPU_HEADROOM=gpu` or `cpu` pins the shared GPU headroom choice for automatic GPU policy, including sampling and body spelling. An explicit GPU-off policy still selects CPU. Unset and other values use measured headroom. Pin this to the choice observed during an ordinary run on the same device when using an instrumented run, because instrumentation can change the wall-time decision. This internal switch is not a throughput setting; its choice and explicit-off priority are covered by the [headroom pin test](../../../tests/palette/sampling/0108_gpu_headroom_pin.t).

The frame count and mask are committed only after successful encoding; output failure invalidates them with history. CPU, Metal, and Vulkan consume the same selected host mask. `SIXEL_TRACE_TOPIC=delta_refresh` reports the frame count since the restart, the period, the selected area and the frame area. This selected area measures re-evaluation work, not painted pixels or output bytes.

## What is retained

The encoder maintains an RGB888 plane plus a validity mask. This plane models the palette colors painted by earlier frames, rather than their original, unquantized source RGB or their old palette indices. Palette indices can change meaning between frames, and the source may have a color that quantization never displayed.

For an encoded frame, the state advances as follows:

| Pixel outcome | SIXEL action | Retained-plane update |
| --- | --- | --- |
| A palette color is painted | Emit the selected color's SIXEL bits. | Store the encoder's emitted palette RGB and mark this position valid. |
| 6delta chooses keep | Leave this position unpainted. | Preserve its previous RGB and validity. |
| Source transparency leaves the pixel unpainted | Preserve the destination under `P2=1`. | Preserve its previous RGB and validity. |
| The pixel is outside this frame's rectangle | No update. | Preserve its previous RGB and validity. |
| There is no valid previous pixel | Do not perform a delta keep. | Establish history when an opaque pixel is painted. |

Source transparency means “do not update this position,” not “erase what was painted here earlier.” A moving object cannot remove its old pixels merely by making them transparent in the next source frame. To restore the background, supply its opaque color or arrange an external repaint and invalidate the affected history. This limitation does not prevent delta from encoding an opaque image with omitted, unchanged pixels.

An initially invalid pixel is not assumed to be black merely because the backing allocation is zero-filled. Similarly, transparent input cannot establish knowledge of a destination color the encoder has never painted. A full repaint after invalidation means “no history-based keeps”; source transparency still applies.

The retained plane is an encoder-side model, not a readback from the terminal. Palette serialization, terminal color interpretation, placement, and external repainting can affect what the receiver actually shows. The library cannot detect those differences automatically.

## How a pixel is selected

### Early keep: a configurable shortcut

Let `S` be the RGB888 sample used for this pixel's keep comparison, `R` its valid retained RGB, and `T` the threshold. With the default `threshold_metric=max`, the early gate keeps the pixel when all three conditions hold:

```text
abs(S.red   - R.red)   <= T
abs(S.green - R.green) <= T
abs(S.blue  - R.blue)  <= T
```

The default max metric is a byte-component tolerance, not a percentage or a perceptual Delta E. `threshold_metric=rgb241` instead compares `(2*dR*dR + 4*dG*dG + dB*dB) <= 7*T*T`, a normalized weighted Euclidean distance in gamma RGB8 units. It changes neither palette lookup nor post-lookup acceptance. `threshold_metric=auto` resolves to max with residual disabled and rgb241 with residual enabled. At `T=0`, it succeeds for an exact RGB match. If it succeeds, the palette lookup can be skipped. If it fails, the pixel still has another opportunity to be kept after lookup.

A positive threshold admits approximate matches before checking whether the palette could represent the sample more accurately. At `T=255`, every valid retained RGB888 pixel satisfies the gate, even after a large content change. This can leave old content indefinitely; it is not merely a more aggressive lossless compression level. Newly invalid positions and source transparency follow their own rules.

### Post-lookup keep: compare with the selected palette color

When the early gate fails, lookup selects a palette candidate `P`. For ordinary gamma RGB output with a byte-only palette, `P` is the emitted RGB101 value expanded to RGB888, as specified [below](#byte-candidate-comparison). Ordinary gamma HLS uses its decoded HLS candidate as described [below](#hls-retained-color-model). Other byte application contracts retain the supplied candidate value. The CPU RGB888 keep helper compares squared RGB distances:

```text
distance(A, B) = (A.red   - B.red)^2
               + (A.green - B.green)^2
               + (A.blue  - B.blue)^2

keep if distance(S, R) <= distance(S, P)
```

Ties select keep. The retained color is an extra candidate specific to this display position; it need not belong to the current frame's palette. The comparison is against the entry that the configured lookup actually selected, not a separate exhaustive search over all palette entries. See [lookup policy](../palette-application/lookup-policy/README.md) for that selection boundary.

For example, consider gray samples, written as one value repeated in all three RGB components:

| Sample `S` | Retained `R` | Selected `P` | Early keep at `T=0` | Post-lookup result |
| ---: | ---: | ---: | --- | --- |
| 130 | 130 | Not needed | Yes | Lookup is skipped. |
| 130 | 140 | 160 | No | Keep: `3 × 10²` is less than `3 × 30²`. |
| 130 | 120 | 140 | No | Keep: equal distances. |
| 130 | 100 | 128 | No | Paint 128: it is closer. |

In the last row, `T=30` would keep 100 before discovering the better palette color 128. This illustrates the extra accuracy tradeoff introduced by a positive threshold.

At zero, a post-lookup keep is no farther from this sample under the helper's RGB metric than the selected palette candidate. That local statement is not a guarantee of identical output, global perceptual quality, or a smaller complete SIXEL stream. Palette reservation, diffusion, future frames, and serialization can all change the result.

### Byte-weighted selection

A threshold compares colors only. It ignores that an isolated pixel costs far more output than one extending a neighboring SIXEL cell, since the writer must select its color and skip the columns between. The experimental `byte_weight=N` (`:WN`) replaces the post-lookup keep decision in every error-diffusion dither on CPU, Metal and Vulkan FP32. For each pixel it minimizes

`distance² + N × scale × estimated bytes`

over the retained color and the palette candidates, where the distance is Euclidean in 8-bit gamma RGB.

Float32 dithers use the same rule and the same unit, so N means the same at both precisions. They convert the corrected sample from the working space to gamma output RGB without rounding or clipping it, and compare it with emitted palette colors there. The lookup policy still searches in the working space, and the error of the winner is taken and diffused there.

| Candidate | CPU bytes | Metal and Vulkan FP32 bytes |
| --- | ---: | ---: |
| Keep the retained color | 0 | 0 |
| A color already painted in the same column of this six-row band | 0.3 | 0.3 |
| A color painted in an adjacent column | 2.0 | 1.0 |
| A color painted 2 to 6 columns back along the scan | 3.0 | 3.0 |
| The nearest palette color, found by the lookup policy | 5.0 | 5.0 |

The scale is `1 + variance / 25`, capped at 24, from the green component of each block of 8 columns by one band. Fine texture hides coarser color, whereas flat areas need closer agreement.

The dither diffuses the error of the winner, kept or painted. Small differences therefore add up in neighboring pixels until one of them pays for an update, so local mean colors follow the source while most pixels stay unpainted. The visible cost is grain, which becomes horizontal streaks in flat areas at large N. `W65` is a starting point for playback, not a calibrated preset.

The estimates describe typical output and never affect its validity. The history still records what was painted. `delta:error=skip` stops diffusion from kept pixels and with it the preservation of local means. A runtime threshold limit of 0 suspends the weight, so an idle caller still gets an exact refinement.

The threshold decides first: a pixel within it is kept before any cost is weighed. Refresh and residual masks lower that threshold as usual, so all of them combine with the weight. Every lookup policy works as the source of new colors, at different speeds. For weighted diffusion with `auto`, Metal and Vulkan FP32 select [`certlut`](../palette-application/lookup-policy/certlut.md) for exact single queries. Unweighted Vulkan FP32 uses the VP-tree. The Metal exception for an explicit blockcull lookup is listed below.

Vulkan FP32 supports the band scan under `force` and `offload` on the same opaque native delta route as unweighted diffusion. A lane scans up to 128 columns with a 16-column warm-up. The kernel compares error in gamma RGB byte units and propagates residuals in the selected working space. It reads the normal lookup table, honors the refresh threshold before charging for paint and writes shared index and omission planes. Use `SIXEL_TRACE_TOPIC=palette_resident` to check for `backend=vulkan|precision=float32|dither=cost`.

The weight is independent of the other options. Where nothing can use it, the output equals that of the same options without it, and no error is reported:

| Configuration | Reason |
| --- | --- |
| `none`, `a_dither`, `x_dither`, `bluenoise` | These dithers carry no error, so nothing would ever repay a kept pixel. |
| High color | It has no shared palette and retains no plane. |
| Progressive repair | Its passes exist to approach the exact image. |
| A forced Vulkan RGB8 or WebGPU device | Those dithers have no byte cost. The automatic GPU policy uses the CPU there instead and keeps the weight. |
| RGB8 on a Metal device whose lookup answers only whole tiles | The cost kernel asks for one color at a time. For float32 it uses the ordered search instead, which finds the same colors. |

The two scans differ, so their output differs. The CPU follows image rows. Metal and Vulkan FP32 follow the columns of each SIXEL band, as described for the [GPU component](../palette-application/dithering/lso2-gpu.md#byte-weighted-delta-on-metal-and-vulkan). On two 1080p film scenes at `W65`, Metal output was 9–14% larger than CPU output, with equal or higher measured quality and weaker horizontal streaks.

### Dither samples and kept-pixel error

Error-diffusion policies make their comparison using the current error-corrected sample. With `compare=target` (the default), positional A-dither, X-dither and blue noise compare the unperturbed source while their noise selects the palette candidate. `compare=query` (`:Cq`) instead uses their perturbed lookup input at both the early-threshold gate and the post-lookup distance contest. Byte input uses the same truncated, clipped query as lookup; native float input keeps its unrounded, potentially extended query. The selected candidate and retained RGB remain actual emitted colors, including the existing palette snap and wire projection. No equality requirement between a float query and retained bytes is introduced.

The setting applies to CPU positional policies and their RGB8 GPU paths. `none` and spatial error diffusion retain their existing comparison samples and error propagation. Query comparison changes neither the palette nor noise strength, phase or temporal evolution. At T0, a retained color still wins a post-lookup distance tie; this is not forced repainting or equality with the selected palette entry. At positive T, the tolerance is measured from the selected sample. `refresh` lowers the local threshold using that same sample (T0 with default modifiers), and a caller's adaptive threshold limit remains authoritative. Changing comparison mode resets residual/refresh age while preserving valid retained RGB; reapplying the same effective mode preserves age.

Query comparison can retain more positional texture by allowing a noisy lookup candidate to replace a color that was preferable to the unperturbed source. This trades source-domain fidelity and potentially output size for spatial noise, without guaranteeing lower banding or improved perceptual quality on every scene. It does not introduce an error buffer or a new temporal mask.

With `--update-policy=delta:error=diffuse`, a kept pixel's quantization error is calculated against retained RGB and propagated through the chosen diffusion kernel. The target is the color left on screen, not the transparency marker's RGB. With `skip`, propagation from a kept pixel is omitted; ordinary painted pixels still use the selected diffusion policy. Skipping can change following pixels and temporal appearance as well as execution time. Positional dithers and `none` have no spatial error diffusion for this switch to suppress.

## What goes on the wire

6delta uses ordinary palette definitions, six-row SIXEL masks, and a `P2=1` DCS request. The internal transparency key is a marker for omitted pixels; there is no instruction meaning “paint with transparent RGB,” no motion vector, and no rectangle-copy command. Copying or scrolling a display region is an application or terminal operation outside this encoder feature.

As a small wire example, suppose a 3-column by 6-row red rectangle has already been painted. A second frame changes only column 1, row 2 to blue, using zero-based coordinates. The escaped streams below are hand-written illustrations of valid drawing operations, not canonical bytes promised by the optimizer:

```text
Initial red frame:
ESC P 0;1 q "1;1;3;6 #0;2;100;0;0 !3~ ESC \

One blue pixel, preserving the other 17 pixels:
ESC P 0;1 q "1;1;3;6 #1;2;0;0;100 ?C ESC \
```

Spaces separate explanatory tokens and are not transmitted. Both DCS images must be placed at the same display origin. `~` paints all six vertical positions, `!3` repeats it across three columns, `?` advances one column without painting, and `C` paints the third vertical position because its SIXEL value is `67 - 63 = 4`. The second frame does not resend red pixels or define their color again.

A standalone decode of that second frame yields one painted blue pixel and unpainted positions. Reconstruct the display by applying its paint mask to the preceding canvas. Reusing decoder palette registers alone does not reconstruct the retained display surface. The [decoding pipeline](../../decoder/pipeline/README.md) separates palette state, paint masks, and image representations.

Omitting pixels can reduce drawing work, but palette definitions, framing, horizontal skips, and band changes still cost bytes. Scattered keeps can also break repeated patterns that ordinary SIXEL compresses efficiently. The percentage of kept pixels is therefore not a compression ratio.

## C API and partial updates

The public declarations are in [sixel.h.in](../../../include/sixel.h.in). The feature macros `SIXEL_HAVE_ENCODER_6DELTA_PLANE`, `SIXEL_HAVE_ENCODER_6DELTA_REFINEMENT`, and `SIXEL_HAVE_ENCODER_ENCODE_FRAME` allow consumers to test header capabilities.

| API | Purpose and lifetime |
| --- | --- |
| `sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY, "delta:threshold=0:error=diffuse")` | Select delta and its parameters. |
| `sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY, "full")` | Disable temporal keeps and discard history. |
| `sixel_encoder_set_6delta_plane_size(encoder, width, height)` | Declare the persistent surface in output pixels. Changing the size discards history; repeating the same size preserves it. `(0, 0)` restores frame-sized history. |
| `sixel_encoder_set_6delta_plane_origin(encoder, x, y)` | Locate the next frame inside the declared plane. The nonnegative pixel origin persists until changed. |
| `sixel_encoder_set_accumulation_buffer(encoder, pixels, width, height, pixelformat)` | Copy a supplied previous image into RGB888 history, mark all positions valid, and declare its dimensions as the plane size. Passing `NULL` clears the history. |
| `sixel_encoder_invalidate_6delta_plane(encoder)` | Discard history while preserving the declared plane size and origin. |
| `sixel_encoder_encode_frame(encoder, frame, output)` | Encode an initialized frame and advance the retained state through the high-level encoder. |
| `sixel_encoder_set_6delta_threshold_limit(encoder, limit)` | Apply a persistent runtime ceiling without changing the configured threshold or history. |
| `sixel_encoder_get_6delta_painted_pixels(encoder)` | Count opaque pixels painted in the latest successful delta frame independently of protocol overhead; zero after invalidation or when delta is disabled. |
| `sixel_encoder_needs_6delta_refinement(encoder)` | Query the latest successful frame for approximate early keeps, including partially painted frames; scheduling and source lifetime belong to the caller. |

### Caller-driven idle refinement

A positive threshold is the maximum early-keep tolerance. Consumers compiled with `SIXEL_HAVE_ENCODER_6DELTA_REFINEMENT` can apply a temporary ceiling with `sixel_encoder_set_6delta_threshold_limit(encoder, limit)`. The effective threshold is `min(configured_threshold, limit)`. The limit accepts 0 through 255, defaults to 255, and persists until changed. It neither changes the configured maximum nor invalidates history. Restore 255 before ordinary encoding; setting zero keeps delta enabled and still permits the post-lookup keep comparison.

After a successful frame, `sixel_encoder_needs_6delta_refinement(encoder)` reports whether at least one pixel was kept by a nonexact, positive-threshold early match, even when other pixels were painted. Exact matches, source transparency, and post-lookup keeps alone do not request refinement. `sixel_encoder_get_6delta_painted_pixels(encoder)` reports the number of opaque painted pixels during the same retained-plane update, without another scan. `SIXEL_HAVE_ENCODER_6DELTA_REFINEMENT >= 2` identifies this accessor and the partially painted refinement result (revision 1 reported only zero-paint frames). The predicate does not measure output volume: SIXEL envelopes and palette definitions can still be emitted for an entirely omitted frame. The query describes only the latest frame of that encoder, is false after invalidation, and does not retain a source image or schedule work.

An interactive caller can retain this result across subsequent damage rectangles and arm one short timer when its primary encoded output falls below an activity budget. A zero painted-pixel count can bypass the byte budget so protocol overhead does not block idle repair. Repeated small updates must not extend that deadline; larger updates can defer the work without forgetting earlier approximate keeps. On expiry, set the ceiling to zero and re-evaluate the current source over the affected surface, retaining delta history. Re-evaluating the whole visible surface is a simple way to cover earlier omitted rectangles when damage moves. Use current source pixels, not a saved old frame that could overwrite later changes. Respect output backpressure and cancel obsolete work after geometry/history invalidation. A refinement pass must not arm itself again; a zero-threshold post-lookup keep may already be preferable to repainting. The library does not create threads, timers, or unsolicited writes, and `img2sixel` does not automatically replay idle frames.

Output budgets and timing belong to the caller. The query alone does not track outstanding error outside the latest frame rectangle; callers must retain that obligation until full-surface refinement or history invalidation. Continuous threshold decay, regional aging, and guaranteed convergence beyond the selected palette are separate policies.

### Progressive repair API

`SIXEL_HAVE_ENCODER_6DELTA_PROGRESSIVE >= 1` provides a bounded repair API over the same retained plane. A repair context owns an immutable, preprocessed target and resumable work; the encoder continues to own displayed colors and validity. Repair can improve ordinary palette error after a single baseline, including at ordinary threshold zero. It does not require a positive result from the legacy refinement predicate.

| Function | Contract |
| --- | --- |
| `sixel_progressive_config_init(config, sizeof(*config))` | Initialize the supported configuration layout. Future structure tails remain untouched. |
| `sixel_progressive_new(&context, encoder, config, allocator)` | Copy configuration and retain the encoder and allocator. Effective delta must be enabled; one repair context may attach to an encoder. A null allocator selects the default allocator. |
| `sixel_progressive_bind_frame(context, frame, x, y, generation)` | Copy and preprocess an unprocessed source at the explicit retained-plane origin. Use nonzero, increasing generations. A failed bind preserves the previous binding. |
| `sixel_progressive_step(context, budget, output, stats)` | Resume bounded work and submit at most one complete sparse `P2=1` DCS. A null output uses the encoder's configured destination. |
| `sixel_progressive_unref(context)` | Release the context after its active/waiting calls finish. Compatible retained history remains available to ordinary delta. |

Preserve the original source before ordinary encoding can modify a working frame. Establish the baseline, bind that original source, and call `step` at caller-selected opportunities. Set `struct_size` on zero-initialized budget and statistics structures. All three budget limits must be positive: `max_packet_bytes` counts the complete DCS, while `max_pixel_visits` and `max_distance_evaluations` bound resumable computation. The public default-limit macros provide starting values; they do not impose a timer or a frame rate. A successful output callback must consume or copy the entire submitted span into an ordered, reliable path. Any nonnegative callback result, including zero, means acceptance; report an incomplete write as negative. Output failure invalidates retained history.

Check both the returned status and `stats.outcome`; `SIXEL_INTERRUPTED` is not a failure-class status. Successful outcomes are:

| Outcome | Caller action |
| --- | --- |
| `FRAME_EMITTED` | The packet and acc update completed. More repair may remain. |
| `YIELDED` | Resume later. `yield_reason` distinguishes work exhaustion, a pending ordinary update, and a busy encoder. |
| `CONVERGED` | A complete canonical audit found no source-domain residual above the configured threshold. |
| `STALLED` | Full-domain recovery found no improvement using the bounded palette and direct-source-projection strategy. This is not a proof of an output-color optimum. |
| `NEEDS_BASELINE` | Establish valid history for the unknown source-domain positions. |
| `NEEDS_SOURCE` | Bind a newer source after an ordinary frame or relevant configuration change. |
| `BUDGET_TOO_SMALL` | Increase the byte budget; `required_packet_bytes` reports the staged one-pixel packet size. |
| `UNSUPPORTED` | Select a supported configuration or output path. |

Residuals and acceptance use the effective `-W` coordinates. Each accepted pixel strictly reduces its unperturbed squared distance to the target after the actual RGB101/HLS output projection. The defaults use an upper-residual fraction of 0.25, alternating with full selection; a population-weighted retained-aware palette with at most 32 colors, 4096 samples and 128 candidates; and fixed positional blue noise of strength 0.055 with exhaustive lookup. Automatic stopping distances are `2/255` in gamma, `0.005` in linear, and `0.01` in normalized perceptual workspaces. Zero-noise application and direct-source-projection recovery distinguish stalled work from a converged audit. These defaults do not establish monotonic MS-SSIM or Delta E improvement.

Configuration is immutable for one context. `stop_distance_auto=0` selects the explicit nonnegative `stop_distance`, whose square must be finite; equality with that threshold is resolved. `selection_fraction` is in `(0, 1]`, `max_colors` in `1..255`, `sample_limit` in `1..65536`, and `candidate_limit` in `max_colors..4096`. `min_gain_ratio` is in `[0, 1)`, `swap_limit` in `0..16`, and `noise_strength` must be finite and nonnegative with safe squared arithmetic. Noise phases are `0..63`, and `noise_channel_rgb` is a boolean selecting shared versus separate channel noise. `gpu_policy` accepts `SIXEL_PROGRESSIVE_GPU_INHERIT` or an existing GPU policy constant. Invalid values are rejected before attaching a context.

Statistics describe the owned snapshot only when `state_snapshot_valid` is true. Full-domain residual totals additionally require `audit_complete`; a successful paint invalidates the pre-paint audit. Successful paint and packet byte counts describe this call only and are zero on yields and errors. Work totals are per binding, reset on successful rebinding and reject a quantum that could overflow; they never wrap. Color counts distinguish the constructed palette from the pruned, transmitted palette. Source/history/configuration revisions identify the reported state.

The caller owns placement, pacing and output order. Position each emitted packet at the bound rectangle, and account for cursor-prefix bytes separately from the DCS byte limit. A writer can prepend positioning only when it actually receives a packet; a yielded or completed analysis emits no bytes. Direct frame and byte APIs remain one ordinary frame per call. New ordinary work registered before repair's output admission has priority; an already admitted packet finishes its write and acc update before that ordinary operation proceeds. Thread-enabled builds serialize individual operations. The caller still protects compound origin/frame sequences and object lifetimes, and serializes all access in thread-disabled builds. A callback must not reenter its active encoder or repair context.

The CPU audit establishes canonical residuals in the `-W` float coordinates. On Metal, the CPU selects the eligible mask and the device gathers global sample ranks and weights from that mask. Palette application then uses the same Metal kernels for RGB888 and native FP32 sources. Vulkan can issue device residual proposals and uses CPU audit data to correct float mask boundaries before sampling. Sampling uses the complete selected population across bounded dispatches, including video eligibility and luminance weights. For identity sRGB output, the CPU projects wire colors only for selected samples and pixels that can become the protected candidate. Positional noise uses the shared absolute-coordinate CPU helper. Palette construction, per-pixel acceptance and full-domain convergence audits remain on the CPU.

GPU `off` uses CPU selection and lookup. `auto` admits selection when the canonical unresolved population reaches the encoder's `palette_threshold` (`-G auto:Pvalue`); palette application separately uses the final selected population. Allocation or device failure permits CPU fallback. Admission uses each complete population, independently of the resumable work quantum. `force` bypasses that threshold and reports `UNSUPPORTED` when the selected GPU is unavailable; other backend failures remain errors. Metal batches scan up to 65,536 positions and apply up to 65,536 lookups, with a lower application cap for larger palettes. Global sampling bounds each submission by the earliest rank that would exceed its result buffer. Batches and palette slices respect pixel and distance budgets, including a one-distance quantum, with priority and cancellation checks between completed submissions. Failed GPU attempts are conservatively charged against work limits before CPU retry.

The context owns scratch device buffers and releases them on rebinding or destruction; a failed dispatch evicts reusable device state. A `METAL` or `VULKAN` backend statistic identifies the executor and means that the current preparation has completed GPU selection or lookup, not that its audit or acceptance ran on the GPU. Float near-ties can choose a different candidate than CPU lookup, but cannot bypass canonical acceptance.

Fixed palettes, monochrome, high-color, OR mode, macros, DRCS, PNG output, multiplexer penetration, body/header suppression and transparent output offsets are unsupported by this repair path. Ordinary encoding retains its own supported paths and policies.

### Surface coordinates

By default, history has the current frame's dimensions and origin `(0, 0)`. It has no knowledge that two same-sized input rectangles might represent different screen positions. A dimension change makes old history incompatible; a same-sized rectangle moved by the application must not reuse frame-local history as though it were still at the old location.

Applications sending damage rectangles should declare the full persistent surface once and set each frame's origin. A frame-local coordinate `(x, y)` then addresses retained position `(origin_x + x, origin_y + y)`. Unvisited parts of the declared surface remain invalid until painted, while overlapping updates can keep known pixels.

For example, on a 48 × 24 plane, a 24 × 12 frame at `(0, 0)` followed by another at `(12, 6)` overlaps by 12 × 6 pixels. Only that overlap has history from the first frame; the other positions in the new rectangle still need painting. The retained-plane regression exercises this moving-rectangle case.

The plane origin selects history coordinates. It does **not** move the terminal cursor, add SIXEL padding, or choose a terminal drawing location. The application must place output at the matching destination. `--transparent-offset` is a separate wire-layout feature that adds left/top padding; it is not an alias for the plane-origin API. Coordinates and extents must describe the pixels actually encoded after preprocessing.

If a frame does not fit at its requested origin, it is encoded without delta keeps and the retained plane is discarded. Use `(0, 0)` for both extents to restore the default geometry; a single zero extent or a negative extent is rejected. A negative origin is rejected. The size and origin setters do not themselves enable 6delta.

### Integration sequence

Keep one encoder per independently retained surface. The following helper assumes that the caller has already created the encoder, configured its RGB888 processing path, and owns initialized frames and an output context. It enables the feature and declares the surface with checked return values:

```c
static SIXELSTATUS
prepare_delta_surface(sixel_encoder_t *encoder, int width, int height)
{
    SIXELSTATUS status;

    status = sixel_encoder_setopt(encoder,
                                  SIXEL_OPTFLAG_ALPHA_POLICY, "keep");
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_setopt(encoder,
                                  SIXEL_OPTFLAG_UPDATE_POLICY,
                                  "delta:threshold=0:error=diffuse");
    if (SIXEL_FAILED(status)) {
        return status;
    }
    return sixel_encoder_set_6delta_plane_size(encoder, width, height);
}

static SIXELSTATUS
encode_delta_rectangle(sixel_encoder_t *encoder, sixel_frame_t *frame,
                       sixel_output_t *output, int x, int y)
{
    SIXELSTATUS status;

    status = sixel_encoder_set_6delta_plane_origin(encoder, x, y);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    /* The caller places this output at the matching terminal position. */
    return sixel_encoder_encode_frame(encoder, frame, output);
}
```

Call preparation once for a new surface, then encode each rectangle in delivery order. Establish an opaque initial repaint when the whole surface must be known. Use normal frame/output ownership rules and release the encoder when finished. The low-level `sixel_encode` function by itself does not own this high-level retained-plane lifecycle.

If seeding history, provide the colors already displayed, not the original pre-quantized source. The copied buffer is treated as entirely known; it is not an API for importing a sparse validity mask. Do not call it with every incoming source frame as a shortcut for updating history.

### Invalidation and delivery

Invalidate whenever the encoder's history no longer describes the destination: terminal clear/reset, external scrolling, resize, overlays, reconnect, a dropped delta frame, or a failed/partial delivery. Then repaint the affected surface before relying on old pixels again. The available invalidation call discards the whole retained plane, even when the external damage was local.

A successful encode does not acknowledge terminal presentation. If an application queues output and later drops it, the encoder may already have advanced its history. Serialize encoding and delivery for each surface, or invalidate and send a repaint when the queue is abandoned. This also matters when replaying saved streams: begin from their required base image and preserve order and placement.

## Execution paths and interactions

Independent GPU playback resolves against the preceding resolved history, which may be ahead of encoded or delivered output. Only its R owner advances that history. S owns history-free palette-dependent work; E consumes immutable indexes and skip decisions. A failed or discarded dependent output suffix invalidates the chain after its users drain; there is no rollback buffer. Direct encoding retains receipt-checked publication. [Animation threading](../../threading/animation.md) owns the queue, cancellation and source-lifetime rules.

| Path or feature | Current scope |
| --- | --- |
| CPU RGB888 | Early and post-lookup keep helpers are used by `none`, `fs`, `atkinson`, `lso2`, `jajuni`, `stucki`, `burkes`, `sierra1`, `sierra2`, `sierra3`, `a_dither`, `x_dither`, and `bluenoise`. `auto` resolves to a concrete dither policy. |
| Native float32 generated and fixed palettes | The selected CPU native path supports `-W srgb\|linear\|oklab\|cielab\|din99d -U srgb\|linear\|smpte-c\|display-p3 -t auto\|rgb\|hls`, at least two requested colors for generated palettes, ordinary SIXEL output, and `none`, the nine spatial diffusion policies or the three positional methods listed above (`auto` resolves as usual). Working samples and centroids retain negative, over-one and sub-byte components. Retained colors compete in the selected output RGB; see the comparison rule below. Genuine byte-eligible requests remain byte paths. |
| Palette-free monochrome `-e` | Conflicts with `-Z delta`, including environment-selected delta. It paints foreground bits and omits background bits; `P2=1` cannot erase previous foreground pixels when they become background. Rejection occurs before output, independently of precision or inversion. Select `-Z full` before `-e` to disable delta. Opaque black-and-white `-b gray1` paints both endpoints and is a distinct, supported fixed-palette case. |
| Other float32 combinations | Float paths without the RGB101 wire palette keep their existing gamma-RGB history behavior. This is not a claim of equivalent delta behavior on every legacy float path. |
| Periodic refresh masks | Bluenoise retains its CPU/Metal/Vulkan and modifier support. Active horizontal8 uses A0/A1 and option-selected J on CPU and supported GPU applications. G1–G4 require L4/A1. A2 and caller-selected period arrays reject before output. Dormant selectors do not change backend selection. |
| GPU palette application | The Metal and Vulkan paths support RGB888 `none`, `a_dither`, `x_dither` and `bluenoise` with a compatible retained plane. Direct, Eytzinger, blockcull, gridlut, ordered, delaunay and FHEDT lookup exclude the reserved omission key from paintable candidates, as CPU lookup does. A keep must carry its omission mask; an ordinary palette selection must paint and advance history to the emitted color. The GPU implements both threshold and post-lookup decisions. CPU error-diffusion kernels are a separate path. |
| GPU with a larger or offset retained plane | In-bounds RGB888 rectangles use the declared canvas origin and row width. With owner-provided device buffers, GPU addressing uses the declared canvas stride and origin directly. Otherwise the host copies only the rectangle's retained RGB and validity rows into reusable GPU buffers. Lookup and both delta decisions preserve the same frame-local results. Result masks remain frame-local, and commit preserves history outside the rectangle. `auto` applies its population cutoff to the rectangle, not the canvas. `force` admits these rectangles when the selected lookup/dither combination and GPU device are supported. |
| Generated palette | An active retained plane requires a reserved transparency key. In the ordinary generated-palette path, one slot is taken from the requested budget; for `-p 256`, up to 255 entries remain for painted colors when that reservation is required. The key is excluded from ordinary nearest-color lookup. |
| Fixed palette and inter-frame palette reuse | Keeping display pixels and reusing palette construction are different operations. A stable palette does not establish a valid retained plane. Native gamma/linear sRGB, SMPTE-C or Display P3 `-b` and `-m` preserve all supplied entries, including 256-color tables, and omit by a separate mask as described below. Byte routes retain their earlier behavior; they do not gain native fixed-palette keeps solely by enabling delta. |
| OR output `-O` | Conflicts with `-Z delta`, including environment-selected delta. `P2=5` reconstructs palette-index bit planes and does not carry the `P2=1` operation that preserves omitted destination RGB. Zero bits are not delta keeps. Rejected option selection preserves prior options and history; the encoder also validates the combination before output. Select `-Z full` before enabling OR. Full OR encoding and low-level OR APIs retain their existing behavior. |
| DRCS `-@` | Conflicts with `-Z delta`, including environment-selected delta. Glyph definitions omit the ordinary SIXEL `P2` header and do not update the retained display plane. Selection rejects before changing DRCS settings or opening/truncating the character-output path; selecting delta after DRCS preserves the previous policy and history on rejection. Earlier successful DRCS selections may already have opened their output path; rejecting a later delta selection does not undo those earlier effects. Frame validation rejects before palette work and DRCS geometry lookup, as well as before definition bytes. Select `-Z full` before DRCS to disable delta. Full glyph output retains its existing behavior. |
| Terminal macros `-u` / `-n` | Conflict with `-Z delta`, including environment-selected delta and combined `-u -n` selection. A definition is not a display update; a cached invocation can occur against a different surface. The current emitter shares one display history and does not track or restore the base required by each stored delta. Either option order rejects before changing selectors, delta settings or retained history; frame validation also rejects before definition/invocation bytes. Select `-Z full` before the macro option. Full definitions, automatic invocations and animation replay retain their existing behavior. This is a current implementation limit, not a restriction of the macro wire format itself. |
| PNG snapshots | Conflict with `-Z delta`, including environment-selected delta, for `.png`, `png:<path>` and `png:-` targets. The snapshot decoder starts without the retained base and cannot reconstruct omitted pixels. Both option orders reject before changing destinations, policy settings or history. Frame validation rejects before palette work; file encoding rejects before input or staging access. Select `-Z full` before the PNG destination, or switch to ordinary SIXEL before selecting delta. Full snapshot pixels and color tagging retain their existing behavior. This is the current snapshot implementation boundary; composing a complete retained surface would require an explicit frame, geometry and validity contract. |
| High-color output `-I` | This has separate repeated-register dispatch. This guide does not claim `-Z delta -I` as a supported combination; use ordinary indexed output for the workflow above. |
| Missing emitted RGB result | If the encode path cannot supply trustworthy emitted colors, the high-level update discards history instead of seeding it from source RGB. |

### Wire-rounded history across byte and float paths

Ordinary gamma RGB palette output captures the same RGB101 percentages that the serializer sends, then stores each percentage `c` as the byte `(c*255+50)/100`. This applies to byte and native float palettes, in serial and pipelined encoding. A fixed-table encoder can switch between byte and native float application without discarding its retained surface: history keeps one wire-based representation across that precision change.

Capture projects a temporary palette of at most 768 bytes, only when delta RGB capture is enabled. It does not modify working entries, lookup, residuals, snap policy or mapfile export, and adds no image-sized allocation beyond the existing RGB capture. A legacy float-backed output palette must use its serialized float component, not its byte shadow; the component `.0051` emits 1% (retained byte 3), even though its byte shadow is 1. Its `.0001` margin from the `.005` percentage boundary is much larger than float storage error. The output and retained integer expectations are exact; preservation of the original palette is checked as a byte-for-byte copy contract.

The byte correction covers ordinary gamma RGB and HLS definitions; HLS uses the reconstruction [below](#hls-retained-color-model). Legacy output other than `-U srgb` and body-only output retain their separate migration boundaries. The high-level encoder rejects palette-free monochrome, OR composition, DRCS, macro output and PNG snapshots with delta. Candidate comparison for byte-only gamma palettes follows the rule below; legacy float-backed application remains separate.

### Byte candidate comparison

For an ordinary gamma RGB output call with gamma source coordinates and no float-backed palette, post-lookup byte comparison projects each selected byte `b` to `c=(b*100+127)/255`, then `P=(c*255+50)/100`, using integer division. A readonly 256-byte table performs this exact projection without repeated divisions in the per-pixel comparison. It compares that emitted candidate with the retained RGB888 color. The query remains the current byte sample; this projection never overwrites the palette used by lookup or by newly painted-pixel diffusion. Ties retain the previous color. The early threshold gate and kept-color diffuse/skip rules are unchanged.

For example, source 32, retained 33 and selected entry 32 must keep: the entry emits 13%, represented as 33 in history. Retained 34 instead must repaint. Source 34 with retained 35 and selected entry 32 is another tie (distance 1 to both 35 and emitted 33); rounding the source to 33 would incorrectly reject it. These integer witnesses need no floating-point tolerance. Repeated generated frames with literal grays 32/96/160 retain 33/97/161 and omit the second frame in both serial and producer/writer encoding; changing the source to black paints again.

The output owner binds this comparison hint to its dither object for the encode call, before serial application or worker use, and clears it on success and failure. There is no global switch or retained-frame reset. Standalone PaletteApply has no wire-format contract and keeps its supplied-candidate comparison. OR, body-only, transformed source/output and legacy float-backed palettes do not acquire this byte comparison hint. HLS uses a separate palette-sized projection with the same call lifetime. Fixed byte tables still require their existing omission mechanism; this change does not add the native fixed-table mask path to them. Native float comparison remains as described below.

Metal and Vulkan receive the same emitted-candidate comparison view for byte RGB and HLS. The RGB projection runs once per palette; HLS reuses the output owner's prepared bytes. At most 768 comparison bytes accompany the existing GPU parameters. Direct and Eytzinger lookup still select from the original palette, and blue noise still perturbs only that selection. The post-lookup comparison uses the unperturbed source and the selected entry's emitted RGB. Without an output-owned view, standalone GPU application compares the supplied candidate as before. An undersized explicit view is rejected before dispatch.

For a chromatic RGB witness, target `(13,13,8)` and retained `(10,10,8)` have squared error 18. Candidate `(11,11,6)` appears to cost 12 before serialization, but emits `(10,10,5)` with error 27, so it must keep. Likewise, repainting target 32 over retained 33 with entry 32 cannot reduce the error: that entry also emits 33. These are candidate-effect errors, not evidence of corrupt retained history.

### Native float comparison and retained precision

The retained surface remains RGB888 in the selected gamma/linear sRGB, SMPTE-C or Display P3 output coordinates; this migration does not add a per-pixel float history or a public API. Each RGB101 component is represented in history as `(code * 255 + 50) / 100` using integer division. Native keep decisions compare that retained value with the same projection of the selected entry's emitted code (RGB101 or the HLS model below), rather than with its unrounded working centroid. Otherwise, even an identical frame can repaint because its original centroid is closer to the input than the already displayed, rounded color. Ties keep the displayed pixel. This comparison is a decision about sending another color, not palette snapping: lookup and residuals for newly painted pixels still use the authoritative working float palette.

The corrected float sample is never clipped or rounded for the keep test. The per-channel threshold is normalized by 255, and squared distances are accumulated in double. The current native implementation performs lookup before this decision; it does not promise the byte path's early-lookup avoidance. For `-U srgb -W srgb`, a kept pixel supplies the retained RGB888 value normalized to float for `diffuse`. Other workspaces and output other than `-U srgb` convert the corrected query to the selected output RGB before the comparison, then convert the retained output color into the workspace for the residual. The threshold means output-RGB channel units divided by 255 (linear-light units for `-U srgb-linear`), independently of `-W`; it does not become a Lab lightness/chroma threshold. `skip` suppresses the residual. A failed query transform declines the keep without recording a mask bit; it never substitutes a clipped query. Source masks still take precedence. Plane origins, invalid holes and explicit invalidation follow the same lifecycle as byte encoding. The byte retained surface is an approximation of the receiver's RGB101 colors, not a measurement of its physical output; both competing wire colors use the same approximation.

For a non-gamma workspace or output other than `-U srgb`, a keep outside the explicit threshold must also have no greater squared error in normalized working coordinates than the selected emitted color. Both wire colors are transformed back to the workspace for this guard. It uses unweighted coordinate distance, independently of lookup-specific axis weights, and does not replace the selected palette entry. This additional conservative condition prevents a virtual working query whose inverse is far outside gamma RGB from favoring a bright retained color over a dark chosen color. The query remains unclamped. A keep inside the explicit output threshold still follows that user-selected approximation tolerance.

For `a_dither`, `x_dither` and `bluenoise`, the noisy query selects the palette entry, but the keep threshold and distance comparison use the original, unperturbed float sample. This matches the byte positional contract: noise is a palette-selection technique, not a change to the desired color. There is no residual to propagate, so `diffuse` and `skip` have no neighboring-error effect for these methods. Absolute image coordinates determine the noise and retained-plane address; warmup rows do not write results or keep-mask entries. Source-mask omissions do not count as retained-color keeps.

Positional keep tests use literal red endpoints 0 and .2, retained as bytes 0 and 51, and source red .09 or .11. At `(0,0)`, A/X shift red by `-32/255`; the fixed blue-noise red tap sum is `52/255` at strength 1 with RGB channel offsets and zero phase. The query and original source land on opposite sides of the .1 distance boundary. A `2e-6` absolute query tolerance covers float stores and bias arithmetic, while the original-source decision has a .01 margin. Positive-threshold controls use .02/.18 sources and threshold `50/255`, with more than .016 margin. Palette indices and keep masks therefore have exact independent expectations; these tests do not derive their expectations from the production keep or noise helpers.

The connected path adds no persistent image-sized buffer beyond the existing RGB888 surface and validity mask. The workspace conversion uses bounded local triplets and no history-sized cache. sRGB output with the gamma workspace keeps its existing direct path. Other workspaces and output other than `-U srgb` add a query transform for valid-history comparisons, a retained-color transform for tentative keeps, and a selected-wire-color transform for tentative keeps outside the threshold. P3 reuses immutable color definitions owned by the prepared palette; workers read them without mutation. No per-pixel profile construction or image-sized conversion cache is involved. These transforms increase encoding cost, so reduced painting does not imply lower CPU time. HLS uses the palette-sized projection described below.

Workspace value tests use independent neutral-axis sRGB, linear, Oklab, CIELAB and DIN99d equations, with `3e-6` absolute tolerance in normalized working units for matrix coefficient rounding and float32 storage. The gamma decision witnesses have at least `.011` threshold margin; their exact keep masks do not depend on floating-point ties. An FS linear witness retains byte 171, whose linear value is approximately `.40724021`: source `.32` sends a `7/16` residual of approximately `-.03816759`. A following `.51` becomes black while `.56` stays white. Both skip behavior and using gamma history directly produce a different observable result. Generated-color tests additionally preserve extended, chromatic centroids against independently evaluated literal references. The virtual-color guard uses DIN99d `(0,1,-1)`, black, and retained `(247,245,209)`: black has exactly 2 squared error in working coordinates, while the retained color exceeds 3. Its decision therefore has a large margin without relying on exact inverse-transform results. These are value contracts; the wider transform arithmetic is owned by the [color-space documentation](../../concepts/colorspace/README.md).

### HLS retained-color model

Native float delta also accepts `-t hls` with `-U srgb`, `srgb-linear`, `smpte-c` or `display-p3` and each of the five supported working spaces. HLS field generation follows [native HLS serialization](output-colorspace.md#native-hls-serialization): the destination float RGB is rounded directly to integer H/L/S, without an intermediate RGB101 store. To model the painted color, those fields pass through the decoder's established HLS-to-RGB percentage conversion, then each percentage becomes an RGB888 component via `(c*255+50)/100`. Candidate comparison and history capture use this same reconstruction. The working palette remains unsnapped; ordinary lookup and painted-pixel diffusion still use its original coordinates.

For example, gamma RGB `(.123,.456,.789)` produces HLS `(330,46,73)`. The decoder models this as percentages `(12,46,80)` and retained bytes `(31,117,204)`. Direct RGB serialization instead emits `(12,46,79)` and retains `(31,117,201)`. Mixing the latter candidate with the former history would repaint an identical HLS frame. Conversely, a source near blue `.80` must compare against 204 when considering that HLS candidate, rather than 201. Independent value witnesses protect both directions.

The palette owns at most 768 additional bytes for the reconstructed HLS percentages. It prepares this derived view before serial application or worker dispatch when native HLS delta is active, and invalidates it with the other output views. Workers borrow it read-only. Preparation requires no image-sized allocation or per-pixel HLS conversion. An encode-call hint selects this view and is cleared on success and failure. Standalone PaletteApply does not implicitly acquire a wire contract.

Ordinary byte HLS with gamma source/output coordinates also compares the selected candidate and captures painted history using this decoder model. The output owner prepares an immutable, stack-owned table of at most 768 bytes before lookup or worker dispatch. Each byte policy supplies the chosen palette index; comparison reads its reconstructed RGB888 entry without per-pixel HLS conversion. An explicit exact-snap setting is applied to this derived copy just as it is to the writer copy, without changing the lookup palette or enabling snap. The borrowed pointer and count are cleared on success and failure. Genuine byte work stays byte; HLS alone does not request float precision. This does not add the native fixed-table omission-mask contract to legacy fixed tables.

Byte HLS capture reconstructs the final writer palette, including a legacy float-backed palette when present. Comparison binding for a legacy float-backed application remains outside this byte-only scope. Native float comparison already uses its own prepared output view. Generated frames can switch byte→float→byte or float→byte→float while retaining compatible HLS history; source-alpha holes, partial-plane origins and invalidation follow the common plane rules.

Independent chromatic byte witnesses distinguish all three representations: `(31,116,201)` emits HLS `(330,45,73)` and retains `(31,115,199)`, while direct RGB percentages retain `(31,115,201)`. The three byte-frame fixtures have at least `1/102` field-unit distance from forward rounding boundaries and `.06` percentage-unit distance from inverse rounding boundaries. Float input representation and working arithmetic remain comfortably within the stated native fixture budgets. Candidate keep/repaint decisions use literal integer distances. The byte method tests isolate post-lookup ties with `error=skip`; they do not claim to revalidate each diffusion kernel's residual propagation.

Changing RGB/HLS syntax alone keeps compatible destination-RGB history: it does not relabel the RGB basis or require resetting the surface. The next candidate is evaluated using its new serialization. Changing the output color interpretation still follows the invalidation rule below. Fixed palettes retain all supplied indices, separate transparency masks, partial-plane origins and cached-palette reuse; generated palettes retain their omission-slot rule. Alternate delta transports remain outside this migration. Palette-free monochrome is incompatible with delta preservation rather than a pending color-model migration.

This is the library decoder's existing percentage approximation, not terminal readback. A receiver that reconstructs HLS at a different precision can display slightly different RGB values. The model does not establish receiver-specific HLS accuracy or universal perceptual improvement. Tests assert independent integer fields, reconstructed colors, keep/paint bits and stored history; they do not treat a round trip through shared production helpers as an independent expected value. Chromatic field witnesses have at least `.005` field-unit margin from a half-integer boundary; a `3e-6` working-coordinate budget and `5e-7` destination-component budget give a propagated HLS bound below `.002` field units for these fixtures (chroma exceeds `.3`), below that decision margin. Exact gray and endpoint cases exercise separate algebraic branches.

### Display P3 history interpretation

The retained plane records its output definition and transfer interpretation once for the whole surface. Changing `-U` makes old history incompatible; the next successful frame starts a new plane, with unpainted regions invalid. Repeating the same output setting, changing only working space or precision, or rejecting an invalid option does not change compatible history. A failed encode does not relabel old pixels as a new definition. The application must separately keep the receiver's interpretation and drawing location synchronized.

`sixel_encoder_set_accumulation_buffer()` interprets its normalized RGB values in the encoder's current output definition. Select that definition before supplying a seed. The API does not run source-image CMS over the seed. For exact agreement with encoder-generated history, use the emitted RGB101 colors expanded to RGB888 as described above. Identical numeric black is deliberately tested across sRGB/P3 switches: differing primary colors alone would not detect an incorrect history-identity check.

A P3 red `(1,0,0)` becomes approximately `(1.224940176,-.042056955,-.019637555)` in linear sRGB. Preserving those extended components is necessary when diffusing error from a retained pixel. P3 transform tests derive independent reference values from xy primaries, D65, signed sRGB transfer and the documented working equations; `3e-6` absolute tolerance covers matrix coefficient rounding and float32 representation. A two-pixel FS test fixes the following red sample at `.6`; the retained-red residual changes it to approximately `.492817735`, below the black/red boundary. Using raw P3 values or clipping retained red to 1 instead selects red. Threshold tests use a separate negative P3 witness with a margin from both integer threshold boundaries. Cached definitions are also tested for independent ownership, invalidation and failure without partial publication.

### Linear and SMPTE-C output history

The native ordinary-RGB delta path also supports `-U srgb-linear` and `-U smpte-c` with all five working spaces. It preserves the same RGB101-to-RGB888 history convention, output-channel threshold, conservative working-distance guard and separate omission mask. A linear code is interpreted as linear light; SMPTE-C uses the option's existing signed power-2.2 decoding and inverse primary matrix before conversion into the workspace. The inverse preserves negative and above-one sRGB components and validates results before publication. This does not add SMPTE-C as a clustering or working space, change byte-path eligibility, or add gamut mapping. Output interpretation changes invalidate compatibility even when both surfaces contain identical numeric black; a working-space change alone does not.

Inverse value tests evaluate the documented legacy matrix and transfer equations independently in Decimal and store literal results, including bounded green whose sRGB inverse has a negative blue component. Their `2e-12` absolute double tolerance allows intermediate arithmetic differences; it does not independently calibrate the legacy matrix. Frame tests reuse the independent [output-native fixtures](../../../tools/generate_output_native_fixtures.py) and assert exact paint masks, emitted RGB101 values expanded to bytes, and retained bytes across all five workspaces. FS tests use retained output red `128/255`, which becomes gamma red approximately `.73664694` for linear output or `.49152858` for SMPTE-C. The next samples cross the black/red decision boundary only when the retained-color residual is propagated. Threshold witnesses place destination red at `-.0067` against retained `1/255`, between `2/255` and `3/255`, and check the returned working color with `2e-8` absolute tolerance. These small value/state tests establish coordinate and lifecycle correctness, not a multi-image quality or performance improvement.

### Fixed-table omission and ownership

Native gamma/linear sRGB, SMPTE-C or Display P3 `-b` and `-m` use a separate omission mask, preserving palette order, duplicates, unused entries and the complete 256-entry capacity. Index zero is an internal placeholder for an omitted sample; it remains an ordinary lookup candidate and is painted wherever the mask is clear. The table has no reserved keycolor. Source-alpha holes and delta keeps are combined in the existing dither-owned delta result mask. Palette-free `-e` is rejected with delta because it cannot paint the background to erase an earlier foreground pixel. Its actual foreground RGB is also receiver-dependent; neither that value nor a background repaint may be inferred from the lookup table.

The output layer prepares the mask before parallel workers copy their output views. Palette application reinitializes the same allocation for the same geometry, then publishes each row after writing both its indices and mask bits. Warmup rows do not publish keep bits. The pointer remains owned by the dither and the output borrow is cleared after success or failure. This connects fixed tables to the existing one-byte-per-pixel delta result mask; it does not introduce another dedicated omission plane. Source-mask preparation remains distinct from output consumption.

Image mapfiles construct their palette independently of the display history: an active retained plane must not reserve a color while quantizing the map image. Application caches may reuse a fixed source, while working/output/precision changes rebuild the appropriate view. Invalidation, full/delta transitions, origins and source masks follow the same retained-plane lifecycle as generated palettes. A genuinely byte-eligible job retains its existing route; use an explicit float precision request when the native fixed-table delta contract is required.

Fixed-table tests compare all working gray fractions against the independent sRGB8 formula `entry/255` with absolute tolerance `2e-7`; the RGB101 code `(entry*100+127)/255` has at least `1/510` code unit of rounding margin. Emitted RGB, the preservation header (`P2=1`) and paint masks have exact expectations, including simultaneously omitted and painted pixels with placeholder/index zero. A gray2-to-gray1 FS control retains emitted 67% gray (byte 171): the residual from desired .6 makes the following .51 sample black in `diffuse`, while `skip` leaves it white. Its decision margin exceeds .01, far above float arithmetic uncertainty.

The support table describes the current implementation, rather than a guarantee that every selectable combination has end-to-end coverage. Source transparency takes precedence over history-based color selection. Terminal preservation, color-register behavior, and cursor placement still require verification on the intended receiver.

## Progressive presentation

`img2sixel -Z progressive` displays one composed still and overlays repairs until the working-space residual meets the stop threshold, the bounded repair strategy cannot improve it, or a presentation limit is reached. Animation input defaults to source frame zero, excluding an APNG poster. `-T` takes precedence over `SIXEL_LOADER_ANIMATION_START_FRAME_NO`. The implicit still selection belongs to this policy selection; selecting `-Z delta` or `-Z full` restores ordinary loading unless `-S` was explicitly requested.

`-Z delta:progressive=1` (or `-Z delta:P1`) keeps animation playback and pairs each ordinary image with at most one non-overlapping repair image in the same source interval. Each image uses an independently generated palette; the repair palette is not restricted to the ordinary `-p` colors. Both images preserve omitted pixels, and the repair restores the same image origin without adding another source-frame delay. The default is `0`; `SIXEL_UPDATE_DELTA_PROGRESSIVE=1|0` supplies the delta default without enabling delta itself.

The progressive switch follows the shared strict boolean contract: CLI long and short forms and the environment accept only exact `0` and `1`. Use `:progressive=0` or `:P0` to disable it. Textual values such as `on` and `off` are rejected.

The pair captures the ordinary image's final paint mask and excludes those positions from repair. Approximate delta keeps remain eligible, but only against the latest composed source and current retained history; an omission is not proof of an unchanged source. Source transparency without a known target remains excluded. Compatible unchanged target pixels retain a bounded residual age across source updates. Changed targets reset their age, and all candidate colors are evaluated against the newly bound target. The final still pass removes the ordinary-paint restriction so the last source can be refined over its full known domain.

Video repair selects and weights residuals using local luminance-mean and gradient error normalized by target brightness and variance, with bounded age weighting. Brightness and contrast normalization retains sensitivity to dark, flat defects; bounded terms prevent one extreme edge from outweighing an entire region. Gamma uses encoded Rec.709 luma; other workspaces convert to linear Y. Palette construction still evaluates retained-aware color costs in `-W`, with a bounded 128-sample pool, at most the configured repair color count of candidates, no swap iterations and no repair dither. A spatial luminance-error guard evaluates the actual packet after byte fitting, including unchanged neighbors, and rejects a worsening proposal. This inexpensive guard does not establish monotonic MS-SSIM, perceptual optimality or correction of every defect within a fixed number of frames. Per-pixel accepted color changes retain the canonical `-W` improvement rule.

The scheduler immediately reserves up to half a source interval for bounded repair work, constrained by the remaining absolute deadline and measured drain margin. Whole-frame write observations estimate packet throughput without treating one-byte flush overhead as a bulk transfer rate. Both DCS envelopes, palettes and placement consume the available output budget. An unavailable budget or exhausted work slot emits no repair and never certifies convergence. Source prefetch does not cancel the reserved slot. A bounded ordered adapter accepts at most one complete repair ahead of the host sink in threaded builds; thread-disabled builds use ordered synchronous writes. An admitted packet drains before a later ordinary frame. Host acceptance is not a terminal-display acknowledgement, and a blocking sink can exceed the estimated deadline. `-g` and zero-duration frames skip intermediate repairs. Finite playback refines its final frame.

Both paths use the repair API and generated palettes, including its optional GPU selection and palette application. The ordinary baseline retains its own GPU input and dither restrictions. Fixed palettes, high color, multiplexer wrapping and transparent offsets are unsupported, as are the ordinary delta conflicts above. Both presentation policies validate the final options and reject custom output ICC profiles (`-U icc`) before writing any image or cursor controls. A named SIXEL destination is opened after this validation, so rejection preserves any existing file. The repair context API likewise rejects a custom output ICC. Direct frame/byte calls remain caller-paced, do not run this presentation loop, and can use an output ICC without a repair context.

Both presentation policies accept `stop_threshold=auto|distance` (`:Svalue`), `max_passes=N` (`:Nvalue`) and `max_seconds=S` (`:Mvalue`). Defaults are `auto`, `0`, and `5`, respectively. The stop distance is in `-W`, with explicit values in `0..1e154`; it is not a Delta E00 grade. A zero stop distance requests exact agreement. Pass counts are integers in `0..4294967295`; time is any nonnegative finite number of seconds. Zero disables the respective resource cap. Passes count the initial ordinary image plus accepted repair packets, not resumable work calls. Limits on `delta` do not enable progressive repair by themselves. `full` rejects these suffixes.

Each source's elapsed time starts after its ordinary image is accepted, before source-binding work. Animation resets limits only for a new source; final-frame refinement retains that source's count and start time. The controller checks elapsed time during bounded work and immediately before output admission. An already admitted packet completes and remains in the retained history; a blocked host write can exceed the time allowance. Source-frame deadlines continue to take precedence over optional repair and are never extended by a limit or by repair count.

Reaching a resource cap returns success with the last complete output image. It does not certify that the quality target was met. Verbose output (`-v`) distinguishes `converged`, `stalled`, `max_passes`, and `max_seconds`, and reports the `max_seconds` value held by the presentation consumer. A positive time cap shorter than the platform clock resolution does not guarantee a one-pass stop: the clock may return the same value across multiple observations. Deadline tests use an injected clock; CLI route-equivalence tests use a one-pass cap and inspect the consumed time budget so their output does not depend on host clock granularity. For example, `img2sixel input.png -Z progressive:stop_threshold=auto:max_passes=10:max_seconds=2` limits the display to ten total passes and two seconds after the initial image. `-Z progressive:max_seconds=0` removes the default time cap. Environment defaults are `SIXEL_UPDATE_PROGRESSIVE_STOP_THRESHOLD`, `SIXEL_UPDATE_PROGRESSIVE_MAX_PASSES`, and `SIXEL_UPDATE_PROGRESSIVE_MAX_SECONDS`; explicit suffixes take precedence, and a new `-Z` selection starts again from defaults and the selected base's environment.

File presentation uses fixed initial residual quantiles to move toward smaller residuals, allowing at most two accepted packets per nonfinal threshold stage. Empty or non-improving masks advance immediately. The final full-domain stage permanently disables noise for that source and retains the direct-projection rescue before reporting a strategy stall. The final quality target itself never changes. This policy bounds coarse-stage residence; it does not promise a universal optimal bandwidth/quality tradeoff or a pass bound at the final stage. Direct callers of the progressive step API retain their own configuration and scheduling; CLI caps do not change the public step or stats layouts.

A still capture contains one initial `ESC 7` followed by its complete P2=1 baseline, then `ESC 8` before each actual repair. No cursor restoration is emitted for an audit or a no-output yield. Cursor controls and image bytes use the same selected destination; live-terminal space reservation occurs before the initial save. Decode a still capture with `sixel2png -M 6delta-progressive`, or assess its final composition with `lsqa -M 6delta-progressive`. No IDCS attributes are emitted.

## Quality and performance evaluation

Start with threshold zero and `diffuse`, then compare a fixed sequence of frames at the same geometry, palette settings, dither policy, precision, GPU policy, and thread budget. Measure both the first repaint and steady-state updates. A positive threshold may avoid more lookups; `skip` may avoid more diffusion work. Neither promises lower total latency or acceptable visual error.

Useful observations are complementary:

- Reconstruct the persistent canvas after every frame, using emitted paint masks and the correct origins. Compare this canvas with the intended source and with a non-delta baseline. Comparing isolated transparent delta PNGs with opaque input images measures the wrong object.
- Measure complete stream bytes, including palette definitions and framing. Also record kept-pixel counts, but do not use them as a substitute for bytes.
- Separate palette construction, lookup/dither, SIXEL serialization, transport, and receiver rendering. The retained plane and validity checks add work even when few pixels can be kept; palette construction is not automatically removed.
- Include unchanged frames, moving damage rectangles, changing text, flat light/dark areas, gradients, abrupt scene changes, and recovery after invalidation. Small residual errors in nearly uniform areas and stale content after scene changes deserve particular attention with positive thresholds.

For a plane of `W × H` pixels, retained RGB and one byte of validity per pixel account for approximately `4 × W × H` bytes. Per-frame masks, emitted-RGB capture, source pixels, palette state, and allocator overhead are additional. This is not the total encoder memory budget.

No universal speedup or quality threshold is claimed here. Per-pixel RGB selection, whole-canvas perceptual error, temporal artifacts, and transmitted size are different measurements; follow the [quality measurement policy](../../quality/measurement-policy.md) when publishing comparisons.

## Implementation references

- [High-level encoder](../../../src/encoder.c): option/default handling, `sixel_encoder_bind_transparent_mask`, geometry resolution, palette-key reservation, public plane APIs, and `sixel_encoder_update_accumulation_from_frame`.
- [Dither state and keep helpers](../../../src/dither.c): `sixel_dither_rgb888_delta_within`, origin/validity checks, `sixel_dither_pipeline_6delta_try_keep_rgb888`, `sixel_dither_pipeline_6delta_try_keep_after_lookup`, result masks, and RGB capture.
- [FS](../../../src/dither-policy-fs-cpu-float32.c), [LSO2](../../../src/dither-policy-lso2-cpu-float32.c), and [blue noise](../../../src/dither-policy-bluenoise-cpu-float32.c): sample selection and policy-specific handling of kept pixels.
- [Indexed encoder core](../../../src/encoder-core-encode.c): emitted palette/index capture and SIXEL serialization.
- [GPU request checks](../../../src/gpu-palette.c) and [Metal implementation](../../../src/gpu-palette-metal.m) and [Vulkan implementation](../../../src/gpu-palette-vulkan.c): retained-plane capability and per-pixel GPU decisions.
- [Option registry](../../../src/options-registry.c), [CLI help](../../../converters/img2sixel.c), and [manual](../../../converters/img2sixel.1): accepted controls and environment defaults.

## Indexed retained-state transactions

The ordinary byte indexed path stores retained RGB and validity in the `image/retained-plane` component. A read lease pins one stream, epoch and committed sequence. `begin_update` binds an unpublished indexed image to that baseline and reserves optional paint-mark storage before output. Read leases and producer/body users must drain before commit. The result is immutable after publication; source pixels and a predicted palette are not evidence of the image that was sent.

RetainedPlane has two explicit publication contracts. Direct encoding uses `begin_update` and `commit(update, receipt, stats)`; a successful receipt identifies the stream, epoch, base sequence and new sequence accepted by the callback. Independent playback uses `begin_resolved_update` and `advance_resolved(update, stats)` after R promises ordered output. Its publication requires no receipt and does not imply physical display. The first successful begin in an epoch selects one contract. Crossing contracts is rejected before mutation; abort preserves the selection, and invalidation resets it. Controllers invalidate when attaching/detaching the independent path.

Both contracts require a COMPLETE indexed result, current identity, drained image users and no live retained readers. GPU publication additionally requires successful staging. Publication is allocation-free and rejects stale or repeated updates. CPU expansion preserves skipped pixels and expands painted indexes through the exact wire palette; GPU publication swaps a completed candidate. Skipped sentinel indexes are never palette addresses. Origin coordinates address the retained plane; SIXEL padding belongs only to serialization.

On ARM64 with NEON enabled, CPU commit processes 16 pixels at a time using the frozen emitted-byte palette. Kept lanes preserve RGB, validity and presentation marks; approximate keeps still request refinement even in an entirely kept block. Short tails and other CPU targets use scalar arithmetic with the same byte results. These kernels do not change palette selection, delta thresholds or emitted output. RetainedPlane owns the private row kernels and its prepared row workers; the [threading contract](../../threading/encoder.md#typed-row-publication-and-drain) defines admission and CPU-budget handling.

For a prepared GPU PaletteApply plan, RetainedPlane binds the selected device before acquiring a read lease. It owns coherent RGB/validity buffers for the committed canvas and a private candidate; PaletteApply only borrows the committed buffers, eliminating repeated baseline uploads. The component owns its [Metal](../../../src/retained-plane-metal-8bit.metal) and [Vulkan](../../../src/retained-plane-vulkan-8bit.glsl) update kernels, staging storage and statistics. GPU buffers expose coherent host memory through their allocation interface; only the matching device runtime adapts native handles.

Metal statistics combine every SIMD group's paint count and approximate-keep flag after the threadgroup barrier. The host's `threadExecutionWidth` is not proof of the shader's actual SIMD width: an Intel pipeline can report 32 while executing eight lanes. A final reduction limited to one SIMD group's lanes would then omit partial results. One lane explicitly combines all published partial results, including groups beyond its own SIMD width. The count and refinement tests use 17 by 17 pixels to cover a full 256-thread group and a short tail; the only approximate keep is late in the first group so a truncated reduction cannot pass by observing the tail.

`stage` requires a COMPLETE indexed image and finishes candidate expansion before returning. It may overlap remaining body encoding, but its GPU wait occurs outside the plane gate and pins the update through a resource-user lease. Candidate failure, abort or an invalid receipt never changes the baseline. Commit submits no GPU work and allocates nothing; GPU publication reports zero CPU participants. A CPU transition copies the last accepted canvas before releasing GPU storage; legacy CPU access can also borrow committed coherent memory exclusively. The serialized encoder rebinds its read aliases after each typed session because device migration and candidate publication can replace the allocation; this does not copy pixels, advance identity or mark a candidate dirty.

Partial updates preserve the rest of the canvas. The inactive allocation tracks its stale rectangle; staging first reconciles that span when the current rectangle does not overwrite it, then expands only current source pixels. Full-frame updates need no reconciliation copy. Failure conservatively retains the possibly touched range; exclusive CPU edits or invalidation mark the entire candidate stale. This metadata describes changed storage, not accumulated pixel error. Two RGB/validity canvases cost approximately eight bytes per canvas pixel, plus indexed staging, statistics and optional paint storage. Source indexes and skip bytes still transfer for GPU staging; stage cost and memory consumption must be included in performance comparisons.

Aborting an update preserves the prior committed plane. A partial external write instead makes that plane unknown: the session drains workers, aborts framing and invalidates history before another dependent delta frame. Seek, geometry or interpretation changes and discarded queued packets likewise require admission to stop, dependent work to drain and history to be invalidated. Receipt acceptance means ordered packet construction or callback acceptance, not physical terminal display. Transport owners must preserve packet order or discard the dependent suffix and request a fresh baseline.

Legacy highcolor and specialized repair adapters borrow the same component-owned storage exclusively; they do not own a second retained RGB plane. Their existing wire projection and recovery contracts remain in effect. The indexed component protocol itself does not acknowledge a downstream terminal queue or detect a later transport failure.

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

The IDs below map to existing assertions. A representative fixture establishes its stated observation, not exhaustive coverage of every RGB value, threshold, backend, or terminal.

| ID | Contract and assertion boundary | Owning test |
| --- | --- | --- |
| DRA-01 | A1/J5/L4 reevaluates constant error 8 exactly once per 40 frames over two longest cycles. | [tests/delta/refresh/0058_curve1_error8_period.t](../../../tests/delta/refresh/0058_curve1_error8_period.t) |
| DRA-02 | A1/J5/L4 reevaluates constant error 9 exactly once per 20 frames over two longest cycles. | [tests/delta/refresh/0059_curve1_error9_period.t](../../../tests/delta/refresh/0059_curve1_error9_period.t) |
| DRA-03 | A1/J5/L4 reevaluates constant error 16 exactly once per 20 frames over two longest cycles. | [tests/delta/refresh/0060_curve1_error16_period.t](../../../tests/delta/refresh/0060_curve1_error16_period.t) |
| DRA-04 | A1/J5/L4 reevaluates constant error 17 exactly once per 10 frames over two longest cycles. | [tests/delta/refresh/0061_curve1_error17_period.t](../../../tests/delta/refresh/0061_curve1_error17_period.t) |
| DRA-05 | A1/J5/L4 reevaluates constant error 32 exactly once per 10 frames over two longest cycles. | [tests/delta/refresh/0062_curve1_error32_period.t](../../../tests/delta/refresh/0062_curve1_error32_period.t) |
| DRA-06 | A1/J5/L4 reevaluates constant error 33 exactly once per 5 frames over two longest cycles. | [tests/delta/refresh/0063_curve1_error33_period.t](../../../tests/delta/refresh/0063_curve1_error33_period.t) |
| DRA-07 | A2/J5/L4 reevaluates constant error 8 exactly once per 320 frames over two longest cycles. | [tests/delta/refresh/0064_curve2_error8_period.t](../../../tests/delta/refresh/0064_curve2_error8_period.t) |
| DRA-08 | A2/J5/L4 reevaluates constant error 9 exactly once per 80 frames over two longest cycles. | [tests/delta/refresh/0065_curve2_error9_period.t](../../../tests/delta/refresh/0065_curve2_error9_period.t) |
| DRA-09 | A2/J5/L4 reevaluates constant error 17 exactly once per 20 frames over two longest cycles. | [tests/delta/refresh/0066_curve2_error17_period.t](../../../tests/delta/refresh/0066_curve2_error17_period.t) |
| DRA-10 | A2/J5/L4 reevaluates constant error 33 exactly once per 5 frames over two longest cycles. | [tests/delta/refresh/0067_curve2_error33_period.t](../../../tests/delta/refresh/0067_curve2_error33_period.t) |
| DRA-11 | Error equal to L8 receives no scheduled reevaluation. | [tests/delta/refresh/0068_floor8_equal_error_kept.t](../../../tests/delta/refresh/0068_floor8_equal_error_kept.t) |
| DRA-12 | Explicit A0/L0 preserves the legacy mask byte for byte. | [tests/delta/refresh/0069_zero_modifiers_legacy.t](../../../tests/delta/refresh/0069_zero_modifiers_legacy.t) |
| DRA-13 | L8 cannot raise a runtime threshold cap of 4. | [tests/delta/refresh/0070_floor_runtime_cap.t](../../../tests/delta/refresh/0070_floor_runtime_cap.t) |
| DRA-14 | A geometry restart reevaluates at T0 even with L8/A2. | [tests/delta/refresh/0071_floor_restart_exact.t](../../../tests/delta/refresh/0071_floor_restart_exact.t) |
| DRA-15 | Invalid L256 fails without changing the effective configuration or age. | [tests/delta/refresh/0072_floor_bounds_atomic.t](../../../tests/delta/refresh/0072_floor_bounds_atomic.t) |
| DRA-16 | Invalid A3 fails without changing the effective configuration or age. | [tests/delta/refresh/0073_curve_bounds_atomic.t](../../../tests/delta/refresh/0073_curve_bounds_atomic.t) |
| DRA-17 | Changing L restarts the schedule. | [tests/delta/refresh/0074_floor_change_restart.t](../../../tests/delta/refresh/0074_floor_change_restart.t) |
| DRA-18 | Changing A restarts the schedule. | [tests/delta/refresh/0075_curve_change_restart.t](../../../tests/delta/refresh/0075_curve_change_restart.t) |
| DRA-19 | Reapplying the same effective L/A preserves the schedule age. | [tests/delta/refresh/0076_same_modifiers_keep_age.t](../../../tests/delta/refresh/0076_same_modifiers_keep_age.t) |
| DRA-20 | An active adaptive curve accepts a change to Floyd–Steinberg diffusion. | [tests/delta/refresh/0077_curve_diffusion_accepted.t](../../../tests/delta/refresh/0077_curve_diffusion_accepted.t) |
| DRA-21 | CPU A1/J1/L4 updates a gray plane from 102 to emitted RGB8 107 within eight frames and then preserves it. | [tests/delta/refresh/0078_adaptive_off_gray_history.t](../../../tests/delta/refresh/0078_adaptive_off_gray_history.t) |
| DRA-22 | Forced GPU A1/J1/L4 satisfies the same literal gray-plane deadline and emitted-color oracle. | [tests/delta/refresh/0079_adaptive_force_gray_history.t](../../../tests/delta/refresh/0079_adaptive_force_gray_history.t) |
| DRA-23 | Forced GPU none output matches CPU bytes on a changing adaptive-refresh sequence. | [tests/delta/refresh/0080_adaptive_none_gpu_bytes.t](../../../tests/delta/refresh/0080_adaptive_none_gpu_bytes.t) |
| DRA-24 | Forced GPU a_dither output matches CPU bytes on a changing adaptive-refresh sequence. | [tests/delta/refresh/0081_adaptive_a_dither_gpu_bytes.t](../../../tests/delta/refresh/0081_adaptive_a_dither_gpu_bytes.t) |
| DRA-25 | Forced GPU x_dither output matches CPU bytes on a changing adaptive-refresh sequence. | [tests/delta/refresh/0082_adaptive_x_dither_gpu_bytes.t](../../../tests/delta/refresh/0082_adaptive_x_dither_gpu_bytes.t) |
| DRA-26 | Forced GPU bluenoise output matches CPU bytes on a changing adaptive-refresh sequence. | [tests/delta/refresh/0083_adaptive_bluenoise_gpu_bytes.t](../../../tests/delta/refresh/0083_adaptive_bluenoise_gpu_bytes.t) |
| DRS-01 | Active regions reevaluate errors 5..8 once per 16J frames at J1 and J5. The floor, other deadlines and runtime caps stay intact. | [tests/delta/refresh/0084_spatial_low_band_16_frames.t](../../../tests/delta/refresh/0084_spatial_low_band_16_frames.t) |
| DRS-02 | Active regions reevaluate errors 5..8 once per 32J frames at J1 and J5. | [tests/delta/refresh/0085_spatial_low_band_32_frames.t](../../../tests/delta/refresh/0085_spatial_low_band_32_frames.t) |
| DRS-03 | Inactive regions retain the 8J low-band period at J1 and J5. | [tests/delta/refresh/0086_spatial_flat_original_period.t](../../../tests/delta/refresh/0086_spatial_flat_original_period.t) |
| DRS-04 | A flat input produces no active cells. | [tests/delta/refresh/0087_spatial_flat_map.t](../../../tests/delta/refresh/0087_spatial_flat_map.t) |
| DRS-05 | A dense four-pixel stripe fixture produces active cells. | [tests/delta/refresh/0088_spatial_texture_map.t](../../../tests/delta/refresh/0088_spatial_texture_map.t) |
| DRS-06 | A held producer never blocks submission; pending input is latest-only and reset discards old geometry. | [tests/delta/refresh/0089_spatial_async_latest_snapshot.t](../../../tests/delta/refresh/0089_spatial_async_latest_snapshot.t) |
| DRS-07 | A completed map older than eight encoded frames falls back to A1. | [tests/delta/refresh/0090_spatial_async_stale_fallback.t](../../../tests/delta/refresh/0090_spatial_async_stale_fallback.t) |
| DRS-08 | Spatial refresh rejects L8. | [tests/delta/refresh/0091_spatial_option_requires_l4.t](../../../tests/delta/refresh/0091_spatial_option_requires_l4.t) |
| DRS-09 | A threaded build accepts G2 with J5/L4/A1. | [tests/delta/refresh/0092_spatial_option_accepts_g2.t](../../../tests/delta/refresh/0092_spatial_option_accepts_g2.t) |
| DRS-10 | The fused GPU gate keeps a low error where the spatial bit permits delay. | [tests/delta/refresh/0093_spatial_blue_gpu_fused_keep.t](../../../tests/delta/refresh/0093_spatial_blue_gpu_fused_keep.t) |
| DRS-11 | The fused GPU gate reevaluates the same low error in an inactive cell. | [tests/delta/refresh/0094_spatial_blue_gpu_fused_paint.t](../../../tests/delta/refresh/0094_spatial_blue_gpu_fused_paint.t) |
| DRS-12 | The legacy GPU gate honors a spatial delay. | [tests/delta/refresh/0095_spatial_blue_gpu_legacy_keep.t](../../../tests/delta/refresh/0095_spatial_blue_gpu_legacy_keep.t) |
| DRS-13 | The CPU policy binding preserves the spatial mask encoding. | [tests/delta/refresh/0096_spatial_blue_cpu_keep.t](../../../tests/delta/refresh/0096_spatial_blue_cpu_keep.t) |
| DRS-14 | Short and environment spatial-refresh assignments with J5 preserve the same first-frame output. | [tests/cli/output-options/0028_update_delta_refresh_spatial_image_regression.t](../../../tests/cli/output-options/0028_update_delta_refresh_spatial_image_regression.t) |
| DRS-15 | The fused GPU gate applies ordinary T when the spatial tile has no deadline for a pixel. | [tests/delta/refresh/0097_spatial_blue_gpu_unscheduled_keep.t](../../../tests/delta/refresh/0097_spatial_blue_gpu_unscheduled_keep.t) |
| DRS-16 | Floyd–Steinberg GPU finish applies the luminance gate to the spatial middle-band threshold. | [tests/delta/refresh/0098_spatial_fs_gpu_finish.t](../../../tests/delta/refresh/0098_spatial_fs_gpu_finish.t) |
| DRS-17 | Floyd–Steinberg GPU resolve applies the luminance gate to the spatial middle-band threshold. | [tests/delta/refresh/0099_spatial_fs_gpu_resolve.t](../../../tests/delta/refresh/0099_spatial_fs_gpu_resolve.t) |
| DRS-18 | Spatial refresh supplies J1:L4:A1 for omitted values. | [tests/delta/refresh/0101_spatial_defaults.t](../../../tests/delta/refresh/0101_spatial_defaults.t) |
| DRS-19 | J0 disables the spatial refresh schedule. | [tests/delta/refresh/0102_spatial_explicit_disable.t](../../../tests/delta/refresh/0102_spatial_explicit_disable.t) |
| DRS-20 | The internal deterministic switch consumes the preceding submitted map at the next frame boundary. | [tests/delta/refresh/0103_spatial_deterministic_env.t](../../../tests/delta/refresh/0103_spatial_deterministic_env.t) |
| H8-01 | Horizontal8 A0/J1 preserves eight-pixel groups and exact one-frame deadlines across a clipped tile at a nonzero origin. | [tests/delta/refresh/0104_horizontal_a0_j1.t](../../../tests/delta/refresh/0104_horizontal_a0_j1.t) |
| H8-02 | Horizontal8 A0/J5 preserves group alignment, five-frame deadlines and exact restart on an origin change. | [tests/delta/refresh/0105_horizontal_a0_j5.t](../../../tests/delta/refresh/0105_horizontal_a0_j5.t) |
| H8-03 | Horizontal8 A0/J65 covers periods longer than the 64 phase values without starvation. | [tests/delta/refresh/0106_horizontal_a0_j65.t](../../../tests/delta/refresh/0106_horizontal_a0_j65.t) |
| H8-04 | Horizontal8 A1/J2 preserves nested 16/8/4/2-frame opportunities across a full tile and clipped edges. | [tests/delta/refresh/0107_horizontal_a1_j2.t](../../../tests/delta/refresh/0107_horizontal_a1_j2.t) |
| H8-05 | Horizontal8 A1/J4 preserves nested 32/16/8/4-frame opportunities and absolute group alignment. | [tests/delta/refresh/0108_horizontal_a1_j4.t](../../../tests/delta/refresh/0108_horizontal_a1_j4.t) |
| H8-06 | Default bluenoise A0 matches the original translated phase oracle at every tile coordinate. | [tests/delta/refresh/0109_bluenoise_a0_phases.t](../../../tests/delta/refresh/0109_bluenoise_a0_phases.t) |
| H8-07 | Default bluenoise A1 matches the original base/cycle phase oracle at every tile coordinate. | [tests/delta/refresh/0110_bluenoise_a1_phases.t](../../../tests/delta/refresh/0110_bluenoise_a1_phases.t) |
| H8-08 | Invalid API and CLI mask assignments preserve configuration revision and refresh age. | [tests/delta/refresh/0111_horizontal_invalid_atomic.t](../../../tests/delta/refresh/0111_horizontal_invalid_atomic.t) |
| H8-09 | A mask selection alone enables neither refresh nor a positive threshold. | [tests/delta/refresh/0112_horizontal_dormant.t](../../../tests/delta/refresh/0112_horizontal_dormant.t) |
| H8-10 | Mask mutation is rejected while playback is attached. | [tests/delta/refresh/0113_horizontal_playback_config.t](../../../tests/delta/refresh/0113_horizontal_playback_config.t) |
| H8-11 | Forced GPU horizontal8 positional application dispatches a GPU kernel and matches CPU bytes and retained RGB. | [tests/delta/refresh/0114_horizontal_gpu_positional.t](../../../tests/delta/refresh/0114_horizontal_gpu_positional.t) |
| H8-12 | Explicit bluenoise matches omitted-mask bytes and retained RGB over a changing A1 sequence. | [tests/delta/refresh/0115_bluenoise_explicit_output.t](../../../tests/delta/refresh/0115_bluenoise_explicit_output.t) |
| H8-13 | Changing the mask preserves retained RGB while restarting age, and reapplying it preserves age. | [tests/delta/refresh/0116_horizontal_history_restart.t](../../../tests/delta/refresh/0116_horizontal_history_restart.t) |
| H8-14 | Reapplying the same mask preserves configuration revision and refresh age. | [tests/delta/refresh/0117_horizontal_noop_age.t](../../../tests/delta/refresh/0117_horizontal_noop_age.t) |
| H8-15 | Resetting UPDATE_POLICY restores bluenoise and restarts changed mask age. | [tests/delta/refresh/0118_horizontal_policy_reset.t](../../../tests/delta/refresh/0118_horizontal_policy_reset.t) |
| H8-16 | Active horizontal8 rejects A2 atomically. | [tests/delta/refresh/0119_horizontal_a2_rejected.t](../../../tests/delta/refresh/0119_horizontal_a2_rejected.t) |
| H8-17 | Active horizontal8 accepts spatial refresh and preserves grouped deadlines for every G strength. | [tests/delta/refresh/0120_horizontal_spatial_cadence.t](../../../tests/delta/refresh/0120_horizontal_spatial_cadence.t) |
| H8-18 | Horizontal8 rejects caller-selected period arrays without publishing them. | [tests/delta/refresh/0121_horizontal_periods_rejected.t](../../../tests/delta/refresh/0121_horizontal_periods_rejected.t) |
| H8-19 | Setting horizontal8 after GPU FORCE preserves both requested settings. | [tests/delta/refresh/0122_horizontal_force_first_accepted.t](../../../tests/delta/refresh/0122_horizontal_force_first_accepted.t) |
| H8-20 | Setting GPU FORCE after horizontal8 preserves both requested settings. | [tests/delta/refresh/0123_horizontal_force_after_accepted.t](../../../tests/delta/refresh/0123_horizontal_force_after_accepted.t) |
| H8-21 | Short and environment mask assignments store horizontal8 and produce identical nonempty SIXEL output. | [tests/cli/output-options/0029_update_delta_refresh_mask_image_regression.t](../../../tests/cli/output-options/0029_update_delta_refresh_mask_image_regression.t) |
| H8-22 | With the same host palette solver, horizontal8 GPU AUTO and FORCE select GPU Floyd–Steinberg and produce matching bytes and retained RGB. | [tests/delta/refresh/0124_horizontal_fs_gpu_dispatch.t](../../../tests/delta/refresh/0124_horizontal_fs_gpu_dispatch.t) |
| H8-23 | Failed horizontal8 output invalidates retained history and tentative refresh age. | [tests/delta/refresh/0125_horizontal_output_failure.t](../../../tests/delta/refresh/0125_horizontal_output_failure.t) |
| H8-24 | Forced GPU A0/J5 consumes horizontal8 gates and commits exact gray history within five frames. | [tests/delta/refresh/0126_horizontal_gpu_a0_mask.t](../../../tests/delta/refresh/0126_horizontal_gpu_a0_mask.t) |
| H8-25 | Forced GPU A1/J2 consumes per-pixel horizontal8 levels and commits low-error gray history within 16 frames. | [tests/delta/refresh/0127_horizontal_gpu_a1_mask.t](../../../tests/delta/refresh/0127_horizontal_gpu_a1_mask.t) |
| H8-26 | With the same host palette solver, horizontal8 GPU AUTO and FORCE select GPU LSO2 and produce matching bytes and retained RGB. | [tests/delta/refresh/0128_horizontal_lso2_gpu_dispatch.t](../../../tests/delta/refresh/0128_horizontal_lso2_gpu_dispatch.t) |
| DRA-27 | Compact and environment refresh_floor routes store the same value and produce identical nonempty initial-image bytes. | [tests/cli/output-options/0026_update_delta_refresh_floor_image_regression.t](../../../tests/cli/output-options/0026_update_delta_refresh_floor_image_regression.t) |
| DRA-28 | Compact and environment refresh_curve routes store the same value and produce identical nonempty initial-image bytes. | [tests/cli/output-options/0027_update_delta_refresh_curve_image_regression.t](../../../tests/cli/output-options/0027_update_delta_refresh_curve_image_regression.t) |
| D6-290 | Compact and environment refresh-period routes store 5 frames and produce identical nonempty initial-image bytes. | [tests/cli/output-options/0024_update_delta_refresh_image_regression.t](../../../tests/cli/output-options/0024_update_delta_refresh_image_regression.t) |
| D6-280 | Disabled default, long/compact period options, bounds and conflicting policy changes are atomic. | [tests/delta/refresh/0001_option_atomicity.t](../../../tests/delta/refresh/0001_option_atomicity.t) |
| D6-281 | Four frames of a four-frame period cover all blue-noise tile positions exactly once. | [tests/delta/refresh/0002_staggered_coverage.t](../../../tests/delta/refresh/0002_staggered_coverage.t) |
| D6-282 | The second period selects the same phases in the same order as the first. | [tests/delta/refresh/0003_period_cycle.t](../../../tests/delta/refresh/0003_period_cycle.t) |
| D6-283 | Preparing a frame that is never committed does not advance the frame count. | [tests/delta/refresh/0004_uncommitted_frame.t](../../../tests/delta/refresh/0004_uncommitted_frame.t) |
| D6-284 | Moving the rectangle restarts with full re-evaluation, then resumes staggered deadlines. | [tests/delta/refresh/0005_rectangle_restart.t](../../../tests/delta/refresh/0005_rectangle_restart.t) |
| D6-285 | CPU playback updates the exact blue-noise pixel positions on an uneven 130x77 frame, with literal paint counts and expected emitted RGB history. | [tests/delta/refresh/0006_cpu_playback.t](../../../tests/delta/refresh/0006_cpu_playback.t) |
| D6-286 | Metal playback preserves the same pixel positions, uneven-edge paint counts and emitted RGB history as CPU playback. | [tests/delta/refresh/0007_gpu_playback.t](../../../tests/delta/refresh/0007_gpu_playback.t) |
| D6-287 | The option-struct size before palette_source initializes only its own fields and is accepted on submission. | [tests/delta/refresh/0008_legacy_options.t](../../../tests/delta/refresh/0008_legacy_options.t) |
| DRA-29 | A caller can set nested frame periods and retain their staggered RGB8 updates after rejection of an invalid replacement. | [tests/delta/refresh/0100_custom_band_periods.t](../../../tests/delta/refresh/0100_custom_band_periods.t) |
| DRF-01 | CPU FP32 Oklab with ordered lookup and FS emits T0 output when J1 selects the entire changed frame. | [tests/delta/refresh/0129_float32_oklab_fs_refresh.t](../../../tests/delta/refresh/0129_float32_oklab_fs_refresh.t) |
| D6-288 | Failed output invalidates retained pixels and the tentative refresh schedule. | [tests/delta/refresh/0009_failed_output.t](../../../tests/delta/refresh/0009_failed_output.t) |
| D6-291 | For every dither method on CPU and automatic GPU paths, `refresh=1` produces the same bytes as T0 on three slightly changing frames. | [tests/delta/refresh/0028_none_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0028_none_gpu_off_refresh_t0.t), [tests/delta/refresh/0029_none_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0029_none_gpu_auto_refresh_t0.t), [tests/delta/refresh/0030_atkinson_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0030_atkinson_gpu_off_refresh_t0.t), [tests/delta/refresh/0031_atkinson_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0031_atkinson_gpu_auto_refresh_t0.t), [tests/delta/refresh/0032_fs_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0032_fs_gpu_off_refresh_t0.t), [tests/delta/refresh/0033_fs_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0033_fs_gpu_auto_refresh_t0.t), [tests/delta/refresh/0034_fs_serpentine_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0034_fs_serpentine_gpu_off_refresh_t0.t), [tests/delta/refresh/0035_fs_serpentine_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0035_fs_serpentine_gpu_auto_refresh_t0.t), [tests/delta/refresh/0036_jajuni_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0036_jajuni_gpu_off_refresh_t0.t), [tests/delta/refresh/0037_jajuni_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0037_jajuni_gpu_auto_refresh_t0.t), [tests/delta/refresh/0038_stucki_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0038_stucki_gpu_off_refresh_t0.t), [tests/delta/refresh/0039_stucki_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0039_stucki_gpu_auto_refresh_t0.t), [tests/delta/refresh/0040_burkes_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0040_burkes_gpu_off_refresh_t0.t), [tests/delta/refresh/0041_burkes_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0041_burkes_gpu_auto_refresh_t0.t), [tests/delta/refresh/0042_sierra1_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0042_sierra1_gpu_off_refresh_t0.t), [tests/delta/refresh/0043_sierra1_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0043_sierra1_gpu_auto_refresh_t0.t), [tests/delta/refresh/0044_sierra2_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0044_sierra2_gpu_off_refresh_t0.t), [tests/delta/refresh/0045_sierra2_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0045_sierra2_gpu_auto_refresh_t0.t), [tests/delta/refresh/0046_sierra3_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0046_sierra3_gpu_off_refresh_t0.t), [tests/delta/refresh/0047_sierra3_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0047_sierra3_gpu_auto_refresh_t0.t), [tests/delta/refresh/0048_a_dither_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0048_a_dither_gpu_off_refresh_t0.t), [tests/delta/refresh/0049_a_dither_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0049_a_dither_gpu_auto_refresh_t0.t), [tests/delta/refresh/0050_x_dither_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0050_x_dither_gpu_off_refresh_t0.t), [tests/delta/refresh/0051_x_dither_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0051_x_dither_gpu_auto_refresh_t0.t), [tests/delta/refresh/0052_bluenoise_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0052_bluenoise_gpu_off_refresh_t0.t), [tests/delta/refresh/0053_bluenoise_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0053_bluenoise_gpu_auto_refresh_t0.t), [tests/delta/refresh/0054_lso2_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0054_lso2_gpu_off_refresh_t0.t), [tests/delta/refresh/0055_lso2_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0055_lso2_gpu_auto_refresh_t0.t), [tests/delta/refresh/0056_lso2_raster_gpu_off_refresh_t0.t](../../../tests/delta/refresh/0056_lso2_raster_gpu_off_refresh_t0.t), [tests/delta/refresh/0057_lso2_raster_gpu_auto_refresh_t0.t](../../../tests/delta/refresh/0057_lso2_raster_gpu_auto_refresh_t0.t) |
| D6-289 | Latest-palette playback retains the same frame-count and emitted-history assertions. | [tests/delta/refresh/0010_latest_playback.t](../../../tests/delta/refresh/0010_latest_playback.t) |
| DRP-01 | A partial direct encode uses absolute blue-noise phases and preserves the canvas outside its damage. | [tests/delta/refresh/0011_partial_direct.t](../../../tests/delta/refresh/0011_partial_direct.t) |
| DRP-02 | Ahead playback retains partial refresh placement and deadline selection. | [tests/delta/refresh/0012_partial_ahead.t](../../../tests/delta/refresh/0012_partial_ahead.t) |
| DRP-03 | Latest-palette playback retains partial refresh placement and deadline selection. | [tests/delta/refresh/0013_partial_latest.t](../../../tests/delta/refresh/0013_partial_latest.t) |
| DRP-04 | Changing a rectangle x origin reevaluates that rectangle at T0. | [tests/delta/refresh/0014_partial_move_x.t](../../../tests/delta/refresh/0014_partial_move_x.t) |
| DRP-05 | Changing a rectangle width reevaluates that rectangle at T0. | [tests/delta/refresh/0015_partial_resize.t](../../../tests/delta/refresh/0015_partial_resize.t) |
| DRP-06 | Changing a rectangle y origin reevaluates that rectangle at T0. | [tests/delta/refresh/0016_partial_move_y.t](../../../tests/delta/refresh/0016_partial_move_y.t) |
| DRP-07 | A failed partial output invalidates the refresh schedule. | [tests/delta/refresh/0017_partial_output_failure.t](../../../tests/delta/refresh/0017_partial_output_failure.t) |
| DRP-08 | An out-of-plane refresh rectangle is rejected before output. | [tests/delta/refresh/0018_partial_out_of_bounds.t](../../../tests/delta/refresh/0018_partial_out_of_bounds.t) |
| DRP-09 | Partial refresh rejects transparent holes before output. | [tests/delta/refresh/0019_partial_alpha_rejected.t](../../../tests/delta/refresh/0019_partial_alpha_rejected.t) |
| DRP-10 | Returning to an earlier rectangle cannot consume its absent deadlines. | [tests/delta/refresh/0020_partial_return.t](../../../tests/delta/refresh/0020_partial_return.t) |
| DRP-11 | Changing rectangle height reevaluates its pixels at T0. | [tests/delta/refresh/0021_partial_height.t](../../../tests/delta/refresh/0021_partial_height.t) |
| DGR-01 | Direct GPU rectangle indexes match exhaustive CPU lookup. | [tests/delta/gpu-rectangle/0001_direct.t](../../../tests/delta/gpu-rectangle/0001_direct.t) |
| DGR-02 | GPU rectangle indexes match the bounded CPU byte Eytzinger policy. | [tests/delta/gpu-rectangle/0002_eytzinger.t](../../../tests/delta/gpu-rectangle/0002_eytzinger.t) |
| DGR-03 | Blockcull GPU rectangle indexes match exhaustive CPU lookup. | [tests/delta/gpu-rectangle/0003_blockcull.t](../../../tests/delta/gpu-rectangle/0003_blockcull.t) |
| DGR-04 | Gridlut GPU rectangle indexes match exhaustive CPU lookup. | [tests/delta/gpu-rectangle/0004_gridlut.t](../../../tests/delta/gpu-rectangle/0004_gridlut.t) |
| DGR-05 | Ordered GPU rectangle indexes match exhaustive CPU lookup. | [tests/delta/gpu-rectangle/0005_ordered.t](../../../tests/delta/gpu-rectangle/0005_ordered.t) |
| DGR-06 | Ordered GPU A-dither rectangle indexes match CPU output. | [tests/delta/gpu-rectangle/0006_arithmetic_a.t](../../../tests/delta/gpu-rectangle/0006_arithmetic_a.t) |
| DGR-07 | Ordered GPU X-dither rectangle indexes match CPU output. | [tests/delta/gpu-rectangle/0007_arithmetic_x.t](../../../tests/delta/gpu-rectangle/0007_arithmetic_x.t) |
| DGR-08 | Ordered GPU blue-noise rectangle indexes match CPU output. | [tests/delta/gpu-rectangle/0008_bluenoise.t](../../../tests/delta/gpu-rectangle/0008_bluenoise.t) |
| DGR-09 | GPU rectangle omission masks match the CPU mask, including invalid retained pixels. | [tests/delta/gpu-rectangle/0009_skip_mask.t](../../../tests/delta/gpu-rectangle/0009_skip_mask.t) |
| DGR-10 | CPU-owned retained RGB upload contains exactly three bytes per rectangle pixel. | [tests/delta/gpu-rectangle/0010_rgb_upload.t](../../../tests/delta/gpu-rectangle/0010_rgb_upload.t) |
| DGR-11 | CPU-owned retained validity upload contains exactly one byte per rectangle pixel. | [tests/delta/gpu-rectangle/0011_valid_upload.t](../../../tests/delta/gpu-rectangle/0011_valid_upload.t) |
| DGR-18 | An omitted validity mask treats the retained rectangle as known, matching CPU indexes. | [tests/delta/gpu-rectangle/0018_no_valid_mask.t](../../../tests/delta/gpu-rectangle/0018_no_valid_mask.t) |
| DGR-19 | AUTO declines a rectangle below its population cutoff even when its retained canvas is larger. | [tests/delta/gpu-rectangle/0019_auto_rectangle_cutoff.t](../../../tests/delta/gpu-rectangle/0019_auto_rectangle_cutoff.t) |
| DGR-20 | A full-width rectangle below the canvas origin uses the contiguous upload path with CPU-equivalent indexes. | [tests/delta/gpu-rectangle/0020_full_width_offset.t](../../../tests/delta/gpu-rectangle/0020_full_width_offset.t) |
| DGR-25 | Forced GPU direct refresh preserves the expected absolute-phase retained canvas. | [tests/delta/refresh/0022_gpu_direct.t](../../../tests/delta/refresh/0022_gpu_direct.t) |
| DGR-26 | Forced GPU ahead playback preserves the expected partial refresh canvas. | [tests/delta/refresh/0023_gpu_ahead.t](../../../tests/delta/refresh/0023_gpu_ahead.t) |
| DGR-27 | Forced GPU latest-palette playback preserves partial refresh placement and deadline selection. | [tests/delta/refresh/0024_gpu_latest.t](../../../tests/delta/refresh/0024_gpu_latest.t) |
| DGR-28 | Moving a GPU rectangle reevaluates the new region at T0 and preserves the remaining canvas. | [tests/delta/refresh/0025_gpu_move.t](../../../tests/delta/refresh/0025_gpu_move.t) |
| DGR-29 | Failed GPU rectangle output invalidates the tentative refresh schedule. | [tests/delta/refresh/0026_gpu_failure.t](../../../tests/delta/refresh/0026_gpu_failure.t) |
| DGR-30 | Returning to an earlier GPU rectangle reevaluates it without consuming absent deadlines. | [tests/delta/refresh/0027_gpu_return.t](../../../tests/delta/refresh/0027_gpu_return.t) |
| D6-01 | No history keeps on the first opaque frame; repeats keep pixels; a moving rectangle keeps some overlap without keeping the entire new rectangle; invalidation and a full/delta transition force no history keeps; rejected full suboptions preserve state. | [tests/delta/comparison/0001_filter_encode_6delta_plane.t](../../../tests/delta/comparison/0001_filter_encode_6delta_plane.t) |
| D6-02 | Repeated content can produce keeps at threshold zero. | [tests/delta/comparison/0002_filter_encode_6delta_keycolor.t](../../../tests/delta/comparison/0002_filter_encode_6delta_keycolor.t) |
| D6-03 | CLI threshold 8 is accepted; 256, -1, and nonnumeric input are rejected; `skip` is accepted. | [tests/delta/comparison/0018_update_delta_threshold_cli_range.t](../../../tests/delta/comparison/0018_update_delta_threshold_cli_range.t) |
| D6-04 | `diffuse` and `skip` are accepted; `carry` is rejected. | [tests/cli/output-options/0009_option_matching_update_delta_error_choice.t](../../../tests/cli/output-options/0009_option_matching_update_delta_error_choice.t) |
| D6-05 | Threshold 32 supplied through the environment produces the same animation bytes as `-Z delta:threshold=32` for the fixture. | [tests/cli/output-options/0011_update_delta_threshold_environment_cli_equivalence.t](../../../tests/cli/output-options/0011_update_delta_threshold_environment_cli_equivalence.t) |
| D6-06 | Environment `skip` produces the same animation bytes as `-Z delta:error=skip` for the fixture. | [tests/cli/output-options/0012_update_delta_error_environment_cli_equivalence.t](../../../tests/cli/output-options/0012_update_delta_error_environment_cli_equivalence.t) |
| D6-07 | Default `auto` requests `P2=1` with 6delta. | [tests/delta/comparison/0019_6delta_auto_policy_selects_keep.t](../../../tests/delta/comparison/0019_6delta_auto_policy_selects_keep.t) |
| D6-08 | Explicit `clear` conflicts with 6delta and reports the alpha-policy requirement. | [tests/delta/comparison/0020_6delta_explicit_alpha_policy_conflict.t](../../../tests/delta/comparison/0020_6delta_explicit_alpha_policy_conflict.t) |
| D6-09 | Explicit `composite` conflicts with 6delta and reports the alpha-policy requirement. | [tests/delta/comparison/0021_6delta_composite_policy_conflict.t](../../../tests/delta/comparison/0021_6delta_composite_policy_conflict.t) |
| D6-10 | LSO2 selects the keep index at threshold zero and propagates retained-color error to the next sample. | [tests/delta/comparison/0003_filter_dither_6delta_lso2.t](../../../tests/delta/comparison/0003_filter_dither_6delta_lso2.t) |
| D6-11 | Jarvis, Judice & Ninke applies the same keep/error observation. | [tests/delta/comparison/0004_filter_dither_6delta_jajuni.t](../../../tests/delta/comparison/0004_filter_dither_6delta_jajuni.t) |
| D6-12 | Stucki applies the same keep/error observation. | [tests/delta/comparison/0005_filter_dither_6delta_stucki.t](../../../tests/delta/comparison/0005_filter_dither_6delta_stucki.t) |
| D6-13 | Burkes applies the same keep/error observation. | [tests/delta/comparison/0006_filter_dither_6delta_burkes.t](../../../tests/delta/comparison/0006_filter_dither_6delta_burkes.t) |
| D6-14 | Sierra Lite applies the same keep/error observation. | [tests/delta/comparison/0007_filter_dither_6delta_sierra1.t](../../../tests/delta/comparison/0007_filter_dither_6delta_sierra1.t) |
| D6-15 | Sierra Two-row applies the same keep/error observation. | [tests/delta/comparison/0008_filter_dither_6delta_sierra2.t](../../../tests/delta/comparison/0008_filter_dither_6delta_sierra2.t) |
| D6-16 | Sierra-3 applies the same keep/error observation. | [tests/delta/comparison/0009_filter_dither_6delta_sierra3.t](../../../tests/delta/comparison/0009_filter_dither_6delta_sierra3.t) |
| D6-17 | A-dither records a keep index and mask when retained RGB beats its perturbed palette choice. | [tests/delta/comparison/0010_filter_dither_6delta_a_dither.t](../../../tests/delta/comparison/0010_filter_dither_6delta_a_dither.t) |
| D6-18 | X-dither records the corresponding keep index and mask. | [tests/delta/comparison/0011_filter_dither_6delta_x_dither.t](../../../tests/delta/comparison/0011_filter_dither_6delta_x_dither.t) |
| D6-19 | CPU blue noise records the corresponding keep index and mask. | [tests/delta/comparison/0012_filter_dither_6delta_bluenoise.t](../../../tests/delta/comparison/0012_filter_dither_6delta_bluenoise.t) |
| D6-20 | `skip` leaves the following sample unchanged by a kept pixel for Jajuni, Stucki, Burkes, and the three Sierra policies. | [tests/delta/comparison/0014_filter_dither_6delta_diffusion_skip.t](../../../tests/delta/comparison/0014_filter_dither_6delta_diffusion_skip.t) |
| D6-21 | High-level forced GPU blue noise attaches an exact-size retained plane and returns the expected keep index/mask; requires a GPU-capable build and device. | [tests/delta/comparison/0016_filter_dither_6delta_bluenoise_gpu_exact_plane.t](../../../tests/delta/comparison/0016_filter_dither_6delta_bluenoise_gpu_exact_plane.t) |
| D6-22 | Forced legacy GPU blue-noise application keeps against the declared offset retained pixel. | [tests/delta/comparison/0017_filter_dither_6delta_bluenoise_gpu_partial_plane.t](../../../tests/delta/comparison/0017_filter_dither_6delta_bluenoise_gpu_partial_plane.t) |
| D6-24 | Environment tuning alone does not enable delta; explicit suffixes override it; repeated delta resets tuning; invalid arguments preserve parameters; invalid base environment falls back to full. | [tests/encoder/pipeline/0039_filter_encode_accumulation_buffer.t](../../../tests/encoder/pipeline/0039_filter_encode_accumulation_buffer.t) |
| D6-25 | Extended float centroids remain unrounded; first/repeated/invalidated frames respectively paint, keep and repaint; changed content then repaints, with retained RGB matching decoded RGB101. | [tests/delta/palette/0001_delta_float_centroid.t](../../../tests/delta/palette/0001_delta_float_centroid.t) |
| D6-26 | A genuinely byte-eligible no-dither request retains its byte route and the same retained-plane lifecycle. | [tests/delta/palette/0002_delta_byte_control.t](../../../tests/delta/palette/0002_delta_byte_control.t) |
| D6-27 | Moving four-pixel updates on a six-pixel plane keep only the two-pixel overlap; invalidation leaves untouched positions invalid. | [tests/delta/output-representation/0001_delta_plane_origin.t](../../../tests/delta/output-representation/0001_delta_plane_origin.t) |
| D6-28 | Source-mask holes remain unpainted and invalid while visible pixels participate in native delta. | [tests/delta/output-representation/0002_delta_source_mask.t](../../../tests/delta/output-representation/0002_delta_source_mask.t) |
| D6-29 | Observed multiworker dispatch encodes a 25-row image with a partial final band; repeated pixels keep and invalidation repaints. | [tests/delta/palette/0003_delta_parallel_rows.t](../../../tests/delta/palette/0003_delta_parallel_rows.t) |
| D6-30 | FS native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0031_delta_residual_fs.t](../../../tests/delta/residual/0031_delta_residual_fs.t) |
| D6-31 | ATKINSON native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0032_delta_residual_atkinson.t](../../../tests/delta/residual/0032_delta_residual_atkinson.t) |
| D6-32 | JAJUNI native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0033_delta_residual_jajuni.t](../../../tests/delta/residual/0033_delta_residual_jajuni.t) |
| D6-33 | STUCKI native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0034_delta_residual_stucki.t](../../../tests/delta/residual/0034_delta_residual_stucki.t) |
| D6-34 | BURKES native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0035_delta_residual_burkes.t](../../../tests/delta/residual/0035_delta_residual_burkes.t) |
| D6-35 | SIERRA1 native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0036_delta_residual_sierra1.t](../../../tests/delta/residual/0036_delta_residual_sierra1.t) |
| D6-36 | SIERRA2 native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0037_delta_residual_sierra2.t](../../../tests/delta/residual/0037_delta_residual_sierra2.t) |
| D6-37 | SIERRA3 native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0038_delta_residual_sierra3.t](../../../tests/delta/residual/0038_delta_residual_sierra3.t) |
| D6-38 | LSO2 native float diffusion uses the retained color residual; `skip` leaves the following sample unchanged. | [tests/delta/residual/0039_delta_residual_lso2.t](../../../tests/delta/residual/0039_delta_residual_lso2.t) |
| D6-39 | A signed sample distinguishes thresholds 1 and 2 without intermediate clipping; the retained normalized value has an explicit tolerance. | [tests/delta/palette/0004_delta_signed_threshold.t](../../../tests/delta/palette/0004_delta_signed_threshold.t) |
| D6-40 | P3 OR delta rejects before output; the same encoder can recover with ordinary RGB serialization. | [tests/delta/output-representation/0003_delta_p3_or_recovery.t](../../../tests/delta/output-representation/0003_delta_p3_or_recovery.t) |
| D6-41 | AUTO and every admitted spatial method reach native delta through the high-level encoder, retaining the working centroid and repeated-frame wire colors. | [tests/delta/palette/0005_delta_spatial_dispatch.t](../../../tests/delta/palette/0005_delta_spatial_dispatch.t) |
| D6-42 | a: Original-source fidelity and threshold decisions differ from the biased query; invalid history and disabled delta paint normally, and the source is unchanged. | [tests/delta/palette/0006_delta_a_source.t](../../../tests/delta/palette/0006_delta_a_source.t) |
| D6-43 | x: Original-source fidelity and threshold decisions differ from the biased query; invalid history and disabled delta paint normally, and the source is unchanged. | [tests/delta/palette/0007_delta_x_source.t](../../../tests/delta/palette/0007_delta_x_source.t) |
| D6-44 | blue: Original-source fidelity and threshold decisions differ from the biased query; invalid history and disabled delta paint normally, and the source is unchanged. | [tests/delta/palette/0008_delta_blue_source.t](../../../tests/delta/palette/0008_delta_blue_source.t) |
| D6-45 | a: Native float first/repeated/invalidated/changed frames preserve exact emitted colors, with shifted origins and source-mask holes. | [tests/delta/palette/0009_delta_a_frames.t](../../../tests/delta/palette/0009_delta_a_frames.t) |
| D6-46 | x: Native float first/repeated/invalidated/changed frames preserve exact emitted colors, with shifted origins and source-mask holes. | [tests/delta/palette/0010_delta_x_frames.t](../../../tests/delta/palette/0010_delta_x_frames.t) |
| D6-47 | blue: Native float first/repeated/invalidated/changed frames preserve exact emitted colors, with shifted origins and source-mask holes. | [tests/delta/palette/0011_delta_blue_frames.t](../../../tests/delta/palette/0011_delta_blue_frames.t) |
| D6-48 | a: Multiworker serialization preserves the native centroid and retained-plane lifecycle across full and partial bands. | [tests/delta/palette/0012_delta_a_workers.t](../../../tests/delta/palette/0012_delta_a_workers.t) |
| D6-49 | x: Multiworker serialization preserves the native centroid and retained-plane lifecycle across full and partial bands. | [tests/delta/palette/0013_delta_x_workers.t](../../../tests/delta/palette/0013_delta_x_workers.t) |
| D6-50 | blue: Multiworker serialization preserves the native centroid and retained-plane lifecycle across full and partial bands. | [tests/delta/palette/0014_delta_blue_workers.t](../../../tests/delta/palette/0014_delta_blue_workers.t) |
| D6-51 | a: A byte-eligible positional request retains its byte route and emitted-color lifecycle. | [tests/delta/palette/0015_delta_a_byte.t](../../../tests/delta/palette/0015_delta_a_byte.t) |
| D6-52 | x: A byte-eligible positional request retains its byte route and emitted-color lifecycle. | [tests/delta/palette/0016_delta_x_byte.t](../../../tests/delta/palette/0016_delta_x_byte.t) |
| D6-53 | blue: A byte-eligible positional request retains its byte route and emitted-color lifecycle. | [tests/delta/palette/0017_delta_blue_byte.t](../../../tests/delta/palette/0017_delta_blue_byte.t) |
| D6-54 | a: Absolute band and plane origins, warmup/result-mask fences, invalid history and source-mask priority agree in raster and serpentine scans. | [tests/delta/palette/0018_delta_a_band.t](../../../tests/delta/palette/0018_delta_a_band.t) |
| D6-55 | x: Absolute band and plane origins, warmup/result-mask fences, invalid history and source-mask priority agree in raster and serpentine scans. | [tests/delta/palette/0019_delta_x_band.t](../../../tests/delta/palette/0019_delta_x_band.t) |
| D6-56 | blue: Absolute band and plane origins, warmup/result-mask fences, invalid history and source-mask priority agree in raster and serpentine scans. | [tests/delta/palette/0020_delta_blue_band.t](../../../tests/delta/palette/0020_delta_blue_band.t) |
| D6-57 | Built-in gray8 retains all 256 working entries and exact wire colors through repeat, invalidation, changed content and full/delta transitions. | [tests/delta/palette/0021_delta_builtin_slots.t](../../../tests/delta/palette/0021_delta_builtin_slots.t) |
| D6-58 | A 256-entry PAL retains every entry through the same native lifecycle. | [tests/delta/palette/0022_delta_map_slots.t](../../../tests/delta/palette/0022_delta_map_slots.t) |
| D6-59 | Duplicate and unused PAL entries retain their positions and values. | [tests/delta/palette/0023_delta_map_duplicates.t](../../../tests/delta/palette/0023_delta_map_duplicates.t) |
| D6-60 | Source-mask holes move independently of keeps; real index zero remains paintable. | [tests/delta/palette/0024_delta_builtin_mask.t](../../../tests/delta/palette/0024_delta_builtin_mask.t) |
| D6-61 | Full-size fixed maps combine source holes and delta keeps without taking a color slot. | [tests/delta/palette/0025_delta_map_mask.t](../../../tests/delta/palette/0025_delta_map_mask.t) |
| D6-62 | Overlapping updates use retained-plane coordinates and repaint invalid regions. | [tests/delta/palette/0026_delta_builtin_origin.t](../../../tests/delta/palette/0026_delta_builtin_origin.t) |
| D6-63 | Mapfile updates preserve the same shifted-plane lifecycle. | [tests/delta/palette/0027_delta_map_origin.t](../../../tests/delta/palette/0027_delta_map_origin.t) |
| D6-64 | Observed multiworker encoding preserves full-table keeps across six-row bands and a partial final band. | [tests/delta/palette/0028_delta_builtin_workers.t](../../../tests/delta/palette/0028_delta_builtin_workers.t) |
| D6-65 | Parallel mapfile delta consumes the shared result mask. | [tests/delta/palette/0029_delta_map_workers.t](../../../tests/delta/palette/0029_delta_map_workers.t) |
| D6-66 | Animation reuses fixed source/application state while retaining valid delta history. | [tests/delta/palette/0030_delta_builtin_animation.t](../../../tests/delta/palette/0030_delta_builtin_animation.t) |
| D6-67 | Animation reuses the mapfile application and its unchanged palette. | [tests/delta/palette/0031_delta_map_animation.t](../../../tests/delta/palette/0031_delta_map_animation.t) |
| D6-68 | A byte-eligible fixed table keeps its byte route and repaint behavior while recording wire-rounded history. | [tests/delta/palette/0032_delta_builtin_byte.t](../../../tests/delta/palette/0032_delta_builtin_byte.t) |
| D6-69 | A byte-eligible map keeps its byte route and repaint behavior while recording wire-rounded history. | [tests/delta/palette/0033_delta_map_byte.t](../../../tests/delta/palette/0033_delta_map_byte.t) |
| D6-70 | Native/byte/native transitions preserve valid wire history without explicit invalidation. | [tests/delta/palette/0034_delta_builtin_reuse.t](../../../tests/delta/palette/0034_delta_builtin_reuse.t) |
| D6-71 | Mapfile application transitions retain independent source ownership and wire history without invalidation. | [tests/delta/palette/0035_delta_map_reuse.t](../../../tests/delta/palette/0035_delta_map_reuse.t) |
| D6-72 | Retaining a color outside the new fixed table diffuses its residual and paints black index zero next to an omission. | [tests/delta/palette/0036_delta_fixed_fs_diffuse.t](../../../tests/delta/palette/0036_delta_fixed_fs_diffuse.t) |
| D6-73 | Skipping the retained-color residual paints white at the following sample. | [tests/delta/palette/0037_delta_fixed_fs_skip.t](../../../tests/delta/palette/0037_delta_fixed_fs_skip.t) |
| D6-74 | Mask allocation failure, disabled capture and missing history expose no stale active mask; retry and same-size reuse succeed. | [tests/delta/commit/0001_delta_fixed_mask_failure.t](../../../tests/delta/commit/0001_delta_fixed_mask_failure.t) |
| D6-75 | Image-map construction retains all 256 grayscale colors independently of active display history. | [tests/delta/palette/0038_delta_image_map_capacity.t](../../../tests/delta/palette/0038_delta_image_map_capacity.t) |
| D6-76 | Byte built-in tables record exact emitted RGB across parallel bands. | [tests/delta/palette/0039_delta_byte_workers.t](../../../tests/delta/palette/0039_delta_byte_workers.t) |
| D6-77 | Byte mapfile tables record the same wire-rounded parallel history. | [tests/delta/palette/0040_delta_byte_map_workers.t](../../../tests/delta/palette/0040_delta_byte_map_workers.t) |
| D6-78 | Capture follows float-backed percentage serialization and preserves the original palette. | [tests/delta/output-representation/0004_delta_wire_float_palette.t](../../../tests/delta/output-representation/0004_delta_wire_float_palette.t) |
| D6-79 | Disabled RGB capture creates no retained-RGB allocation and does not alter wire output. | [tests/delta/output-representation/0005_delta_wire_disabled.t](../../../tests/delta/output-representation/0005_delta_wire_disabled.t) |
| D6-80 | Generated byte palettes record the independently specified RGB101 expansion. | [tests/delta/output-representation/0006_delta_wire_generated.t](../../../tests/delta/output-representation/0006_delta_wire_generated.t) |
| D6-81 | Generated byte palettes use that same capture rule in the producer/writer pipeline. | [tests/delta/output-representation/0007_delta_wire_generated_workers.t](../../../tests/delta/output-representation/0007_delta_wire_generated_workers.t) |
| D6-82 | Byte none retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0041_delta_byte_none_keep.t](../../../tests/delta/palette/0041_delta_byte_none_keep.t) |
| D6-83 | Byte fs retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0042_delta_byte_fs_keep.t](../../../tests/delta/palette/0042_delta_byte_fs_keep.t) |
| D6-84 | Byte atkinson retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0043_delta_byte_atkinson_keep.t](../../../tests/delta/palette/0043_delta_byte_atkinson_keep.t) |
| D6-85 | Byte lso2 retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0044_delta_byte_lso2_keep.t](../../../tests/delta/palette/0044_delta_byte_lso2_keep.t) |
| D6-86 | Byte jajuni retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0045_delta_byte_jajuni_keep.t](../../../tests/delta/palette/0045_delta_byte_jajuni_keep.t) |
| D6-87 | Byte stucki retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0046_delta_byte_stucki_keep.t](../../../tests/delta/palette/0046_delta_byte_stucki_keep.t) |
| D6-88 | Byte burkes retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0047_delta_byte_burkes_keep.t](../../../tests/delta/palette/0047_delta_byte_burkes_keep.t) |
| D6-89 | Byte sierra1 retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0048_delta_byte_sierra1_keep.t](../../../tests/delta/palette/0048_delta_byte_sierra1_keep.t) |
| D6-90 | Byte sierra2 retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0049_delta_byte_sierra2_keep.t](../../../tests/delta/palette/0049_delta_byte_sierra2_keep.t) |
| D6-91 | Byte sierra3 retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0050_delta_byte_sierra3_keep.t](../../../tests/delta/palette/0050_delta_byte_sierra3_keep.t) |
| D6-92 | Byte a-dither retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0051_delta_byte_a_dither_keep.t](../../../tests/delta/palette/0051_delta_byte_a_dither_keep.t) |
| D6-93 | Byte x-dither retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0052_delta_byte_x_dither_keep.t](../../../tests/delta/palette/0052_delta_byte_x_dither_keep.t) |
| D6-94 | Byte bluenoise-dither retains the selected wire-color tie without changing the working palette. | [tests/delta/palette/0053_delta_byte_bluenoise_dither_keep.t](../../../tests/delta/palette/0053_delta_byte_bluenoise_dither_keep.t) |
| D6-95 | Byte comparison uses exact emitted candidates, preserves the query, rejects worse history and leaves standalone comparison unchanged. | [tests/delta/palette/0054_delta_byte_compare.t](../../../tests/delta/palette/0054_delta_byte_compare.t) |
| D6-96 | RGB/HLS byte syntax reuse preserves projected keeps; failure recovery clears the call hints. | [tests/delta/palette/0055_delta_byte_syntax_reuse.t](../../../tests/delta/palette/0055_delta_byte_syntax_reuse.t) |
| D6-97 | The or boundary does not acquire byte wire comparison; dither reuse and failure recovery clear the call hint. | [tests/delta/palette/0056_delta_byte_scope_or.t](../../../tests/delta/palette/0056_delta_byte_scope_or.t) |
| D6-98 | The body boundary does not acquire byte wire comparison; dither reuse and failure recovery clear the call hint. | [tests/delta/palette/0057_delta_byte_scope_body.t](../../../tests/delta/palette/0057_delta_byte_scope_body.t) |
| D6-99 | The source boundary does not acquire byte wire comparison; dither reuse and failure recovery clear the call hint. | [tests/delta/palette/0058_delta_byte_scope_source.t](../../../tests/delta/palette/0058_delta_byte_scope_source.t) |
| D6-100 | The output boundary does not acquire byte wire comparison; dither reuse and failure recovery clear the call hint. | [tests/delta/palette/0059_delta_byte_scope_output.t](../../../tests/delta/palette/0059_delta_byte_scope_output.t) |
| D6-101 | The float boundary does not acquire byte wire comparison; dither reuse and failure recovery clear the call hint. | [tests/delta/palette/0060_delta_byte_scope_float.t](../../../tests/delta/palette/0060_delta_byte_scope_float.t) |
| D6-102 | Generated byte frames paint, omit an identical frame, and repaint changed black content in serial output. | [tests/delta/palette/0061_delta_byte_repeat.t](../../../tests/delta/palette/0061_delta_byte_repeat.t) |
| D6-103 | Generated byte frames paint, omit an identical frame, and repaint changed black content through actual parallel serialization. | [tests/delta/palette/0062_delta_byte_repeat_workers.t](../../../tests/delta/palette/0062_delta_byte_repeat_workers.t) |
| D6-104 | Every byte candidate maps to the exact RGB101 expansion, checked by an independent nearest-grid enumeration and both comparison endpoints. | [tests/delta/palette/0063_delta_byte_grid.t](../../../tests/delta/palette/0063_delta_byte_grid.t) |
| D6-105 | Linear workspace keeps extended centroids and the paint/keep/invalidate/change lifecycle. | [tests/delta/palette/0064_delta_linear_frames.t](../../../tests/delta/palette/0064_delta_linear_frames.t) |
| D6-106 | Oklab FS retains the same wire-history lifecycle and unrounded chromatic centroids. | [tests/delta/palette/0065_delta_oklab_frames.t](../../../tests/delta/palette/0065_delta_oklab_frames.t) |
| D6-107 | CIELAB LSO2 retains the same wire-history lifecycle and unrounded chromatic centroids. | [tests/delta/palette/0066_delta_cielab_frames.t](../../../tests/delta/palette/0066_delta_cielab_frames.t) |
| D6-108 | DIN99d positional delta preserves extended centroids and the paint/keep/invalidate/change lifecycle. | [tests/delta/palette/0067_delta_din99d_frames.t](../../../tests/delta/palette/0067_delta_din99d_frames.t) |
| D6-109 | Linear FS transforms retained colors before diffusing their residual. | [tests/delta/palette/0068_delta_linear_diffuse.t](../../../tests/delta/palette/0068_delta_linear_diffuse.t) |
| D6-110 | Linear FS skip suppresses the retained-color residual. | [tests/delta/palette/0069_delta_linear_skip.t](../../../tests/delta/palette/0069_delta_linear_skip.t) |
| D6-111 | Linear working values use gamma comparison and threshold units; retained residuals use linear coordinates. | [tests/delta/palette/0070_delta_linear_compare.t](../../../tests/delta/palette/0070_delta_linear_compare.t) |
| D6-112 | Oklab working values use gamma comparison and threshold units; retained residuals use Oklab coordinates. | [tests/delta/palette/0071_delta_oklab_compare.t](../../../tests/delta/palette/0071_delta_oklab_compare.t) |
| D6-113 | CIELAB working values use gamma comparison and threshold units; retained residuals use CIELAB coordinates. | [tests/delta/palette/0072_delta_cielab_compare.t](../../../tests/delta/palette/0072_delta_cielab_compare.t) |
| D6-114 | DIN99d working values use gamma comparison and threshold units; retained residuals use DIN99d coordinates. | [tests/delta/palette/0073_delta_din99d_compare.t](../../../tests/delta/palette/0073_delta_din99d_compare.t) |
| D6-115 | A negative linear query remains extended through the gamma threshold comparison. | [tests/delta/palette/0074_delta_linear_extended.t](../../../tests/delta/palette/0074_delta_linear_extended.t) |
| D6-116 | Fixed-palette workspace changes preserve history and distinguish painted black index zero from omission. | [tests/delta/commit/0002_delta_workspace_fixed.t](../../../tests/delta/commit/0002_delta_workspace_fixed.t) |
| D6-117 | The same fixed-palette workspace changes preserve omission through actual parallel output. | [tests/delta/commit/0003_delta_workspace_workers.t](../../../tests/delta/commit/0003_delta_workspace_workers.t) |
| D6-118 | CIELAB generated-palette delta preserves source-mask holes and history validity. | [tests/delta/commit/0004_delta_workspace_mask.t](../../../tests/delta/commit/0004_delta_workspace_mask.t) |
| D6-119 | DIN99d delta respects plane origins and explicit invalidation. | [tests/delta/commit/0005_delta_workspace_origin.t](../../../tests/delta/commit/0005_delta_workspace_origin.t) |
| D6-120 | Linear generated delta preserves partial bands through actual worker output. | [tests/delta/commit/0006_delta_workspace_bands.t](../../../tests/delta/commit/0006_delta_workspace_bands.t) |
| D6-121 | A nonrepresentable DIN99d inverse declines the keep without recording a result bit. | [tests/delta/commit/0007_delta_workspace_domain.t](../../../tests/delta/commit/0007_delta_workspace_domain.t) |
| D6-122 | Delta without the RGB101 wire palette never takes the float keep path or acquires transformed-workspace semantics. | [tests/delta/commit/0008_delta_workspace_legacy.t](../../../tests/delta/commit/0008_delta_workspace_legacy.t) |
| D6-123 | A virtual DIN99d `(0,1,-1)` query rejects pale retained `(247,245,209)` in favor of black despite the inverse gamma distance. | [tests/delta/output-representation/0008_delta_virtual_guard.t](../../../tests/delta/output-representation/0008_delta_virtual_guard.t) |
| D6-124 | FS applies the same virtual-color guard and emits black instead of the keep index. | [tests/delta/output-representation/0009_delta_virtual_fs.t](../../../tests/delta/output-representation/0009_delta_virtual_fs.t) |
| D6-125 | Independently derived P3/sRGB gamma transforms preserve extended coordinates. | [tests/delta/palette/0075_delta_p3_gamma_transform.t](../../../tests/delta/palette/0075_delta_p3_gamma_transform.t) |
| D6-126 | Independent P3/linear transforms preserve negative and over-one components. | [tests/delta/palette/0076_delta_p3_linear_transform.t](../../../tests/delta/palette/0076_delta_p3_linear_transform.t) |
| D6-127 | Independent P3/Oklab transforms match normalized coordinates. | [tests/delta/palette/0077_delta_p3_oklab_transform.t](../../../tests/delta/palette/0077_delta_p3_oklab_transform.t) |
| D6-128 | Independent P3/CIELAB transforms match normalized coordinates. | [tests/delta/palette/0078_delta_p3_cielab_transform.t](../../../tests/delta/palette/0078_delta_p3_cielab_transform.t) |
| D6-129 | Independent P3/DIN99d transforms match normalized coordinates. | [tests/delta/palette/0079_delta_p3_din99d_transform.t](../../../tests/delta/palette/0079_delta_p3_din99d_transform.t) |
| D6-130 | P3 output threshold uses device coordinates without clipping the query. | [tests/delta/palette/0080_delta_p3_threshold.t](../../../tests/delta/palette/0080_delta_p3_threshold.t) |
| D6-131 | FS diffuses the retained P3 color after converting to linear working units. | [tests/delta/palette/0081_delta_p3_diffuse.t](../../../tests/delta/palette/0081_delta_p3_diffuse.t) |
| D6-132 | Skip omits the retained P3 residual while ordinary selection remains active. | [tests/delta/palette/0082_delta_p3_skip.t](../../../tests/delta/palette/0082_delta_p3_skip.t) |
| D6-133 | Prepared P3 definition ownership and invalidation are local to each palette. | [tests/delta/palette/0083_delta_p3_cache_lifetime.t](../../../tests/delta/palette/0083_delta_p3_cache_lifetime.t) |
| D6-134 | Invalid P3 transforms and rejected preparation preserve published output. | [tests/delta/commit/0009_delta_p3_cache_failure.t](../../../tests/delta/commit/0009_delta_p3_cache_failure.t) |
| D6-135 | Gamma P3 frames paint, retain, change and invalidate independent RGB values. | [tests/delta/palette/0084_delta_p3_gamma_frames.t](../../../tests/delta/palette/0084_delta_p3_gamma_frames.t) |
| D6-136 | Linear P3 frames paint, retain, change and invalidate independent RGB values. | [tests/delta/palette/0085_delta_p3_linear_frames.t](../../../tests/delta/palette/0085_delta_p3_linear_frames.t) |
| D6-137 | Oklab P3 frames paint, retain, change and invalidate independent RGB values. | [tests/delta/palette/0086_delta_p3_oklab_frames.t](../../../tests/delta/palette/0086_delta_p3_oklab_frames.t) |
| D6-138 | CIELAB P3 frames paint, retain, change and invalidate independent RGB values. | [tests/delta/palette/0087_delta_p3_cielab_frames.t](../../../tests/delta/palette/0087_delta_p3_cielab_frames.t) |
| D6-139 | DIN99d P3 frames paint, retain, change and invalidate independent RGB values. | [tests/delta/palette/0088_delta_p3_din99d_frames.t](../../../tests/delta/palette/0088_delta_p3_din99d_frames.t) |
| D6-140 | Actual parallel P3 body dispatch preserves wire colors and retained pixels. | [tests/delta/palette/0089_delta_p3_workers.t](../../../tests/delta/palette/0089_delta_p3_workers.t) |
| D6-141 | sRGB/P3 changes repaint identical numeric black; unchanged and invalid settings preserve history. | [tests/delta/palette/0090_delta_p3_definition_switch.t](../../../tests/delta/palette/0090_delta_p3_definition_switch.t) |
| D6-142 | An explicitly seeded P3 plane retains pixels and follows output-identity changes. | [tests/delta/palette/0091_delta_p3_seed_definition.t](../../../tests/delta/palette/0091_delta_p3_seed_definition.t) |
| D6-143 | Independent linear output inverse preserves extended coordinates. | [tests/delta/palette/0092_delta_linear_output_inverse.t](../../../tests/delta/palette/0092_delta_linear_output_inverse.t) |
| D6-144 | linear output thresholds use destination units and return working residuals. | [tests/delta/palette/0093_delta_linear_output_threshold.t](../../../tests/delta/palette/0093_delta_linear_output_threshold.t) |
| D6-145 | linear output FS propagates retained-color error in gamma working units. | [tests/delta/palette/0094_delta_linear_output_diffuse.t](../../../tests/delta/palette/0094_delta_linear_output_diffuse.t) |
| D6-146 | linear output FS skips retained-color error in gamma working units. | [tests/delta/palette/0095_delta_linear_output_skip.t](../../../tests/delta/palette/0095_delta_linear_output_skip.t) |
| D6-147 | linear output with gamma working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0096_delta_linear_output_gamma_frames.t](../../../tests/delta/palette/0096_delta_linear_output_gamma_frames.t) |
| D6-148 | linear output with linear working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0097_delta_linear_output_linear_frames.t](../../../tests/delta/palette/0097_delta_linear_output_linear_frames.t) |
| D6-149 | linear output with oklab working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0098_delta_linear_output_oklab_frames.t](../../../tests/delta/palette/0098_delta_linear_output_oklab_frames.t) |
| D6-150 | linear output with cielab working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0099_delta_linear_output_cielab_frames.t](../../../tests/delta/palette/0099_delta_linear_output_cielab_frames.t) |
| D6-151 | linear output with din99d working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0100_delta_linear_output_din99d_frames.t](../../../tests/delta/palette/0100_delta_linear_output_din99d_frames.t) |
| D6-152 | linear output preserves retained colors through actual worker dispatch. | [tests/delta/palette/0101_delta_linear_output_workers.t](../../../tests/delta/palette/0101_delta_linear_output_workers.t) |
| D6-153 | A seeded linear surface follows transfer/definition identity across fixed-palette frames. | [tests/delta/palette/0102_delta_linear_output_identity.t](../../../tests/delta/palette/0102_delta_linear_output_identity.t) |
| D6-154 | Independent smptec output inverse preserves extended coordinates. | [tests/delta/palette/0103_delta_smptec_output_inverse.t](../../../tests/delta/palette/0103_delta_smptec_output_inverse.t) |
| D6-155 | smptec output thresholds use destination units and return working residuals. | [tests/delta/palette/0104_delta_smptec_output_threshold.t](../../../tests/delta/palette/0104_delta_smptec_output_threshold.t) |
| D6-156 | smptec output FS propagates retained-color error in gamma working units. | [tests/delta/palette/0105_delta_smptec_output_diffuse.t](../../../tests/delta/palette/0105_delta_smptec_output_diffuse.t) |
| D6-157 | smptec output FS skips retained-color error in gamma working units. | [tests/delta/palette/0106_delta_smptec_output_skip.t](../../../tests/delta/palette/0106_delta_smptec_output_skip.t) |
| D6-158 | smptec output with gamma working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0107_delta_smptec_output_gamma_frames.t](../../../tests/delta/palette/0107_delta_smptec_output_gamma_frames.t) |
| D6-159 | smptec output with linear working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0108_delta_smptec_output_linear_frames.t](../../../tests/delta/palette/0108_delta_smptec_output_linear_frames.t) |
| D6-160 | smptec output with oklab working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0109_delta_smptec_output_oklab_frames.t](../../../tests/delta/palette/0109_delta_smptec_output_oklab_frames.t) |
| D6-161 | smptec output with cielab working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0110_delta_smptec_output_cielab_frames.t](../../../tests/delta/palette/0110_delta_smptec_output_cielab_frames.t) |
| D6-162 | smptec output with din99d working coordinates preserves wire values and paint/keep/change/invalidate state. | [tests/delta/palette/0111_delta_smptec_output_din99d_frames.t](../../../tests/delta/palette/0111_delta_smptec_output_din99d_frames.t) |
| D6-163 | smptec output preserves retained colors through actual worker dispatch. | [tests/delta/palette/0112_delta_smptec_output_workers.t](../../../tests/delta/palette/0112_delta_smptec_output_workers.t) |
| D6-164 | A seeded smptec surface follows transfer/definition identity across fixed-palette frames. | [tests/delta/palette/0113_delta_smptec_output_identity.t](../../../tests/delta/palette/0113_delta_smptec_output_identity.t) |
| D6-165 | Nonfinite/overflow and unsupported output inverses leave the destination unchanged. | [tests/delta/commit/0010_delta_output_inverse_failure.t](../../../tests/delta/commit/0010_delta_output_inverse_failure.t) |
| D6-166 | HLS gamma output in gamma workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0010_delta_hls_gamma_gamma_frames.t](../../../tests/delta/output-representation/0010_delta_hls_gamma_gamma_frames.t) |
| D6-167 | HLS gamma output in linear workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0011_delta_hls_gamma_linear_frames.t](../../../tests/delta/output-representation/0011_delta_hls_gamma_linear_frames.t) |
| D6-168 | HLS gamma output in oklab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0012_delta_hls_gamma_oklab_frames.t](../../../tests/delta/output-representation/0012_delta_hls_gamma_oklab_frames.t) |
| D6-169 | HLS gamma output in cielab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0013_delta_hls_gamma_cielab_frames.t](../../../tests/delta/output-representation/0013_delta_hls_gamma_cielab_frames.t) |
| D6-170 | HLS gamma output in din99d workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0014_delta_hls_gamma_din99d_frames.t](../../../tests/delta/output-representation/0014_delta_hls_gamma_din99d_frames.t) |
| D6-171 | HLS linear output in gamma workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0015_delta_hls_linear_gamma_frames.t](../../../tests/delta/output-representation/0015_delta_hls_linear_gamma_frames.t) |
| D6-172 | HLS linear output in linear workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0016_delta_hls_linear_linear_frames.t](../../../tests/delta/output-representation/0016_delta_hls_linear_linear_frames.t) |
| D6-173 | HLS linear output in oklab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0017_delta_hls_linear_oklab_frames.t](../../../tests/delta/output-representation/0017_delta_hls_linear_oklab_frames.t) |
| D6-174 | HLS linear output in cielab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0018_delta_hls_linear_cielab_frames.t](../../../tests/delta/output-representation/0018_delta_hls_linear_cielab_frames.t) |
| D6-175 | HLS linear output in din99d workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0019_delta_hls_linear_din99d_frames.t](../../../tests/delta/output-representation/0019_delta_hls_linear_din99d_frames.t) |
| D6-176 | HLS smptec output in gamma workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0020_delta_hls_smptec_gamma_frames.t](../../../tests/delta/output-representation/0020_delta_hls_smptec_gamma_frames.t) |
| D6-177 | HLS smptec output in linear workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0021_delta_hls_smptec_linear_frames.t](../../../tests/delta/output-representation/0021_delta_hls_smptec_linear_frames.t) |
| D6-178 | HLS smptec output in oklab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0022_delta_hls_smptec_oklab_frames.t](../../../tests/delta/output-representation/0022_delta_hls_smptec_oklab_frames.t) |
| D6-179 | HLS smptec output in cielab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0023_delta_hls_smptec_cielab_frames.t](../../../tests/delta/output-representation/0023_delta_hls_smptec_cielab_frames.t) |
| D6-180 | HLS smptec output in din99d workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0024_delta_hls_smptec_din99d_frames.t](../../../tests/delta/output-representation/0024_delta_hls_smptec_din99d_frames.t) |
| D6-181 | HLS p3 output in gamma workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0025_delta_hls_p3_gamma_frames.t](../../../tests/delta/output-representation/0025_delta_hls_p3_gamma_frames.t) |
| D6-182 | HLS p3 output in linear workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0026_delta_hls_p3_linear_frames.t](../../../tests/delta/output-representation/0026_delta_hls_p3_linear_frames.t) |
| D6-183 | HLS p3 output in oklab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0027_delta_hls_p3_oklab_frames.t](../../../tests/delta/output-representation/0027_delta_hls_p3_oklab_frames.t) |
| D6-184 | HLS p3 output in cielab workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0028_delta_hls_p3_cielab_frames.t](../../../tests/delta/output-representation/0028_delta_hls_p3_cielab_frames.t) |
| D6-185 | HLS p3 output in din99d workspace retains independent wire colors across paint, keep, change and invalidation. | [tests/delta/output-representation/0029_delta_hls_p3_din99d_frames.t](../../../tests/delta/output-representation/0029_delta_hls_p3_din99d_frames.t) |
| D6-186 | HLS P3 delta preserves emitted colors through actual worker dispatch. | [tests/delta/output-representation/0030_delta_hls_workers.t](../../../tests/delta/output-representation/0030_delta_hls_workers.t) |
| D6-187 | HLS candidate keep uses decoded HLS RGB rather than directly rounded RGB percentages. | [tests/delta/output-representation/0031_delta_hls_candidate_keep.t](../../../tests/delta/output-representation/0031_delta_hls_candidate_keep.t) |
| D6-188 | HLS candidate repaint uses decoded HLS RGB rather than directly rounded RGB percentages. | [tests/delta/output-representation/0032_delta_hls_candidate_repaint.t](../../../tests/delta/output-representation/0032_delta_hls_candidate_repaint.t) |
| D6-189 | HLS derived palette cache isolation preserves publication and ownership boundaries. | [tests/delta/output-representation/0033_delta_hls_cache_isolation.t](../../../tests/delta/output-representation/0033_delta_hls_cache_isolation.t) |
| D6-190 | HLS derived palette cache invalidation preserves publication and ownership boundaries. | [tests/delta/output-representation/0034_delta_hls_cache_invalidation.t](../../../tests/delta/output-representation/0034_delta_hls_cache_invalidation.t) |
| D6-191 | HLS fixed palettes preserve all 256 slots and mask state across frames. | [tests/delta/output-representation/0035_delta_hls_fixed_mask.t](../../../tests/delta/output-representation/0035_delta_hls_fixed_mask.t) |
| D6-192 | HLS fixed palettes preserve all 256 slots and origin state across frames. | [tests/delta/output-representation/0036_delta_hls_fixed_origin.t](../../../tests/delta/output-representation/0036_delta_hls_fixed_origin.t) |
| D6-193 | HLS fixed palettes preserve all 256 slots and reuse state across frames. | [tests/delta/output-representation/0037_delta_hls_fixed_reuse.t](../../../tests/delta/output-representation/0037_delta_hls_fixed_reuse.t) |
| D6-194 | HLS kept-color diffuse uses the retained displayed gray in FS diffusion. | [tests/delta/residual/0040_delta_hls_residual_diffuse.t](../../../tests/delta/residual/0040_delta_hls_residual_diffuse.t) |
| D6-195 | HLS kept-color skip uses the retained displayed gray in FS diffusion. | [tests/delta/residual/0041_delta_hls_residual_skip.t](../../../tests/delta/residual/0041_delta_hls_residual_skip.t) |
| D6-196 | RGB and HLS syntax changes preserve compatible history and compare their distinct emitted colors. | [tests/delta/output-representation/0038_delta_hls_syntax_reuse.t](../../../tests/delta/output-representation/0038_delta_hls_syntax_reuse.t) |
| D6-197 | HLS encode failure and successful reuse clear the call-scoped comparison hint. | [tests/delta/commit/0011_delta_hls_failure_recovery.t](../../../tests/delta/commit/0011_delta_hls_failure_recovery.t) |
| D6-198 | Six chromatic sectors, gray and a double-rounding witness match independent HLS fields and decoded percentages. | [tests/delta/output-representation/0039_delta_hls_field_model.t](../../../tests/delta/output-representation/0039_delta_hls_field_model.t) |
| D6-199 | Byte HLS none captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0040_delta_byte_hls_none.t](../../../tests/delta/output-representation/0040_delta_byte_hls_none.t) |
| D6-200 | Byte HLS fs captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0041_delta_byte_hls_fs.t](../../../tests/delta/output-representation/0041_delta_byte_hls_fs.t) |
| D6-201 | Byte HLS atkinson captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0042_delta_byte_hls_atkinson.t](../../../tests/delta/output-representation/0042_delta_byte_hls_atkinson.t) |
| D6-202 | Byte HLS jajuni captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0043_delta_byte_hls_jajuni.t](../../../tests/delta/output-representation/0043_delta_byte_hls_jajuni.t) |
| D6-203 | Byte HLS stucki captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0044_delta_byte_hls_stucki.t](../../../tests/delta/output-representation/0044_delta_byte_hls_stucki.t) |
| D6-204 | Byte HLS burkes captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0045_delta_byte_hls_burkes.t](../../../tests/delta/output-representation/0045_delta_byte_hls_burkes.t) |
| D6-205 | Byte HLS sierra1 captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0046_delta_byte_hls_sierra1.t](../../../tests/delta/output-representation/0046_delta_byte_hls_sierra1.t) |
| D6-206 | Byte HLS sierra2 captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0047_delta_byte_hls_sierra2.t](../../../tests/delta/output-representation/0047_delta_byte_hls_sierra2.t) |
| D6-207 | Byte HLS sierra3 captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0048_delta_byte_hls_sierra3.t](../../../tests/delta/output-representation/0048_delta_byte_hls_sierra3.t) |
| D6-208 | Byte HLS lso2 captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0049_delta_byte_hls_lso2.t](../../../tests/delta/output-representation/0049_delta_byte_hls_lso2.t) |
| D6-209 | Byte HLS a-dither captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0050_delta_byte_hls_a_dither.t](../../../tests/delta/output-representation/0050_delta_byte_hls_a_dither.t) |
| D6-210 | Byte HLS x-dither captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0051_delta_byte_hls_x_dither.t](../../../tests/delta/output-representation/0051_delta_byte_hls_x_dither.t) |
| D6-211 | Byte HLS bluenoise captures and compares independent emitted colors without float promotion. | [tests/delta/output-representation/0052_delta_byte_hls_bluenoise.t](../../../tests/delta/output-representation/0052_delta_byte_hls_bluenoise.t) |
| D6-212 | Byte HLS candidate keep compares the indexed HLS reconstruction rather than pre-wire RGB. | [tests/delta/output-representation/0053_delta_byte_hls_candidate_keep.t](../../../tests/delta/output-representation/0053_delta_byte_hls_candidate_keep.t) |
| D6-213 | Byte HLS candidate repaint compares the indexed HLS reconstruction rather than pre-wire RGB. | [tests/delta/output-representation/0054_delta_byte_hls_candidate_repaint.t](../../../tests/delta/output-representation/0054_delta_byte_hls_candidate_repaint.t) |
| D6-214 | Generated HLS frames preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0055_delta_byte_hls_frames.t](../../../tests/delta/output-representation/0055_delta_byte_hls_frames.t) |
| D6-215 | Generated HLS workers preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0056_delta_byte_hls_workers.t](../../../tests/delta/output-representation/0056_delta_byte_hls_workers.t) |
| D6-216 | Generated HLS byte-float preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0057_delta_byte_hls_byte_float.t](../../../tests/delta/output-representation/0057_delta_byte_hls_byte_float.t) |
| D6-217 | Generated HLS float-byte preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0058_delta_byte_hls_float_byte.t](../../../tests/delta/output-representation/0058_delta_byte_hls_float_byte.t) |
| D6-218 | Generated HLS mask preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0059_delta_byte_hls_mask.t](../../../tests/delta/output-representation/0059_delta_byte_hls_mask.t) |
| D6-219 | Generated HLS origin preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0060_delta_byte_hls_origin.t](../../../tests/delta/output-representation/0060_delta_byte_hls_origin.t) |
| D6-220 | Generated HLS invalidation preserves exact painted history, compatible keeps and byte eligibility. | [tests/delta/output-representation/0061_delta_byte_hls_invalidation.t](../../../tests/delta/output-representation/0061_delta_byte_hls_invalidation.t) |
| D6-221 | Byte HLS failure clears the borrowed comparison view before reuse. | [tests/delta/commit/0012_delta_byte_hls_failure.t](../../../tests/delta/commit/0012_delta_byte_hls_failure.t) |
| D6-222 | Independent byte HLS contexts rebuild comparison views after palette changes. | [tests/delta/output-representation/0062_delta_byte_hls_instances.t](../../../tests/delta/output-representation/0062_delta_byte_hls_instances.t) |
| D6-223 | Explicit exact snap is reflected in byte HLS candidate comparison. | [tests/delta/output-representation/0063_delta_byte_hls_snap.t](../../../tests/delta/output-representation/0063_delta_byte_hls_snap.t) |
| D6-224 | Legacy indexed HLS history follows the final float palette rather than its byte shadow. | [tests/delta/output-representation/0064_delta_byte_hls_float_palette.t](../../../tests/delta/output-representation/0064_delta_byte_hls_float_palette.t) |
| D6-225 | Selecting delta after monochrome rejects without changing options or retained history. | [tests/delta/palette/0114_delta_mono_then_delta.t](../../../tests/delta/palette/0114_delta_mono_then_delta.t) |
| D6-226 | Selecting monochrome after delta rejects without changing options or retained history. | [tests/delta/palette/0115_delta_delta_then_mono.t](../../../tests/delta/palette/0115_delta_delta_then_mono.t) |
| D6-227 | Environment-selected delta also rejects monochrome. | [tests/delta/palette/0116_delta_mono_environment.t](../../../tests/delta/palette/0116_delta_mono_environment.t) |
| D6-228 | Selecting full before monochrome clears delta history and allows monochrome. | [tests/delta/palette/0117_delta_mono_full_override.t](../../../tests/delta/palette/0117_delta_mono_full_override.t) |
| D6-229 | Final output validation rejects monochrome delta before writing and permits full-output reuse. | [tests/delta/palette/0118_delta_mono_output_reject.t](../../../tests/delta/palette/0118_delta_mono_output_reject.t) |
| D6-230 | Opaque black and white overwrite each other in delta output; a repeated frame preserves both pixels. | [tests/delta/palette/0119_delta_opaque_bw_frames.t](../../../tests/delta/palette/0119_delta_opaque_bw_frames.t) |
| D6-231 | Selecting delta after OR rejects without changing options or retained history. | [tests/delta/output-representation/0065_delta_or_then_delta.t](../../../tests/delta/output-representation/0065_delta_or_then_delta.t) |
| D6-232 | Selecting OR after delta rejects without changing options or retained history. | [tests/delta/palette/0120_delta_delta_then_or.t](../../../tests/delta/palette/0120_delta_delta_then_or.t) |
| D6-233 | Environment-selected delta also rejects OR output. | [tests/delta/output-representation/0066_delta_or_environment.t](../../../tests/delta/output-representation/0066_delta_or_environment.t) |
| D6-234 | Selecting full before OR clears delta history and permits OR output. | [tests/delta/output-representation/0067_delta_or_full_override.t](../../../tests/delta/output-representation/0067_delta_or_full_override.t) |
| D6-235 | Byte OR delta rejects before output; full-output reuse paints both black and white endpoints. | [tests/delta/output-representation/0068_delta_or_byte_recovery.t](../../../tests/delta/output-representation/0068_delta_or_byte_recovery.t) |
| D6-236 | Float OR delta rejects before output; full-output reuse preserves native float application and opaque endpoints. | [tests/delta/output-representation/0069_delta_or_float_recovery.t](../../../tests/delta/output-representation/0069_delta_or_float_recovery.t) |
| D6-237 | P3 OR delta rejects before output; full-output reuse preserves native P3 application and opaque endpoints. | [tests/delta/output-representation/0070_delta_or_p3_recovery.t](../../../tests/delta/output-representation/0070_delta_or_p3_recovery.t) |
| D6-238 | Selecting delta after DRCS rejects without changing options or retained history. | [tests/delta/output-representation/0071_delta_drcs_then_delta.t](../../../tests/delta/output-representation/0071_delta_drcs_then_delta.t) |
| D6-239 | Selecting DRCS after delta rejects before glyph settings or tile routing change. | [tests/delta/output-representation/0072_delta_delta_then_drcs.t](../../../tests/delta/output-representation/0072_delta_delta_then_drcs.t) |
| D6-240 | Environment-selected delta also rejects DRCS without changing options. | [tests/delta/output-representation/0073_delta_drcs_environment.t](../../../tests/delta/output-representation/0073_delta_drcs_environment.t) |
| D6-241 | Selecting full before DRCS clears delta history and permits glyph definitions. | [tests/delta/output-representation/0074_delta_drcs_full_override.t](../../../tests/delta/output-representation/0074_delta_drcs_full_override.t) |
| D6-242 | A rejected DRCS selection leaves the existing character-output file intact. | [tests/delta/output-representation/0075_delta_drcs_tile_untouched.t](../../../tests/delta/output-representation/0075_delta_drcs_tile_untouched.t) |
| D6-243 | Byte DRCS delta rejects before palette work and output; full glyph reuse preserves opaque endpoint values. | [tests/delta/output-representation/0076_delta_drcs_byte_recovery.t](../../../tests/delta/output-representation/0076_delta_drcs_byte_recovery.t) |
| D6-244 | Float DRCS delta rejects before palette work and output; full reuse retains native float application. | [tests/delta/output-representation/0077_delta_drcs_float_recovery.t](../../../tests/delta/output-representation/0077_delta_drcs_float_recovery.t) |
| D6-245 | P3 DRCS delta rejects before output; full reuse retains native P3 application and endpoint values. | [tests/delta/output-representation/0078_delta_drcs_p3_recovery.t](../../../tests/delta/output-representation/0078_delta_drcs_p3_recovery.t) |
| D6-246 | Selecting delta after automatic macro output preserves options and history on rejection. | [tests/delta/output-representation/0079_delta_macro_use_then_delta.t](../../../tests/delta/output-representation/0079_delta_macro_use_then_delta.t) |
| D6-247 | Selecting automatic macro output after delta rejects before changing selection. | [tests/delta/output-representation/0080_delta_delta_then_macro_use.t](../../../tests/delta/output-representation/0080_delta_delta_then_macro_use.t) |
| D6-248 | Selecting delta after a fixed-ID macro preserves options and history on rejection. | [tests/delta/output-representation/0081_delta_macro_number_then_delta.t](../../../tests/delta/output-representation/0081_delta_macro_number_then_delta.t) |
| D6-249 | Selecting a fixed macro ID after delta rejects without installing the ID. | [tests/delta/output-representation/0082_delta_delta_then_macro_number.t](../../../tests/delta/output-representation/0082_delta_delta_then_macro_number.t) |
| D6-250 | Environment-selected delta rejects automatic macro output. | [tests/delta/output-representation/0083_delta_macro_use_environment.t](../../../tests/delta/output-representation/0083_delta_macro_use_environment.t) |
| D6-251 | Environment-selected delta rejects fixed-ID macro output. | [tests/delta/output-representation/0084_delta_macro_number_environment.t](../../../tests/delta/output-representation/0084_delta_macro_number_environment.t) |
| D6-252 | Explicit full output clears delta history and allows automatic macros. | [tests/delta/output-representation/0085_delta_macro_use_full_override.t](../../../tests/delta/output-representation/0085_delta_macro_use_full_override.t) |
| D6-253 | Explicit full output clears delta history and allows fixed-ID macros. | [tests/delta/output-representation/0086_delta_macro_number_full_override.t](../../../tests/delta/output-representation/0086_delta_macro_number_full_override.t) |
| D6-254 | Byte macro delta rejects with zero output; full recovery defines and invokes the exact white pixel. | [tests/delta/output-representation/0087_delta_macro_byte_recovery.t](../../../tests/delta/output-representation/0087_delta_macro_byte_recovery.t) |
| D6-255 | Float macro delta rejects with zero output; full recovery retains native application and defines the exact white pixel. | [tests/delta/output-representation/0088_delta_macro_float_recovery.t](../../../tests/delta/output-representation/0088_delta_macro_float_recovery.t) |
| D6-256 | P3 macro delta rejects with zero output; full recovery retains native application and fixed-ID precedence over automatic invocation. | [tests/delta/output-representation/0089_delta_macro_p3_recovery.t](../../../tests/delta/output-representation/0089_delta_macro_p3_recovery.t) |
| D6-257 | Delta rejects a combined automatic and fixed-ID macro selection without changing either selector. | [tests/delta/output-representation/0090_delta_macro_combined_selection.t](../../../tests/delta/output-representation/0090_delta_macro_combined_selection.t) |
| D6-258 | Selecting delta after a PNG stdout target preserves destination and history on rejection. | [tests/writer/snapshot/0010_delta_stdout_then_delta.t](../../../tests/writer/snapshot/0010_delta_stdout_then_delta.t) |
| D6-259 | Selecting a PNG stdout target after delta rejects before changing output state. | [tests/writer/snapshot/0011_delta_delta_then_stdout.t](../../../tests/writer/snapshot/0011_delta_delta_then_stdout.t) |
| D6-260 | Selecting delta after a prefixed PNG path preserves the configured path bytes after host path conversion, its ownership and history. | [tests/writer/snapshot/0012_delta_prefix_then_delta.t](../../../tests/writer/snapshot/0012_delta_prefix_then_delta.t) |
| D6-261 | Selecting a prefixed PNG path after delta leaves destination ownership unchanged. | [tests/writer/snapshot/0013_delta_delta_then_prefix.t](../../../tests/writer/snapshot/0013_delta_delta_then_prefix.t) |
| D6-262 | Selecting delta after a PNG filename suffix preserves the configured path bytes after host path conversion, its ownership and history. | [tests/writer/snapshot/0014_delta_suffix_then_delta.t](../../../tests/writer/snapshot/0014_delta_suffix_then_delta.t) |
| D6-263 | Selecting a PNG filename suffix after delta leaves output state unchanged. | [tests/writer/snapshot/0015_delta_delta_then_suffix.t](../../../tests/writer/snapshot/0015_delta_delta_then_suffix.t) |
| D6-264 | Environment-selected delta rejects PNG snapshot selection. | [tests/writer/snapshot/0016_delta_environment.t](../../../tests/writer/snapshot/0016_delta_environment.t) |
| D6-265 | Explicit full clears delta history and permits PNG snapshots. | [tests/writer/snapshot/0017_delta_full_override.t](../../../tests/writer/snapshot/0017_delta_full_override.t) |
| D6-266 | Switching a PNG destination back to ordinary SIXEL permits delta. | [tests/writer/snapshot/0018_delta_sixel_switch.t](../../../tests/writer/snapshot/0018_delta_sixel_switch.t) |
| D6-267 | PNG-selected byte frames reject delta before palette work; full reuse paints exact white and black endpoints. | [tests/writer/snapshot/0019_delta_byte_recovery.t](../../../tests/writer/snapshot/0019_delta_byte_recovery.t) |
| D6-268 | PNG-selected float frames reject delta before palette work; full reuse preserves native application and exact endpoints. | [tests/writer/snapshot/0020_delta_float_recovery.t](../../../tests/writer/snapshot/0020_delta_float_recovery.t) |
| D6-269 | PNG-selected P3 frames reject delta before palette work; full reuse preserves native P3 application and exact endpoints. | [tests/writer/snapshot/0021_delta_p3_recovery.t](../../../tests/writer/snapshot/0021_delta_p3_recovery.t) |
| D6-270 | The PNG file frontend rejects delta before input/staging access and preserves its stored destination bytes after host path conversion, ownership and history. | [tests/writer/snapshot/0022_delta_file_guard.t](../../../tests/writer/snapshot/0022_delta_file_guard.t) |
| D6-271 | The PNG stdout frontend rejects delta before input/staging access and preserves its descriptor and history. | [tests/writer/snapshot/0023_delta_stdout_guard.t](../../../tests/writer/snapshot/0023_delta_stdout_guard.t) |
| D6-272 | Forced GPU direct and Eytzinger lookup with `none` or `bluenoise` cannot select the appended omission key as a color; a black source chooses the real dark entry and leaves the keep mask clear. | [tests/lookup/dispatch/0003_reserved_key_none_none.t](../../../tests/lookup/dispatch/0003_reserved_key_none_none.t), [tests/lookup/dispatch/0043_reserved_key_none_bluenoise.t](../../../tests/lookup/dispatch/0043_reserved_key_none_bluenoise.t), [tests/lookup/dispatch/0044_reserved_key_eytzinger_none.t](../../../tests/lookup/dispatch/0044_reserved_key_eytzinger_none.t), [tests/lookup/dispatch/0045_reserved_key_eytzinger_bluenoise.t](../../../tests/lookup/dispatch/0045_reserved_key_eytzinger_bluenoise.t) |
| D6-273 | A forced GPU blue-noise white/dark-ramp/black/repeated-black sequence at threshold 8 satisfies independent per-pixel color bounds, and the retained RGB/validity exactly matches the decoded, composed canvas after every frame. The ramp requires lossy quantization, so a uniform-image shortcut cannot satisfy this check. | [tests/dither/bluenoise/0049_fade_history.t](../../../tests/dither/bluenoise/0049_fade_history.t) |
| D6-274 | CPU byte early keeps request refinement with zero painted pixels; a zero ceiling paints the full fixture black without changing the maximum or another encoder. | [tests/delta/palette/0121_delta_refine_byte.t](../../../tests/delta/palette/0121_delta_refine_byte.t) |
| D6-275 | CPU float early keeps support the same retained-history refinement contract. | [tests/delta/palette/0122_delta_refine_float.t](../../../tests/delta/palette/0122_delta_refine_float.t) |
| D6-276 | Forced GPU blue-noise early keeps support the same refinement contract when Metal is available. | [tests/delta/palette/0123_delta_refine_gpu.t](../../../tests/delta/palette/0123_delta_refine_gpu.t) |
| D6-277 | An exactly matching frame does not request refinement. | [tests/delta/palette/0124_delta_refine_exact.t](../../../tests/delta/palette/0124_delta_refine_exact.t) |
| D6-278 | Approximate early keeps request refinement even when another opaque pixel is painted; the painted count is one. | [tests/delta/palette/0125_delta_refine_partial.t](../../../tests/delta/palette/0125_delta_refine_partial.t) |
| D6-279 | Nonzero source transparency masks do not impersonate approximate delta keeps. | [tests/delta/output-representation/0091_delta_refine_source_mask.t](../../../tests/delta/output-representation/0091_delta_refine_source_mask.t) |
| D6-292 | The profiling headroom pin selects GPU or CPU for automatic policy, while explicit GPU-off policy retains CPU. | [tests/palette/sampling/0108_gpu_headroom_pin.t](../../../tests/palette/sampling/0108_gpu_headroom_pin.t) |
| DC-01 | query a early bypass | [tests/delta/comparison/0022_query_a_early_bypass.t](../../../tests/delta/comparison/0022_query_a_early_bypass.t) |
| DC-02 | query a post replace | [tests/delta/comparison/0023_query_a_post_replace.t](../../../tests/delta/comparison/0023_query_a_post_replace.t) |
| DC-03 | query a early keep | [tests/delta/comparison/0024_query_a_early_keep.t](../../../tests/delta/comparison/0024_query_a_early_keep.t) |
| DC-04 | query a post tie | [tests/delta/comparison/0025_query_a_post_tie.t](../../../tests/delta/comparison/0025_query_a_post_tie.t) |
| DC-05 | query a float post | [tests/delta/comparison/0026_query_a_float_post.t](../../../tests/delta/comparison/0026_query_a_float_post.t) |
| DC-06 | query a gpu legacy early bypass | [tests/delta/comparison/0027_query_a_gpu_legacy_early_bypass.t](../../../tests/delta/comparison/0027_query_a_gpu_legacy_early_bypass.t) |
| DC-07 | query a gpu legacy post replace | [tests/delta/comparison/0028_query_a_gpu_legacy_post_replace.t](../../../tests/delta/comparison/0028_query_a_gpu_legacy_post_replace.t) |
| DC-08 | query a gpu fused early bypass | [tests/delta/comparison/0029_query_a_gpu_fused_early_bypass.t](../../../tests/delta/comparison/0029_query_a_gpu_fused_early_bypass.t) |
| DC-09 | query a gpu fused post replace | [tests/delta/comparison/0030_query_a_gpu_fused_post_replace.t](../../../tests/delta/comparison/0030_query_a_gpu_fused_post_replace.t) |
| DC-10 | query x early bypass | [tests/delta/comparison/0031_query_x_early_bypass.t](../../../tests/delta/comparison/0031_query_x_early_bypass.t) |
| DC-11 | query x post replace | [tests/delta/comparison/0032_query_x_post_replace.t](../../../tests/delta/comparison/0032_query_x_post_replace.t) |
| DC-12 | query x early keep | [tests/delta/comparison/0033_query_x_early_keep.t](../../../tests/delta/comparison/0033_query_x_early_keep.t) |
| DC-13 | query x post tie | [tests/delta/comparison/0034_query_x_post_tie.t](../../../tests/delta/comparison/0034_query_x_post_tie.t) |
| DC-14 | query x float post | [tests/delta/comparison/0035_query_x_float_post.t](../../../tests/delta/comparison/0035_query_x_float_post.t) |
| DC-15 | query x gpu legacy early bypass | [tests/delta/comparison/0036_query_x_gpu_legacy_early_bypass.t](../../../tests/delta/comparison/0036_query_x_gpu_legacy_early_bypass.t) |
| DC-16 | query x gpu legacy post replace | [tests/delta/comparison/0037_query_x_gpu_legacy_post_replace.t](../../../tests/delta/comparison/0037_query_x_gpu_legacy_post_replace.t) |
| DC-17 | query x gpu fused early bypass | [tests/delta/comparison/0038_query_x_gpu_fused_early_bypass.t](../../../tests/delta/comparison/0038_query_x_gpu_fused_early_bypass.t) |
| DC-18 | query x gpu fused post replace | [tests/delta/comparison/0039_query_x_gpu_fused_post_replace.t](../../../tests/delta/comparison/0039_query_x_gpu_fused_post_replace.t) |
| DC-19 | query blue early bypass | [tests/delta/comparison/0040_query_blue_early_bypass.t](../../../tests/delta/comparison/0040_query_blue_early_bypass.t) |
| DC-20 | query blue post replace | [tests/delta/comparison/0041_query_blue_post_replace.t](../../../tests/delta/comparison/0041_query_blue_post_replace.t) |
| DC-21 | query blue early keep | [tests/delta/comparison/0042_query_blue_early_keep.t](../../../tests/delta/comparison/0042_query_blue_early_keep.t) |
| DC-22 | query blue post tie | [tests/delta/comparison/0043_query_blue_post_tie.t](../../../tests/delta/comparison/0043_query_blue_post_tie.t) |
| DC-23 | query blue float post | [tests/delta/comparison/0044_query_blue_float_post.t](../../../tests/delta/comparison/0044_query_blue_float_post.t) |
| DC-24 | query blue gpu legacy early bypass | [tests/delta/comparison/0045_query_blue_gpu_legacy_early_bypass.t](../../../tests/delta/comparison/0045_query_blue_gpu_legacy_early_bypass.t) |
| DC-25 | query blue gpu legacy post replace | [tests/delta/comparison/0046_query_blue_gpu_legacy_post_replace.t](../../../tests/delta/comparison/0046_query_blue_gpu_legacy_post_replace.t) |
| DC-26 | query blue gpu fused early bypass | [tests/delta/comparison/0047_query_blue_gpu_fused_early_bypass.t](../../../tests/delta/comparison/0047_query_blue_gpu_fused_early_bypass.t) |
| DC-27 | query blue gpu fused post replace | [tests/delta/comparison/0048_query_blue_gpu_fused_post_replace.t](../../../tests/delta/comparison/0048_query_blue_gpu_fused_post_replace.t) |
| DC-28 | query blue cpu threshold | [tests/delta/comparison/0049_query_blue_cpu_threshold.t](../../../tests/delta/comparison/0049_query_blue_cpu_threshold.t) |
| DC-29 | query blue cpu refresh | [tests/delta/comparison/0050_query_blue_cpu_refresh.t](../../../tests/delta/comparison/0050_query_blue_cpu_refresh.t) |
| DC-30 | query blue gpu legacy threshold | [tests/delta/comparison/0051_query_blue_gpu_legacy_threshold.t](../../../tests/delta/comparison/0051_query_blue_gpu_legacy_threshold.t) |
| DC-31 | query blue gpu legacy refresh | [tests/delta/comparison/0052_query_blue_gpu_legacy_refresh.t](../../../tests/delta/comparison/0052_query_blue_gpu_legacy_refresh.t) |
| DC-32 | query blue gpu fused threshold | [tests/delta/comparison/0053_query_blue_gpu_fused_threshold.t](../../../tests/delta/comparison/0053_query_blue_gpu_fused_threshold.t) |
| DC-33 | query blue gpu fused refresh | [tests/delta/comparison/0054_query_blue_gpu_fused_refresh.t](../../../tests/delta/comparison/0054_query_blue_gpu_fused_refresh.t) |
| DC-34 | compare invalid execution | [tests/delta/comparison/0055_compare_invalid_execution.t](../../../tests/delta/comparison/0055_compare_invalid_execution.t) |
| DC-35 | compare default | [tests/delta/comparison/0056_compare_default.t](../../../tests/delta/comparison/0056_compare_default.t) |
| DC-36 | compare long | [tests/delta/comparison/0057_compare_long.t](../../../tests/delta/comparison/0057_compare_long.t) |
| DC-37 | compare short | [tests/delta/comparison/0058_compare_short.t](../../../tests/delta/comparison/0058_compare_short.t) |
| DC-38 | compare target | [tests/delta/comparison/0059_compare_target.t](../../../tests/delta/comparison/0059_compare_target.t) |
| DC-39 | compare reset | [tests/delta/comparison/0060_compare_reset.t](../../../tests/delta/comparison/0060_compare_reset.t) |
| DC-40 | compare environment | [tests/delta/comparison/0061_compare_environment.t](../../../tests/delta/comparison/0061_compare_environment.t) |
| DC-41 | compare precedence | [tests/delta/comparison/0062_compare_precedence.t](../../../tests/delta/comparison/0062_compare_precedence.t) |
| DC-42 | compare invalid environment | [tests/delta/comparison/0063_compare_invalid_environment.t](../../../tests/delta/comparison/0063_compare_invalid_environment.t) |
| DC-43 | compare invalid atomic | [tests/delta/comparison/0064_compare_invalid_atomic.t](../../../tests/delta/comparison/0064_compare_invalid_atomic.t) |
| DC-44 | compare full reject | [tests/delta/comparison/0065_compare_full_reject.t](../../../tests/delta/comparison/0065_compare_full_reject.t) |
| DC-45 | compare progressive reject | [tests/delta/comparison/0066_compare_progressive_reject.t](../../../tests/delta/comparison/0066_compare_progressive_reject.t) |
| DC-46 | compare change preserves rgb | [tests/delta/comparison/0067_compare_change_preserves_rgb.t](../../../tests/delta/comparison/0067_compare_change_preserves_rgb.t) |
| DC-47 | compare same preserves age | [tests/delta/comparison/0068_compare_same_preserves_age.t](../../../tests/delta/comparison/0068_compare_same_preserves_age.t) |
| DC-48 | query encode cpu | [tests/delta/comparison/0069_query_encode_cpu.t](../../../tests/delta/comparison/0069_query_encode_cpu.t) |
| DC-49 | target encode cpu | [tests/delta/comparison/0070_target_encode_cpu.t](../../../tests/delta/comparison/0070_target_encode_cpu.t) |
| DC-50 | query playback cpu | [tests/delta/comparison/0071_query_playback_cpu.t](../../../tests/delta/comparison/0071_query_playback_cpu.t) |
| DC-51 | query latest cpu | [tests/delta/comparison/0072_query_latest_cpu.t](../../../tests/delta/comparison/0072_query_latest_cpu.t) |
| DC-52 | query partial cpu | [tests/delta/comparison/0073_query_partial_cpu.t](../../../tests/delta/comparison/0073_query_partial_cpu.t) |
| DC-53 | query limit cpu | [tests/delta/comparison/0074_query_limit_cpu.t](../../../tests/delta/comparison/0074_query_limit_cpu.t) |
| DC-54 | query none cpu | [tests/delta/comparison/0075_query_none_cpu.t](../../../tests/delta/comparison/0075_query_none_cpu.t) |
| DC-55 | query encode gpu | [tests/delta/comparison/0076_query_encode_gpu.t](../../../tests/delta/comparison/0076_query_encode_gpu.t) |
| DC-56 | target encode gpu | [tests/delta/comparison/0077_target_encode_gpu.t](../../../tests/delta/comparison/0077_target_encode_gpu.t) |
| DC-57 | query playback gpu | [tests/delta/comparison/0078_query_playback_gpu.t](../../../tests/delta/comparison/0078_query_playback_gpu.t) |
| DC-58 | query latest gpu | [tests/delta/comparison/0079_query_latest_gpu.t](../../../tests/delta/comparison/0079_query_latest_gpu.t) |
| DC-59 | query partial gpu | [tests/delta/comparison/0080_query_partial_gpu.t](../../../tests/delta/comparison/0080_query_partial_gpu.t) |
| DC-60 | query limit gpu | [tests/delta/comparison/0081_query_limit_gpu.t](../../../tests/delta/comparison/0081_query_limit_gpu.t) |
| DC-61 | query none gpu | [tests/delta/comparison/0082_query_none_gpu.t](../../../tests/delta/comparison/0082_query_none_gpu.t) |
| DC-62 | query fs cpu | [tests/delta/comparison/0083_query_fs_cpu.t](../../../tests/delta/comparison/0083_query_fs_cpu.t) |
| DC-63 | byte weight shrinks updates and keeps block means | [tests/delta/comparison/0084_byte_weight_size.t](../../../tests/delta/comparison/0084_byte_weight_size.t) |
| DC-64 | byte weight zero keeps ordinary delta output | [tests/delta/comparison/0085_byte_weight_off.t](../../../tests/delta/comparison/0085_byte_weight_off.t) |
| DC-65 | threshold limit zero suspends the byte weight | [tests/delta/comparison/0086_byte_weight_limit.t](../../../tests/delta/comparison/0086_byte_weight_limit.t) |
| DC-66 | byte weight combines with other delta options | [tests/delta/comparison/0087_byte_weight_options.t](../../../tests/delta/comparison/0087_byte_weight_options.t) |
| DC-69 | Metal byte weight shrinks updates, keeps block means and honors a suspended limit | [tests/delta/comparison/0088_byte_weight_metal.t](../../../tests/delta/comparison/0088_byte_weight_metal.t) |
| DC-70 | byte weight serves every error diffusion | [tests/delta/comparison/0089_byte_weight_diffusions.t](../../../tests/delta/comparison/0089_byte_weight_diffusions.t) |
| DC-71 | Metal byte weight serves every error diffusion | [tests/delta/comparison/0090_byte_weight_diffusions_metal.t](../../../tests/delta/comparison/0090_byte_weight_diffusions_metal.t) |
| DC-72 | byte weight serves every lookup policy | [tests/delta/comparison/0091_byte_weight_lookups.t](../../../tests/delta/comparison/0091_byte_weight_lookups.t) |
| DC-73 | Metal byte weight serves every lookup policy | [tests/delta/comparison/0092_byte_weight_lookups_metal.t](../../../tests/delta/comparison/0092_byte_weight_lookups_metal.t) |
| DC-74 | positional dithers ignore the byte weight | [tests/delta/comparison/0093_byte_weight_positional.t](../../../tests/delta/comparison/0093_byte_weight_positional.t) |
| DC-75 | Metal positional dithers ignore the byte weight | [tests/delta/comparison/0094_byte_weight_positional_metal.t](../../../tests/delta/comparison/0094_byte_weight_positional_metal.t) |
| DC-76 | float32 byte weight serves every error diffusion | [tests/delta/comparison/0095_byte_weight_float32_diffusions.t](../../../tests/delta/comparison/0095_byte_weight_float32_diffusions.t) |
| DC-77 | Metal float32 byte weight serves every error diffusion | [tests/delta/comparison/0096_byte_weight_float32_diffusions_metal.t](../../../tests/delta/comparison/0096_byte_weight_float32_diffusions_metal.t) |
| DC-78 | float32 byte weight serves every lookup policy | [tests/delta/comparison/0097_byte_weight_float32_lookups.t](../../../tests/delta/comparison/0097_byte_weight_float32_lookups.t) |
| DC-79 | Metal float32 byte weight serves every lookup policy | [tests/delta/comparison/0098_byte_weight_float32_lookups_metal.t](../../../tests/delta/comparison/0098_byte_weight_float32_lookups_metal.t) |
| DC-80 | byte weight serves every native working space | [tests/delta/comparison/0099_byte_weight_float32_spaces.t](../../../tests/delta/comparison/0099_byte_weight_float32_spaces.t) |
| DC-81 | Metal byte weight serves every native working space | [tests/delta/comparison/0100_byte_weight_float32_spaces_metal.t](../../../tests/delta/comparison/0100_byte_weight_float32_spaces_metal.t) |
| DC-82 | byte weight keeps the exact automatic lookup on the CPU | [tests/delta/comparison/0101_byte_weight_auto_lookup.t](../../../tests/delta/comparison/0101_byte_weight_auto_lookup.t) |
| DC-83 | Metal byte weight resolves the automatic lookup to certlut | [tests/delta/comparison/0102_byte_weight_auto_lookup_metal.t](../../../tests/delta/comparison/0102_byte_weight_auto_lookup_metal.t) |
| DC-84 | Vulkan FP32 byte weight reduces the encoded update size and preserves block means across diffusion methods. | [tests/delta/comparison/0103_byte_weight_float32_diffusions_vulkan.t](../../../tests/delta/comparison/0103_byte_weight_float32_diffusions_vulkan.t) |
| DC-85 | Vulkan FP32 byte weight reduces the encoded update size and preserves block means across lookup policies. | [tests/delta/comparison/0104_byte_weight_float32_lookups_vulkan.t](../../../tests/delta/comparison/0104_byte_weight_float32_lookups_vulkan.t) |
| DC-86 | Vulkan FP32 byte weight reduces the encoded update size and preserves block means across working spaces. | [tests/delta/comparison/0105_byte_weight_float32_spaces_vulkan.t](../../../tests/delta/comparison/0105_byte_weight_float32_spaces_vulkan.t) |
| DC-87 | Vulkan FP32 selects certlut for automatic weighted diffusion and matches the named policy. | [tests/delta/comparison/0106_byte_weight_float32_auto_vulkan.t](../../../tests/delta/comparison/0106_byte_weight_float32_auto_vulkan.t) |
| DC-67 | Short and environment routes bind the byte weight and produce identical nonempty output. | [tests/cli/output-options/0030_update_delta_byte_weight_image_regression.t](../../../tests/cli/output-options/0030_update_delta_byte_weight_image_regression.t) |
| DC-68 | Short and environment routes bind query comparison and produce identical nonempty output. | [tests/cli/output-options/0025_update_delta_compare_image_regression.t](../../../tests/cli/output-options/0025_update_delta_compare_image_regression.t) |

### GPU emitted-candidate comparison tests

| ID | GPU comparison contract | Test |
| --- | --- | --- |
| GW-01 | RGB direct lookup compares emitted colors, with ties, repaint and invalid history. | [tests/lookup/none/0001_wire_rgb_none.t](../../../tests/lookup/none/0001_wire_rgb_none.t) |
| GW-02 | RGB blue noise preserves the emitted-color keep comparison. | [tests/dither/bluenoise/0051_wire_rgb_bluenoise.t](../../../tests/dither/bluenoise/0051_wire_rgb_bluenoise.t) |
| GW-03 | Eytzinger selects from working entries and compares their emitted colors. | [tests/lookup/eytzinger/0001_wire_rgb_eytzinger.t](../../../tests/lookup/eytzinger/0001_wire_rgb_eytzinger.t) |
| GW-04 | HLS direct lookup uses the output owner's reconstructed RGB view. | [tests/lookup/none/0002_wire_hls_none.t](../../../tests/lookup/none/0002_wire_hls_none.t) |
| GW-05 | HLS blue noise uses the same reconstructed view. | [tests/dither/bluenoise/0052_wire_hls_bluenoise.t](../../../tests/dither/bluenoise/0052_wire_hls_bluenoise.t) |
| GW-06 | Standalone GPU application retains supplied-candidate semantics. | [tests/lookup/dispatch/0004_comparison_default.t](../../../tests/lookup/dispatch/0004_comparison_default.t) |
| GW-07 | A short comparison view is rejected before any GPU access. | [tests/lookup/dispatch/0005_comparison_short.t](../../../tests/lookup/dispatch/0005_comparison_short.t) |

The encode witnesses assert literal keep masks and decoded paints independently on CPU and forced GPU, preserve the working palette, and verify that comparison hints are cleared after the call. They establish byte RGB/HLS comparison behavior, not perceptual improvement for every video or support for legacy float-backed comparison.

### Quality regression tests

| ID | Observation and limit | Owning test |
| --- | --- | --- |
| D6-23 | Alternating black/white regions are composed onto a retained canvas and checked against brightness bounds, detecting accidental ordinary-color selection of the transparency key. This is a targeted stale-color regression, not an MS-SSIM guarantee or exact equality of every output pixel. | [tests/delta/comparison/0002_filter_encode_6delta_keycolor.t](../../../tests/delta/comparison/0002_filter_encode_6delta_keycolor.t) |


### Defensive and malformed-input tests

The [GPU rectangle defensive cases](../../../tests/delta/gpu-rectangle/) reject negative origins, out-of-canvas extents, short RGB or validity buffers, incomplete canvas dimensions and inconsistent frame pixel counts before backend dispatch. The small CPU/Metal comparison fixtures establish coordinate and keep semantics, not terminal rendering or end-to-end desktop latency.

The [filter test directory](../../../tests/delta) also checks contradictory internal GPU enable/capability flags and exercises direct GPU request wiring. General malformed SIXEL and allocation coverage belongs to the [testing guide](../../testing/guide.md); it does not prove retained-screen correctness on a terminal.

### Coverage limits and manual validation

The exact early-match and threshold-255 boundaries, plane-size rejection/reset details, seeded-buffer lifecycle, broader float32/output-space scope, and missing-emitted-RGB fallback are audited against owning code. The table does not provide a separate focused automated assertion for every one of those dimensions. Likewise, the listed LSO2 test asserts `diffuse`, while D6-20's `skip` test covers only its six named policies. GPU tests may skip when the required device or backend is unavailable.

Receiver preservation, palette interpretation, external scroll/overlay recovery, delivery loss, and temporal appearance are application/terminal integration observations. Validate them with the actual receiver and a composed frame sequence; a passing single-frame decoder test cannot establish them.

### Progressive API contract tests

| ID | Contract | Owning test |
| --- | --- | --- |
| DP-01 | Bounded public calls report per-call and cumulative work, commit counts, complete audits and stale-source outcomes. | [tests/encoder/progressive-refinement/0069_public_statistics_resume.t](../../../tests/encoder/progressive-refinement/0069_public_statistics_resume.t) |
| DP-02 | A null output writes the complete repair to the configured destination. | [tests/encoder/progressive-refinement/0070_public_default_destination.t](../../../tests/encoder/progressive-refinement/0070_public_default_destination.t) |
| DP-03 | Invalid layout sizes are rejected and future structure tails remain untouched. | [tests/encoder/progressive-refinement/0071_public_layout_validation.t](../../../tests/encoder/progressive-refinement/0071_public_layout_validation.t) |
| DP-04 | Work counters reject overflow without output, and successful rebinding resets them. | [tests/encoder/progressive-refinement/0072_public_counter_exhaustion.t](../../../tests/encoder/progressive-refinement/0072_public_counter_exhaustion.t) |
| DP-05 | Envelope suppression reports unsupported repair without output or history changes. | [tests/encoder/progressive-refinement/0073_public_unsupported_controls.t](../../../tests/encoder/progressive-refinement/0073_public_unsupported_controls.t) |
| DP-06 | Busy admission and pending-update admission return distinct yield reasons without reading unowned image state. | [tests/encoder/progressive-transport/0027_public_admission_snapshot.t](../../../tests/encoder/progressive-transport/0027_public_admission_snapshot.t) |
| DP-07 | A normal update registered before output admission prevents repair emission. | [tests/encoder/progressive-transport/0025_step_pre_admission_priority.t](../../../tests/encoder/progressive-transport/0025_step_pre_admission_priority.t) |
| DP-08 | An admitted repair commits before a later normal update uses its history. | [tests/encoder/progressive-transport/0026_step_admitted_packet_order.t](../../../tests/encoder/progressive-transport/0026_step_admitted_packet_order.t) |
| DP-09 | A failed output callback invalidates retained history. | [tests/encoder/progressive-transport/0014_step_failed_output.t](../../../tests/encoder/progressive-transport/0014_step_failed_output.t) |
| DP-10 | The repair context and a custom output ICC are mutually exclusive in either API order. | [tests/encoder/progressive-refinement/0184_output_icc_context_reject.t](../../../tests/encoder/progressive-refinement/0184_output_icc_context_reject.t) |
| DP-11 | A rejected custom output ICC leaves the attached repair context and existing gamut mapper usable. | [tests/encoder/progressive-refinement/0185_output_icc_gamut_retry.t](../../../tests/encoder/progressive-refinement/0185_output_icc_gamut_retry.t) |
| DP-12 | Direct frame and byte encoding apply a custom output ICC without attaching a repair context, even with the repair option set. | [tests/encoder/progressive-refinement/0186_direct_frame_output_icc.t](../../../tests/encoder/progressive-refinement/0186_direct_frame_output_icc.t) and [tests/encoder/progressive-refinement/0187_direct_bytes_output_icc.t](../../../tests/encoder/progressive-refinement/0187_direct_bytes_output_icc.t) |

Additional [progressive tests](../../../tests/encoder) exercise canonical output projection, selection and recovery, budgeted packet construction, allocator failures, cancellation, callback reentry and ordinary-update ordering. These establish numeric and stream behavior; they do not measure perceptual pass curves, terminal presentation or GPU repair performance.

### Progressive presentation coverage

Presentation contracts are covered by:

- [tests/encoder/progressive-refinement/0074_still_capture_history.t](../../../tests/encoder/progressive-refinement/0074_still_capture_history.t): still capture history.
- [tests/encoder/progressive-refinement/0075_gif_default_frame.t](../../../tests/encoder/progressive-refinement/0075_gif_default_frame.t): gif default frame.
- [tests/encoder/progressive-refinement/0076_gif_composed_selection.t](../../../tests/encoder/progressive-refinement/0076_gif_composed_selection.t): gif composed selection.
- [tests/encoder/progressive-refinement/0077_gif_negative_selection.t](../../../tests/encoder/progressive-refinement/0077_gif_negative_selection.t): gif negative selection.
- [tests/encoder/progressive-refinement/0078_apng_poster_exclusion.t](../../../tests/encoder/progressive-refinement/0078_apng_poster_exclusion.t): apng poster exclusion.
- [tests/encoder/progressive-refinement/0079_apng_invalid_selection.t](../../../tests/encoder/progressive-refinement/0079_apng_invalid_selection.t): apng invalid selection.
- [tests/encoder/progressive-refinement/0080_still_8bit_capture.t](../../../tests/encoder/progressive-refinement/0080_still_8bit_capture.t): still 8bit capture.
- [tests/encoder/progressive-transport/0028_presentation_option_atomicity.t](../../../tests/encoder/progressive-transport/0028_presentation_option_atomicity.t): presentation option atomicity.

Scheduler and ordered output contracts are covered by:

- [tests/encoder/progressive-transport/0029_transport_capacity_admission.t](../../../tests/encoder/progressive-transport/0029_transport_capacity_admission.t): transport capacity admission.
- [tests/encoder/progressive-transport/0030_deadline_admission.t](../../../tests/encoder/progressive-transport/0030_deadline_admission.t): deadline admission.
- [tests/encoder/progressive-refinement/0081_source_clock_preserved.t](../../../tests/encoder/progressive-refinement/0081_source_clock_preserved.t): source clock preserved.
- [tests/encoder/progressive-refinement/0082_zero_and_ignored_delay.t](../../../tests/encoder/progressive-refinement/0082_zero_and_ignored_delay.t): zero and ignored delay.
- [tests/encoder/progressive-refinement/0083_delay_cancellation.t](../../../tests/encoder/progressive-refinement/0083_delay_cancellation.t): delay cancellation.
- [tests/encoder/progressive-transport/0031_ordered_transport.t](../../../tests/encoder/progressive-transport/0031_ordered_transport.t): ordered transport.
- [tests/encoder/progressive-transport/0032_transport_write_failure.t](../../../tests/encoder/progressive-transport/0032_transport_write_failure.t): transport write failure.
- [tests/encoder/progressive-refinement/0084_ignored_delay_final_repair.t](../../../tests/encoder/progressive-refinement/0084_ignored_delay_final_repair.t): ignored delay final repair.

CLI selection and precedence are covered by:

- [tests/cli/progressive/0001_environment_base.t](../../../tests/cli/progressive/0001_environment_base.t): environment base selection.
- [tests/cli/progressive/0002_source_environment_precedence.t](../../../tests/cli/progressive/0002_source_environment_precedence.t): explicit source index precedence.
- [tests/cli/progressive/0003_policy_reset_animation.t](../../../tests/cli/progressive/0003_policy_reset_animation.t): policy reset restores animation loading.
- [tests/cli/progressive/0004_explicit_static_preserved.t](../../../tests/cli/progressive/0004_explicit_static_preserved.t): explicit static survives policy reset.
- [tests/cli/progressive/0005_progressive_disable_precedence.t](../../../tests/cli/progressive/0005_progressive_disable_precedence.t): explicit progressive off overrides environment.
- [tests/cli/progressive/0006_source_environment_selection.t](../../../tests/cli/progressive/0006_source_environment_selection.t): source environment selects the composed frame.


### Presentation limit coverage

- [tests/encoder/progressive-transport/0034_limit_option_values.t](../../../tests/encoder/progressive-transport/0034_limit_option_values.t): limit option values.
- [tests/encoder/progressive-transport/0035_limit_option_atomicity.t](../../../tests/encoder/progressive-transport/0035_limit_option_atomicity.t): limit option atomicity.
- [tests/encoder/progressive-transport/0036_presentation_pass_limit.t](../../../tests/encoder/progressive-transport/0036_presentation_pass_limit.t): presentation pass limit.
- [tests/cli/output-options/0018_update_progressive_max_seconds_image_regression.t](../../../tests/cli/output-options/0018_update_progressive_max_seconds_image_regression.t): short and environment time-budget routes reach both presentation consumers with deterministic one-pass output.
- [tests/encoder/progressive-transport/0037_presentation_time_limit.t](../../../tests/encoder/progressive-transport/0037_presentation_time_limit.t): presentation time limit.
- [tests/encoder/progressive-transport/0038_presentation_admitted_deadline.t](../../../tests/encoder/progressive-transport/0038_presentation_admitted_deadline.t): presentation admitted deadline.
- [tests/encoder/progressive-transport/0039_presentation_zero_limits.t](../../../tests/encoder/progressive-transport/0039_presentation_zero_limits.t): presentation zero limits.
- [tests/encoder/progressive-transport/0040_presentation_rebind_limits.t](../../../tests/encoder/progressive-transport/0040_presentation_rebind_limits.t): presentation rebind limits.
- [tests/encoder/progressive-transport/0041_animation_pass_limit_clock.t](../../../tests/encoder/progressive-transport/0041_animation_pass_limit_clock.t): animation pass limit clock.
- [tests/encoder/progressive-refinement/0107_animation_tail_time_limit.t](../../../tests/encoder/progressive-refinement/0107_animation_tail_time_limit.t): animation tail time limit.
- [tests/encoder/progressive-transport/0042_presentation_final_no_noise.t](../../../tests/encoder/progressive-transport/0042_presentation_final_no_noise.t): presentation final no noise.
- [tests/encoder/progressive-transport/0043_video_pair_disjoint_palettes.t](../../../tests/encoder/progressive-transport/0043_video_pair_disjoint_palettes.t): disjoint paired images retain independent palette colors and one source interval.
- [tests/encoder/progressive-transport/0044_video_stable_residual_age.t](../../../tests/encoder/progressive-transport/0044_video_stable_residual_age.t): unchanged targets carry residual age while changed targets reset it.
- [tests/encoder/progressive-transport/0045_video_latest_source_revalidation.t](../../../tests/encoder/progressive-transport/0045_video_latest_source_revalidation.t): the next repair uses the latest target rather than a stale source.
- [tests/encoder/progressive-transport/0046_video_structure_guard.t](../../../tests/encoder/progressive-transport/0046_video_structure_guard.t): reject a pixel improvement that worsens the declared spatial luminance loss.
- [tests/encoder/progressive-transport/0047_video_pair_deadline.t](../../../tests/encoder/progressive-transport/0047_video_pair_deadline.t): an exhausted pair slot does not emit or claim full convergence.
- [tests/encoder/progressive-transport/0048_video_pair_write_failure.t](../../../tests/encoder/progressive-transport/0048_video_pair_write_failure.t): repair write failure invalidates retained history.
- [tests/encoder/progressive-transport/0049_video_final_full_domain.t](../../../tests/encoder/progressive-transport/0049_video_final_full_domain.t): final refinement includes positions excluded from the paired repair.
- [tests/encoder/progressive-refinement/0108_progressive_boolean_syntax.t](../../../tests/encoder/progressive-refinement/0108_progressive_boolean_syntax.t): accept exact boolean long/short syntax and atomically reject textual or malformed values.

CLI precedence and selection reset are verified by [tests/cli/progressive/0007_limit_cli_environment_precedence.t](../../../tests/cli/progressive/0007_limit_cli_environment_precedence.t) and [tests/cli/progressive/0008_limit_selection_reset.t](../../../tests/cli/progressive/0008_limit_selection_reset.t).

The CLI rejects a custom output ICC before writing any output for [tests/cli/progressive/0009_output_icc_reject.t](../../../tests/cli/progressive/0009_output_icc_reject.t) and [tests/cli/progressive/0010_delta_repair_output_icc_reject.t](../../../tests/cli/progressive/0010_delta_repair_output_icc_reject.t).

A valid final setting takes precedence when the CLI reselects [tests/cli/progressive/0011_icc_progressive_reset_full.t](../../../tests/cli/progressive/0011_icc_progressive_reset_full.t), [tests/cli/progressive/0012_icc_delta_repair_reset.t](../../../tests/cli/progressive/0012_icc_delta_repair_reset.t) or [tests/cli/progressive/0013_progressive_output_reset_gamma.t](../../../tests/cli/progressive/0013_progressive_output_reset_gamma.t). Full output also overrides default progressive in [tests/cli/progressive/0014_icc_environment_progressive_reset.t](../../../tests/cli/progressive/0014_icc_environment_progressive_reset.t).

Existing named destinations are preserved on final ICC rejection in [tests/cli/progressive/0015_rejected_icc_preserves_outfile.t](../../../tests/cli/progressive/0015_rejected_icc_preserves_outfile.t) and [tests/cli/progressive/0016_rejected_delta_icc_preserves_outfile.t](../../../tests/cli/progressive/0016_rejected_delta_icc_preserves_outfile.t). A valid final configuration writes all inputs to the selected destination in [tests/cli/progressive/0017_icc_overrides_keep_outfile.t](../../../tests/cli/progressive/0017_icc_overrides_keep_outfile.t).

### Progressive GPU application coverage

These behavioral tests exercise deliberate-margin fixtures and canonical acceptance; they do not calibrate performance, automatic admission thresholds or perceptual quality. GPU-dependent cases skip when no device is available. Residual scan and global sampling are covered separately below; GPU summaries are never used to certify convergence.

| ID | Contract | Owning test |
| --- | --- | --- |
| PG-01 | Forced preparation uses the selected GPU when available and reports unsupported otherwise. | [tests/encoder/progressive-refinement/0067_prepare_force_policy.t](../../../tests/encoder/progressive-refinement/0067_prepare_force_policy.t) |
| PG-02 | Reject malformed lookup requests without publishing matches. | [tests/encoder/progressive-refinement/0118_gpu_lookup_validation.t](../../../tests/encoder/progressive-refinement/0118_gpu_lookup_validation.t) |
| PG-03 | Search ordered signed float palettes with first-slot ties. | [tests/encoder/progressive-refinement/0119_gpu_lookup_float_palette.t](../../../tests/encoder/progressive-refinement/0119_gpu_lookup_float_palette.t) |
| PG-04 | Isolate owners and refresh reused query and palette addresses. | [tests/encoder/progressive-refinement/0120_gpu_lookup_cache_isolation.t](../../../tests/encoder/progressive-refinement/0120_gpu_lookup_cache_isolation.t) |
| PG-05 | Preserve output on failure, allow AUTO fallback and recover. | [tests/encoder/progressive-refinement/0121_gpu_lookup_failure_fallback.t](../../../tests/encoder/progressive-refinement/0121_gpu_lookup_failure_fallback.t) |
| PG-06 | Match CPU zero-noise masks on sparse offset input. | [tests/encoder/progressive-refinement/0122_gpu_application_none.t](../../../tests/encoder/progressive-refinement/0122_gpu_application_none.t) |
| PG-07 | Preserve absolute noise phase, protected pixels and keep masks. | [tests/encoder/progressive-refinement/0123_gpu_application_bluenoise.t](../../../tests/encoder/progressive-refinement/0123_gpu_application_bluenoise.t) |
| PG-08 | Resume a forced GPU palette search with one-distance budgets. | [tests/encoder/progressive-refinement/0124_gpu_application_budget_resume.t](../../../tests/encoder/progressive-refinement/0124_gpu_application_budget_resume.t) |
| PG-09 | Reject equal canonical error even when GPU float distance rounds down. | [tests/encoder/progressive-refinement/0125_gpu_application_canonical_guard.t](../../../tests/encoder/progressive-refinement/0125_gpu_application_canonical_guard.t) |
| PG-10 | Commit decoded GPU repair colors only at the bound plane origin. | [tests/encoder/progressive-refinement/0126_gpu_public_commit.t](../../../tests/encoder/progressive-refinement/0126_gpu_public_commit.t) |
| PG-11 | Rebind to a new source and switch from GPU to CPU without stale data. | [tests/encoder/progressive-refinement/0127_gpu_public_rebind_transition.t](../../../tests/encoder/progressive-refinement/0127_gpu_public_rebind_transition.t) |
| PG-12 | Admit AUTO by selected population independently of dispatch size. | [tests/encoder/progressive-transport/0051_gpu_public_auto_admission.t](../../../tests/encoder/progressive-transport/0051_gpu_public_auto_admission.t) |
| PG-13 | Invalidate retained history after a GPU repair writer failure. | [tests/encoder/progressive-refinement/0128_gpu_public_write_failure.t](../../../tests/encoder/progressive-refinement/0128_gpu_public_write_failure.t) |
| PG-14 | Cancel after GPU selection and after GPU lookup, resuming each without early output. | [tests/encoder/progressive-refinement/0129_gpu_public_cancel_resume.t](../../../tests/encoder/progressive-refinement/0129_gpu_public_cancel_resume.t) |
| PG-15 | Retry a failed GPU batch on CPU while accounting for its work budget. | [tests/encoder/progressive-refinement/0130_gpu_application_auto_fallback.t](../../../tests/encoder/progressive-refinement/0130_gpu_application_auto_fallback.t) |

### Progressive GPU selection coverage

GPU residual masks are corrected against the canonical audit before global sampling. Sample strata and video weights do not depend on dispatch size. These tests verify functional contracts, not performance or perceptual calibration.

| ID | Contract | Owning test |
| --- | --- | --- |
| PS-01 | Preserve global sample positions and populations across filtered batches. | [tests/encoder/progressive-refinement/0131_gpu_global_strata.t](../../../tests/encoder/progressive-refinement/0131_gpu_global_strata.t) |
| PS-02 | Reject malformed global sampling requests before GPU submission. | [tests/encoder/progressive-refinement/0132_gpu_global_validation.t](../../../tests/encoder/progressive-refinement/0132_gpu_global_validation.t) |
| PS-03 | Preserve more than 128 global samples across bounded GPU dispatches. | [tests/encoder/progressive-refinement/0133_gpu_selection_global_samples.t](../../../tests/encoder/progressive-refinement/0133_gpu_selection_global_samples.t) |
| PS-04 | Resume GPU selection and sampling with one-unit work budgets. | [tests/encoder/progressive-refinement/0134_gpu_selection_budget_resume.t](../../../tests/encoder/progressive-refinement/0134_gpu_selection_budget_resume.t) |
| PS-05 | Restore canonical residuals omitted by a rounded float threshold. | [tests/encoder/progressive-refinement/0135_gpu_selection_threshold_guard.t](../../../tests/encoder/progressive-refinement/0135_gpu_selection_threshold_guard.t) |
| PS-06 | Preserve luminance priority masks and weighted sample populations. | [tests/encoder/progressive-transport/0052_gpu_selection_video_priority.t](../../../tests/encoder/progressive-transport/0052_gpu_selection_video_priority.t) |
| PS-07 | Account failed GPU selection work before AUTO resumes on CPU. | [tests/encoder/progressive-refinement/0136_gpu_selection_auto_fallback.t](../../../tests/encoder/progressive-refinement/0136_gpu_selection_auto_fallback.t) |
| PS-08 | Keep frozen mask thresholds and protected candidates on the GPU path. | [tests/encoder/progressive-refinement/0137_gpu_selection_ladder.t](../../../tests/encoder/progressive-refinement/0137_gpu_selection_ladder.t) |
| PS-09 | Reject stale GPU scan work after an ordinary update and rebind safely. | [tests/encoder/progressive-refinement/0138_gpu_scan_update_rebind.t](../../../tests/encoder/progressive-refinement/0138_gpu_scan_update_rebind.t) |
| PS-10 | Use GPU scan and lookup for disjoint paired images with independent palettes. | [tests/encoder/progressive-transport/0053_gpu_video_pair.t](../../../tests/encoder/progressive-transport/0053_gpu_video_pair.t) |

### Progressive GPU operation ordering coverage

GPU batches complete synchronously while the encoder operation gate owns the context. A waiting ordinary update or rebind receives the gate at the next preparation checkpoint; after output admission, the packet and retained-history commit finish first. Context teardown also waits for that gate, keeping source snapshots, host work and device caches alive through the active operation. These tests register an actual waiting thread at a completed GPU batch or the output-admission boundary. They do not inject a driver failure or suspend an in-flight device command.

| ID | Contract | Owning test |
| --- | --- | --- |
| PO-01 | Yield to a registered ordinary update after a real GPU scan. | [tests/encoder/progressive-refinement/0139_gpu_scan_pending_update.t](../../../tests/encoder/progressive-refinement/0139_gpu_scan_pending_update.t) |
| PO-02 | Yield to a registered ordinary update after a real GPU lookup. | [tests/encoder/progressive-refinement/0140_gpu_lookup_pending_update.t](../../../tests/encoder/progressive-refinement/0140_gpu_lookup_pending_update.t) |
| PO-03 | Suppress a prepared GPU repair when an update precedes admission. | [tests/encoder/progressive-transport/0054_gpu_pending_before_admission.t](../../../tests/encoder/progressive-transport/0054_gpu_pending_before_admission.t) |
| PO-04 | Commit an admitted GPU repair before a waiting ordinary update. | [tests/encoder/progressive-transport/0055_gpu_pending_after_admission.t](../../../tests/encoder/progressive-transport/0055_gpu_pending_after_admission.t) |
| PO-05 | Keep GPU binding storage alive until a waiting rebind owns the gate. | [tests/encoder/progressive-refinement/0141_gpu_pending_rebind.t](../../../tests/encoder/progressive-refinement/0141_gpu_pending_rebind.t) |
| PO-06 | Finish an admitted GPU repair before a waiting context destruction. | [tests/encoder/progressive-refinement/0142_gpu_pending_destroy.t](../../../tests/encoder/progressive-refinement/0142_gpu_pending_destroy.t) |

### Progressive GPU color interpretation coverage

The matrix below exercises the public repair API with all five working spaces, the four supported output interpretations and both RGB and HLS wire definitions. Each case uses an offset source rectangle with transparent holes and runs with zero noise and positional blue noise. Both GPU selection and lookup must actually execute under FORCE and admitted AUTO; OFF and AUTO below its population threshold must remain on CPU. The AUTO cases inherit encoder policy and distinguish the four eligible pixels from the six-pixel rectangle. The packet is independently decoded in the selected output coordinates and compared exactly with retained history; omitted pixels and the outside halo must remain unchanged. A fresh canonical audit must show strictly reduced error at every painted position in the selected working space.

Repair source preparation normalizes packed alpha before producing typed float samples, independently of the ordinary encoder's palette, lookup and GPU restrictions. Ordinary Display P3 encoding retains its own GPU rejection; support in this repair API does not expand the ordinary encoder or CLI baseline path.

The CPU comparison establishes backend consistency, not an independent reference for color-space conversion or a perceptual quality score. Exact packet/history agreement is checked only for fixtures whose nearest and runner-up lookup distances differ by more than `32 * FLT_EPSILON * max(1, runner_up_distance)`, bounding float subtraction, multiplication and accumulation error for both candidates (including fused evaluation). Query coordinates are the shared float positional queries; the oracle computes their distances in double. This margin is asserted at runtime before accepting exact agreement. General conversion correctness and numerical methods remain owned by [color-space handling](../colorspace-handling/README.md) and the [testing guide](../../testing/guide.md#intermediate-floating-point-error). Output interpretation is checked through API metadata; the SIXEL packet does not announce Display P3 or another wide-gamut interpretation.

| ID | Working space | Output coordinates | Wire definition | Owning test |
| --- | --- | --- | --- | --- |
| PC-01 | `srgb` | `srgb` | RGB | [tests/encoder/progressive-refinement/0143_gpu_gamma_gamma_rgb.t](../../../tests/encoder/progressive-refinement/0143_gpu_gamma_gamma_rgb.t) |
| PC-02 | `srgb` | `srgb` | HLS | [tests/encoder/progressive-refinement/0144_gpu_gamma_gamma_hls.t](../../../tests/encoder/progressive-refinement/0144_gpu_gamma_gamma_hls.t) |
| PC-03 | `srgb` | `srgb-linear` | RGB | [tests/encoder/progressive-refinement/0145_gpu_gamma_linear_rgb.t](../../../tests/encoder/progressive-refinement/0145_gpu_gamma_linear_rgb.t) |
| PC-04 | `srgb` | `srgb-linear` | HLS | [tests/encoder/progressive-refinement/0146_gpu_gamma_linear_hls.t](../../../tests/encoder/progressive-refinement/0146_gpu_gamma_linear_hls.t) |
| PC-05 | `srgb` | `smpte-c` | RGB | [tests/encoder/progressive-refinement/0147_gpu_gamma_smptec_rgb.t](../../../tests/encoder/progressive-refinement/0147_gpu_gamma_smptec_rgb.t) |
| PC-06 | `srgb` | `smpte-c` | HLS | [tests/encoder/progressive-refinement/0148_gpu_gamma_smptec_hls.t](../../../tests/encoder/progressive-refinement/0148_gpu_gamma_smptec_hls.t) |
| PC-07 | `srgb` | `display-p3` | RGB | [tests/encoder/progressive-refinement/0149_gpu_gamma_display_p3_rgb.t](../../../tests/encoder/progressive-refinement/0149_gpu_gamma_display_p3_rgb.t) |
| PC-08 | `srgb` | `display-p3` | HLS | [tests/encoder/progressive-refinement/0150_gpu_gamma_display_p3_hls.t](../../../tests/encoder/progressive-refinement/0150_gpu_gamma_display_p3_hls.t) |
| PC-09 | `srgb-linear` | `srgb` | RGB | [tests/encoder/progressive-refinement/0151_gpu_linear_gamma_rgb.t](../../../tests/encoder/progressive-refinement/0151_gpu_linear_gamma_rgb.t) |
| PC-10 | `srgb-linear` | `srgb` | HLS | [tests/encoder/progressive-refinement/0152_gpu_linear_gamma_hls.t](../../../tests/encoder/progressive-refinement/0152_gpu_linear_gamma_hls.t) |
| PC-11 | `srgb-linear` | `srgb-linear` | RGB | [tests/encoder/progressive-refinement/0153_gpu_linear_linear_rgb.t](../../../tests/encoder/progressive-refinement/0153_gpu_linear_linear_rgb.t) |
| PC-12 | `srgb-linear` | `srgb-linear` | HLS | [tests/encoder/progressive-refinement/0154_gpu_linear_linear_hls.t](../../../tests/encoder/progressive-refinement/0154_gpu_linear_linear_hls.t) |
| PC-13 | `srgb-linear` | `smpte-c` | RGB | [tests/encoder/progressive-refinement/0155_gpu_linear_smptec_rgb.t](../../../tests/encoder/progressive-refinement/0155_gpu_linear_smptec_rgb.t) |
| PC-14 | `srgb-linear` | `smpte-c` | HLS | [tests/encoder/progressive-refinement/0156_gpu_linear_smptec_hls.t](../../../tests/encoder/progressive-refinement/0156_gpu_linear_smptec_hls.t) |
| PC-15 | `srgb-linear` | `display-p3` | RGB | [tests/encoder/progressive-refinement/0157_gpu_linear_display_p3_rgb.t](../../../tests/encoder/progressive-refinement/0157_gpu_linear_display_p3_rgb.t) |
| PC-16 | `srgb-linear` | `display-p3` | HLS | [tests/encoder/progressive-refinement/0158_gpu_linear_display_p3_hls.t](../../../tests/encoder/progressive-refinement/0158_gpu_linear_display_p3_hls.t) |
| PC-17 | `oklab` | `srgb` | RGB | [tests/encoder/progressive-refinement/0159_gpu_oklab_gamma_rgb.t](../../../tests/encoder/progressive-refinement/0159_gpu_oklab_gamma_rgb.t) |
| PC-18 | `oklab` | `srgb` | HLS | [tests/encoder/progressive-refinement/0160_gpu_oklab_gamma_hls.t](../../../tests/encoder/progressive-refinement/0160_gpu_oklab_gamma_hls.t) |
| PC-19 | `oklab` | `srgb-linear` | RGB | [tests/encoder/progressive-refinement/0161_gpu_oklab_linear_rgb.t](../../../tests/encoder/progressive-refinement/0161_gpu_oklab_linear_rgb.t) |
| PC-20 | `oklab` | `srgb-linear` | HLS | [tests/encoder/progressive-refinement/0162_gpu_oklab_linear_hls.t](../../../tests/encoder/progressive-refinement/0162_gpu_oklab_linear_hls.t) |
| PC-21 | `oklab` | `smpte-c` | RGB | [tests/encoder/progressive-refinement/0163_gpu_oklab_smptec_rgb.t](../../../tests/encoder/progressive-refinement/0163_gpu_oklab_smptec_rgb.t) |
| PC-22 | `oklab` | `smpte-c` | HLS | [tests/encoder/progressive-refinement/0164_gpu_oklab_smptec_hls.t](../../../tests/encoder/progressive-refinement/0164_gpu_oklab_smptec_hls.t) |
| PC-23 | `oklab` | `display-p3` | RGB | [tests/encoder/progressive-refinement/0165_gpu_oklab_display_p3_rgb.t](../../../tests/encoder/progressive-refinement/0165_gpu_oklab_display_p3_rgb.t) |
| PC-24 | `oklab` | `display-p3` | HLS | [tests/encoder/progressive-refinement/0166_gpu_oklab_display_p3_hls.t](../../../tests/encoder/progressive-refinement/0166_gpu_oklab_display_p3_hls.t) |
| PC-25 | `lab-d65` | `srgb` | RGB | [tests/encoder/progressive-refinement/0167_gpu_cielab_gamma_rgb.t](../../../tests/encoder/progressive-refinement/0167_gpu_cielab_gamma_rgb.t) |
| PC-26 | `lab-d65` | `srgb` | HLS | [tests/encoder/progressive-refinement/0168_gpu_cielab_gamma_hls.t](../../../tests/encoder/progressive-refinement/0168_gpu_cielab_gamma_hls.t) |
| PC-27 | `lab-d65` | `srgb-linear` | RGB | [tests/encoder/progressive-refinement/0169_gpu_cielab_linear_rgb.t](../../../tests/encoder/progressive-refinement/0169_gpu_cielab_linear_rgb.t) |
| PC-28 | `lab-d65` | `srgb-linear` | HLS | [tests/encoder/progressive-refinement/0170_gpu_cielab_linear_hls.t](../../../tests/encoder/progressive-refinement/0170_gpu_cielab_linear_hls.t) |
| PC-29 | `lab-d65` | `smpte-c` | RGB | [tests/encoder/progressive-refinement/0171_gpu_cielab_smptec_rgb.t](../../../tests/encoder/progressive-refinement/0171_gpu_cielab_smptec_rgb.t) |
| PC-30 | `lab-d65` | `smpte-c` | HLS | [tests/encoder/progressive-refinement/0172_gpu_cielab_smptec_hls.t](../../../tests/encoder/progressive-refinement/0172_gpu_cielab_smptec_hls.t) |
| PC-31 | `lab-d65` | `display-p3` | RGB | [tests/encoder/progressive-refinement/0173_gpu_cielab_display_p3_rgb.t](../../../tests/encoder/progressive-refinement/0173_gpu_cielab_display_p3_rgb.t) |
| PC-32 | `lab-d65` | `display-p3` | HLS | [tests/encoder/progressive-refinement/0174_gpu_cielab_display_p3_hls.t](../../../tests/encoder/progressive-refinement/0174_gpu_cielab_display_p3_hls.t) |
| PC-33 | `din99d` | `srgb` | RGB | [tests/encoder/progressive-refinement/0175_gpu_din99d_gamma_rgb.t](../../../tests/encoder/progressive-refinement/0175_gpu_din99d_gamma_rgb.t) |
| PC-34 | `din99d` | `srgb` | HLS | [tests/encoder/progressive-refinement/0176_gpu_din99d_gamma_hls.t](../../../tests/encoder/progressive-refinement/0176_gpu_din99d_gamma_hls.t) |
| PC-35 | `din99d` | `srgb-linear` | RGB | [tests/encoder/progressive-refinement/0177_gpu_din99d_linear_rgb.t](../../../tests/encoder/progressive-refinement/0177_gpu_din99d_linear_rgb.t) |
| PC-36 | `din99d` | `srgb-linear` | HLS | [tests/encoder/progressive-refinement/0178_gpu_din99d_linear_hls.t](../../../tests/encoder/progressive-refinement/0178_gpu_din99d_linear_hls.t) |
| PC-37 | `din99d` | `smpte-c` | RGB | [tests/encoder/progressive-refinement/0179_gpu_din99d_smptec_rgb.t](../../../tests/encoder/progressive-refinement/0179_gpu_din99d_smptec_rgb.t) |
| PC-38 | `din99d` | `smpte-c` | HLS | [tests/encoder/progressive-refinement/0180_gpu_din99d_smptec_hls.t](../../../tests/encoder/progressive-refinement/0180_gpu_din99d_smptec_hls.t) |
| PC-39 | `din99d` | `display-p3` | RGB | [tests/encoder/progressive-refinement/0181_gpu_din99d_display_p3_rgb.t](../../../tests/encoder/progressive-refinement/0181_gpu_din99d_display_p3_rgb.t) |
| PC-40 | `din99d` | `display-p3` | HLS | [tests/encoder/progressive-refinement/0182_gpu_din99d_display_p3_hls.t](../../../tests/encoder/progressive-refinement/0182_gpu_din99d_display_p3_hls.t) |
| PC-41 | Ordinary encoding | `display-p3` | GPU admission still rejects before output | [tests/encoder/progressive-refinement/0183_gpu_p3_ordinary_boundary.t](../../../tests/encoder/progressive-refinement/0183_gpu_p3_ordinary_boundary.t) |

### Residual threshold contract tests

| ID | Contract | Owning test |
| --- | --- | --- |
| DR-0001 | Defaults. | [tests/delta/residual/0001_defaults.t](../../../tests/delta/residual/0001_defaults.t) |
| DR-0002 | Option routes. | [tests/delta/residual/0002_option_routes.t](../../../tests/delta/residual/0002_option_routes.t) |
| DR-0003 | Invalid option atomicity. | [tests/delta/residual/0003_invalid_option_atomicity.t](../../../tests/delta/residual/0003_invalid_option_atomicity.t) |
| DR-0004 | Dependent option atomicity. | [tests/delta/residual/0004_dependent_option_atomicity.t](../../../tests/delta/residual/0004_dependent_option_atomicity.t) |
| DR-0005 | Policy age reset. | [tests/delta/residual/0005_policy_age_reset.t](../../../tests/delta/residual/0005_policy_age_reset.t) |
| DR-0006 | Metric boundaries. | [tests/delta/residual/0006_metric_boundaries.t](../../../tests/delta/residual/0006_metric_boundaries.t) |
| DR-0007 | Signed filter. | [tests/delta/residual/0007_signed_filter.t](../../../tests/delta/residual/0007_signed_filter.t) |
| DR-0008 | Filter threshold boundary. | [tests/delta/residual/0008_filter_threshold_boundary.t](../../../tests/delta/residual/0008_filter_threshold_boundary.t) |
| DR-0009 | Cell boundaries. | [tests/delta/residual/0009_cell_boundaries.t](../../../tests/delta/residual/0009_cell_boundaries.t) |
| DR-0010 | Cpu three observations. | [tests/delta/residual/0010_cpu_three_observations.t](../../../tests/delta/residual/0010_cpu_three_observations.t) |
| DR-0011 | Gpu three observations. | [tests/delta/residual/0011_gpu_three_observations.t](../../../tests/delta/residual/0011_gpu_three_observations.t) |
| DR-0012 | Gpu bluenoise observations. | [tests/delta/residual/0012_gpu_bluenoise_observations.t](../../../tests/delta/residual/0012_gpu_bluenoise_observations.t) |
| DR-0013 | Runtime ceiling. | [tests/delta/residual/0013_runtime_ceiling.t](../../../tests/delta/residual/0013_runtime_ceiling.t) |
| DR-0014 | History reset. | [tests/delta/residual/0014_history_reset.t](../../../tests/delta/residual/0014_history_reset.t) |
| DR-0015 | Output failure. | [tests/delta/residual/0015_output_failure.t](../../../tests/delta/residual/0015_output_failure.t) |
| DR-0016 | Partial frame rejection. | [tests/delta/residual/0016_partial_frame_rejection.t](../../../tests/delta/residual/0016_partial_frame_rejection.t) |
| DR-0017 | Progressive conflict. | [tests/delta/residual/0017_progressive_conflict.t](../../../tests/delta/residual/0017_progressive_conflict.t) |
| DR-0018 | Metric without mask. | [tests/delta/residual/0018_metric_without_mask.t](../../../tests/delta/residual/0018_metric_without_mask.t) |
| DR-0019 | gpu metric none. | [tests/delta/residual/0019_gpu_metric_none.t](../../../tests/delta/residual/0019_gpu_metric_none.t) |
| DR-0020 | gpu metric bluenoise. | [tests/delta/residual/0020_gpu_metric_bluenoise.t](../../../tests/delta/residual/0020_gpu_metric_bluenoise.t) |
| DR-0021 | gpu cell edges none. | [tests/delta/residual/0021_gpu_cell_edges_none.t](../../../tests/delta/residual/0021_gpu_cell_edges_none.t) |
| DR-0022 | gpu cell edges bluenoise. | [tests/delta/residual/0022_gpu_cell_edges_bluenoise.t](../../../tests/delta/residual/0022_gpu_cell_edges_bluenoise.t) |
| DR-0023 | cpu a observations with the existing observation/keep contract. | [tests/delta/residual/0023_cpu_a_observations.t](../../../tests/delta/residual/0023_cpu_a_observations.t) |
| DR-0024 | cpu x observations with the existing observation/keep contract. | [tests/delta/residual/0024_cpu_x_observations.t](../../../tests/delta/residual/0024_cpu_x_observations.t) |
| DR-0025 | gpu a observations with the existing observation/keep contract. | [tests/delta/residual/0025_gpu_a_observations.t](../../../tests/delta/residual/0025_gpu_a_observations.t) |
| DR-0026 | gpu x observations with the existing observation/keep contract. | [tests/delta/residual/0026_gpu_x_observations.t](../../../tests/delta/residual/0026_gpu_x_observations.t) |
| DR-0027 | gpu metric a with the existing observation/keep contract. | [tests/delta/residual/0027_gpu_metric_a.t](../../../tests/delta/residual/0027_gpu_metric_a.t) |
| DR-0028 | gpu metric x with the existing observation/keep contract. | [tests/delta/residual/0028_gpu_metric_x.t](../../../tests/delta/residual/0028_gpu_metric_x.t) |
| DR-0029 | gpu cells a with the existing observation/keep contract. | [tests/delta/residual/0029_gpu_cells_a.t](../../../tests/delta/residual/0029_gpu_cells_a.t) |
| DR-0030 | gpu cells x with the existing observation/keep contract. | [tests/delta/residual/0030_gpu_cells_x.t](../../../tests/delta/residual/0030_gpu_cells_x.t) |
| DR-0031 | CPU/Metal A dither uses unperturbed targets and emitted RGB/HLS colors for post-lookup acceptance with direct/Eytzinger lookup. | [tests/dither/a-dither/0039_wire_a_rgb_none.t](../../../tests/dither/a-dither/0039_wire_a_rgb_none.t), [tests/dither/a-dither/0044_wire_a_rgb_eytzinger.t](../../../tests/dither/a-dither/0044_wire_a_rgb_eytzinger.t), [tests/dither/a-dither/0045_wire_a_hls_none.t](../../../tests/dither/a-dither/0045_wire_a_hls_none.t), [tests/dither/a-dither/0046_wire_a_hls_eytzinger.t](../../../tests/dither/a-dither/0046_wire_a_hls_eytzinger.t) |
| DR-0032 | CPU/Metal X dither uses unperturbed targets and emitted RGB/HLS colors for post-lookup acceptance with direct/Eytzinger lookup. | [tests/dither/x-dither/0045_wire_x_rgb_none.t](../../../tests/dither/x-dither/0045_wire_x_rgb_none.t), [tests/dither/x-dither/0050_wire_x_rgb_eytzinger.t](../../../tests/dither/x-dither/0050_wire_x_rgb_eytzinger.t), [tests/dither/x-dither/0051_wire_x_hls_none.t](../../../tests/dither/x-dither/0051_wire_x_hls_none.t), [tests/dither/x-dither/0052_wire_x_hls_eytzinger.t](../../../tests/dither/x-dither/0052_wire_x_hls_eytzinger.t) |

These numeric and decoded-output witnesses cover configured mask semantics, not a general perceptual quality gain. GPU tests require an available Metal application backend. Filter scale is in pixels; gains measured at one resolution do not establish gains at another.

### Indexed commit and writer coverage

| ID | Contract | Owning test |
| --- | --- | --- |
| IC-01 | A painted index updates only its declared plane origin. | [tests/encoder/indexed/0001_retained_origin.t](../../../tests/encoder/indexed/0001_retained_origin.t) |
| IC-02 | An approximate keep requests refinement. | [tests/encoder/indexed/0002_retained_approximate.t](../../../tests/encoder/indexed/0002_retained_approximate.t) |
| IC-03 | Paint count excludes kept pixels. | [tests/encoder/indexed/0003_retained_paint_count.t](../../../tests/encoder/indexed/0003_retained_paint_count.t) |
| IC-04 | Presentation marks identify accepted paint only. | [tests/encoder/indexed/0004_retained_paint_marks.t](../../../tests/encoder/indexed/0004_retained_paint_marks.t) |
| IC-05 | Accepted packets advance the baseline without display waits. | [tests/encoder/indexed/0005_retained_sequence.t](../../../tests/encoder/indexed/0005_retained_sequence.t) |
| IC-06 | A duplicate receipt cannot commit the update twice. | [tests/encoder/indexed/0006_retained_duplicate.t](../../../tests/encoder/indexed/0006_retained_duplicate.t) |
| IC-07 | A foreign receipt cannot change retained history. | [tests/encoder/indexed/0007_retained_wrong_receipt.t](../../../tests/encoder/indexed/0007_retained_wrong_receipt.t) |
| IC-08 | A live baseline reader blocks commit. | [tests/encoder/indexed/0008_retained_reader_pin.t](../../../tests/encoder/indexed/0008_retained_reader_pin.t) |
| IC-09 | An active body consumer blocks commit. | [tests/encoder/indexed/0009_retained_user_pin.t](../../../tests/encoder/indexed/0009_retained_user_pin.t) |
| IC-10 | A failed producer cannot commit an accepted stream. | [tests/encoder/indexed/0010_retained_failed_image.t](../../../tests/encoder/indexed/0010_retained_failed_image.t) |
| IC-11 | Abort leaves the previous committed bytes intact. | [tests/encoder/indexed/0011_retained_abort.t](../../../tests/encoder/indexed/0011_retained_abort.t) |
| IC-12 | Invalidation clears validity without inventing replacement RGB. | [tests/encoder/indexed/0012_retained_invalidate.t](../../../tests/encoder/indexed/0012_retained_invalidate.t) |
| IC-13 | Invalidation cannot race a prepared update. | [tests/encoder/indexed/0013_retained_busy_invalidate.t](../../../tests/encoder/indexed/0013_retained_busy_invalidate.t) |
| IC-14 | Unpublished rows cannot be consumed. | [tests/encoder/indexed/0014_indexed_unpublished.t](../../../tests/encoder/indexed/0014_indexed_unpublished.t) |
| IC-15 | A skipped sentinel is never interpreted as a palette index. | [tests/encoder/indexed/0015_indexed_kept_sentinel.t](../../../tests/encoder/indexed/0015_indexed_kept_sentinel.t) |
| IC-16 | An out-of-range painted index seals the producer as failed. | [tests/encoder/indexed/0016_indexed_invalid_paint.t](../../../tests/encoder/indexed/0016_indexed_invalid_paint.t) |
| IC-17 | Completion requires every source row to be published. | [tests/encoder/indexed/0017_indexed_early_complete.t](../../../tests/encoder/indexed/0017_indexed_early_complete.t) |
| IC-18 | Published rows survive release of the producer reference. | [tests/encoder/indexed/0018_indexed_published_lifetime.t](../../../tests/encoder/indexed/0018_indexed_published_lifetime.t) |
| IC-19 | A rejected header never issues an acceptance receipt. | [tests/encoder/indexed/0019_writer_failed_header.t](../../../tests/encoder/indexed/0019_writer_failed_header.t) |
| IC-20 | A rejected body remains sticky through end_image. | [tests/encoder/indexed/0020_writer_failed_body.t](../../../tests/encoder/indexed/0020_writer_failed_body.t) |
| IC-21 | Abort closes framing without an acceptance receipt. | [tests/encoder/indexed/0021_writer_abort.t](../../../tests/encoder/indexed/0021_writer_abort.t) |
| IC-22 | A failed header drains writer state for the next image. | [tests/encoder/indexed/0022_writer_reuse_after_failure.t](../../../tests/encoder/indexed/0022_writer_reuse_after_failure.t) |
| IC-23 | Keeping an uninitialized hole leaves it invalid. | [tests/encoder/indexed/0023_retained_invalid_keep.t](../../../tests/encoder/indexed/0023_retained_invalid_keep.t) |
| IC-24 | An exact keep preserves the committed wire color. | [tests/encoder/indexed/0024_retained_exact_keep.t](../../../tests/encoder/indexed/0024_retained_exact_keep.t) |
| IC-25 | The last resource user safely drains an abandoned update. | [tests/encoder/indexed/0025_retained_deferred_abort.t](../../../tests/encoder/indexed/0025_retained_deferred_abort.t) |
| IC-26 | NEON expands all 256 palette indexes to their exact emitted RGB. | [tests/encoder/indexed/0085_retained_neon_palette_256_rgb.t](../../../tests/encoder/indexed/0085_retained_neon_palette_256_rgb.t) |
| IC-27 | NEON preserves kept RGB while painting mixed lanes at a partial-plane origin. | [tests/encoder/indexed/0086_retained_neon_mixed_rgb.t](../../../tests/encoder/indexed/0086_retained_neon_mixed_rgb.t) |
| IC-28 | NEON preserves kept validity and marks painted mixed lanes valid. | [tests/encoder/indexed/0087_retained_neon_mixed_valid.t](../../../tests/encoder/indexed/0087_retained_neon_mixed_valid.t) |
| IC-29 | NEON records only painted mixed lanes in frame-local presentation marks. | [tests/encoder/indexed/0088_retained_neon_mixed_paint.t](../../../tests/encoder/indexed/0088_retained_neon_mixed_paint.t) |
| IC-30 | NEON counts painted mixed lanes exactly. | [tests/encoder/indexed/0089_retained_neon_mixed_count.t](../../../tests/encoder/indexed/0089_retained_neon_mixed_count.t) |
| IC-31 | NEON reports approximate keeps in a mixed block. | [tests/encoder/indexed/0090_retained_neon_mixed_refinement.t](../../../tests/encoder/indexed/0090_retained_neon_mixed_refinement.t) |
| IC-32 | An all-exact-keep NEON block does not request refinement. | [tests/encoder/indexed/0091_retained_neon_exact_keep_refinement.t](../../../tests/encoder/indexed/0091_retained_neon_exact_keep_refinement.t) |
| IC-33 | An all-approximate-keep NEON block requests refinement. | [tests/encoder/indexed/0092_retained_neon_all_approximate_refinement.t](../../../tests/encoder/indexed/0092_retained_neon_all_approximate_refinement.t) |
| IC-34 | An entirely kept NEON block preserves RGB. | [tests/encoder/indexed/0093_retained_neon_all_keep_rgb.t](../../../tests/encoder/indexed/0093_retained_neon_all_keep_rgb.t) |
| IC-35 | A missing skip plane paints every NEON lane with exact wire RGB. | [tests/encoder/indexed/0094_retained_neon_without_skip_rgb.t](../../../tests/encoder/indexed/0094_retained_neon_without_skip_rgb.t) |
| IC-36 | Kept sentinel indexes with a two-color palette never alter retained RGB. | [tests/encoder/indexed/0095_retained_neon_short_palette_sentinel.t](../../../tests/encoder/indexed/0095_retained_neon_short_palette_sentinel.t) |
| IC-37 | A scalar tail after a NEON block preserves the exact partial-plane RGB result. | [tests/encoder/indexed/0096_retained_neon_tail_rgb.t](../../../tests/encoder/indexed/0096_retained_neon_tail_rgb.t) |
| IC-38 | Rows shorter than 16 pixels select the scalar kernel. | [tests/encoder/indexed/0097_retained_subvector_scalar_backend.t](../../../tests/encoder/indexed/0097_retained_subvector_scalar_backend.t) |
| IC-39 | A fully painted NEON block writes exact wire RGB. | [tests/encoder/indexed/0098_retained_neon_fullpaint_rgb.t](../../../tests/encoder/indexed/0098_retained_neon_fullpaint_rgb.t) |
| IC-40 | A bounded NEON row range preserves all RGB outside that range. | [tests/encoder/indexed/0099_retained_neon_partial_rows_rgb.t](../../../tests/encoder/indexed/0099_retained_neon_partial_rows_rgb.t) |
| IC-41 | The scalar mixed-lane path preserves exact partial-plane RGB. | [tests/encoder/indexed/0100_retained_scalar_mixed_rgb.t](../../../tests/encoder/indexed/0100_retained_scalar_mixed_rgb.t) |
| IC-42 | The scalar path counts mixed painted lanes exactly. | [tests/encoder/indexed/0101_retained_scalar_mixed_count.t](../../../tests/encoder/indexed/0101_retained_scalar_mixed_count.t) |
| IC-43 | The scalar path reports mixed approximate keeps. | [tests/encoder/indexed/0102_retained_scalar_mixed_refinement.t](../../../tests/encoder/indexed/0102_retained_scalar_mixed_refinement.t) |
| IC-44 | An entirely kept NEON block preserves validity. | [tests/encoder/indexed/0103_retained_neon_all_keep_valid.t](../../../tests/encoder/indexed/0103_retained_neon_all_keep_valid.t) |
| IC-45 | An entirely kept NEON block preserves presentation marks. | [tests/encoder/indexed/0104_retained_neon_all_keep_paint.t](../../../tests/encoder/indexed/0104_retained_neon_all_keep_paint.t) |
| RG-01 | GPU binding preserves committed RGB. | [tests/encoder/retained/0001_gpu_bind_rgb.t](../../../tests/encoder/retained/0001_gpu_bind_rgb.t) |
| RG-02 | Binding the same device reuses allocations. | [tests/encoder/retained/0002_gpu_same_device.t](../../../tests/encoder/retained/0002_gpu_same_device.t) |
| RG-03 | A live read rejects device migration. | [tests/encoder/retained/0003_gpu_live_read_device.t](../../../tests/encoder/retained/0003_gpu_live_read_device.t) |
| RG-04 | An active update rejects device migration. | [tests/encoder/retained/0004_gpu_live_update_device.t](../../../tests/encoder/retained/0004_gpu_live_update_device.t) |
| RG-05 | GPU staging rejects an incomplete image. | [tests/encoder/retained/0005_gpu_stage_building.t](../../../tests/encoder/retained/0005_gpu_stage_building.t) |
| RG-06 | GPU commit requires a completed candidate. | [tests/encoder/retained/0006_gpu_unstaged_commit.t](../../../tests/encoder/retained/0006_gpu_unstaged_commit.t) |
| RG-07 | Staging leaves the read baseline unchanged. | [tests/encoder/retained/0007_gpu_staged_isolation.t](../../../tests/encoder/retained/0007_gpu_staged_isolation.t) |
| RG-08 | Aborting a candidate preserves committed RGB. | [tests/encoder/retained/0008_gpu_abort_isolation.t](../../../tests/encoder/retained/0008_gpu_abort_isolation.t) |
| RG-09 | GPU publication counts all 289 painted pixels across a full threadgroup and a short tail. | [tests/encoder/retained/0009_gpu_commit_count.t](../../../tests/encoder/retained/0009_gpu_commit_count.t) |
| RG-10 | GPU staging records frame-local painted pixels. | [tests/encoder/retained/0010_gpu_paint_mask.t](../../../tests/encoder/retained/0010_gpu_paint_mask.t) |
| RG-11 | Disabled presentation marks allocate no paint view. | [tests/encoder/retained/0011_gpu_paint_disabled.t](../../../tests/encoder/retained/0011_gpu_paint_disabled.t) |
| RG-12 | A wrong receipt cannot publish a GPU candidate. | [tests/encoder/retained/0012_gpu_wrong_receipt.t](../../../tests/encoder/retained/0012_gpu_wrong_receipt.t) |
| RG-13 | A repeated GPU commit is rejected. | [tests/encoder/retained/0013_gpu_repeated_commit.t](../../../tests/encoder/retained/0013_gpu_repeated_commit.t) |
| RG-14 | GPU publication advances the expected identity. | [tests/encoder/retained/0014_gpu_commit_identity.t](../../../tests/encoder/retained/0014_gpu_commit_identity.t) |
| RG-15 | CPU migration preserves the accepted GPU image. | [tests/encoder/retained/0015_gpu_cpu_migration.t](../../../tests/encoder/retained/0015_gpu_cpu_migration.t) |
| RG-16 | A pre-dispatch failure preserves committed RGB. | [tests/encoder/retained/0016_gpu_dispatch_failure.t](../../../tests/encoder/retained/0016_gpu_dispatch_failure.t) |
| RG-17 | A completed but failed GPU command preserves committed RGB. | [tests/encoder/retained/0017_gpu_completion_failure.t](../../../tests/encoder/retained/0017_gpu_completion_failure.t) |
| RG-18 | GPU history invalidation clears validity and advances epoch. | [tests/encoder/retained/0018_gpu_invalidate.t](../../../tests/encoder/retained/0018_gpu_invalidate.t) |
| RG-19 | Legacy CPU access updates coherent GPU storage. | [tests/encoder/retained/0019_gpu_legacy_map.t](../../../tests/encoder/retained/0019_gpu_legacy_map.t) |
| RG-20 | GPU statistics report the sole approximate keep at pixel 255 in a 17 by 17 image, including late SIMD groups. | [tests/encoder/retained/0020_gpu_refinement.t](../../../tests/encoder/retained/0020_gpu_refinement.t) |
| RG-21 | A full GPU update matches literal emitted colors. | [tests/encoder/retained/0021_gpu_full_rgb.t](../../../tests/encoder/retained/0021_gpu_full_rgb.t) |
| RG-22 | A partial GPU update preserves untouched RGB and validity. | [tests/encoder/retained/0022_gpu_partial_rgb.t](../../../tests/encoder/retained/0022_gpu_partial_rgb.t) |
| RG-23 | Kept sentinel indexes never overwrite retained RGB. | [tests/encoder/retained/0023_gpu_all_keep.t](../../../tests/encoder/retained/0023_gpu_all_keep.t) |
| RG-24 | Resident partial history preserves lookup indexes. | [tests/encoder/retained/0024_gpu_resident_indexes.t](../../../tests/encoder/retained/0024_gpu_resident_indexes.t) |
| RG-25 | Resident partial history preserves final skip bytes. | [tests/encoder/retained/0025_gpu_resident_skip.t](../../../tests/encoder/retained/0025_gpu_resident_skip.t) |
| RG-26 | Resident history avoids retained RGB upload. | [tests/encoder/retained/0026_gpu_resident_rgb_upload.t](../../../tests/encoder/retained/0026_gpu_resident_rgb_upload.t) |
| RG-27 | Resident history avoids validity upload. | [tests/encoder/retained/0027_gpu_resident_valid_upload.t](../../../tests/encoder/retained/0027_gpu_resident_valid_upload.t) |
| RG-28 | A moving rectangle preserves the prior accepted update. | [tests/encoder/retained/0028_gpu_moving_rectangles.t](../../../tests/encoder/retained/0028_gpu_moving_rectangles.t) |
| RG-29 | A later rectangle never publishes an aborted candidate. | [tests/encoder/retained/0029_gpu_abort_then_move.t](../../../tests/encoder/retained/0029_gpu_abort_then_move.t) |
| RG-30 | A later rectangle never publishes a failed candidate. | [tests/encoder/retained/0030_gpu_failure_then_move.t](../../../tests/encoder/retained/0030_gpu_failure_then_move.t) |
| RG-31 | A later GPU rectangle preserves an intervening CPU edit. | [tests/encoder/retained/0031_gpu_legacy_then_move.t](../../../tests/encoder/retained/0031_gpu_legacy_then_move.t) |
| RG-32 | A later GPU rectangle preserves invalidated holes. | [tests/encoder/retained/0032_gpu_invalidate_then_move.t](../../../tests/encoder/retained/0032_gpu_invalidate_then_move.t) |

The resident-history tests check literal emitted colors, validity, receipt isolation, device migration and successive partial updates. The existing GPU comparison, partial-refresh and residual-observation cases also exercise the upper encoder aliases after publication. Transfer counters distinguish native buffers from an upload fallback. Injected failures before dispatch and after completion test candidate isolation; they do not simulate an actual device reset. GPU cases skip when no usable device is available.

| ID | Contract | Owning test |
| --- | --- | --- |
| RP-0033 | advance without receipt. | [tests/encoder/retained/0033_advance_without_receipt.t](../../../tests/encoder/retained/0033_advance_without_receipt.t) |
| RP-0034 | direct missing receipt. | [tests/encoder/retained/0034_direct_missing_receipt.t](../../../tests/encoder/retained/0034_direct_missing_receipt.t) |
| RP-0035 | direct reject resolved. | [tests/encoder/retained/0035_direct_reject_resolved.t](../../../tests/encoder/retained/0035_direct_reject_resolved.t) |
| RP-0036 | advance reject direct. | [tests/encoder/retained/0036_advance_reject_direct.t](../../../tests/encoder/retained/0036_advance_reject_direct.t) |
| RP-0037 | abort preserves contract. | [tests/encoder/retained/0037_abort_preserves_contract.t](../../../tests/encoder/retained/0037_abort_preserves_contract.t) |
| RP-0038 | invalidate changes contract. | [tests/encoder/retained/0038_invalidate_changes_contract.t](../../../tests/encoder/retained/0038_invalidate_changes_contract.t) |
| RP-0039 | advance live reader. | [tests/encoder/retained/0039_advance_live_reader.t](../../../tests/encoder/retained/0039_advance_live_reader.t) |
| RP-0040 | advance stale identity. | [tests/encoder/retained/0040_advance_stale_identity.t](../../../tests/encoder/retained/0040_advance_stale_identity.t) |
| RP-0041 | advance repeat rejected. | [tests/encoder/retained/0041_advance_repeat_rejected.t](../../../tests/encoder/retained/0041_advance_repeat_rejected.t) |
| RP-0042 | advance exact rgb. | [tests/encoder/retained/0042_advance_exact_rgb.t](../../../tests/encoder/retained/0042_advance_exact_rgb.t) |
| RP-0043 | GPU resolved history: rgb | [tests/encoder/retained/0043_advance_gpu_rgb.t](../../../tests/encoder/retained/0043_advance_gpu_rgb.t) |
| RP-0044 | GPU resolved history: partial | [tests/encoder/retained/0044_advance_gpu_partial.t](../../../tests/encoder/retained/0044_advance_gpu_partial.t) |
| RP-0045 | GPU resolved history: keep | [tests/encoder/retained/0045_advance_gpu_keep.t](../../../tests/encoder/retained/0045_advance_gpu_keep.t) |
