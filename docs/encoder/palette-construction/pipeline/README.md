# Palette Construction Pipeline Architecture

## Purpose

Palette construction is a sequence of distinct decisions. Sampling chooses
which source pixels represent the image, binning converts those samples into a
weighted color population, and quantization selects palette entries from that
population. These decisions must remain independently selectable even when the
runtime fuses their implementations.

This document defines the target architecture and the migration invariants for
introducing independent sampling and binning policies. It complements
[Palette Quantization](../quantization/README.md), which explains the mathematical
objectives of the palette solvers.

## Logical pipeline

The fixed-palette branch has the following logical data flow:

```text
loaded frame
    |
    v
sampling
    |
    v
sample point stream
    |
    v
palette-colorspace transform (-X)
    |
    v
binning
    |
    v
weighted point set
    |
    v
quantization (-Q)
    |
    v
palette finalization -> lookup preparation -> palette application
```

The stages have separate responsibilities:

- sampling chooses which spatial observations enter palette construction;
- the palette-colorspace transform defines the coordinates in which colors are
  clustered;
- binning aggregates sample mass in that color space;
- quantization selects at most `K` representatives from the resulting point
  set.

The normal image-processing branch and palette branch join only after the
palette and its lookup preparation are ready. A supplied-palette path may skip
sampling, binning, and quantization completely.

## Sampling policy

Sampling controls extraction from the source image. Its policy includes the
selection method, target population, deterministic seed where applicable, and
small-region preservation. It does not choose histogram precision or a
palette solver.

The policy is expected to grow around a structure such as:

```text
method = auto | full | grid | stratified | random
target = COUNT
solid = on | off
seed = INTEGER
```

The current adaptive grid and solid-region augmentation behavior must be
representable without changing output during migration. Solid-region
augmentation currently repeats selected colors to increase their influence.
The target point-stream contract should express that influence as an explicit
base weight and retain its origin:

```text
sample point:
    color
    base weight
    provenance = grid | solid | reserved
```

An explicit weight prevents a later binning implementation from accidentally
discarding the protection provided to a small solid-colored feature.

`-4`/`--sampling-policy=auto|full-frame|adaptive-grid` selects which source pixels feed palette construction. `SIXEL_SAMPLING_POLICY` supplies the environment default; an explicit command-line value takes precedence. `auto` resolves to `adaptive-grid` with reason `sampling-default`, independently of thread count, clip, resize, colorspace work, and palette-worker availability. An input that cannot use adaptive sampling resolves to `full-frame` with reason `input-metadata` instead: a palette-format frame whose palette is retained, a fixed or reused palette, or a disabled palette job. This eligibility depends only on the input and encoder configuration, so it does not reintroduce a thread-count dependency. Explicit policies retain reason `explicit`.

| Effective sampling | Input source | Selection |
| --- | --- | --- |
| `adaptive-grid` | configured crop in loaded-frame coordinates, before resize and colorspace preprocessing | `auto` or explicit `adaptive-grid` |
| `full-frame` | output frame after clip, resize, and colorspace preprocessing | explicit `full-frame`, or the recorded automatic failure fallback below |

Adaptive sampling owns its sample and runs before preprocessing can mutate the loaded frame. It runs synchronously when no palette worker is admitted. Full-frame sampling borrows the preprocessed frame. Both execute through the sample filter vtable and produce the same typed sample-stream artifact.

`-4 POLICY:solid=on|off` (short `S`, environment `SIXEL_SAMPLING_SOLID`, default `on`) controls solid-region augmentation of adaptive-grid samples. `off` skips the source scan entirely and the sample is the grid alone, so it is no longer independent of the grid phase: a thin solid feature enters the palette only in the phases where the grid lands on it. The scan is the dominant sampling cost on large frames (about 14% of encode cycles for 1866x1050 video), and delta updates retain previously painted cells, which hides most of that flicker in motion playback. Full-frame samples never run the scan, so the suboption has no effect there. The command-line value overrides the environment.

`-Q ...:sample_target=COUNT` controls the effective adaptive-grid target, without changing the selected policy. Without an override, the target is at least 4096 and at least 64 times the requested color count; high quality doubles it and full quality quadruples it. The grid stride is one when the cropped pixel count is at most that target. This does **not** guarantee equivalence to full-frame sampling: solid-region augmentation can append repeated colors even at stride one, and resize changes the full-frame source population. Therefore small images keep `adaptive-grid` and its recorded reason. Indexed loader frames are cloned and expanded to RGB888 before adaptive extraction, keeping the original frame available to preprocessing.

Resize can introduce colors absent from the loaded-frame sample, so `full-frame` remains useful when the output distribution should determine the palette. Clip limits the adaptive grid and the centers of solid-region checks to the crop. A solid-region check can read neighbors across the crop edge within the full frame. Both operations preserve automatic policy selection.

For eligible unmasked RGB888 frames, Metal, Vulkan and WebGPU can build the integer solid-color histogram on the device. Metal also scans normalized sRGB and linear-sRGB FP32 frames. It tests the same five-pixel cross in the loaded coordinates, keeps channel sums with 24 fractional bits, and leaves the ranked solid colors in FP32. The CPU and Metal use the same sample geometry and anchor selection. WebGPU reads the histogram back for the shared CPU color selection, so the feature preserves the adaptive sample and its tie order. By default the device scan needs a clip of at least 524,288 pixels, or 1,048,576 on WebGPU, whose separate upload and readback cost more; greedy threading removes that floor. Vulkan also scans only while [measured device headroom](../../execution-map/README.md#gpu-construction-and-load-headroom) selects the GPU. When the sample comes from the unchanged loaded frame, the Vulkan scan keeps its upload for the dither of that frame; a separate palette source, which no dither consumes, is scanned from the scanner's own input buffer.

Resolution and scheduling are ordered explicitly:

```text
frame work analysis
    -> resolve sampling independently of worker capacity
    -> allocate workers for the effective sampling policy
```

The scheduler admits an asynchronous palette job only for an eligible `adaptive-grid` job when the total thread budget minus active clip, resize, and colorspace work exceeds one. An admitted job receives `floor(N/2)` of the `N` execution slots while it overlaps preprocessing, and the main pre-plan keeps the rest; [encoder threading](../../../threading/encoder.md) describes the caller-local budgets and how a running float working-space conversion reclaims completed palette slots at chunk boundaries, while later stages use the full budget after collection. Full-frame and bypassed paths admit no palette job. A resize normally also needs linear-RGB colorspace work. These capacity checks affect overlap only: one thread always samples synchronously, and two threads do so when preprocessing consumes the spare capacity.

`LSXSPL1` records the requested and effective sampling names, input source,
lifecycle phase, resolution reason, thread count, heavy-operation count, and
both thread-budget admission and final palette-job readiness. Fixed, preserved,
and high-color palette paths mark sampling as bypassed.

The palette worker is an opportunistic overlap optimization, so inability to use it must not by itself stop encoding. A thread-creation failure after sampling can
preserve semantics by building synchronously from the same sample. If no
sample exists, or if the sampled palette builder itself fails, the current
implicit automatic sampling policy retries with the preprocessed full frame.
Sampling remains implicit and automatic even when `-Q` selects an explicit
quantizer. The latter retry is an availability fallback, but it is also an
execution-time sampling-policy change and must be reported as such.

The failure contract distinguishes worker initialization, sample creation, thread creation, worker colorspace conversion, palette construction, and lookup preparation. The `palette_contract` trace (`LSXPFB1`) records the stage, action, original status, and result. A failed builder's partial dither is never published.

| Failed stage | Automatic sampling action |
| --- | --- |
| `init`, `sample`, `worker-convert`, `worker-build` | Retry palette construction synchronously from the preprocessed full frame (`full-frame-sync`). |
| `thread-create` | Build synchronously from the completed sample (`same-sample-sync`); classify any subsequent failure by its actual stage. |
| `worker-post-build` | Exercise a late construction failure after policy state has committed; discard that attempt and retry the full frame (`full-frame-sync`). |
| `lookup` | Return the original status and additional diagnostic (`propagate`); never reconstruct the palette. |

Lookup preparation consumes an already finalized palette. Changing the sample population cannot repair a lookup configuration error or make a failed lookup allocation part of palette construction. This rule applies regardless of sampling origin or worker admission. Worker diagnostics move as raw markup into the collecting thread before its error is returned; transferring an existing diagnostic requires no allocation. A join performed only for cleanup does not overwrite a preprocessing error. FHEDT preparation remains inside the palette worker's budget and can overlap full-frame working-colorspace conversion.

A full-frame retry re-resolves sampling to `full-frame` from `preprocessed-frame`, records `fallback` as its reason, and marks it executed only after synchronous palette construction succeeds. It discards the failed attempt's samples, quantizer and binning execution state, and quantizer retry count while retaining requests and origins. This is necessary even when construction committed its policy state before a later palette-output failure. A thread-creation failure that successfully reuses its completed sample keeps `adaptive-grid` as the executed policy because its population did not change. The internal `_SIXEL_TEST_PALETTE_JOB_FAILURE=lookup` hook fails lookup preparation after palette construction in synchronous, worker, builtin, and mapfile paths; `worker-post-build` exercises the late construction retry independently of backend validation rules.

An explicit sampling policy does not silently inherit the automatic policy's
full-frame retry. Cross-policy fallback is permitted only when the resolver
has retained an automatic request origin and records the additional attempt.
An explicit request either uses the same sample or returns the failure unless
a separately specified fallback chain says otherwise. When it returns a
palette-worker failure, it preserves that failure status rather than replacing
it with the resolver's cross-policy rejection status.

Synchronous sample or palette-construction errors propagate when no worker is admitted. Worker-stage failures can instead enter the automatic full-frame retry described above. Thus failure outcomes and fallback palettes can still depend on worker admission; successful automatic resolution does not.

### Parallel adaptive extraction

Adaptive-grid extraction partitions grid rows into disjoint output ranges and scans solid regions into one private 4096-cell integer histogram per job. Histograms are merged in job order; farthest-point selection and round-robin solid-color repetition remain serial. Thread count does not change sample bytes, order, repeated-color weights, transparency, dimensions, or the reported sample row count. RGB888, expanded PAL8, and float32 grid copies share this contract, including clips, explicit sample targets, and high/full quality targets. Solid-region augmentation retains its byte-format eligibility (three or four bytes per pixel); float32 samples have no byte solid-color scan. Indexed expansion and packed-grayscale normalization finish before dispatch.

Parallel dispatch requires a threaded build, more than one available slot and at least 524288 pixels in the clipped source. This floor keeps 640×480 and 160×120 inputs serial to avoid pool setup costs. `SIXEL_SAMPLE_PARALLEL_MIN_PIXELS` overrides the floor; `-j auto:sample_min=PIXELS` (`:SPIXELS`) takes precedence through the runtime-policy registry. Zero removes the size floor but preserves the thread and row limits. Each phase uses at most one job per available slot and per sampled row. The caller runs the final job, so the pool adds at most N−1 threads. Partial-histogram allocation or pool creation failure uses the serial path; rejected submissions run on the caller without overlapping accepted ranges. See [encoder threading](../../../threading/encoder.md#adaptive-sample-extraction) for budget scopes and timeline events.

`sixel_encoder_set_reserved_palette(encoder, rgb, count)` copies an ordered list of distinct sRGB RGB888 colors into the leading palette slots. Set it before attaching playback; zero clears the list. Reserved colors bypass quantization, merge, cover and snapping, while working-space conversion and the final output color definition still apply. The requested total color budget includes these entries and any alpha/6delta key; at least one generated image color must remain. Duplicate colors, insufficient budgets, supplied/highcolor palettes and indexed output inputs are rejected. Failed setter or option changes retain the previous reservation and configuration.

`sixel_playback_options_t.palette_source` optionally supplies a separate immutable true-color frame for sampling. Its dimensions are independent of the submitted composite, and its pixel format and colorspace must match that composite. An explicit analytic sRGB definition matches implicit gamma sRGB in either position. Playback compares analytic RGB definitions by their D50 colorants and channel transfer functions, and ICC definitions by their complete profile bytes. Crop and resize settings do not transform this source. Adaptive sampling keeps its normal bounded sample target; explicit full-frame and automatic full-frame retries sample the entire separate source. Submission retains the source wrapper until completion, including cancellation; borrowed pixel storage must also remain valid through the completion callback. Full-frame work that requires private storage clones only this source. A null source uses the submitted image. Options initialized with the previous structure size preserve that behavior without accessing a trailing field.

The [playback guide](../../playback.md#choose-how-palettes-are-made) explains how separate palette sources and reserved colors fit into an application's frame queue.

## Binning policy

Binning consumes points after their palette-colorspace coordinates are known. It
controls how sample mass is aggregated, independently of the quantizer that
will consume the result.

The top-level `-5`/`--binning-policy=POLICY` option and its
`SIXEL_BINNING_POLICY` environment default distinguish:

```text
mode = auto | none | exact | hard | soft
bits = INTEGER
kernel = trilinear
grid-map = POLICY
```

The binning policy has one command-line spelling and one environment spelling. Quantizer suboptions do not select the binning policy. Diagnostics retain `environment`, `explicit`, or `auto` provenance after precedence is applied.

The modes have these intended meanings:

- `none` preserves the individual sample sequence;
- `exact` combines only identical color coordinates;
- `hard` assigns all of a sample's mass to one finite grid cell;
- `soft` distributes the mass among neighboring cells according to a kernel.

The distinction between `none` and `exact` matters. Combining duplicate points
preserves many weighted objectives, but it may change initialization order,
candidate identity, or medoid selection. It must not be described as a
universally invisible optimization.

Dense and compact-sparse storage are implementation backends, not binning
policies. The planner may choose between them from the finite bin domain,
estimated occupied cells, and memory budget. They should appear in diagnostics
but should not become stable user-facing semantics.

The internal contract represents these axes independently. `none` uses a
direct point sequence; `exact` uses no finite grid and combines only equal
coordinates; `hard` uses a finite grid without a distribution kernel; and
`soft` uses a finite grid plus an explicit kernel. The initial kernel is
trilinear, so one source point can contribute to at most eight grid cells.
`dense` and `compact-sparse` identify storage selected for `hard` or `soft`;
they do not alter the requested binning policy.

The resolved binning state records the source point count and a strict upper
bound on output entries. For a three-dimensional grid with `b` bits per axis,
the bound is:

```text
none or exact: source point count
hard:          min(source point count, 2^(3b))
soft:          min(8 * source point count, 2^(3b))
```

The multiplication saturates before applying the finite-domain bound, so an
untrusted point count cannot wrap the allocation estimate. This upper bound is
not an occupancy prediction and must not by itself force a dense allocation.

### Range adaptation at a fixed depth

[Preserving tones through a fade](range-adaptation.md) explains the addressing mechanism with images and diagrams; the [measurement companion](range-measurements/README.md) compares decoded quality and encoding cost across fades, ordinary images, quantizers and palette sizes.

The CPU collectors below can refine hard-bin addresses from the retained sample distribution. This is a per-build addressing map at the selected depth, separate from the future [automatic depth selection](#adaptive-hard-grid-resolution). Distribution collection and final aggregation use the same retained samples, with no thumbnail, resampling, or change to solver coordinates. Between them, bounded occupancy probes select a feasible map without running a quantizer.

| Phase | Operation | Result |
| --- | --- | --- |
| First pass | The palette-colorspace filter collects exact marginal value counts and safe-tone evidence, excluding hidden samples. | Immutable statistics and aligned native-space safe-tone projections. |
| Activation probe | Binning counts occupied nominal cells and distinct safe colors within those cells. | A strict shortage decision and a recovery-capacity bound. |
| Between passes | Binning reduces the marginals, proposes subdivisions and verifies candidate occupancy against its budget. | A frozen feasible map; at most eight candidate probes at strength 100. |
| Second pass | Replay the same population with the same visibility exclusions and aggregate through that map. | Histogram moments or weighted points in the original color coordinates. |

Use `--binning-policy=auto:strength=N` (or `-5 auto:SN`) with integer `N` from 0 through 100 and default 100. `SIXEL_BINNING_RANGE_STRENGTH` supplies the environment default; an explicit suboption takes precedence. Strength 0 skips adaptive statistics and retains the nominal grid. Nonzero strength limits both spare-address allocation and the extra candidate budget. Unsupported collectors ignore range adaptation; explicit non-auto binning modes do not accept this suboption.

Refinement requires both `H < P` and `U > H`: `H` is the occupied nominal histogram count, `P` the requested palette size, and `U` the distinct sampled gamma-RGB triplets after bounded byte rounding and the SIXEL safe-tone table. `U` saturates at 1024, preserving the decision for every supported `P`. The probe stops when `H` reaches `min(P, U)`; its trace distinguishes complete counts from sufficient lower bounds. A deficit without additional safe tones retains the nominal map.

Let `R` count distinct `(nominal cell, safe RGB triplet)` pairs, saturated at 1024. Counting within cells preserves pre-existing boundaries when the same safe color straddles them. The candidate budget is `H + floor((min(F * P, R) - H) * N / 100)`, where `F` is 2 for k-means and k-medoids, and 1 for byte Heckbert and k-center. The actual resolved quantizer supplies this policy, including when `-Q auto` selects it. A bounded search keeps only maps whose measured occupancy fits the budget; moving subdivision boundaries makes occupancy nonmonotone, so this is the strongest tested feasible map, not a global optimum.

Within a nominal cell, refinement addresses use the sample's gamma-RGB safe tone projected into native clustering coordinates. Samples with the same safe RGB triplet therefore cannot gain different refinement addresses in that cell. Original coordinates and weights still feed histogram moments and solvers. The producer reuses a matching gamma source when available, otherwise converts the complete native triplet; binning performs no color conversion. This is the library's gamma-RGB output model, not destination ICC or terminal characterization. Local and global gradients remain disabled.

Only empty nominal intervals donate addresses. Each occupied interval keeps at least one, preserving sparse bright intervals beside dense dark ramps without percentile clipping. At trial strength `S`, an axis with `O` occupied intervals and `L` available addresses receives at most `O + floor((L - O) * S / 100)` addresses. Extra addresses go to the interval with the largest count-weighted variance divided by squared subdivision count. Byte intervals cannot exceed their observed integer span. An axis without spare addresses or useful subdivisions retains its nominal map.

For `b` bits, an axis still has at most `2^b` addresses; the three-axis entry bound above is unchanged. Alpha keeps its nominal grid. Only grouping addresses change: source coordinates, accumulated mass and solver-distance scales remain intact. The map is local to one palette build and is frozen before aggregation, so a later sample cannot redefine an earlier histogram entry. Bright-interval preservation applies to this aggregation stage; a final palette with fewer entries can still merge colors, and range adaptation does not guarantee identical UI pixels or eliminate source banding.

The activation conditions are specific to each collector. Sharing the address helper does not extend a quantizer's supported top-level binning modes.

| Collector | Range adaptation enabled |
| --- | --- |
| Byte Heckbert | RGB/RGBA fast-pack histogram, lookup policy `auto`, non-reversible input. Native float histograms and explicit lookup policies keep their own behavior. |
| K-means | Requested binning `auto` resolved to `hard`. Explicit `hard` keeps the nominal grid. |
| K-center | Hard binning selected by `auto` or the default profile. Explicit `hard` keeps the nominal grid. |
| K-medoids | Automatic non-reversible candidate collection. The later nearest-observed representative scan reuses the frozen map. |

Explicit `hard` does not request adaptive axis statistics. Palette-colorspace conversion still runs if the sample coordinates require it; when neither conversion nor statistics is needed, orchestration omits that filter. An applicable `auto` collector with nonzero strength requests statistics even when the transform is identity. Unsupported explicit binning/solver combinations remain errors.

The shared `none`, `exact` and `soft` modes do not apply this refinement. A fixed `binbits` or `histbits` value bounds the address count even when the applicable automatic collector refines its intervals. The [range-adaptation contract tests](#range-adaptation-contracts) cover narrow ramps with highlights, unchanged fully occupied grids, constants, native coordinates and visibility exclusions. Quality and processing cost depend on the resulting occupied population and encoded stream, so they require separate measurement.

## Progressive automatic resolution

Sampling and binning are independent explicit policies, but their `auto`
values are resolved only when the next stage needs a concrete value. The
quantizer declares capabilities and preferences; it does not implement
sampling or binning itself.

```text
frame metadata -> resolve sampling -> sampling
                                      |
                                      v
                 sample metadata -> resolve binning -> binning
                                                        |
                                                        v
                         weighted-point metadata -> quantization
```

An unresolved value remains part of the per-frame plan until its execution
boundary is reached. Resolution follows these rules:

| Sampling | Binning | Resolver action |
| --- | --- | --- |
| `auto` | `auto` | Resolve sampling first, then select the measured hard binning profile when the quantizer supports it. |
| explicit | `auto` | Select hard binning when supported, otherwise choose the quantizer-compatible form. |
| `auto` | explicit | Resolve sampling without replacing the explicit binning policy. |
| explicit | explicit | Validate the combination without replacing it. |

The current capability table describes implemented artifact entry points, not
what an algorithm could support after a future adapter is written:

| Quantizer | Raw samples | Weighted points | Fractional weights | Requires observed representatives | Additional moments |
| --- | --- | --- | --- | --- | --- |
| Heckbert | yes | no | no | no | no |
| K-means | yes | yes | yes | no | no |
| K-medoids | yes | no | no | yes | no |
| K-center | yes | yes | no | no | no |

K-center consumes the shared weighted-point-set artifact. It accepts unit or
integral bin weights, but not fractional weights, because its pruning and
candidate-selection stages retain integer population counts. K-medoids still
builds a private weighted candidate structure and therefore remains `no` until
its public quantizer boundary consumes the shared artifact. K-medoids also
replaces each histogram-bin mean by its nearest observed input color before
solving, whereas K-center solves over histogram-bin means under hard binning.
Only K-medoids therefore declares the observed-color constraint. The `auto`
quantizer name has no capabilities of its own; a resolver must first select a
concrete family.

Stage resolvers are pure functions over explicit input and result structures.
They neither mutate the per-frame lifecycle state nor read process-wide option
overrides. The caller applies a successful selection to the owning state before
execution. A failed selection leaves both the plan and result object unchanged.
The sampling compatibility wrapper uses this contract before scheduler
allocation. K-means resolves binning at point-set construction after sampling.
The multi-fixture quality and performance measurements below make `hard` the
automatic profile for quantizers that consume weighted points without an
observed-representative constraint. Quantizers without weighted-point support
resolve to `none`, while a quantizer that requires observed representatives
resolves to `exact`. Soft binning remains available only by explicit request.

An explicit unsupported combination is rejected during resolution. In
particular, soft binning requires a weighted-point consumer that accepts
fractional weights, while hard binning cannot feed a quantizer that requires
representatives to remain observed input colors. The `exact` and `hard`
artifacts are executable by K-means and K-center. Soft is executable only by
K-means. Other quantizers remain unsupported until their palette-builder
boundaries consume the shared weighted-point-set artifact. Resolver failure
never triggers an allocation-time or execution-time algorithm fallback.

Wave 7b exposes the top-level option at the encoder boundary. Palette
construction preflights compatibility without committing the quantizer to the
per-frame lifecycle state. The palette builder resolves the concrete consumer
only when it is ready to construct the palette. Thus
`-Qauto --binning-policy=hard` and `-Qauto --binning-policy=exact`, `hard`, or `soft` select K-means, while an
incompatible explicit quantizer is rejected. This capability preflight runs
before sampling and scheduler allocation, so a known policy error cannot be
misclassified as a worker failure or enter the full-frame sampling fallback.
K-means `auto` binning remains unresolved until its point-set builder reaches
the binning boundary. The encoder does not duplicate the profile decision from
frame dimensions or scheduler state.

Only a successful palette-builder attempt commits quantizer and binning state
to the encode DAG. Each quantizer-engine retry uses an attempt-local binning
state. The dither call copies that state into the palette instance's build
context and copies the result out after `generate()`; no process-global or
thread-local pointer refers to the encoder's stack frame. Concurrent palette
instances are therefore independent, and re-entry on one active instance is
rejected instead of overwriting another operation's result target.

K-means, K-center, K-medoids and Heckbert choose their engine from the actual input type. A failed typed float build returns its error without byte narrowing or an alternate-solver retry; see [ordinary float generators](../quantization/README.md#ordinary-float-iterative-solvers). Where historical fallback remains available for true byte input, a successful fallback records the solver that actually produced the palette with `fallback` as its reason and discards the failed attempt's binning state. A fallback is rejected when its solver cannot consume an explicit `exact`, `hard`, or `soft` artifact; it cannot silently erase that request. An asynchronous palette worker commits effective policy, origin, lifecycle phase, resolution reason, and actual source-point count only after its successful attempt, before collection completes.

When automatic adaptive sampling falls back to the full preprocessed frame,
binning keeps its request and origin but resolves its sample-dependent metadata
again against the replacement sample stream.

When `-Qauto` is also requested, the planner retains a quantizer candidate set.
If binning needs a concrete consumer capability, the quantizer family is
resolved at that boundary rather than at the beginning of the frame. Remaining
quantizer subpolicies may stay unresolved until the weighted point set exists.
Candidate selection may use palette size, frame dimensions, colorspace,
quality profile, sample count, and memory budget. It must be deterministic for
the same inputs and settings.

Each quantizer must declare whether it accepts raw samples, weighted points, fractional weights, observed-color representatives, and additional moments. An unsupported explicit combination is an error. Only an `auto` input may be replaced during planning. Each effective choice is fixed before its owning stage executes and is never reopened within that attempt. A solver or automatic sampling fallback is an explicit attempt transition: it must be compatible with the requested artifact, record the effective solver, and leave the frame state unchanged if the fallback is rejected.

Soft binning can contribute one sample to as many as eight cells for a
trilinear three-dimensional kernel. Sparse capacity estimates must be bounded
by both the contribution count and the finite grid domain:

```text
maximum occupied entries =
    min(sample count * maximum contributions per sample,
        addressable bin count)
```

The effective plan must be visible in verbose diagnostics and measurement
metadata, including the requested values, resolution phase, resolved policies,
storage backend, estimated allocation, and resolution reason. Request origin
and lifecycle are separate: an `auto` request remains identified as `auto`
after an effective value has been selected.

## Filter and artifact boundaries

Logical stages are filters. Orchestration code creates concrete filters through
the filter factory and executes them through `sixel_filter_run()`. It must not
call a concrete filter's initializer, apply function, or whole-frame execution
helper directly. Concrete execution entry points remain private to the owning
filter implementation.

The current filter I/O contract carries frame slots. The target palette branch
requires typed artifacts so that a point stream or weighted point set is not
disguised as an image frame:

```text
FRAME -> SAMPLE_STREAM -> WEIGHTED_POINT_SET -> PALETTE -> LOOKUP
```

The `SAMPLE_STREAM` representation accepts either a frame payload adapter or a
borrowed flat pixel buffer. It records the effective sampling policy, input
source, point count, pixel format, colorspace, and storage ownership. Frame
streams also retain their dimensions. A borrowed full-frame view never changes
the frame reference count; an owned adaptive sample transfers its frame
reference into the artifact. The flat-buffer form carries no invented image
geometry and allows palette engines to expose an already contiguous sample
population even when its point count cannot be represented as a frame width.
It is borrowed for the duration of one filter execution and cannot be
refreshed as a frame-backed stream.

The `palette-colorspace` filter consumes a sample stream and publishes a stream in the requested `-X` coordinates. Its configuration separates conversion from statistics collection. A conversion owns a cloned output payload and leaves its input untouched; an identity transform borrows the input payload. Both preserve sampling policy and source metadata. Working-space conversion (`-W`) belongs to the image-processing branch and does not determine the coordinate system of these statistics.

`SAMPLE_STREAM` and the unaggregated point-set adapter carry a reference-counted statistics object, independent of filter lifetime. It contains the coordinate-space tag, byte/float domain, visible count, axis extrema, exact marginals and bounded distinct gamma-RGB safe-tone count. Bytes use 256 counters per axis; floats use sparse tables of finite values. Float samples also carry aligned safe RGB keys and native-space projections. The distinct counter and conversion cache saturate at 1024; aligned projections continue for every visible sample. Statistics are immutable after publication. Neither the artifact nor its producer selects a grid, palette size, strength or solver.

Binning consumes these observations without collecting marginal distributions or performing safe-tone color conversion. Its activation and candidate-budget probes inspect retained points on the consumer's grid. It validates coordinate-space and storage-domain tags before adaptation. Source-changing operations invalidate observations: frame-stream refresh drops its reference, while palette adapters reuse attempt statistics only for the same buffer, length and pixel format. Alpha compaction, gamut mapping, normalization and fallback populations request fresh statistics after coordinates settle. A failed producer publishes neither partial statistics nor a partial output artifact.

Spatial neighborhoods belong to the sampling stage; binning has no source-image neighborhood access. Local and global gradient statistics are not currently collected. Adding them requires a sampling-owned observation contract, distinct from marginal color distributions.

The byte-layout boundary remains canonical: a buffer consumed by binning is
RGB888 or RGBA8888. K-center adapts packed ARGB8888, BGRA8888, and ABGR8888
inputs to RGBA8888 before binding the stream, preserving alpha values without
premultiplication or compositing. This keeps pixel-layout conversion out of
the binning algorithm while retaining the public dither input contract.

The `WEIGHTED_POINT_SET` contract carries three interleaved coordinates in the
palette colorspace, output weights, the source and output point counts, total
sample mass, the effective binning semantics, the storage backend, and the
entry-capacity bound. An unaggregated `none` result may omit its weight array to
represent unit weights. `exact`, `hard`, and `soft` results must carry explicit
weights; otherwise a downstream quantizer could silently discard aggregation
mass. Borrowed and owned arrays are distinct artifact states, and a failed
ownership transfer leaves the caller's pointer slots unchanged.

K-means exact, hard, and soft binning and K-center none, exact, and hard
binning execute through the `binning` filter vtable. The filter accepts only
the unit-mass form of an unaggregated `none` artifact and publishes an owned
weighted artifact. This restriction avoids accepting weighted input until
re-binning has a specified mass-validation contract. Hard and soft use the
compact sparse histogram retained from the K-means implementation. K-means
keeps native hash-table traversal order so the structural migration does not
perturb deterministic seeding and palette output. K-center requests ascending
packed-bin-key order for hard binning to preserve its historical dense-table
scan order. The residual histogram used by K-means feedback is a quantizer
operation, not a second preprocessing filter, although it reuses the same
compact histogram primitive.

K-center hard binning starts from a separate uniform-grid mapping with a half-open `[0, 256)` address domain. For nominal byte coordinates and `b` bits per axis, the nominal address is:

```text
bin(x) = floor(x * 2^b / 256)
```

Explicit `hard` preserves `((unsigned int)x) >> (8 - b)` behavior for integer bytes; the applicable automatic collectors can then apply [range adaptation](#range-adaptation-at-a-fixed-depth). The distinction from the general closed `[0, 255]` mapping is observable for fractional coordinates near a bin boundary. Float input outside the nominal range expands the addressing bounds before this mapping; the original sample coordinates remain unchanged. Address mapping and the fixed solver-distance scales are separate, as specified by the [ordinary float generator contract](../quantization/README.md#ordinary-float-iterative-solvers). Soft binning rejects this hard-only compatibility grid.

Exact aggregation uses a separate compact hash table because finite grid keys
cannot represent full palette-colorspace coordinates. Equality is numeric equality
across all three finite coordinates; positive and negative zero therefore
name the same point. The table stores the first coordinate tuple unchanged and
sums the weights of later equal tuples. It does not average, round, or map the
coordinates through `bits` or `grid-map`. The initial capacity is bounded from
the source point count with an initial target of at most 64 unique entries. The
table doubles when observed occupancy crosses 70 percent, so an explicit
`exact` request still requires linear auxiliary memory when every input point
is distinct without reserving for the full source count up front. Hash-slot
traversal gives deterministic output for the same input and build, but it does
not preserve insertion order. Automatic binning does not select `exact` for
K-means in this wave; an explicit `exact` request paired with `-Qauto` selects
K-means by capability.

Algorithmic services may be shared below a filter, such as solid-color
detection or lookup construction. Such services must not duplicate the
filter's complete execution contract or provide an alternate orchestration
path.

The repository static suite enforces the current dispatch boundary. Concrete
filter headers may not expose `*_apply()` or `*_frame()` execution helpers,
concrete constructors may only be called by their owning implementation and
the filter factory, and execution calls may only occur inside the owning
filter. This source check is especially important for the amalgamated build,
where translation-unit visibility can allow a private-looking call to compile.

This component-ownership check applies to the library implementation under
`src/`. Programs under `converters/` are public-API consumers rather than
filter-component implementations. A separate private-include check prevents
those programs from depending on `src/*.h`; they are not treated as additional
filter owners.

## Logical separation and physical fusion

Separate filters do not require an intermediate allocation after every stage.
The planner may select one of the following physical forms while preserving the
same logical DAG and diagnostics:

```text
materialized:
    sampling -> sample buffer -> transform -> point buffer -> binning

streamed:
    sampling -> batches -> transform -> binning

fused:
    one execution operator implements sampling + transform + binning
```

Batch streaming is preferable to a virtual call per point. Fusion is an
internal optimization, not a CLI policy. It must be benchmarked because a
materialized contiguous buffer can be better for SIMD or GPU conversion, while
direct histogram updates can avoid allocation and memory traffic.

## Adaptive hard-grid resolution

This section describes future automatic grid-depth selection. The implemented [range adaptation](#range-adaptation-at-a-fixed-depth) reallocates addresses within a fixed depth; it does not select a depth from occupancy or distortion thresholds. Equal fixed depths do not preserve equivalent solver inputs across clustering color spaces. The measured difference in nominal hard-grid occupancy and quality is documented in [Palette Clustering Color Space](../clustering-colorspace/README.md#hard-binning-occupancy).

The pipeline should keep the following decisions independent:

- sampling chooses which source observations enter the palette path;
- clustering-space conversion defines the geometry of those observations;
- binning policy defines whether and how observations are aggregated;
- grid-depth resolution controls hard-bin precision; and
- storage planning chooses a dense or sparse representation under a memory
  budget.

When both policies are automatic, `-Q` may choose compatible initial sampling
and binning policies. It must not permanently resolve a hard-grid depth before
the binning filter observes the transformed distribution. An explicit sampling
policy, binning policy, or fixed grid depth remains authoritative. Automatic
depth is therefore a pending per-frame resolution state between transform and
binning execution, not a hidden quantizer fallback.

Occupied cells alone are an inadequate selection signal. For palette size `K`,
the resolver should combine an effective-population ratio such as `S_b / K`
with normalized within-cell squared error `E_b / T`. The first detects a point
set that is too small for useful clustering; the second detects destructive
aggregation even when many cells happen to be occupied. The definitions and an
initial candidate rule are in
[Adaptive hard-binning design](../clustering-colorspace/README.md#adaptive-hard-binning-design).

The dedicated five-fixture, five-seed study confirms that population is only a
warning signal. Under its balanced criterion, stable thresholds range from
0.49 through 2,050 effective points per palette color, and 28 of 75 conditions
remain unresolved at the finest measured 8-bit grid. Even among measured cells
at or above 32 points per color, only 45.8 percent pass. See
[Measured point sufficiency](../clustering-colorspace/README.md#measured-point-sufficiency)
for the protocol, graphs, and raw data. Automatic depth must therefore not use
a scalar point-count threshold as its acceptance rule.

A bounded implementation can build a 6-bit histogram first. If it retains cell
weights, coordinate sums, and squared moments, nested keys can be coalesced to
evaluate 5- and 4-bit candidates without replaying samples. A failed 6-bit
candidate can then rebuild at 7 or 8 bits from a materialized or explicitly
replayable transformed point stream. Storage planning must enforce a peak-memory
budget at each refinement; automatic mode must not allocate the largest table
unconditionally.

Stable diagnostics must expose the source count, occupied count, normalized
binning distortion, selected depth, peak capacity, and resolution reason.
Focused tests should fix each boundary independently: explicit-depth authority,
low-color `S_8` saturation, occupancy failure, distortion failure, refinement,
memory-limited selection, per-frame reset, and deterministic replay. A static
check should keep depth resolution in the binning component so quantizers cannot
bypass the filter DAG.

The point-count study is complete, but the CLI spelling and default thresholds
remain deliberately unspecified until normalized binning distortion is
measured and an implemented adaptive policy is compared for quality, speed,
size, and peak memory. Any public grid-depth control should be binning-owned
rather than another `-Q` suboption.

## Measurement protocol for automatic profiles

Automatic sampling and binning defaults must be selected from controlled
measurements rather than from one complete `-Q` configuration. The initial
experiment keeps K-means, colorspace conversion, palette application, and
post-processing fixed while changing one pipeline axis at a time:

| Comparison axis | Policies | Fixed peer policy |
| --- | --- | --- |
| sampling | `full-frame`, `adaptive-grid` | `hard` binning |
| binning | `none`, `exact`, `hard`, `soft` | `full-frame` sampling |

The controlled command uses one thread, the 8-bit path, full quality, a fully
specified K-means configuration with seed 1 and `sample_target=16384`, OKLab
clustering coordinates, gamma-space palette application, no dithering, exact
palette lookup, no GPU assistance, no final merge, and no cover repair. The
manifest records the complete K-means suboption string. It sweeps
`K = 8, 16, 32, 64, 128, 256`. Quality records both MS-SSIM and mean Delta
E00. Speed records repeated fresh-process end-to-end time and a separate
instrumented top-level palette-build span. Size is the exact byte length of
the same no-dither SIXEL stream assessed for quality.

The requested 8-bit path is required to resolve to an effective `rgb888`
working format. Sampling and binning can observe different point populations
when the base path is float32, even though Linear RGB and Lab-family
clustering coordinates themselves remain float32-only. The matched `K=64`
cross-section is documented in
[Encoder Working Precision](../../precision/README.md#sampling-and-binning).

The runner measures five physical configurations. The full-frame/hard control
is executed and stored once, then projected into both plot facets: as the
full-frame sampling point and as the hard-binning point. Thus each facet stays
self-contained without treating one command as two independent observations.
The CSV files contain only directly measured quality, duration, and byte-count
values; ratios, speedups, medians, and quartiles are derived by consumers when
needed. Each timing row records its domain, phase, round, Williams sequence,
position, raw duration, and exact command template. Warm-ups and boundary
washouts are retained in the CSV so the validator can reconstruct the actual
schedule instead of trusting a claimed run count.

In durable mode, the reproduction wrapper refuses a dirty tracked worktree. It
rebuilds the binaries, records the source revision, input and executable hashes,
build and host information, and verifies that the selected build directory was
configured from the recorded source tree. Timing follows a ten-sequence
Williams design for the five physical configurations. This balances immediate
predecessor and successor effects within each sequence rather than leaving a
fixed pairwise order. One common full-frame/hard washout runs before every
sequence, preventing the last policy of one sequence from becoming the
unbalanced predecessor of the next. Its duration is recorded for audit but
excluded from comparison statistics. Each policy occupies the first
post-washout position equally often in a complete design. The runner records
whether both tools embed the amalgamation or link the library. In amalgamated
mode the executable payload contains libsixel. In library mode the runner reads
`src/libsixel.la` and snapshots the selected `dlname` or `old_library` artifact,
including platform-specific names, rather than globbing possibly stale build
products. It snapshots that linkage, the tracked source state, the input, and
both executable payloads before measurement, and rejects the run if any
snapshot differs afterward. The wrapper then generates every CSV and plot and
validates every row and canonical command against the manifest:

```sh
tools/reproduce_palette_pipeline_measurements.sh
```

Durable measurements always use two warm-ups and ten recorded runs, one full
Williams sequence. A shorter run must be marked exploratory and must name a
separate output directory. The wrapper resolves the path and rejects the durable
artifact directory even if it is supplied explicitly or through an equivalent
relative path:

```sh
PALETTE_PIPELINE_EXPLORATORY=1 \
PALETTE_PIPELINE_WARMUPS=0 \
PALETTE_PIPELINE_RUNS=1 \
tools/reproduce_palette_pipeline_measurements.sh /tmp/palette-pipeline
```

### Multi-fixture confirmation suite

The single-image experiment is followed by a checked-in content and scale
suite. Its fixture manifest is
[`tools/palette_pipeline_suite.json`](../../../../tools/palette_pipeline_suite.json).
The content facet covers a natural photograph, flat artwork, a smooth
gradient, sparse rare colors, and Adobe RGB gamut ramps. The scale facet uses
the same continuous gradient function sampled at three resolutions, so pixel
count changes without also changing the underlying image function.

| Fixture | Class | Dimensions | Facet |
| --- | --- | ---: | --- |
| `images/snake.png` | natural photograph | 600 x 450 | content |
| `images/vimperator3.png` | flat artwork | 582 x 746 | content |
| `images/measurements/palette-pipeline/smooth-gradient-128x96.png` | smooth gradient | 128 x 96 | scale |
| `images/measurements/palette-pipeline/smooth-gradient-600x450.png` | smooth gradient | 600 x 450 | content, scale |
| `images/measurements/palette-pipeline/smooth-gradient-900x675.png` | smooth gradient | 900 x 675 | scale |
| `images/measurements/palette-pipeline/rare-colors-600x450.png` | sparse rare colors | 600 x 450 | content |
| `images/measurements/palette-pipeline/a98-gamut-600x450.png` | Adobe RGB gamut ramps | 600 x 450 | content |

The synthetic files are generated by
`tools/generate_palette_pipeline_suite_fixtures.py`. The generator writes a
fixed PNG chunk order and canonical stored DEFLATE blocks rather than relying
on a host zlib encoder. Its `--check` mode therefore compares exact bytes, not
only decoded pixels. The Adobe RGB profile is extracted from the tracked
`tests/data/inputs/snake_64_embedded_a98_icc.webp` fixture, avoiding an
unrecorded host profile dependency.

All suite inputs use `libpng:cms_engine=builtin!` in the encoder. Quality
assessment uses `libpng,builtin!`: the reference PNG is handled by libpng with
`SIXEL_LOADER_LIBPNG_CMS_ENGINE=builtin`, while the target stream falls through
to the SIXEL-capable builtin loader. The actual `lsqa` token sequence is stored
as `assessment_command` in every quality row and independently checked. This
is essential for the Adobe RGB fixture: merely embedding an ICC profile does
not make a broad-gamut measurement when loader CMS is disabled. The runner
also removes inherited `LSQA_*` variables before setting its private output
prefix and verbosity, so a developer's interactive assessment configuration
cannot silently alter the durable quality protocol.

Quality and size are evaluated once per fixture and physical configuration.
Timing interleaves fixtures within each `(K, domain, round)` block. Policy order
uses the complete ten-sequence Williams design. Fixture order uses the same
construction over seven fixtures: the first seven measured sequences balance
fixture position, and the ten recorded sequences cover 39 of the 42 directed
adjacent fixture pairs, each once or twice. It is intentionally described as
Williams-derived rather than fully carryover-balanced, whose fourteen-sequence
period would conflict with the ten-run policy design. Both sequence numbers and
positions are retained in the raw timing CSV.

The suite wrapper regenerates or checks every input, builds once, rejects dirty
tracked source or untracked protocol inputs in durable mode, measures all
fixtures, rechecks mutable inputs afterward, renders the aggregate plots, and
validates the result in one command:

```sh
tools/reproduce_palette_pipeline_suite_measurements.sh
```

Durable suite measurements require two warm-ups and ten recorded runs. Use a
separate explicit directory for a shorter exploratory run:

```sh
PALETTE_PIPELINE_SUITE_EXPLORATORY=1 \
PALETTE_PIPELINE_SUITE_WARMUPS=0 \
PALETTE_PIPELINE_SUITE_RUNS=1 \
tools/reproduce_palette_pipeline_suite_measurements.sh \
    /tmp/palette-pipeline-suite
```

The aggregate CSV files remain canonical. The quality and size plots show
within-fixture improvement relative to the fixed peer policy; the content
speed plot shows median control/candidate ratios; and the scale plot shows raw
palette-build medians at `K=64` and `K=256`. A default change still requires a
clean durable suite result and a separate resolver decision; an exploratory
run is not evidence for changing `auto`.

### Multi-fixture measured result

The current durable suite run was recorded from revision `f2c138d8f` on arm64
macOS with the amalgamated command-line tools. It contains 210 quality rows,
210 size rows, and 6,048 raw timing rows after two warm-ups and ten recorded
runs. The source tree was clean at the start, and the fixture, executable,
linkage, and source snapshots still matched after measurement.

![Quality differences across the content fixtures](suite-measurements/palette-pipeline-suite-quality.png)

Adaptive-grid sampling changes quality in a content-dependent way, especially
at small palettes. Its MS-SSIM difference from full-frame sampling ranges from
-0.014705 to +0.057015 over the content suite, with both extrema occurring on
the sparse-rare-color fixture below `K=64`. At `K >= 64`, that range narrows to
-0.006158 through +0.015178. The result supports resolving sampling from image
scale and requested palette construction rather than treating the faster path
as an output-equivalent optimization.

Binning has the same semantic warning. Relative to hard binning, none improves
MS-SSIM by as much as 0.084976 at `K=8`, while soft loses 0.069335 at `K=64`,
both on the sparse-rare-color fixture. None lowers mean Delta E00 by 2.089192
in the first cell, while soft raises it by 1.039360 in the second. The
broad-gamut and rare-color fixtures expose differences that the natural and
flat-artwork fixtures largely hide.

![Palette-build and end-to-end speed across the content fixtures](suite-measurements/palette-pipeline-suite-speed-content.png)

Adaptive-grid sampling is 1.56x to 24.48x faster in the palette-build span and
1.11x to 1.71x faster end to end over the content facet. The scale facet shows
why this should remain conditional: on the 12,288-pixel gradient it provides
no useful gain at `K=256`, while at 270,000 and 607,500 pixels its palette-build
median stays near 10.7--11.0 ms and full-frame hard grows from 16.78 ms to
22.77 ms.

![Palette-build scaling on one continuous gradient](suite-measurements/palette-pipeline-suite-speed-scale.png)

Hard is the fastest full-frame binning policy in 26 of 30 content cells. Exact
wins on flat artwork and sparse rare colors at `K=8` and `K=16`; its largest
advantage is the flat-artwork `K=8` cell, where it is 1.58x faster in the
palette span and 1.07x end to end. The large `K=256` gradient makes the usual
scaling difference concrete: hard takes 22.77 ms, soft 46.34 ms, exact
521.00 ms, and none 1,339.26 ms. These results define hard as the automatic
binning baseline; exact remains useful when repeated-color structure makes its
deduplication cheaper.

![SIXEL-size differences across the content fixtures](suite-measurements/palette-pipeline-suite-size.png)

Stream size has no global winner. Relative changes range from -11.6% to +23.8%
across the binning comparisons and change sign with content and `K`.
The resolver therefore must not infer a size advantage from palette-build
speed alone.

The canonical values and full provenance are retained in
[`palette-pipeline-suite-quality.csv`](suite-measurements/palette-pipeline-suite-quality.csv),
[`palette-pipeline-suite-size.csv`](suite-measurements/palette-pipeline-suite-size.csv),
[`palette-pipeline-suite-speed.csv`](suite-measurements/palette-pipeline-suite-speed.csv),
and
[`palette-pipeline-suite-run.json`](suite-measurements/palette-pipeline-suite-run.json).
This evidence is sufficient to constrain a separate `auto` resolver change;
it does not itself change the current defaults.

### Initial measured baseline

The current durable run was recorded from revision `f2c138d8f` on arm64 macOS
with the amalgamated command-line tools. These plots are views of the checked-in
CSV data, not separately entered summaries.

![Quality of the measured sampling and binning policies](measurements/palette-pipeline-quality.png)

The sampling comparison is deliberately mixed at low `K`. At `K=8`,
`adaptive-grid` raises MS-SSIM from 0.893544 to 0.911172 while mean Delta E00
increases from 6.106351 to 6.351918. At `K=16`, it improves both metrics, but
the two policies alternate by small amounts at larger palette sizes. A single
quality scalar would therefore hide a real trade-off in the selected palette.

With full-frame sampling, `none` has the highest MS-SSIM at five of the six
palette sizes and the lowest mean Delta E00 from `K=16` through `K=256`.
`exact` has the highest MS-SSIM at `K=32`, while `soft` has the lowest mean
Delta E00 at `K=8`. The `K=256` mean Delta E00 values for `exact` and `none`
are nearly identical, 1.803524 and 1.805527 respectively. `hard` generally
gives up some measured quality, but its performance result explains why it is
an important automatic-policy candidate.

![Runtime of the measured sampling and binning policies](measurements/palette-pipeline-speed.png)

`adaptive-grid` reduces the median palette-build span from 6.364 ms to
0.400 ms at `K=8`, and from 15.674 ms to 4.325 ms at `K=256`. The corresponding
end-to-end medians fall from 46.515 ms to 31.782 ms and from 119.456 ms to
100.229 ms. Sampling is not the only end-to-end cost, so its large palette-span
speedup becomes a smaller, but still measurable, process-level speedup.

For full-frame binning, `hard` is the fastest policy at every measured `K`.
At `K=256`, median palette-build times are 15.674 ms for `hard`, 31.638 ms for
`soft`, 269.394 ms for `exact`, and 1001.222 ms for `none`. End-to-end medians
are 119.456 ms, 135.036 ms, 373.645 ms, and 1103.421 ms respectively. This is
a mechanism measurement on one image, but the widening high-`K` separation is
large enough that automatic resolution must account for palette-build cost.

![SIXEL size from the measured sampling and binning policies](measurements/palette-pipeline-size.png)

The faster policies also change the stream rather than merely accelerating the
same answer. `adaptive-grid` produces 49,782 bytes at `K=8`, versus 41,410 bytes
for full-frame sampling, but the gap narrows to 260,366 versus 259,426 bytes at
`K=256`. In the binning comparison, `hard` gives the smallest stream through
`K=128`; `soft` is smallest at `K=256`, at 249,867 bytes. These are no-dither
streams, so the size differences come from palette selection and application,
not from an error-diffusion pattern.

The raw values and provenance are retained in
[`palette-pipeline-quality.csv`](measurements/palette-pipeline-quality.csv),
[`palette-pipeline-size.csv`](measurements/palette-pipeline-size.csv),
[`palette-pipeline-speed.csv`](measurements/palette-pipeline-speed.csv),
and
[`palette-pipeline-run.json`](measurements/palette-pipeline-run.json).
The timing CSV contains every warm-up, measured run, and boundary washout; plot
medians and interquartile ranges are derived from its raw measured rows.

This baseline did not justify a default on its own. The multi-fixture suite
above now checks its low-`K` metric disagreement and expensive full-frame
policies across broader content classes, while retaining this first run as the
mechanism-level audit trail.

## Migration waves

The migration is intentionally divided so structural changes, CLI changes, and
default changes can be reviewed independently.

1. Enforce filter dispatch boundaries. Route existing sampling and final-merge
   execution through the factory and vtable, make whole-filter helpers private,
   and add a static boundary check.
2. Add requested, effective, reason, and lifecycle state to the existing
   per-frame encode DAG context. Remove unused policy copies from the palette
   worker job without changing output.
3a0. Restore the palette worker's availability contract and make it explicit.
     Reuse an already constructed sample after thread-creation failure, use the
     legacy full-frame retry only for the current implicit automatic policy,
     trace every fallback decision, and cover each failure stage through the
     real encode DAG.
3a. Represent `full-frame` and `adaptive-grid` as independent effective policies, record whether their input is the loaded or preprocessed frame, and test synchronous and asynchronous execution.
3b. Introduce a typed sample-stream artifact that can describe either a
    borrowed full-frame view or an owned compact sample. Retain the frame
    payload adapter and record minimal sample metadata.
3c. Route both effective policies through the sample filter vtable and make
    palette builders consume the sample-stream contract. Keep the existing
    source stage and pixels for each path.
3d. Resolve policy before scheduling. The scheduler consumes the effective policy; `auto` selects adaptive-grid independently of the execution budget.
4. Define orthogonal binning semantics and the weighted-point-set artifact
   contract before moving an implementation.
5. Extract current K-means hard and soft histogram construction into an
   independent binning filter. Pass migrated binning settings explicitly while
   preserving current point order and output.
6. Declare quantizer capabilities and introduce stage-specific pure resolvers.
   Resolve sampling before sampling and binning from actual sample metadata,
   without silent execution-time fallback.
7a. Expose the top-level sampling policy and resolve `auto` to `adaptive-grid` independently of thread count.
7b. Add the top-level binning policy option and remove the quantizer-local
    policy spelling so the independent stage has one option owner.
8a. Implement exact aggregation in the shared binning filter and connect the
    first weighted-point consumer, K-means.
8b. Move other quantizer-specific histogram construction to the shared binning
    stage only where semantics match. Preserve observed-color and candidate
    selection contracts rather than treating every histogram as equivalent.
    K-center is migrated with its integer-weight and historical grid-order
    contracts; K-medoids remains private because the shared artifact does not
    yet carry packed bin keys, second moments, or the input-order information
    required to choose an observed representative deterministically.
9. Measure the sampling, binning, and quantization axes independently. Use the
   results to select automatic profiles and only then change defaults.
10. Add chunk streaming, operator fusion, or storage optimizations where
    measurement shows a benefit, while keeping logical filters, resolution
    records, and trace spans observable.

Each wave must leave the normal and amalgamated builds consistent. Tests must
cover direct policy parsing, effective-plan resolution, unsupported
combinations, output quality, allocation bounds, and the filter boundary
itself.

## Test coverage

<!-- test-coverage: enforced -->

### Range adaptation contracts

The model tests retain a 24-step dark ramp and three sparse bright gray values in a 256-entry palette. They establish palette-level preservation for that fixture, not a universal final-pixel or temporal-quality guarantee. The remaining tests isolate addressing and stream contracts.

| ID | Contract | Owning test |
| --- | --- | --- |
| RA-01 | Byte Heckbert AUTO retains output-distinguishable dark tones and all three highlights. | [tests/palette/range/0001_range_heckbert.t](../../../../tests/palette/range/0001_range_heckbert.t) |
| RA-02 | K-means AUTO retains output-distinguishable dark tones and all three highlights. | [tests/palette/range/0002_range_kmeans.t](../../../../tests/palette/range/0002_range_kmeans.t) |
| RA-03 | K-medoids candidate collection retains output-distinguishable dark tones and all three highlights. | [tests/palette/range/0003_range_medoids.t](../../../../tests/palette/range/0003_range_medoids.t) |
| RA-04 | Default K-center retains output-distinguishable dark tones and all three highlights. | [tests/palette/range/0004_range_kcenter.t](../../../../tests/palette/range/0004_range_kcenter.t) |
| RA-05 | A narrow byte ramp receives distinct bounded addresses while sparse highlights remain separate. | [tests/palette/range/0005_range_refinement.t](../../../../tests/palette/range/0005_range_refinement.t) |
| RA-06 | A fully occupied axis retains every nominal address. | [tests/palette/range/0006_range_full_grid.t](../../../../tests/palette/range/0006_range_full_grid.t) |
| RA-07 | Constant black and white intervals retain their nominal addresses without refinement. | [tests/palette/range/0007_range_constant.t](../../../../tests/palette/range/0007_range_constant.t) |
| RA-08 | A narrow float interval is refined without absorbing a highlight or exceeding the address budget. | [tests/palette/range/0008_range_float.t](../../../../tests/palette/range/0008_range_float.t) |
| RA-09 | Reversing the byte sample order preserves the address map. | [tests/palette/range/0009_range_order.t](../../../../tests/palette/range/0009_range_order.t) |
| RA-10 | Stream binning preserves native float coordinates and sample mass. | [tests/palette/range/0010_range_native_stream.t](../../../../tests/palette/range/0010_range_native_stream.t) |
| RA-11 | A masked highlight contributes no weighted output; visible native coordinates and mass survive. | [tests/palette/range/0011_range_masked_stream.t](../../../../tests/palette/range/0011_range_masked_stream.t) |
| RA-13 | Zero strength preserves every nominal address. | [tests/palette/range/0012_range_zero_strength.t](../../../../tests/palette/range/0012_range_zero_strength.t) |
| RA-14 | Quarter strength steps obey the spare-address budget. | [tests/palette/range/0013_range_strength_budget.t](../../../../tests/palette/range/0013_range_strength_budget.t) |
| RA-15 | Accepted limits, invalid values and reset use the public encoder API. | [tests/palette/range/0014_range_strength_option.t](../../../../tests/palette/range/0014_range_strength_option.t) |
| RA-16 | Strength is isolated between interleaved encoder requests and resets to the default. | [tests/palette/range/0015_range_encoder_isolation.t](../../../../tests/palette/range/0015_range_encoder_isolation.t) |
| RA-18 | Enough nominal candidate colors disable refinement. | [tests/palette/range/0016_range_sufficient_colors.t](../../../../tests/palette/range/0016_range_sufficient_colors.t) |
| RA-19 | Distinct source values that share a single safe tone do not activate refinement. | [tests/palette/range/0017_range_unrecoverable_tones.t](../../../../tests/palette/range/0017_range_unrecoverable_tones.t) |
| RA-20 | A nominal color deficit with additional safe tones activates refinement. | [tests/palette/range/0018_range_recoverable_tones.t](../../../../tests/palette/range/0018_range_recoverable_tones.t) |
| RA-21 | Perceptual sample statistics count safe RGB triplets after inverse color conversion. | [tests/palette/range/0019_range_perceptual_safe_tones.t](../../../../tests/palette/range/0019_range_perceptual_safe_tones.t) |
| RA-22 | A palette with no remaining color capacity does not activate refinement. | [tests/palette/range/0020_range_palette_boundary.t](../../../../tests/palette/range/0020_range_palette_boundary.t) |
| RA-23 | A sparse highlight does not hide recoverable dark tones from the gate. | [tests/palette/range/0021_range_highlight_gate.t](../../../../tests/palette/range/0021_range_highlight_gate.t) |
| RA-24 | Observed candidate occupancy respects the resolved clustering budget. | [tests/palette/range/0022_range_candidate_budget.t](../../../../tests/palette/range/0022_range_candidate_budget.t) |
| RA-25 | Perceptual samples with the same safe RGB tone share refinement addresses inside a nominal cell. | [tests/palette/range/0023_range_perceptual_projection.t](../../../../tests/palette/range/0023_range_perceptual_projection.t) |
| RA-26 | Aligned projections continue after the distinct-color counter saturates. | [tests/palette/range/0024_range_projection_after_saturation.t](../../../../tests/palette/range/0024_range_projection_after_saturation.t) |
| RA-27 | Intermediate strength limits the extra candidate budget. | [tests/palette/range/0025_range_candidate_strength.t](../../../../tests/palette/range/0025_range_candidate_strength.t) |
| RA-28 | Safe-tone projection does not merge distinct nominal intervals. | [tests/palette/range/0026_range_nominal_boundaries.t](../../../../tests/palette/range/0026_range_nominal_boundaries.t) |
| RA-29 | The resolved model supplies the candidate-budget multiplier. | [tests/palette/range/0027_range_model_budget.t](../../../../tests/palette/range/0027_range_model_budget.t) |
| RA-17 | Short-form and environment strength routes store the value and produce identical encoded images. | [tests/cli/palette-stage-options/0066_binning_range_strength_image_regression.t](../../../../tests/cli/palette-stage-options/0066_binning_range_strength_image_regression.t) |
| RA-12 | Omitted and explicit AUTO K-means binning produce the same seeded CLI output. | [tests/cli/quantizer-options/0103_quantize_kmeans_default_auto_binning_equivalence.t](../../../../tests/cli/quantizer-options/0103_quantize_kmeans_default_auto_binning_equivalence.t) |
| PC-01 | Identity conversion preserves sample metadata and exact byte populations; statistics survive filter destruction. | [tests/palette/sampling/0007_processing_filter_palette_colors_identity_statistics.t](../../../../tests/palette/sampling/0007_processing_filter_palette_colors_identity_statistics.t) |
| PC-02 | Conversion preserves its input and collects finite marginals in the output color space. | [tests/palette/sampling/0008_palette_colors_conversion_statistics.t](../../../../tests/palette/sampling/0008_palette_colors_conversion_statistics.t) |
| PC-03 | Disabling collection leaves the statistics artifact absent. | [tests/palette/sampling/0009_palette_colors_statistics_disabled.t](../../../../tests/palette/sampling/0009_palette_colors_statistics_disabled.t) |
| PC-04 | A hidden nonfinite point contributes no statistics. | [tests/palette/sampling/0010_palette_colors_hidden_nonfinite.t](../../../../tests/palette/sampling/0010_palette_colors_hidden_nonfinite.t) |
| PC-05 | A visible nonfinite point fails without publishing a partial output. | [tests/palette/sampling/0011_palette_colors_failure_output.t](../../../../tests/palette/sampling/0011_palette_colors_failure_output.t) |
| PC-06 | Binning rejects statistics tagged for a different color space. | [tests/palette/sampling/0012_binning_statistics_colorspace.t](../../../../tests/palette/sampling/0012_binning_statistics_colorspace.t) |
| PC-07 | Explicit hard with matching coordinates omits the palette-colorspace stage. | [tests/palette/sampling/0013_palette_colors_hard_skips_statistics.t](../../../../tests/palette/sampling/0013_palette_colors_hard_skips_statistics.t) |
| PC-08 | Automatic adaptive binning requests statistics without a color conversion with builtin-loader byte samples (`--loaders=builtin! --precision-policy=8bit`) and explicit gamma working/clustering spaces (`-W srgb -X srgb`). Both storage and coordinates are fixed because adaptive sampling reads the loaded frame, before working-space preparation. | [tests/palette/sampling/0014_processing_filter_palette_colors_identity_statistics.t](../../../../tests/palette/sampling/0014_processing_filter_palette_colors_identity_statistics.t) |
| PC-09 | Explicit hard with different coordinates executes conversion without collecting statistics. | [tests/palette/sampling/0015_palette_colors_hard_conversion_only.t](../../../../tests/palette/sampling/0015_palette_colors_hard_conversion_only.t) |

### Sampling contracts

The following tests compare emitted `#n;2;r;g;b` palette definitions across 1, 2, 3, and 8 threads. They do not require identical dithered pixels, because diffusion band partitioning can depend on the worker budget.

| ID | Contract | Owning test |
| --- | --- | --- |
| PS-01 | auto default plain palette invariance. | [tests/palette/sampling/0083_auto_default_plain.t](../../../../tests/palette/sampling/0083_auto_default_plain.t) |
| PS-02 | auto default clip palette invariance. | [tests/palette/sampling/0084_auto_default_clip.t](../../../../tests/palette/sampling/0084_auto_default_clip.t) |
| PS-03 | auto default down4 palette invariance. | [tests/palette/sampling/0085_auto_default_down4.t](../../../../tests/palette/sampling/0085_auto_default_down4.t) |
| PS-04 | auto default up2 palette invariance. | [tests/palette/sampling/0086_auto_default_up2.t](../../../../tests/palette/sampling/0086_auto_default_up2.t) |
| PS-05 | auto quality plain palette invariance. | [tests/palette/sampling/0087_auto_quality_plain.t](../../../../tests/palette/sampling/0087_auto_quality_plain.t) |
| PS-06 | auto quality clip palette invariance. | [tests/palette/sampling/0088_auto_quality_clip.t](../../../../tests/palette/sampling/0088_auto_quality_clip.t) |
| PS-07 | auto quality down4 palette invariance. | [tests/palette/sampling/0089_auto_quality_down4.t](../../../../tests/palette/sampling/0089_auto_quality_down4.t) |
| PS-08 | auto quality up2 palette invariance. | [tests/palette/sampling/0090_auto_quality_up2.t](../../../../tests/palette/sampling/0090_auto_quality_up2.t) |
| PS-09 | full frame default plain palette invariance. | [tests/palette/sampling/0091_full_frame_default_plain.t](../../../../tests/palette/sampling/0091_full_frame_default_plain.t) |
| PS-10 | full frame default clip palette invariance. | [tests/palette/sampling/0092_full_frame_default_clip.t](../../../../tests/palette/sampling/0092_full_frame_default_clip.t) |
| PS-11 | full frame default down4 palette invariance. | [tests/palette/sampling/0093_full_frame_default_down4.t](../../../../tests/palette/sampling/0093_full_frame_default_down4.t) |
| PS-12 | full frame default up2 palette invariance. | [tests/palette/sampling/0094_full_frame_default_up2.t](../../../../tests/palette/sampling/0094_full_frame_default_up2.t) |
| PS-13 | full frame quality plain palette invariance. | [tests/palette/sampling/0095_full_frame_quality_plain.t](../../../../tests/palette/sampling/0095_full_frame_quality_plain.t) |
| PS-14 | full frame quality clip palette invariance. | [tests/palette/sampling/0096_full_frame_quality_clip.t](../../../../tests/palette/sampling/0096_full_frame_quality_clip.t) |
| PS-15 | full frame quality down4 palette invariance. | [tests/palette/sampling/0097_full_frame_quality_down4.t](../../../../tests/palette/sampling/0097_full_frame_quality_down4.t) |
| PS-16 | full frame quality up2 palette invariance. | [tests/palette/sampling/0098_full_frame_quality_up2.t](../../../../tests/palette/sampling/0098_full_frame_quality_up2.t) |
| PS-17 | adaptive grid default plain palette invariance. | [tests/palette/sampling/0099_adaptive_grid_default_plain.t](../../../../tests/palette/sampling/0099_adaptive_grid_default_plain.t) |
| PS-18 | adaptive grid default clip palette invariance. | [tests/palette/sampling/0100_adaptive_grid_default_clip.t](../../../../tests/palette/sampling/0100_adaptive_grid_default_clip.t) |
| PS-19 | adaptive grid default down4 palette invariance. | [tests/palette/sampling/0101_adaptive_grid_default_down4.t](../../../../tests/palette/sampling/0101_adaptive_grid_default_down4.t) |
| PS-20 | adaptive grid default up2 palette invariance. | [tests/palette/sampling/0102_adaptive_grid_default_up2.t](../../../../tests/palette/sampling/0102_adaptive_grid_default_up2.t) |
| PS-21 | adaptive grid quality plain palette invariance. | [tests/palette/sampling/0103_adaptive_grid_quality_plain.t](../../../../tests/palette/sampling/0103_adaptive_grid_quality_plain.t) |
| PS-22 | adaptive grid quality clip palette invariance. | [tests/palette/sampling/0104_adaptive_grid_quality_clip.t](../../../../tests/palette/sampling/0104_adaptive_grid_quality_clip.t) |
| PS-23 | adaptive grid quality down4 palette invariance. | [tests/palette/sampling/0004_adaptive_grid_quality_down4.t](../../../../tests/palette/sampling/0004_adaptive_grid_quality_down4.t) |
| PS-24 | adaptive grid quality up2 palette invariance. | [tests/palette/sampling/0005_adaptive_grid_quality_up2.t](../../../../tests/palette/sampling/0005_adaptive_grid_quality_up2.t) |
| PS-25 | Stride-one adaptive samples retain solid-region weights even when the default or overridden target covers every source pixel. | [tests/palette/sampling/0038_sampling_small_solid.t](../../../../tests/palette/sampling/0038_sampling_small_solid.t) |
| PS-26 | Default resolution and explicit-policy validation. | [tests/palette/dispatch/0008_palette_stage_resolvers.t](../../../../tests/palette/dispatch/0008_palette_stage_resolvers.t) |
| PS-27 | The automatic lifecycle wrapper selects adaptive-grid and sampling-default. | [tests/palette/sampling/0028_sampling_auto_resolution.t](../../../../tests/palette/sampling/0028_sampling_auto_resolution.t) |
| PS-28 | Worker reservation stays within 1, 2, 3 and 8 thread budgets for each preprocessing workload. | [tests/palette/sampling/0030_sampling_scheduler_contract.t](../../../../tests/palette/sampling/0030_sampling_scheduler_contract.t) |
| PS-29 | CLI sampling overrides the environment policy. | [tests/cli/palette-stage-options/0031_option_matching_sampling_policy_env_cli_precedence.t](../../../../tests/cli/palette-stage-options/0031_option_matching_sampling_policy_env_cli_precedence.t) |
| PS-30 | Short and environment adaptive-grid options produce identical output. | [tests/cli/palette-stage-options/0063_sampling_policy_image_regression.t](../../../../tests/cli/palette-stage-options/0063_sampling_policy_image_regression.t) |
| PS-31 | Automatic full-frame fallback retains request origin and records its source and reason. | [tests/palette/sampling/0031_sampling_fallback_resolution.t](../../../../tests/palette/sampling/0031_sampling_fallback_resolution.t) |
| PS-32 | Worker creation failure reuses the completed adaptive sample. | [tests/palette/dispatch/0004_palette_worker_thread_fallback.t](../../../../tests/palette/dispatch/0004_palette_worker_thread_fallback.t) |
| PS-33 | Explicit adaptive failure retains the original status instead of retrying full-frame. | [tests/palette/sampling/0035_palette_sampling_explicit_failure_preserves_status.t](../../../../tests/palette/sampling/0035_palette_sampling_explicit_failure_preserves_status.t) |
| PS-34 | Explicit adaptive thread-creation failure reuses the completed sample. | [tests/palette/sampling/0036_palette_sampling_explicit_thread_failure_reuses_sample.t](../../../../tests/palette/sampling/0036_palette_sampling_explicit_thread_failure_reuses_sample.t) |
| PS-35 | Automatic sampling resolves an input that is not eligible for adaptive sampling, such as a PAL8 frame given to `sixel_encoder_encode_frame()`, to the full frame, so re-encoding decoded indices reproduces the first generation's pixels at 1, 2 and 8 threads. | [tests/palette/sampling/0039_sampling_auto_pal8_retention.t](../../../../tests/palette/sampling/0039_sampling_auto_pal8_retention.t) |
| PS-36 | RGB888, PAL8 expansion and float32 samples (including solid repetition and transparency) agree at 1, 2, 4 and 8 threads with clipping, high/full quality, sparse and stride-one target overrides; encoded bytes agree between serial and parallel extraction for every tested quality/target and clip setting at each fixed encoder budget. | [tests/palette/sample-stream/0001_rgb888_plain_auto_t2.t](../../../../tests/palette/sample-stream/0001_rgb888_plain_auto_t2.t), [tests/palette/sample-stream/0002_rgb888_plain_auto_t4.t](../../../../tests/palette/sample-stream/0002_rgb888_plain_auto_t4.t), [tests/palette/sample-stream/0003_rgb888_plain_auto_t8.t](../../../../tests/palette/sample-stream/0003_rgb888_plain_auto_t8.t), [tests/palette/sample-stream/0004_rgb888_plain_high_t2.t](../../../../tests/palette/sample-stream/0004_rgb888_plain_high_t2.t), [tests/palette/sample-stream/0005_rgb888_plain_high_t4.t](../../../../tests/palette/sample-stream/0005_rgb888_plain_high_t4.t), [tests/palette/sample-stream/0006_rgb888_plain_high_t8.t](../../../../tests/palette/sample-stream/0006_rgb888_plain_high_t8.t), [tests/palette/sample-stream/0007_rgb888_plain_full_t2.t](../../../../tests/palette/sample-stream/0007_rgb888_plain_full_t2.t), [tests/palette/sample-stream/0008_rgb888_plain_full_t4.t](../../../../tests/palette/sample-stream/0008_rgb888_plain_full_t4.t), [tests/palette/sample-stream/0009_rgb888_plain_full_t8.t](../../../../tests/palette/sample-stream/0009_rgb888_plain_full_t8.t), [tests/palette/sample-stream/0010_rgb888_plain_sparse_t2.t](../../../../tests/palette/sample-stream/0010_rgb888_plain_sparse_t2.t), [tests/palette/sample-stream/0011_rgb888_plain_sparse_t4.t](../../../../tests/palette/sample-stream/0011_rgb888_plain_sparse_t4.t), [tests/palette/sample-stream/0012_rgb888_plain_sparse_t8.t](../../../../tests/palette/sample-stream/0012_rgb888_plain_sparse_t8.t), [tests/palette/sample-stream/0013_rgb888_plain_stride_one_t2.t](../../../../tests/palette/sample-stream/0013_rgb888_plain_stride_one_t2.t), [tests/palette/sample-stream/0014_rgb888_plain_stride_one_t4.t](../../../../tests/palette/sample-stream/0014_rgb888_plain_stride_one_t4.t), [tests/palette/sample-stream/0015_rgb888_plain_stride_one_t8.t](../../../../tests/palette/sample-stream/0015_rgb888_plain_stride_one_t8.t), [tests/palette/sample-stream/0016_rgb888_clip_auto_t2.t](../../../../tests/palette/sample-stream/0016_rgb888_clip_auto_t2.t), [tests/palette/sample-stream/0017_rgb888_clip_auto_t4.t](../../../../tests/palette/sample-stream/0017_rgb888_clip_auto_t4.t), [tests/palette/sample-stream/0018_rgb888_clip_auto_t8.t](../../../../tests/palette/sample-stream/0018_rgb888_clip_auto_t8.t), [tests/palette/sample-stream/0019_rgb888_clip_high_t2.t](../../../../tests/palette/sample-stream/0019_rgb888_clip_high_t2.t), [tests/palette/sample-stream/0020_rgb888_clip_high_t4.t](../../../../tests/palette/sample-stream/0020_rgb888_clip_high_t4.t), [tests/palette/sample-stream/0021_rgb888_clip_high_t8.t](../../../../tests/palette/sample-stream/0021_rgb888_clip_high_t8.t), [tests/palette/sample-stream/0022_rgb888_clip_full_t2.t](../../../../tests/palette/sample-stream/0022_rgb888_clip_full_t2.t), [tests/palette/sample-stream/0023_rgb888_clip_full_t4.t](../../../../tests/palette/sample-stream/0023_rgb888_clip_full_t4.t), [tests/palette/sample-stream/0024_rgb888_clip_full_t8.t](../../../../tests/palette/sample-stream/0024_rgb888_clip_full_t8.t), [tests/palette/sample-stream/0025_rgb888_clip_sparse_t2.t](../../../../tests/palette/sample-stream/0025_rgb888_clip_sparse_t2.t), [tests/palette/sample-stream/0026_rgb888_clip_sparse_t4.t](../../../../tests/palette/sample-stream/0026_rgb888_clip_sparse_t4.t), [tests/palette/sample-stream/0027_rgb888_clip_sparse_t8.t](../../../../tests/palette/sample-stream/0027_rgb888_clip_sparse_t8.t), [tests/palette/sample-stream/0028_rgb888_clip_stride_one_t2.t](../../../../tests/palette/sample-stream/0028_rgb888_clip_stride_one_t2.t), [tests/palette/sample-stream/0029_rgb888_clip_stride_one_t4.t](../../../../tests/palette/sample-stream/0029_rgb888_clip_stride_one_t4.t), [tests/palette/sample-stream/0030_rgb888_clip_stride_one_t8.t](../../../../tests/palette/sample-stream/0030_rgb888_clip_stride_one_t8.t), [tests/encoder/sampling/0001_rgb888_plain_auto_t1_output.t](../../../../tests/encoder/sampling/0001_rgb888_plain_auto_t1_output.t), [tests/encoder/sampling/0002_rgb888_plain_auto_t2_output.t](../../../../tests/encoder/sampling/0002_rgb888_plain_auto_t2_output.t), [tests/encoder/sampling/0003_rgb888_plain_auto_t4_output.t](../../../../tests/encoder/sampling/0003_rgb888_plain_auto_t4_output.t), [tests/encoder/sampling/0004_rgb888_plain_auto_t8_output.t](../../../../tests/encoder/sampling/0004_rgb888_plain_auto_t8_output.t), [tests/encoder/sampling/0005_rgb888_plain_high_t1_output.t](../../../../tests/encoder/sampling/0005_rgb888_plain_high_t1_output.t), [tests/encoder/sampling/0006_rgb888_plain_high_t2_output.t](../../../../tests/encoder/sampling/0006_rgb888_plain_high_t2_output.t), [tests/encoder/sampling/0007_rgb888_plain_high_t4_output.t](../../../../tests/encoder/sampling/0007_rgb888_plain_high_t4_output.t), [tests/encoder/sampling/0008_rgb888_plain_high_t8_output.t](../../../../tests/encoder/sampling/0008_rgb888_plain_high_t8_output.t), [tests/encoder/sampling/0009_rgb888_plain_full_t1_output.t](../../../../tests/encoder/sampling/0009_rgb888_plain_full_t1_output.t), [tests/encoder/sampling/0010_rgb888_plain_full_t2_output.t](../../../../tests/encoder/sampling/0010_rgb888_plain_full_t2_output.t), [tests/encoder/sampling/0011_rgb888_plain_full_t4_output.t](../../../../tests/encoder/sampling/0011_rgb888_plain_full_t4_output.t), [tests/encoder/sampling/0012_rgb888_plain_full_t8_output.t](../../../../tests/encoder/sampling/0012_rgb888_plain_full_t8_output.t), [tests/encoder/sampling/0013_rgb888_plain_sparse_t1_output.t](../../../../tests/encoder/sampling/0013_rgb888_plain_sparse_t1_output.t), [tests/encoder/sampling/0014_rgb888_plain_sparse_t2_output.t](../../../../tests/encoder/sampling/0014_rgb888_plain_sparse_t2_output.t), [tests/encoder/sampling/0015_rgb888_plain_sparse_t4_output.t](../../../../tests/encoder/sampling/0015_rgb888_plain_sparse_t4_output.t), [tests/encoder/sampling/0016_rgb888_plain_sparse_t8_output.t](../../../../tests/encoder/sampling/0016_rgb888_plain_sparse_t8_output.t), [tests/encoder/sampling/0017_rgb888_plain_stride_one_t1_output.t](../../../../tests/encoder/sampling/0017_rgb888_plain_stride_one_t1_output.t), [tests/encoder/sampling/0018_rgb888_plain_stride_one_t2_output.t](../../../../tests/encoder/sampling/0018_rgb888_plain_stride_one_t2_output.t), [tests/encoder/sampling/0019_rgb888_plain_stride_one_t4_output.t](../../../../tests/encoder/sampling/0019_rgb888_plain_stride_one_t4_output.t), [tests/encoder/sampling/0020_rgb888_plain_stride_one_t8_output.t](../../../../tests/encoder/sampling/0020_rgb888_plain_stride_one_t8_output.t), [tests/encoder/sampling/0021_rgb888_clip_auto_t1_output.t](../../../../tests/encoder/sampling/0021_rgb888_clip_auto_t1_output.t), [tests/encoder/sampling/0022_rgb888_clip_auto_t2_output.t](../../../../tests/encoder/sampling/0022_rgb888_clip_auto_t2_output.t), [tests/encoder/sampling/0023_rgb888_clip_auto_t4_output.t](../../../../tests/encoder/sampling/0023_rgb888_clip_auto_t4_output.t), [tests/encoder/sampling/0024_rgb888_clip_auto_t8_output.t](../../../../tests/encoder/sampling/0024_rgb888_clip_auto_t8_output.t), [tests/encoder/sampling/0025_rgb888_clip_high_t1_output.t](../../../../tests/encoder/sampling/0025_rgb888_clip_high_t1_output.t), [tests/encoder/sampling/0026_rgb888_clip_high_t2_output.t](../../../../tests/encoder/sampling/0026_rgb888_clip_high_t2_output.t), [tests/encoder/sampling/0027_rgb888_clip_high_t4_output.t](../../../../tests/encoder/sampling/0027_rgb888_clip_high_t4_output.t), [tests/encoder/sampling/0028_rgb888_clip_high_t8_output.t](../../../../tests/encoder/sampling/0028_rgb888_clip_high_t8_output.t), [tests/encoder/sampling/0029_rgb888_clip_full_t1_output.t](../../../../tests/encoder/sampling/0029_rgb888_clip_full_t1_output.t), [tests/encoder/sampling/0030_rgb888_clip_full_t2_output.t](../../../../tests/encoder/sampling/0030_rgb888_clip_full_t2_output.t), [tests/encoder/sampling/0031_rgb888_clip_full_t4_output.t](../../../../tests/encoder/sampling/0031_rgb888_clip_full_t4_output.t), [tests/encoder/sampling/0032_rgb888_clip_full_t8_output.t](../../../../tests/encoder/sampling/0032_rgb888_clip_full_t8_output.t), [tests/encoder/sampling/0033_rgb888_clip_sparse_t1_output.t](../../../../tests/encoder/sampling/0033_rgb888_clip_sparse_t1_output.t), [tests/encoder/sampling/0034_rgb888_clip_sparse_t2_output.t](../../../../tests/encoder/sampling/0034_rgb888_clip_sparse_t2_output.t), [tests/encoder/sampling/0035_rgb888_clip_sparse_t4_output.t](../../../../tests/encoder/sampling/0035_rgb888_clip_sparse_t4_output.t), [tests/encoder/sampling/0036_rgb888_clip_sparse_t8_output.t](../../../../tests/encoder/sampling/0036_rgb888_clip_sparse_t8_output.t), [tests/encoder/sampling/0037_rgb888_clip_stride_one_t1_output.t](../../../../tests/encoder/sampling/0037_rgb888_clip_stride_one_t1_output.t), [tests/encoder/sampling/0038_rgb888_clip_stride_one_t2_output.t](../../../../tests/encoder/sampling/0038_rgb888_clip_stride_one_t2_output.t), [tests/encoder/sampling/0039_rgb888_clip_stride_one_t4_output.t](../../../../tests/encoder/sampling/0039_rgb888_clip_stride_one_t4_output.t), [tests/encoder/sampling/0040_rgb888_clip_stride_one_t8_output.t](../../../../tests/encoder/sampling/0040_rgb888_clip_stride_one_t8_output.t), [tests/palette/sample-stream/0031_pal8_plain_auto_t2.t](../../../../tests/palette/sample-stream/0031_pal8_plain_auto_t2.t), [tests/palette/sample-stream/0032_pal8_plain_auto_t4.t](../../../../tests/palette/sample-stream/0032_pal8_plain_auto_t4.t), [tests/palette/sample-stream/0033_pal8_plain_auto_t8.t](../../../../tests/palette/sample-stream/0033_pal8_plain_auto_t8.t), [tests/palette/sample-stream/0034_pal8_plain_high_t2.t](../../../../tests/palette/sample-stream/0034_pal8_plain_high_t2.t), [tests/palette/sample-stream/0035_pal8_plain_high_t4.t](../../../../tests/palette/sample-stream/0035_pal8_plain_high_t4.t), [tests/palette/sample-stream/0036_pal8_plain_high_t8.t](../../../../tests/palette/sample-stream/0036_pal8_plain_high_t8.t), [tests/palette/sample-stream/0037_pal8_plain_full_t2.t](../../../../tests/palette/sample-stream/0037_pal8_plain_full_t2.t), [tests/palette/sample-stream/0038_pal8_plain_full_t4.t](../../../../tests/palette/sample-stream/0038_pal8_plain_full_t4.t), [tests/palette/sample-stream/0039_pal8_plain_full_t8.t](../../../../tests/palette/sample-stream/0039_pal8_plain_full_t8.t), [tests/palette/sample-stream/0040_pal8_plain_sparse_t2.t](../../../../tests/palette/sample-stream/0040_pal8_plain_sparse_t2.t), [tests/palette/sample-stream/0041_pal8_plain_sparse_t4.t](../../../../tests/palette/sample-stream/0041_pal8_plain_sparse_t4.t), [tests/palette/sample-stream/0042_pal8_plain_sparse_t8.t](../../../../tests/palette/sample-stream/0042_pal8_plain_sparse_t8.t), [tests/palette/sample-stream/0043_pal8_plain_stride_one_t2.t](../../../../tests/palette/sample-stream/0043_pal8_plain_stride_one_t2.t), [tests/palette/sample-stream/0044_pal8_plain_stride_one_t4.t](../../../../tests/palette/sample-stream/0044_pal8_plain_stride_one_t4.t), [tests/palette/sample-stream/0045_pal8_plain_stride_one_t8.t](../../../../tests/palette/sample-stream/0045_pal8_plain_stride_one_t8.t), [tests/palette/sample-stream/0046_pal8_clip_auto_t2.t](../../../../tests/palette/sample-stream/0046_pal8_clip_auto_t2.t), [tests/palette/sample-stream/0047_pal8_clip_auto_t4.t](../../../../tests/palette/sample-stream/0047_pal8_clip_auto_t4.t), [tests/palette/sample-stream/0048_pal8_clip_auto_t8.t](../../../../tests/palette/sample-stream/0048_pal8_clip_auto_t8.t), [tests/palette/sample-stream/0049_pal8_clip_high_t2.t](../../../../tests/palette/sample-stream/0049_pal8_clip_high_t2.t), [tests/palette/sample-stream/0050_pal8_clip_high_t4.t](../../../../tests/palette/sample-stream/0050_pal8_clip_high_t4.t), [tests/palette/sample-stream/0051_pal8_clip_high_t8.t](../../../../tests/palette/sample-stream/0051_pal8_clip_high_t8.t), [tests/palette/sample-stream/0052_pal8_clip_full_t2.t](../../../../tests/palette/sample-stream/0052_pal8_clip_full_t2.t), [tests/palette/sample-stream/0053_pal8_clip_full_t4.t](../../../../tests/palette/sample-stream/0053_pal8_clip_full_t4.t), [tests/palette/sample-stream/0054_pal8_clip_full_t8.t](../../../../tests/palette/sample-stream/0054_pal8_clip_full_t8.t), [tests/palette/sample-stream/0055_pal8_clip_sparse_t2.t](../../../../tests/palette/sample-stream/0055_pal8_clip_sparse_t2.t), [tests/palette/sample-stream/0056_pal8_clip_sparse_t4.t](../../../../tests/palette/sample-stream/0056_pal8_clip_sparse_t4.t), [tests/palette/sample-stream/0057_pal8_clip_sparse_t8.t](../../../../tests/palette/sample-stream/0057_pal8_clip_sparse_t8.t), [tests/palette/sample-stream/0058_pal8_clip_stride_one_t2.t](../../../../tests/palette/sample-stream/0058_pal8_clip_stride_one_t2.t), [tests/palette/sample-stream/0059_pal8_clip_stride_one_t4.t](../../../../tests/palette/sample-stream/0059_pal8_clip_stride_one_t4.t), [tests/palette/sample-stream/0060_pal8_clip_stride_one_t8.t](../../../../tests/palette/sample-stream/0060_pal8_clip_stride_one_t8.t), [tests/encoder/sampling/0041_pal8_plain_auto_t1_output.t](../../../../tests/encoder/sampling/0041_pal8_plain_auto_t1_output.t), [tests/encoder/sampling/0042_pal8_plain_auto_t2_output.t](../../../../tests/encoder/sampling/0042_pal8_plain_auto_t2_output.t), [tests/encoder/sampling/0043_pal8_plain_auto_t4_output.t](../../../../tests/encoder/sampling/0043_pal8_plain_auto_t4_output.t), [tests/encoder/sampling/0044_pal8_plain_auto_t8_output.t](../../../../tests/encoder/sampling/0044_pal8_plain_auto_t8_output.t), [tests/encoder/sampling/0045_pal8_plain_high_t1_output.t](../../../../tests/encoder/sampling/0045_pal8_plain_high_t1_output.t), [tests/encoder/sampling/0046_pal8_plain_high_t2_output.t](../../../../tests/encoder/sampling/0046_pal8_plain_high_t2_output.t), [tests/encoder/sampling/0047_pal8_plain_high_t4_output.t](../../../../tests/encoder/sampling/0047_pal8_plain_high_t4_output.t), [tests/encoder/sampling/0048_pal8_plain_high_t8_output.t](../../../../tests/encoder/sampling/0048_pal8_plain_high_t8_output.t), [tests/encoder/sampling/0049_pal8_plain_full_t1_output.t](../../../../tests/encoder/sampling/0049_pal8_plain_full_t1_output.t), [tests/encoder/sampling/0050_pal8_plain_full_t2_output.t](../../../../tests/encoder/sampling/0050_pal8_plain_full_t2_output.t), [tests/encoder/sampling/0051_pal8_plain_full_t4_output.t](../../../../tests/encoder/sampling/0051_pal8_plain_full_t4_output.t), [tests/encoder/sampling/0052_pal8_plain_full_t8_output.t](../../../../tests/encoder/sampling/0052_pal8_plain_full_t8_output.t), [tests/encoder/sampling/0053_pal8_plain_sparse_t1_output.t](../../../../tests/encoder/sampling/0053_pal8_plain_sparse_t1_output.t), [tests/encoder/sampling/0054_pal8_plain_sparse_t2_output.t](../../../../tests/encoder/sampling/0054_pal8_plain_sparse_t2_output.t), [tests/encoder/sampling/0055_pal8_plain_sparse_t4_output.t](../../../../tests/encoder/sampling/0055_pal8_plain_sparse_t4_output.t), [tests/encoder/sampling/0056_pal8_plain_sparse_t8_output.t](../../../../tests/encoder/sampling/0056_pal8_plain_sparse_t8_output.t), [tests/encoder/sampling/0057_pal8_plain_stride_one_t1_output.t](../../../../tests/encoder/sampling/0057_pal8_plain_stride_one_t1_output.t), [tests/encoder/sampling/0058_pal8_plain_stride_one_t2_output.t](../../../../tests/encoder/sampling/0058_pal8_plain_stride_one_t2_output.t), [tests/encoder/sampling/0059_pal8_plain_stride_one_t4_output.t](../../../../tests/encoder/sampling/0059_pal8_plain_stride_one_t4_output.t), [tests/encoder/sampling/0060_pal8_plain_stride_one_t8_output.t](../../../../tests/encoder/sampling/0060_pal8_plain_stride_one_t8_output.t), [tests/encoder/sampling/0061_pal8_clip_auto_t1_output.t](../../../../tests/encoder/sampling/0061_pal8_clip_auto_t1_output.t), [tests/encoder/sampling/0062_pal8_clip_auto_t2_output.t](../../../../tests/encoder/sampling/0062_pal8_clip_auto_t2_output.t), [tests/encoder/sampling/0063_pal8_clip_auto_t4_output.t](../../../../tests/encoder/sampling/0063_pal8_clip_auto_t4_output.t), [tests/encoder/sampling/0064_pal8_clip_auto_t8_output.t](../../../../tests/encoder/sampling/0064_pal8_clip_auto_t8_output.t), [tests/encoder/sampling/0065_pal8_clip_high_t1_output.t](../../../../tests/encoder/sampling/0065_pal8_clip_high_t1_output.t), [tests/encoder/sampling/0066_pal8_clip_high_t2_output.t](../../../../tests/encoder/sampling/0066_pal8_clip_high_t2_output.t), [tests/encoder/sampling/0067_pal8_clip_high_t4_output.t](../../../../tests/encoder/sampling/0067_pal8_clip_high_t4_output.t), [tests/encoder/sampling/0068_pal8_clip_high_t8_output.t](../../../../tests/encoder/sampling/0068_pal8_clip_high_t8_output.t), [tests/encoder/sampling/0069_pal8_clip_full_t1_output.t](../../../../tests/encoder/sampling/0069_pal8_clip_full_t1_output.t), [tests/encoder/sampling/0070_pal8_clip_full_t2_output.t](../../../../tests/encoder/sampling/0070_pal8_clip_full_t2_output.t), [tests/encoder/sampling/0071_pal8_clip_full_t4_output.t](../../../../tests/encoder/sampling/0071_pal8_clip_full_t4_output.t), [tests/encoder/sampling/0072_pal8_clip_full_t8_output.t](../../../../tests/encoder/sampling/0072_pal8_clip_full_t8_output.t), [tests/encoder/sampling/0073_pal8_clip_sparse_t1_output.t](../../../../tests/encoder/sampling/0073_pal8_clip_sparse_t1_output.t), [tests/encoder/sampling/0074_pal8_clip_sparse_t2_output.t](../../../../tests/encoder/sampling/0074_pal8_clip_sparse_t2_output.t), [tests/encoder/sampling/0075_pal8_clip_sparse_t4_output.t](../../../../tests/encoder/sampling/0075_pal8_clip_sparse_t4_output.t), [tests/encoder/sampling/0076_pal8_clip_sparse_t8_output.t](../../../../tests/encoder/sampling/0076_pal8_clip_sparse_t8_output.t), [tests/encoder/sampling/0077_pal8_clip_stride_one_t1_output.t](../../../../tests/encoder/sampling/0077_pal8_clip_stride_one_t1_output.t), [tests/encoder/sampling/0078_pal8_clip_stride_one_t2_output.t](../../../../tests/encoder/sampling/0078_pal8_clip_stride_one_t2_output.t), [tests/encoder/sampling/0079_pal8_clip_stride_one_t4_output.t](../../../../tests/encoder/sampling/0079_pal8_clip_stride_one_t4_output.t), [tests/encoder/sampling/0080_pal8_clip_stride_one_t8_output.t](../../../../tests/encoder/sampling/0080_pal8_clip_stride_one_t8_output.t), [tests/palette/sample-stream/0061_float32_plain_auto_t2.t](../../../../tests/palette/sample-stream/0061_float32_plain_auto_t2.t), [tests/palette/sample-stream/0062_float32_plain_auto_t4.t](../../../../tests/palette/sample-stream/0062_float32_plain_auto_t4.t), [tests/palette/sample-stream/0063_float32_plain_auto_t8.t](../../../../tests/palette/sample-stream/0063_float32_plain_auto_t8.t), [tests/palette/sample-stream/0064_float32_plain_high_t2.t](../../../../tests/palette/sample-stream/0064_float32_plain_high_t2.t), [tests/palette/sample-stream/0065_float32_plain_high_t4.t](../../../../tests/palette/sample-stream/0065_float32_plain_high_t4.t), [tests/palette/sample-stream/0066_float32_plain_high_t8.t](../../../../tests/palette/sample-stream/0066_float32_plain_high_t8.t), [tests/palette/sample-stream/0067_float32_plain_full_t2.t](../../../../tests/palette/sample-stream/0067_float32_plain_full_t2.t), [tests/palette/sample-stream/0068_float32_plain_full_t4.t](../../../../tests/palette/sample-stream/0068_float32_plain_full_t4.t), [tests/palette/sample-stream/0069_float32_plain_full_t8.t](../../../../tests/palette/sample-stream/0069_float32_plain_full_t8.t), [tests/palette/sample-stream/0070_float32_plain_sparse_t2.t](../../../../tests/palette/sample-stream/0070_float32_plain_sparse_t2.t), [tests/palette/sample-stream/0071_float32_plain_sparse_t4.t](../../../../tests/palette/sample-stream/0071_float32_plain_sparse_t4.t), [tests/palette/sample-stream/0072_float32_plain_sparse_t8.t](../../../../tests/palette/sample-stream/0072_float32_plain_sparse_t8.t), [tests/palette/sample-stream/0073_float32_plain_stride_one_t2.t](../../../../tests/palette/sample-stream/0073_float32_plain_stride_one_t2.t), [tests/palette/sample-stream/0074_float32_plain_stride_one_t4.t](../../../../tests/palette/sample-stream/0074_float32_plain_stride_one_t4.t), [tests/palette/sample-stream/0075_float32_plain_stride_one_t8.t](../../../../tests/palette/sample-stream/0075_float32_plain_stride_one_t8.t), [tests/palette/sample-stream/0076_float32_clip_auto_t2.t](../../../../tests/palette/sample-stream/0076_float32_clip_auto_t2.t), [tests/palette/sample-stream/0077_float32_clip_auto_t4.t](../../../../tests/palette/sample-stream/0077_float32_clip_auto_t4.t), [tests/palette/sample-stream/0078_float32_clip_auto_t8.t](../../../../tests/palette/sample-stream/0078_float32_clip_auto_t8.t), [tests/palette/sample-stream/0079_float32_clip_high_t2.t](../../../../tests/palette/sample-stream/0079_float32_clip_high_t2.t), [tests/palette/sample-stream/0080_float32_clip_high_t4.t](../../../../tests/palette/sample-stream/0080_float32_clip_high_t4.t), [tests/palette/sample-stream/0081_float32_clip_high_t8.t](../../../../tests/palette/sample-stream/0081_float32_clip_high_t8.t), [tests/palette/sample-stream/0082_float32_clip_full_t2.t](../../../../tests/palette/sample-stream/0082_float32_clip_full_t2.t), [tests/palette/sample-stream/0083_float32_clip_full_t4.t](../../../../tests/palette/sample-stream/0083_float32_clip_full_t4.t), [tests/palette/sample-stream/0084_float32_clip_full_t8.t](../../../../tests/palette/sample-stream/0084_float32_clip_full_t8.t), [tests/palette/sample-stream/0085_float32_clip_sparse_t2.t](../../../../tests/palette/sample-stream/0085_float32_clip_sparse_t2.t), [tests/palette/sample-stream/0086_float32_clip_sparse_t4.t](../../../../tests/palette/sample-stream/0086_float32_clip_sparse_t4.t), [tests/palette/sample-stream/0087_float32_clip_sparse_t8.t](../../../../tests/palette/sample-stream/0087_float32_clip_sparse_t8.t), [tests/palette/sample-stream/0088_float32_clip_stride_one_t2.t](../../../../tests/palette/sample-stream/0088_float32_clip_stride_one_t2.t), [tests/palette/sample-stream/0089_float32_clip_stride_one_t4.t](../../../../tests/palette/sample-stream/0089_float32_clip_stride_one_t4.t), [tests/palette/sample-stream/0090_float32_clip_stride_one_t8.t](../../../../tests/palette/sample-stream/0090_float32_clip_stride_one_t8.t), [tests/encoder/sampling/0081_float32_plain_auto_t1_output.t](../../../../tests/encoder/sampling/0081_float32_plain_auto_t1_output.t), [tests/encoder/sampling/0082_float32_plain_auto_t2_output.t](../../../../tests/encoder/sampling/0082_float32_plain_auto_t2_output.t), [tests/encoder/sampling/0083_float32_plain_auto_t4_output.t](../../../../tests/encoder/sampling/0083_float32_plain_auto_t4_output.t), [tests/encoder/sampling/0084_float32_plain_auto_t8_output.t](../../../../tests/encoder/sampling/0084_float32_plain_auto_t8_output.t), [tests/encoder/sampling/0085_float32_plain_high_t1_output.t](../../../../tests/encoder/sampling/0085_float32_plain_high_t1_output.t), [tests/encoder/sampling/0086_float32_plain_high_t2_output.t](../../../../tests/encoder/sampling/0086_float32_plain_high_t2_output.t), [tests/encoder/sampling/0087_float32_plain_high_t4_output.t](../../../../tests/encoder/sampling/0087_float32_plain_high_t4_output.t), [tests/encoder/sampling/0088_float32_plain_high_t8_output.t](../../../../tests/encoder/sampling/0088_float32_plain_high_t8_output.t), [tests/encoder/sampling/0089_float32_plain_full_t1_output.t](../../../../tests/encoder/sampling/0089_float32_plain_full_t1_output.t), [tests/encoder/sampling/0090_float32_plain_full_t2_output.t](../../../../tests/encoder/sampling/0090_float32_plain_full_t2_output.t), [tests/encoder/sampling/0091_float32_plain_full_t4_output.t](../../../../tests/encoder/sampling/0091_float32_plain_full_t4_output.t), [tests/encoder/sampling/0092_float32_plain_full_t8_output.t](../../../../tests/encoder/sampling/0092_float32_plain_full_t8_output.t), [tests/encoder/sampling/0093_float32_plain_sparse_t1_output.t](../../../../tests/encoder/sampling/0093_float32_plain_sparse_t1_output.t), [tests/encoder/sampling/0094_float32_plain_sparse_t2_output.t](../../../../tests/encoder/sampling/0094_float32_plain_sparse_t2_output.t), [tests/encoder/sampling/0095_float32_plain_sparse_t4_output.t](../../../../tests/encoder/sampling/0095_float32_plain_sparse_t4_output.t), [tests/encoder/sampling/0096_float32_plain_sparse_t8_output.t](../../../../tests/encoder/sampling/0096_float32_plain_sparse_t8_output.t), [tests/encoder/sampling/0097_float32_plain_stride_one_t1_output.t](../../../../tests/encoder/sampling/0097_float32_plain_stride_one_t1_output.t), [tests/encoder/sampling/0098_float32_plain_stride_one_t2_output.t](../../../../tests/encoder/sampling/0098_float32_plain_stride_one_t2_output.t), [tests/encoder/sampling/0099_float32_plain_stride_one_t4_output.t](../../../../tests/encoder/sampling/0099_float32_plain_stride_one_t4_output.t), [tests/encoder/sampling/0100_float32_plain_stride_one_t8_output.t](../../../../tests/encoder/sampling/0100_float32_plain_stride_one_t8_output.t), [tests/encoder/sampling/0101_float32_clip_auto_t1_output.t](../../../../tests/encoder/sampling/0101_float32_clip_auto_t1_output.t), [tests/encoder/sampling/0102_float32_clip_auto_t2_output.t](../../../../tests/encoder/sampling/0102_float32_clip_auto_t2_output.t), [tests/encoder/sampling/0103_float32_clip_auto_t4_output.t](../../../../tests/encoder/sampling/0103_float32_clip_auto_t4_output.t), [tests/encoder/sampling/0104_float32_clip_auto_t8_output.t](../../../../tests/encoder/sampling/0104_float32_clip_auto_t8_output.t), [tests/encoder/sampling/0105_float32_clip_high_t1_output.t](../../../../tests/encoder/sampling/0105_float32_clip_high_t1_output.t), [tests/encoder/sampling/0106_float32_clip_high_t2_output.t](../../../../tests/encoder/sampling/0106_float32_clip_high_t2_output.t), [tests/encoder/sampling/0107_float32_clip_high_t4_output.t](../../../../tests/encoder/sampling/0107_float32_clip_high_t4_output.t), [tests/encoder/sampling/0108_float32_clip_high_t8_output.t](../../../../tests/encoder/sampling/0108_float32_clip_high_t8_output.t), [tests/encoder/sampling/0109_float32_clip_full_t1_output.t](../../../../tests/encoder/sampling/0109_float32_clip_full_t1_output.t), [tests/encoder/sampling/0110_float32_clip_full_t2_output.t](../../../../tests/encoder/sampling/0110_float32_clip_full_t2_output.t), [tests/encoder/sampling/0111_float32_clip_full_t4_output.t](../../../../tests/encoder/sampling/0111_float32_clip_full_t4_output.t), [tests/encoder/sampling/0112_float32_clip_full_t8_output.t](../../../../tests/encoder/sampling/0112_float32_clip_full_t8_output.t), [tests/encoder/sampling/0113_float32_clip_sparse_t1_output.t](../../../../tests/encoder/sampling/0113_float32_clip_sparse_t1_output.t), [tests/encoder/sampling/0114_float32_clip_sparse_t2_output.t](../../../../tests/encoder/sampling/0114_float32_clip_sparse_t2_output.t), [tests/encoder/sampling/0115_float32_clip_sparse_t4_output.t](../../../../tests/encoder/sampling/0115_float32_clip_sparse_t4_output.t), [tests/encoder/sampling/0116_float32_clip_sparse_t8_output.t](../../../../tests/encoder/sampling/0116_float32_clip_sparse_t8_output.t), [tests/encoder/sampling/0117_float32_clip_stride_one_t1_output.t](../../../../tests/encoder/sampling/0117_float32_clip_stride_one_t1_output.t), [tests/encoder/sampling/0118_float32_clip_stride_one_t2_output.t](../../../../tests/encoder/sampling/0118_float32_clip_stride_one_t2_output.t), [tests/encoder/sampling/0119_float32_clip_stride_one_t4_output.t](../../../../tests/encoder/sampling/0119_float32_clip_stride_one_t4_output.t), [tests/encoder/sampling/0120_float32_clip_stride_one_t8_output.t](../../../../tests/encoder/sampling/0120_float32_clip_stride_one_t8_output.t) |
| PS-37 | Lookup preparation errors preserve status and diagnostics with generated, builtin, and mapfile palettes at 1, 2, 4, and 8 threads in byte and float32 precision; worker errors are traced as `lookup/propagate` without a full-frame retry. | [tests/palette/dispatch/0013_palette_lookup_failure.t](../../../../tests/palette/dispatch/0013_palette_lookup_failure.t) |
| PS-38 | A late automatic palette construction failure discards executed attempt state, succeeds on the full-frame retry, and matches an explicit full-frame reference byte for byte. | [tests/palette/dispatch/0014_palette_post_build_fallback.t](../../../../tests/palette/dispatch/0014_palette_post_build_fallback.t) |
| PS-39 | `solid=on` keeps default output, `solid=off` drops solid-region augmentation, long, short and environment spellings agree, the command line overrides the environment, and invalid values are rejected. | [tests/cli/palette-stage-options/0069_sampling_solid_image_regression.t](../../../../tests/cli/palette-stage-options/0069_sampling_solid_image_regression.t), [tests/cli/palette-stage-options/0070_sampling_solid_on_matches_default.t](../../../../tests/cli/palette-stage-options/0070_sampling_solid_on_matches_default.t), [tests/cli/palette-stage-options/0071_sampling_solid_off_changes_output.t](../../../../tests/cli/palette-stage-options/0071_sampling_solid_off_changes_output.t), [tests/cli/palette-stage-options/0072_sampling_solid_cli_overrides_env.t](../../../../tests/cli/palette-stage-options/0072_sampling_solid_cli_overrides_env.t), [tests/cli/palette-stage-options/0073_sampling_solid_invalid_rejected.t](../../../../tests/cli/palette-stage-options/0073_sampling_solid_invalid_rejected.t), [tests/cli/palette-stage-options/0074_sampling_solid_long_matches_short.t](../../../../tests/cli/palette-stage-options/0074_sampling_solid_long_matches_short.t) |
| UPAL-01 | Reserved RGB8 colors and an independent gray source survive encoding. | [tests/encoder/planning/0097_reserved_rgb8_source.t](../../../../tests/encoder/planning/0097_reserved_rgb8_source.t) |
| UPAL-02 | Reserved sRGB colors survive linear float32 encoding. | [tests/encoder/planning/0098_reserved_float_source.t](../../../../tests/encoder/planning/0098_reserved_float_source.t) |
| UPAL-03 | Latest palette publication retains fixed colors and samples only video. | [tests/encoder/planning/0099_reserved_latest_source.t](../../../../tests/encoder/planning/0099_reserved_latest_source.t) |
| UPAL-04 | Automatic palette scheduling retains fixed colors and samples only video. | [tests/encoder/planning/0100_reserved_auto_source.t](../../../../tests/encoder/planning/0100_reserved_auto_source.t) |
| UPAL-05 | Reservation copies input, validates budgets and rejects conflicting changes atomically. | [tests/encoder/planning/0101_reserved_validation.t](../../../../tests/encoder/planning/0101_reserved_validation.t) |
| UPAL-06 | Old playback options neither overwrite nor read the absent source field. | [tests/encoder/planning/0102_reserved_options_abi.t](../../../../tests/encoder/planning/0102_reserved_options_abi.t) |
| UPAL-07 | Explicit full-frame sampling uses only the independent source. | [tests/encoder/planning/0103_reserved_full_source.t](../../../../tests/encoder/planning/0103_reserved_full_source.t) |
| UPAL-08 | Cancellation completes every admitted source after caller references are released. | [tests/encoder/planning/0104_reserved_cancel_source.t](../../../../tests/encoder/planning/0104_reserved_cancel_source.t) |
| UPAL-09 | Reserved UI appears and disappears with cpu per frame t0. | [tests/encoder/planning/0110_reserved_delta_cpu_per_frame_t0.t](../../../../tests/encoder/planning/0110_reserved_delta_cpu_per_frame_t0.t) |
| UPAL-10 | Reserved UI appears and disappears with cpu per frame t48. | [tests/encoder/planning/0111_reserved_delta_cpu_per_frame_t48.t](../../../../tests/encoder/planning/0111_reserved_delta_cpu_per_frame_t48.t) |
| UPAL-11 | Reserved UI appears and disappears with cpu latest t0. | [tests/encoder/planning/0112_reserved_delta_cpu_latest_t0.t](../../../../tests/encoder/planning/0112_reserved_delta_cpu_latest_t0.t) |
| UPAL-12 | Reserved UI appears and disappears with cpu latest t48. | [tests/encoder/planning/0113_reserved_delta_cpu_latest_t48.t](../../../../tests/encoder/planning/0113_reserved_delta_cpu_latest_t48.t) |
| UPAL-13 | Reserved UI appears and disappears with gpu per frame t0. | [tests/encoder/planning/0114_reserved_delta_gpu_per_frame_t0.t](../../../../tests/encoder/planning/0114_reserved_delta_gpu_per_frame_t0.t) |
| UPAL-14 | Reserved UI appears and disappears with gpu per frame t48. | [tests/encoder/planning/0115_reserved_delta_gpu_per_frame_t48.t](../../../../tests/encoder/planning/0115_reserved_delta_gpu_per_frame_t48.t) |
| UPAL-15 | Reserved UI appears and disappears with gpu latest t0. | [tests/encoder/planning/0116_reserved_delta_gpu_latest_t0.t](../../../../tests/encoder/planning/0116_reserved_delta_gpu_latest_t0.t) |
| UPAL-16 | Reserved UI appears and disappears with gpu latest t48. | [tests/encoder/planning/0117_reserved_delta_gpu_latest_t48.t](../../../../tests/encoder/planning/0117_reserved_delta_gpu_latest_t48.t) |
| UPAL-17 | Playback rejects palette sources with different RGB primaries. | [tests/encoder/playback-palette/0025_palette_source_different_primaries.t](../../../../tests/encoder/playback-palette/0025_palette_source_different_primaries.t) |
| UPAL-18 | Playback accepts an explicit sRGB palette for an implicit sRGB frame. | [tests/encoder/playback-palette/0026_palette_source_explicit_srgb.t](../../../../tests/encoder/playback-palette/0026_palette_source_explicit_srgb.t) |
| UPAL-19 | Playback accepts an implicit sRGB palette for an explicit sRGB frame. | [tests/encoder/playback-palette/0027_palette_source_implicit_srgb.t](../../../../tests/encoder/playback-palette/0027_palette_source_implicit_srgb.t) |
| UPAL-20 | Playback accepts independently constructed Display P3 definitions. | [tests/encoder/playback-palette/0028_palette_source_equal_primaries.t](../../../../tests/encoder/playback-palette/0028_palette_source_equal_primaries.t) |
| UPAL-21 | Playback rejects a different transfer exponent in one channel. | [tests/encoder/playback-palette/0029_palette_source_different_transfer.t](../../../../tests/encoder/playback-palette/0029_palette_source_different_transfer.t) |
| UPAL-22 | Playback accepts separate copies of the same RGB ICC profile. | [tests/encoder/playback-palette/0030_palette_source_same_icc.t](../../../../tests/encoder/playback-palette/0030_palette_source_same_icc.t) |
| UPAL-23 | Playback rejects same-size ICC profiles with different colorants. | [tests/encoder/playback-palette/0031_palette_source_different_icc.t](../../../../tests/encoder/playback-palette/0031_palette_source_different_icc.t) |
| UPAL-24 | Gamma playback maps both Display P3 pixels to colors from the separate ICC palette source. | [tests/encoder/playback-palette/0032_gamma_display_p3_palette_pixels.t](../../../../tests/encoder/playback-palette/0032_gamma_display_p3_palette_pixels.t) |

The reserved-UI delta cases replay decoded SIXEL paint masks into an independent display canvas and compare settled frames with full-frame CPU output. The matrix covers T0 and T48 with an 80 ms refresh, per-frame/latest palettes and CPU/GPU application; GPU cases require a dispatch trace. The fixed independent source and appearing/disappearing overlays isolate reservation and refresh behavior, rather than measure motion quality or refresh perceptibility.
