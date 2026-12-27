# Encoder Execution Map

## Scope

This document is the implementation-oriented companion to the introductory [Encoding Pipeline](../pipeline/README.md). It maps the normal per-frame palette path: loader selection, frame preparation, optional palette construction, lookup and dither application, and SIXEL serialization. It also marks the asynchronous boundaries that touch that path.

The diagrams are intentionally layered rather than pretending that one graph has a single meaning. The implementation contains a six-node execution scheduler, a more descriptive planner graph, filters inside those nodes, model-specific palette solvers, and a separate band pipeline inside palette application and output. Collapsing all of them into one flat DAG would imply dependencies and concurrency that do not exist.

High-color output, DRCS, macro playback, 6delta retained-screen comparison, animation timing, and palette export share parts of this route but add specialized branches. They are named where they change a boundary, not expanded into every internal step here.

## 1. The scheduler and the real asynchronous boundary

<picture>
  <source media="(max-width: 640px)" srcset="figures/encoder-scheduler-mobile.svg">
  <img alt="The encoder analyzes frame work, resolves sampling, schedules worker budgets, and rebuilds a descriptive planner graph before running six macro nodes. The six nodes themselves run synchronously on the caller thread. A conditional palette worker can overlap palette construction with preprocessing after loaded-frame sampling has completed. Multi-frame handoff and palette-apply-to-encode bands are separate concurrency domains." src="figures/encoder-scheduler-wide.svg">
</picture>

*Figure 1. The per-frame macro scheduler and its adjacent concurrency domains. Solid teal arrows are caller-thread execution dependencies. Dashed magenta arrows are the conditional palette worker lifetime. Purple labels identify concurrency that is implemented elsewhere rather than by this six-node runner.*

[`sixel_encode_dag_run_nodes`](../../../src/encoder.c) scans the six macro nodes for satisfied dependency masks and calls each ready node directly. It does not submit independent nodes to a pool, so calling this structure a DAG does not mean that its ready nodes execute concurrently.

| Macro node | What it does in the current path | Execution context |
| --- | --- | --- |
| `LOAD` | Establishes the scheduler dependency root; the frame was already delivered by the loader. | Caller thread; currently a no-op. |
| `PALETTE_LAUNCH` | For adaptive sampling, finishes sampling from the loaded frame before preprocessing may mutate it. When admitted, starts the palette worker after the sample exists. Full-frame sampling waits for preprocessing. | Caller thread for sampling and launch; optional worker for the palette build. |
| `PREPLAN` | Materializes the ordered clip, colorspace, resize, working-space and optional gamut filters described by the planner graph. | Caller thread with eligible color/gamut tile overlap; may also overlap the worker-side palette build. |
| `PALETTE_COLLECT` | Joins the palette worker, executes documented synchronous fallbacks, prepares selected eager lookup structures, and configures diffusion-related state. | Caller thread; waits for the optional worker. |
| `DITHER_PLAN` | Prepares gradient/dither filter state. It does not yet run the whole per-pixel PaletteApply loop. | Caller thread. |
| `OUTPUT` | Calls the encoder output path; ordinary non-indexed input reaches PaletteApply here, then SIXEL band generation. | Caller thread plus the separate optional dither/encode band pipeline. |

The palette overlap is deliberately narrow. `adaptive-grid` sampling reads the loaded frame and completes before `PREPLAN`; only palette construction from that owned sample may run on the worker while `PREPLAN` processes the main frame. The automatic scheduler admits that worker only when palette work is eligible, the resolved sampling policy is adaptive, more than one thread exists, and the thread budget remains above one after the planner's heavy-operation accounting. An explicit adaptive policy can still sample without a worker.

### What `replan` actually means

`sixel_encoding_planner_replan()` is real, but it is not an event-driven runtime rescheduler. It clears and rebuilds the planner's descriptive graph from the analyzed frame state and a `palette_ready` flag. The normal setup calls it during scheduling and again after palette-worker readiness is resolved; verbose planner dumping rebuilds the same description for diagnostics.

The palette branch in that planner graph is omitted when no asynchronous palette job is ready and when a loader-provided indexed palette can be preserved. Synchronous palette construction can nevertheless still happen later in `PALETTE_COLLECT`. The planner graph is therefore a filter-order and pipeline description, not a complete record of every operation that will execute. Palette-worker failure also does not invoke `replan`: `PALETTE_COLLECT` performs its fallback inline.

### Feedback placement

The planner owns every placement decision drawn from measured costs, in [`planner-feedback.c`](../../../src/planner-feedback.c). A stage keeps no statistics of its own: before a unit of work it asks the planner where that unit runs, follows the answer, and reports what the unit cost. Keeping the history in one place lets the planner weigh stages against each other, which independent per-stage rules cannot do. The device placement history is process-wide, like the device statistics, because the stages share one device and some of them have no handle back to the encoder that started them.

A placement is one of three answers: run on the CPU, try the device and report its chain time or failure, or run on the CPU and report that time as a measurement. A report for a working set the planner has since left is ignored.

The serial WebGPU SIXEL body is paced this way, one placement per frame, made when the frame is prepared and before palette application, so that a device placement can keep the frame's indexes on the device. Its working set is the frame's width, height and palette count; a change of working set clears its history.

- Under `auto` the first CPU measurement of a working set is discarded and repeated on the next frame, because a cold first emission costs 1.5 to 3.5 times the steady one (a 640 x 480 photograph measured 7.4 ms against a steady 3.0 ms).
- A warm CPU chain, index readback plus emission, of at least 4 ms sends the next fifteen frames to the device; a cheaper chain keeps the CPU for fifteen frames. After those fifteen frames the chain is measured again.
- The first two device frames of a working set finish first-use allocation and are not compared. After them, two consecutive device frames at or above the measured CPU chain return the stage to the CPU for fifteen frames.
- `force` and `offload` measure nothing and place every eligible frame on the device. A failed dispatch returns the stage to the CPU for fifteen frames under every policy.
- `_SIXEL_TEST_GPU_HEADROOM=gpu` places `auto` frames on the device without measuring, and `cpu` keeps them on the CPU; explicit policies are not overridden.

Which frames are eligible at all stays with the stage: [GPU band composition](../../threading/encoder.md#gpu-band-composition) lists the frame shapes the WebGPU body supports and the `body_threshold` size floor. The planner places the Vulkan stages listed under [GPU construction and load headroom](#gpu-construction-and-load-headroom) from the shared device load instead of from measured chain costs. It also keeps the band history from which [parallel encode jobs](../../threading/encoder.md#execution-stages) take one, two or four bands. [Feedback placement tests](#feedback-placement-tests) own these rules.

The planner also chooses between frame and latest palette behavior under `palette=auto`, from paired completion intervals of the ordered emission lane. That history belongs to one encoding session rather than to the process: the session embeds it, and two concurrent sessions never vote in each other's probes. The [threading policy](../../cli/threading-policy.md) owns the probe, margin and reevaluation rules and their tests.

### Palette worker fallback

The worker is an overlap optimization, so failure to start it does not automatically fail the encode. A thread-creation failure can rebuild synchronously from the already completed adaptive sample. For an automatically selected sampling policy, other palette-worker failures can reset attempt-local binning state and retry synchronously from the preprocessed full frame. An explicitly selected sampling policy does not silently cross into a different sampling policy; its failure is propagated unless the same-sample fallback applies.

The loader/encoder multi-frame handoff and the PaletteApply/encoder band pipeline are separate scheduling systems. Loader handoff becomes eligible only after multi-frame metadata is known and the main thread budget allows it. The callback updates handoff metadata without replanning the per-frame DAG. The band pipeline is entered later from the output node and is described in [Encoder Threading](../../threading/encoder.md).

## 2. Loader fallback, frame representation, and preprocessing

<picture>
  <source media="(max-width: 640px)" srcset="figures/frame-preparation-mobile.svg">
  <img alt="The loader manager checks an ordered candidate, invokes that backend's decode and local CMS, orientation, and alpha handling, and either accepts the frame, tries the next candidate for an allowed fallback status, or stops on a terminal error. The resulting frame records its actual pixel format, colorspace, palette, timing, and transparency metadata. Adaptive sampling reads this loaded frame before the main path optionally clips, converts to a resize format, resizes, clips late, and converts to the working format. Full-frame sampling borrows the resulting preprocessed frame." src="figures/frame-preparation-wide.svg">
</picture>

*Figure 2. Loader selection and the two sampling-source boundaries. Blue is the main frame path, magenta is palette sampling, purple is a colorspace/pixelformat conversion, and red is fallback control flow.*

The loader manager constructs an ordered candidate chain. Each component has its own predicate, options, decode implementation, metadata precedence, CMS support, orientation handling, and alpha finalization. A failed candidate advances to the next component only for the explicitly recognized mismatch or decode-error statuses; allocation, argument, cancellation, and other terminal failures stop the chain. Loader CMS is consequently not one universal filter that runs after every decoder. [Image Loader Architecture](../../loader/README.md) expands the `-L` construction rule, compiled backend registry, exact fallback boundary, and backend-dependent output contract.

### The frame is not universally RGBA

The stable handoff is a semantic frame, not a particular four-channel byte layout. A frame records dimensions, byte or float pixels, `pixelformat`, `colorspace`, animation timing, optional indexed palette metadata, a possible transparent palette index, alpha-zero interpretation, and an optional per-pixel transparency mask.

Common concrete forms include:

- three-component byte or float pixels plus an optional binary transparency mask;
- indexed pixels plus a palette and transparent palette index;
- a temporary packed alpha-bearing layout when a loader or later transparency path still needs it.

The first form is common after normalization, but it is not universal. Code at this boundary must inspect the frame's `pixelformat` and transparency metadata. Labels such as “Loaded Frame (RGBA)” or “Get pixel (RGBA)” would be incorrect as general contracts.

### Preplan order and color conversions around resize

The planner builds the main preprocessing order as:

```text
loaded frame
  -> optional early clip when clipfirst is active
  -> optional colorspace/pixelformat conversion to the resize input
  -> optional resize
  -> optional late clip when clipfirst is false
  -> optional colorspace/pixelformat conversion to the effective working representation
  -> optional output-gamut mapping
```

Ordinary quality-preserving resize converts non-float input to linear RGB float32, resamples there, and converts again after resizing when the working representation differs. An explicit preserve-precision runtime mode can keep integer input in RGB888 instead. Non-RGB working spaces cannot be resampled directly and therefore pass through the selected linear RGB scale representation. Alpha-bearing key-preservation paths can suppress a post conversion that would otherwise discard the still-required alpha channel.

The gamut component remains independently runnable. Adjacent float colorspace and gamut filters may use a bounded tile pipeline under the preparation budget, retaining separate callbacks and numerical loops. Resize and clip remain ordering barriers. The [gamut reference](../output/gamut-mapping.md#pipeline-and-policy-boundaries) owns mapping placement and sampling semantics; [encoder threading](../../threading/encoder.md#float-colorspace-transactions) describes actual admission and timing boundaries.

Adaptive sampling branches from the loaded frame before this chain and owns a compact sample frame. Full-frame sampling runs after preprocessing and borrows the resulting frame. These sources intentionally differ; thread count can therefore affect the automatically resolved sample population even though the named quantizer is unchanged.

### Every colorspace boundary

| Boundary | Conversion controlled here |
| --- | --- |
| Loader-local CMS | File/profile interpretation to `cms_target`, using the selected loader's supported CMS path and metadata precedence. |
| Resize input | Loaded/current representation to the scale input, normally linear RGB float32 for quality-preserving resize. |
| Resize output | Scale representation to the effective main-image working representation selected by `-W`. |
| Palette input | Sample view to the clustering representation selected by `-X`. |
| Generated palette handoff | Completed palette from `-X` coordinates to `-W` coordinates. |
| Wire palette copy | Reusable working palette from `-W` to the output RGB coordinates selected by `-U`. |
| SIXEL color introducer | Emit type-2 RGB percentages, or convert those RGB components to DEC's rotated type-1 HLS coordinates when HLS palette output is selected. |

The last two operations are different. `-U` changes the RGB basis of a private palette copy before serialization. HLS palette output then derives hue, lightness, and saturation from that RGB copy and emits a different DECGCI representation; it is not the `-X` or `-W` clustering geometry.

## 3. Generated palette construction

<picture>
  <source media="(max-width: 640px)" srcset="figures/palette-build-mobile.svg">
  <img alt="A typed sample stream is cloned when required, converted to the clustering colorspace, optionally binned into weighted points, and dispatched to one of four different quantizer families. Heckbert uses histogram boxes, K-means uses centroid assignments and means, K-medoids uses sample-constrained swap searches, and K-center uses farthest-first and guarded swaps. Model-specific final processing can include Ward merge and snap hooks. Cover repair follows, then the palette is converted from clustering to working colorspace and may receive a reserved transparency key." src="figures/palette-build-wide.svg">
</picture>

*Figure 3. Common palette contracts around model-specific solver bodies. A uniform card shape means that every solver returns a palette object; it does not mean that every solver performs the same initialization, iteration, or finalization.*

`sixel_encoder_prepare_palette()` resolves the effective quantizer and binning contracts, selects or clones the palette-building frame, converts that view to `-X` when required, and calls the palette component. Binning is a separate artifact boundary: `none`, `exact`, `hard`, and `soft` produce different retained populations and weights before the solver begins.

The top-level `-Q auto` value uses the existing [staged quantizer resolver](../palette-construction/quantization/README.md#auto-compatibility-selection), including binning-driven K-means selection; it is not an image-dependent competition among all models. K-means, K-center and K-medoids select arithmetic from the actual input type and return typed float failures without retrying bytes or another solver. The [quantization reference](../palette-construction/quantization/README.md#ordinary-float-iterative-solvers) owns these failure and precision contracts.

| Quantizer family | Initialization and preprocessing | Repeated or principal work | Model-specific result |
| --- | --- | --- | --- |
| Heckbert median cut | Build a finite color histogram and one initial occupied box. Profiles select range, luminance, or PCA-oriented split behavior and representative rules. | Repeatedly choose and split boxes near a weighted median until the provisional target is reached. | One representative per leaf; an optional oversplit result can enter Ward merge. |
| K-means | Construct weighted points, select legacy distance-weighted or PCA seeds, and run the requested restarts. | Assign points to nearest centroids and replace centroids with weighted means until the configured stop; pruning, feedback, and polishing alter this body. | Continuous centroids minimizing a local weighted squared-error objective. |
| K-medoids | Construct or reduce a candidate set and select sample-constrained medoids. | `pam`, CLARA `sample`, CLARANS `random`, and `bandit` execute different exhaustive, sampled, randomized, or progressive swap searches. | Representatives remain retained samples before optional Ward merge. |
| K-center | Collect/prune candidate points and seed one or more trials. | Farthest-first traversal, replacement swaps, or a hybrid of both; optional polish is accepted only under the radius guard. | A discrete center set selected primarily to control maximum nearest-center distance before optional Ward merge. |

The common telemetry fields `init`, `iterate`, `merge`, and `export` are accounting categories. They must not be read as evidence that all four families share one loop or even that every algorithm has a meaningful iterative phase.

### Final palette ordering

Optional Ward final merge and supported Lloyd passes run inside the model-specific builders. Snap timing may add hooks inside solver iterations or merge iterations; when snap is enabled, the generated palette also receives its required final snap. The byte-palette path then applies cover repair in `palette.c`, after final snap. The selected native float path also applies explicitly selected soft or hard cover there, with active snap excluded; see [cover policy](../palette-construction/cover-policy/README.md#soft-mode). This ordering means a cover replacement can introduce an entry outside the reversible snap set.

After the palette component returns, the encoder converts generated entries from clustering space `-X` to working space `-W`. If the transparency policy reserves a key, the encoder appends that key entry after the conversion and excludes it from ordinary nearest-color competition.

Monochrome, built-in, map-file, grayscale-preserving, and qualifying indexed-input paths bypass some or all sampling, binning, solver, merge, snap, and cover work. They still proceed to the working image, lookup/dither, and wire-output stages that apply to their representation. A fixed palette must not be drawn as though it passed through `-Q`.

### GPU construction and load headroom

Palette construction keeps the CPU as its reference. A GPU stage replaces one bounded step and hands its result back: Heckbert can split its histogram with the [GPU median-cut solver](../palette-construction/quantization/README.md#gpu-median-cut-solver), K-means can iterate with the [GPU K-means backend](../palette-construction/gpu-kmeans.md), and Ward can select its merge pairs on the device as described in the [merge policy](../palette-construction/merge-policy/README.md). Each declines unsupported input before writing output, and the CPU then performs that step.

Some Vulkan stages run on the device only while the device has spare time. They keep no load state of their own: before each run a stage asks the planner, whose [feedback placement](#feedback-placement) reads the process-wide count of device busy nanoseconds that every Vulkan submission records. The stages share one load window and are admitted in this order:

| Order | Stage | Choice the planner makes |
| --- | --- | --- |
| 1 | SIXEL body | Spell the body on the device or only compose it there |
| 2 | Solid sample-region scan | Scan on the device or on the CPU |
| 3 | Heckbert median cut | Solve on the device or on the CPU; `force` skips the choice |

Body spelling comes first because it removes the most CPU work for the least device work: it reuses the spans already composed on the device and spares every encode worker its emission, whereas the scan and the solve add device passes of their own.

Every placement request from any of these stages is one observation of the shared window; a request whose clock reading is not later than the previous one adds nothing. The first observation starts the window and selects the CPU. After every eight observations spanning at least 20 ms, the planner averages the device load of that window with the previous average. From the second window on, an average below 0.50 admits one more stage in the order above, and an average above 0.70 sends the last admitted stage back to the CPU; between the two thresholds the admitted stages stay where they are. Moving one stage per window keeps the stages from crossing a threshold together and driving the load straight across the other one, and a stage is never on the device while a stage before it is on the CPU.

Policy `off` keeps that stage on the CPU without touching the window, missing device statistics return every stage to the CPU and restart the window, and policy `offload` selects the device at once and keeps it there whatever the load; the [GPU policy](../../cli/gpu-policy.md#speed-checks) lists the other checks that `offload` skips. The test-only `_SIXEL_TEST_GPU_HEADROOM=gpu|cpu` pins the `auto` and `force` choice of these stages, because profilers distort the wall-time window.

### Forced resident palette path

Under `--gpu-policy=force`, Metal and Vulkan provide a narrower path that keeps one still frame on the device from the sampling grid to the indexed image, and for the legacy RGB body also to the SIXEL body bytes. Sampling, Heckbert or K-means construction, optional Ward merge with its Lloyd passes, snap, cover, palette lookup and, when admitted, body spelling all run in one submission; caller storage receives only a completed result.

The encoder admits a frame before output only when every one of these conditions holds; any other request uses the ordinary stages:

| Area | Required |
| --- | --- |
| Frame | One still frame without a separate palette source, clip, scaling, transparency, 6delta, OR mode, progressive or macro output |
| Color | RGB888 gamma working, clustering and output space, legacy palette output, no ICC profile or gamut mapper |
| Palette | Adaptive-grid sampling, no forced or reserved entries, no palette export, with the lookup and dither restrictions below |
| Heckbert | Norm split, SSE cut and order, explicit reversible snap, `auto` or `none` binning; Ward or the `average` representative; `6bit` lookup and no dither |
| K-means | GPU backend, PCA seeds, hard 5bit binning, explicit iteration count, one restart, uniform mapping, no polish, feedback or AABB, Elkan or Yinyang pruning. Metal accepts `none`, `5bit`, `6bit`, `gridlut`, or `delaunay` with no dither, A-dither, X-dither or blue noise without gradient correction. Vulkan accepts `6bit` with no dither. |
| Body bytes | `6bit` lookup without dither, single image without delay, RGB palette, no multiplexer or size policy, sides of at most 2048 and at most 2^20 pixels |

After admission on Metal, the planner considers an alternate RGB888 path from load through resident palette construction and application to output. Its input edges either bind a matching Metal buffer or copy the RGB raster into shared storage. The two edges run the same kernels and have one blocking completion, so the planner prefers the edge with no input copy when the frame provides a Metal buffer. The backend checks the device and buffer view before binding. Spelling a supported body extends the same submission and returns a variable-length result instead of the indexed raster and palette. The `palette_resident` trace reports actual input and output copies, submit-to-completion time, and waits. A staged build can produce a different palette, so a transfer-only estimate is insufficient to substitute it for a supported resident build.

For native FP32 Heckbert, Metal also admits opaque SDR sRGB with adaptive-grid sampling, no solid sampling, and undithered none or 6bit lookup, or phased Floyd–Steinberg with none, ordered, blockcull, 5bit, 6bit, gridlut, certlut, Eytzinger, VP-tree, RBC, Mahalanobis, or Delaunay lookup. The planner records an accepted FP32 resident palette branch. One command gathers the grid, builds the distinct-color histogram, resolves any certified SSE cuts, computes the FP32 palette, and maps the frame. Ward requests can merge oversplit Heckbert boxes and run optional Lloyd refinement on that command before snap, cover, and lookup. The resident Heckbert histogram admits up to 256 distinct tuples and uncertified merge decisions retain staged execution. A Metal-backed linear sRGB source can be converted on demand inside this interval. For ordinary sRGB output, staged execution with explicit Metal offload can solve norm/SSE Heckbert from compact FP32 samples independently of palette application.

Vulkan FP32 uses one submission for eligible sRGB grids on devices with shaderFloat64 and coherent cached host memory. The [resident solver](../../../src/palette-resident-vulkan-float32.c) passes the final register count to lookup and body generation on the device. It supports Heckbert with up to 256 distinct colors, including phased Floyd–Steinberg, and K-means with up to 32768 samples. Larger distinct sets can use the staged Heckbert solver for compact FP32 input in the five named spaces. The [acceleration ledger](../../acceleration/ledger.md) lists limits and comparison tests.

Metal and Vulkan K-means have a resident FP32 branch with explicit uniform 4- to 8-bit hard binning and PCA initialization. Multiple restarts share the same binned samples and PCA projection, then select the converged candidate with the lowest weighted SSE on the device. It accepts the lookup and dither combinations listed for Metal RGB888 K-means above. Ward and its optional Lloyd passes run between construction and application in the same command. In the resident Metal paths, the quantizer records the palette construction first. Metal FP32 can record final nearest or reversible snap and soft or hard cover after construction and before lookup. Cover can grow the palette for undithered output and K-means positional dithering. Heckbert with diffusion and growth, earlier snap stages, and ambiguous snap or cover decisions use staged FP32 execution. The application component records against the GPU-written palette and count on the same command. Both precisions record the selected supported lookup and dither.

On Metal and Vulkan, Heckbert and K-means can append RGB101 projection and SIXEL body generation to the same command in both precisions. This path accepts eligible undithered 6bit frames up to 2048 pixels on each axis and 1,048,576 pixels total. It publishes the completed SIXEL body directly to the output writer. If FP32 palette application needs index repair, the encoder uses the existing indexed output path after repair. See the [acceleration ledger](../../acceleration/ledger.md) for the numeric admission limits.

For completed opaque Metal output, the indexed handoff checks the buffer shape and wire palette count. Fixed kernels constrain every index to that count, which lets the handoff skip the CPU raster scan. A backend that declines the admitted request returns control to the ordinary stages. A failure after admission fails the frame.

For the mathematical objective and detailed sub-algorithms of each family, see [Palette Quantization](../palette-construction/quantization/README.md). [Palette Construction Pipeline](../palette-construction/pipeline/README.md), [Final Palette Merge Policy](../palette-construction/merge-policy/README.md), [Palette Snap Policy](../palette-construction/snap-policy/README.md), and [Palette Cover Policy](../palette-construction/cover-policy/README.md) define the surrounding policies.

## 4. Lookup, per-pixel application, and output

<picture>
  <source media="(max-width: 640px)" srcset="figures/palette-apply-output-mobile.svg">
  <img alt="A working palette can build FHEDT, VP-tree, or Eytzinger lookup state eagerly after palette collection, while other lookup policies prepare or reuse their state when palette application begins. Each dither policy scans pixels in its own order, checks transparency, forms a candidate, calls lookup map_pixel, emits an index, and updates diffusion or ordered state. The indexed path publishes final indexes and coverage, serializes exact WirePalette definitions through encoder_core and SixelWriter, then commits painted indexes after a stream receipt." src="figures/palette-apply-output-wide.svg">
</picture>

*Figure 4. The final mapping and wire stages. “Read sample” means a sample in the current working pixelformat and colorspace plus separate transparency metadata; it does not mean RGBA.*

### Lookup preparation is policy-specific

`PALETTE_COLLECT` retains eager CPU FHEDT, VP-tree and Eytzinger preparation; FHEDT can still overlap palette-worker construction with full-frame float conversion. A GPU candidate defers FHEDT and registered GPU lookup construction until admission chooses CPU or GPU. The byte CPU preparer freezes its palette and can retain an already built immutable FHEDT grid. It does not destructively transfer another prepared lookup's state. Other policies prepare through their application context. Lookup preparation therefore need not appear as a node immediately after palette generation.

This distinction matters in performance traces: “lookup preparation” is not guaranteed to be one node immediately after palette generation. Some policies pay a substantial eager build, some allocate a lazy cache and populate it on queries, and `none` performs an exhaustive palette scan for every candidate.

The indexed RGB8 path injects `lookup_preparer`, `gpu_lookup_preparer` and a selected `gpu_device` into PaletteApply. Preparers own resolved settings; creating them does not build lookup tables. PaletteApply chooses the execution capability using the GPU policy, size cutoff and dither eligibility. It never interprets a lookup enum, class name or policy-specific configuration. CPU preparation is lazy. Under GPU `auto`, only an unsupported capability (`SIXEL_FEATURE_ERROR`) permits CPU preparation before output. Allocation and runtime errors propagate; execution never retries on CPU after output starts. A failed prepare leaves the prior prepared application intact.

`gpu_lookup_plan` freezes palette order, searchable count, settings, shader source and device identity. `begin` returns an exclusive binding to policy-owned workspace; a second unfinished invocation is rejected. The runtime calls `finish` exactly once, including cancellation before submission. Successful completion certifies all builder and query commands, allowing cache reuse. A failed attempted rebuild cannot publish a valid cache. A binding retains its plan, and a plan survives release of its preparer. Independently retained plans for different palettes never overwrite one another's workspace.

An optional `gpu_dither_preparer` capability supports methods with their own pass order. PaletteApply obtains its frozen configuration and delegates preparation and execution; it does not branch on the injected method enum. CPU dither can be NULL, in which case GPU-off, unavailable hardware or incompatible lookup cannot fall back to another method. Each GPU diffusion component, such as the [GPU `lso2` component](../palette-application/dithering/lso2-gpu.md), owns its source, two state generations, compiled kernels and invocation ordering, and publishes only after its full solve. Its configuration and ownership tests are listed on that method's page.

`lookup_execution_request.query_kind` distinguishes byte queries from finite fractional coordinates in the code-value cube `[0,255]^3`. The matching program-view field is a required capability declaration and part of lookup cache identity. Fractional point programs expose `lookup_rgb8_fractional` in addition to the byte entry; an incompatible consumer or provider rejects preparation. Source image precision remains a separate property. A GPU dither selects this capability and passes the appropriate palette, without sharing another component's search implementation.

The point form of `metal.lookup-rgb8.v1` admits independent byte and fractional RGB lookup. Each provider owns its shader, builder passes and private table layout. The runtime validates and compiles the supplied program before accepting a plan, then composes `prepare_query -> lookup_rgb8 -> finish_pixel` into one pixel kernel. Builder encoder boundaries order GPU writes before queries; no full-frame query image or intermediate CPU wait is introduced. Native buffers remain opaque to providers. Compiled programs are cached by complete source and builder entry order, with dimensions validated for each plan; diagnostic names never select algorithms.

Setting `lookup_execution_request.allow_batch` permits a fractional plan (or a Vulkan byte plan) to return a `gpu_lookup_batch_dispatch` descriptor. Without that opt-in, a provider requiring collective lookup rejects preparation. A NULL descriptor retains fused point execution. The tile dimensions and local thread dimensions are validated before output, and the runtime compiles the named entry without inspecting a policy name. The batch descriptor replaces point entry requirements; it is not a request to approximate a collective algorithm with separate point scans.

The following handoff remains entirely on the GPU. On Metal, the dither owns the query and index planes through command completion; the provider borrows them for one dispatch and owns its grouping and candidate search. Builders keep bindings 0–3; batch queries, output indexes and extent use bindings 4–6, as specified by [6cells.idl](../../../include/6cells.idl). Inactive lanes and edge padding still participate in collectives but cannot contribute unspecified colors or access outside the image. Active result indexes are validated before residual or output use. Vulkan performs the same handoff inside one 32-thread workgroup per 8×8 tile: the consumer retains two queries per lane in private shader storage, calls the collective entry, then consumes the indexes. Its supported descriptor shape and entry are specified in the Vulkan program contract in `6cells.idl`.

```text
dither: generate corrected queries + activity
       -> lookup: independent tile batches
       -> dither: validate indexes and update residuals
```

Each policy has its own preparation, query and cache implementation; only the composition registry knows concrete constructors. Metal byte plans supply a native implementation descriptor owning their builders, cache identity, query entry and dispatch shape. The runtime executes that descriptor without interpreting a lookup kind. `5bit` and `6bit` are separate components, each with its own construction, table and query implementation. There is no shared candidate-construction or search service.

Concrete policy files share the `lookup-policy-<name>` stem. The following certlut paths show where to read each responsibility; the GPU source is embedded at build time and is never opened by the running library. [Metal embedding](../../build/support-scripts.md#embedded-metal-sources) owns generation and build dependencies.

| Responsibility | Source or build product |
| --- | --- |
| CPU policy | [lookup-policy-certlut-cpu-8bit.c](../../../src/lookup-policy-certlut-cpu-8bit.c) |
| GPU preparation, cache and workspace lifetime | [lookup-policy-certlut-metal-8bit.c](../../../src/lookup-policy-certlut-metal-8bit.c) and its private header |
| GPU construction and search arithmetic | [lookup-policy-certlut-metal-8bit.metal](../../../src/lookup-policy-certlut-metal-8bit.metal) |
| Embedded literal fragments | Build-tree `src/generated-metal/lookup-policy-certlut-metal-8bit-shader.inc.h` |

The optimized Metal byte implementations use hand-written host fragments for [NONE](../../../src/lookup-policy-none-metal-8bit-host.inc.h), [5bit](../../../src/lookup-policy-5bit-metal-8bit-host.inc.h), [6bit](../../../src/lookup-policy-6bit-metal-8bit-host.inc.h), [FHEDT](../../../src/lookup-policy-fhedt-metal-8bit-host.inc.h), [Eytzinger](../../../src/lookup-policy-eytzinger-metal-8bit-host.inc.h), [GridLUT](../../../src/lookup-policy-gridlut-metal-8bit-host.inc.h), [Delaunay](../../../src/lookup-policy-delaunay-metal-8bit-host.inc.h) and [BlockCULL](../../../src/lookup-policy-blockcull-metal-8bit-host.inc.h). Their `.metal` files own the search and builder kernels, including each policy's internal fallback. Compiled consumers are keyed by lookup source, dither source and entry point. Shared Metal code owns device access, allocation, command submission and completion, with no lookup selector or candidate construction.

### The per-pixel loop belongs to the dither policy

`sixel_dither_apply_palette()` resolves precision, transparency fences, GPU eligibility, scan order, the dither policy, and the lookup policy. The selected `IDitherPolicy.apply()` implementation then owns the serial or per-band pixel loop. Its conceptual contract is:

```text
for each sample in the policy's scan order:
    if transparency metadata marks the sample:
        emit the reserved key index and skip ordinary lookup
    candidate = policy_adjust(sample, position, carried_state)
    index = lookup_policy.map_pixel(candidate)
    apply an optional 6delta keep decision
    emit index
    residual = candidate - palette[index]
    update diffusion or ordered-policy state
```

The exact order has specialized fences for 6delta, inter-frame modes, accumulation capture, and GPU execution, but the lookup remains the operation that selects a palette index. The selected [native delta path](../output/delta-encoding.md#native-float-comparison-and-retained-precision) compares retained display RGB with the selected emitted RGB101 color while leaving working float centroids unchanged. `-d none` still calls lookup per pixel; `--lookup-policy=none` still runs PaletteApply and any selected dither policy.

When eligible, the CPU pipeline divides PaletteApply into overlapped row bands and notifies SIXEL band workers as output rows become ready. Lookup state can be shared or worker-local according to policy. A writer thread flushes encoded band buffers in image order. Eligible GPU PaletteApply runs use the same row publication boundary: the GPU computes later ranges while CPU workers encode completed prefixes. The generic GPU consumer owns range dispatch and validation; the injected lookup component still owns its shader, construction and workspace lease. IndexedFrame owns publication, and encoder_core sees only ready rows. Legacy adapters retain whole-image publication. [Typed row publication and drain](../../threading/encoder.md#typed-row-publication-and-drain) defines grouping, the bounded submission window and failure cleanup; retained history still commits only after complete stream acceptance.

### Prepared dither configuration

`dither_policy.prepare()` takes resolved values and copies them into the policy: scan order, working pixel format, palette count and reserved-slot interpretation, clamp/deadzone/perturbation settings, and positional-dither strength, phase, channel and table size. `get_configuration()` returns those prepared values. Changing or releasing the prepare request does not change later applications. Reconfiguration requires another successful prepare before any application workers start.

`dither_policy.apply()` takes borrowed execution views: source and result rows, prepared lookup, working palette, transparency, retained RGB and validity, delta selection, optional gradient analysis, and row notifications. These views live through the completion of all consuming workers. The policy owns no source, output, retained plane or per-frame diffusion buffer between calls. Scan order and pixel format come from prepare; apply cannot override them.

Delta comparison is invocation state: the encoder passes `palette_apply_delta.compare` to PaletteApply, which binds it into `dither_execution.delta_compare` for CPU workers and the equivalent GPU request. Zero selects the compatible target basis. The positional policy owns query construction; the retained plane continues to own only emitted RGB and validity. Changing this setting requires no lookup rebuild, source image copy or additional per-pixel buffer. The [delta comparison tests](../output/delta-encoding.md#test-coverage) cover both gates and their CPU/GPU propagation.

The legacy `sixel_dither_t` adapter resolves option precedence at preparation and translates frame hints into these execution views. It is not part of the subordinate component interface. Existing CPU kernels use an invocation-local compatibility context populated only from the prepared values and borrowed views; it is not a second mutable settings owner. PaletteApply obtains the same prepared configuration for its GPU dispatch and rejects a mismatched source format or scan plan before output.

### Indexed encode components

encoder_core owns reusable CPU band workers, maps, node lists and band-byte capacity. PaletteApply, the stream writer and RetainedPlane do not own or borrow that cache. Successful finish removes frame references while retaining compatible capacity; [encoder threading](../../threading/encoder.md#six-row-jobs-and-ordered-output) owns reuse, invalidation and lifecycle coverage.

The ordinary byte RGB path executes a typed subgraph in [`encoder-core-session.inc.h`](../../../src/encoder-core-session.inc.h). `PaletteApply` owns policy dispatch and publishes `IndexedFrame` rows. `WirePalette` owns the exact serialized definitions and their decoded display RGB. `encoder_core` consumes published indexes and final skip coverage and emits ordered body bytes; it has no dither, source-frame, writer or retained-plane dependency. `SixelWriter` owns framing and callback acceptance and returns a `StreamReceipt`. `RetainedPlane` owns committed RGB/validity and any private GPU candidate; it accepts the receipt before publishing either CPU expansion or the completed candidate.

The adapter injects CPU and GPU lookup preparers as described above; resolved lookup settings belong to those preparers. Successful GPU planning builds no CPU lookup table. CPU instance-sharing constraints apply when CPU preparation is selected: a parallel plan that would share worker-local mutable lookup is declined before output and uses the legacy adapter. These constraints do not reject an independent GPU table. GPU [5bit](../palette-application/lookup-policy/5bit.md#gpu-application) and [6bit](../palette-application/lookup-policy/6bit.md#gpu-application) each own their center tables; CPU packing and instance-sharing controls are not GPU preparation inputs. Runtime failure seals the indexed result FAILED and never retries the frame on CPU, even if no rows have been published.

The physical `indexed-sixel-stream` filter drives its `palette-apply` producer while ready CPU bands flow to body workers. Its typed output is a receipt; the following `retained-commit` filter consumes that receipt and the indexed image after releasing the baseline read lease. This synchronous subgraph does not change the six-node macro scheduler. Filter edges identify working frames, indexed frames, retained reads and receipts separately. Between producer completion and the body join, the stream asks RetainedPlane to stage a candidate when GPU history is selected. Timeline events describe apply, body, staging and commit work.

In thread-disabled WebGPU builds, the serial indexed consumer can classify, compose and spell a large, fully published frame on the device. It periodically measures CPU body emission to select the path and copies the completed body length and byte range back into Wasm. The same writer emits the palette and body packets and closes the image.

A native CPU commit scans final skip coverage once, expands only painted indexes at their destination, and computes paint count, approximate-keep status and optional presentation marks in that loop. RetainedPlane owns its private [row kernels](../../../src/retained-plane-rows.c) and [row executor](../../../src/retained-plane-workers.c); no lookup or encoder component depends on those implementation helpers. Its [prepared execution budget](../../threading/encoder.md#typed-row-publication-and-drain) permits bounded parallel commit without allocating after stream acceptance. The CPU path creates no full-frame emitted-RGB intermediate. RetainedPlane's separate [GPU backend](../../../src/retained-plane-metal-8bit.m) owns emitted-color expansion, private candidate storage and stale-range reconciliation. PaletteApply borrows only read-only committed GPU buffers through the read lease. The allocation runtime exposes coherent memory and native resource adaptation, with no retained-image or lookup-policy state. This removes baseline uploads for that path; index validation and body coverage scans remain.

Admission occurs before output. Highcolor, OR mode, non-gamma interpretation, authoritative float palettes, source-mask adapters, parallel CPU plans with worker-local lookup policies and gradient-modulated application use the explicit legacy adapter until their representation and lifetime contracts are migrated. The legacy low-level API can also supply retained pointers without a RetainedPlane owner; those requests retain their existing path. Unsupported plans never retry after external output has started, and no mode is changed to qualify for native execution.

PaletteApply also exposes an optional prepared deferred facet. The playback controller obtains it through the interface, without checking a dither or lookup name. The facet owns immutable frame validation and wraps the GPU dither's opaque solution; the dither owns its solve/resolve kernels and scratch. The producer completes solve without a retained read. On the ordered lane, the session binds the current identity and baseline, resolves and publishes the IndexedFrame before beginning the writer. EncoderCore still sees only completed indexes. No lookup algorithm or queue service is shared into lower components. [Animation threading](../../threading/animation.md) defines the bounded ownership handoffs and independent execution, and [GPU lso2](../palette-application/dithering/lso2-gpu.md#test-coverage) owns provider and integration evidence.

### Palette serialization and RGB/HLS output

The legacy adapter copies byte and, when available, float palette entries so the reusable dither palette remains in `-W`. It converts the private copy from the core's source colorspace to `-U`, preferring the float copy to avoid an unnecessary byte-rounding cycle. Indexed rows and the converted palette then enter SIXEL serialization.

RGB palette output emits DECGCI type 2 with integer component percentages. HLS palette output reads the RGB components, calculates lightness and saturation, rotates hue by 120 degrees to DEC's blue-zero convention, and emits DECGCI type 1. For the indexed subgraph, the adapter constructs immutable WirePalette definitions before output; encoder_core serializes those same fields, and RetainedPlane uses the RGB derived from them. No HLS definition is reconstructed from rounded retained RGB. Body serialization emits palette selections, six-pixel-high raster bands, runs and carriage movement; SixelWriter adds the configured DCS envelope.

## Implementation landmarks

| Concern | Primary symbols and files |
| --- | --- |
| Six-node scheduler and palette fallback | `sixel_encode_dag_run_nodes`, `sixel_encode_dag_node_palette_launch`, `sixel_encode_dag_node_palette_collect`, and `sixel_encoder_encode_frame_internal` in [`encoder.c`](../../../src/encoder.c) |
| Planner graph, replan, and thread admission | `sixel_encoding_planner_build_dag`, `sixel_encoding_planner_schedule`, `sixel_encoding_planner_replan`, and `sixel_encoding_planner_update_loader_handoff` in [`planner.c`](../../../src/planner.c) |
| Loader candidate chain | `sixel_loader_manager_load` in [`loader-manager.c`](../../../src/loader-manager.c) and `sixel_helper_load_image_file` in [`loader.c`](../../../src/loader.c) |
| Frame representation | `sixel_frame` in [`frame-private.h`](../../../src/frame-private.h), with the semantic contract in [Pixel Formats and Alpha Representation](../../concepts/pixelformat.md) |
| Preplan filters and color conversion | `sixel_encode_dag_node_preplan`, `sixel_encoder_convert_frame_colorspace`, and `sixel_encoder_convert_palette_colorspace` in [`encoder.c`](../../../src/encoder.c) |
| Palette dispatch | `sixel_encoder_prepare_palette` in [`encoder.c`](../../../src/encoder.c) and `sixel_palette_vtbl_generate` in [`palette.c`](../../../src/palette.c) |
| Quantizer implementations | [`palette-heckbert.c`](../../../src/palette-heckbert.c), [`palette-kmeans.c`](../../../src/palette-kmeans.c), [`palette-kmedoids.c`](../../../src/palette-kmedoids.c), and [`palette-kcenter.c`](../../../src/palette-kcenter.c) |
| Lookup preparation and PaletteApply | `sixel_encoder_apply_lut_filter` in [`encoder.c`](../../../src/encoder.c), plus `sixel_dither_apply_palette` and `sixel_dither_resolve_indexes` in [`dither.c`](../../../src/dither.c) |
| Per-policy pixel loops | [`dither-policy-none-cpu-8bit.c`](../../../src/dither-policy-none-cpu-8bit.c), [`dither-policy-none-cpu-float32.c`](../../../src/dither-policy-none-cpu-float32.c), [`dither-policy-fs-cpu-float32.c`](../../../src/dither-policy-fs-cpu-float32.c), and the other `dither-policy-*.c` implementations |
| Wire palette conversion and RGB/HLS | `sixel_encode_dither`, `output_rgb_palette_definition`, and `output_hls_palette_definition` in [`encoder-core-encode.c`](../../../src/encoder-core-encode.c) |

## Reproducing the figures

The figures are deterministic explanatory assets generated from reviewed topology, not timing measurements extracted from a run:

```sh
tools/reproduce_encoder_execution_map_figures.sh
tools/reproduce_encoder_execution_map_figures.sh --check
```

The semantic roles and implementation anchors used by the generator are recorded in [`encoder-execution-map-figures.json`](figures/encoder-execution-map-figures.json). When any referenced execution boundary changes, update the prose, both aspect-ratio variants, and the manifest together.

For eligible independent playback, the [controller](../../../src/encoder-playback-independent.inc.h) composes existing components into P/S/R/E workers. PaletteStore publishes versioned snapshots; selection is a retained reference, not FIFO consumption. S owns PaletteApply solve, R owns all RetainedPlane access and advance, and E owns EncoderCore/private SixelWriter packet production. Typed bounded handoffs transfer complete solutions, images and packets. Algorithms do not depend on controller rings. The [animation owner](../../threading/animation.md) defines capacities, lifetime, cancellation and ordered callback delivery; the [delta owner](../output/delta-encoding.md#indexed-retained-state-transactions) defines history publication.

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

These tests cover prepared configuration ownership at the dither-policy boundary. They do not establish terminal presentation timing or end-to-end playback throughput.

| ID | Contract | Owning test |
| --- | --- | --- |
| DP-01 | Stored configuration survives request reuse: none byte prepared options | [tests/dither/dispatch/0022_none_byte_prepared_options.t](../../../tests/dither/dispatch/0022_none_byte_prepared_options.t) |
| DP-02 | Stored configuration survives request reuse: none float prepared options | [tests/dither/dispatch/0023_none_float_prepared_options.t](../../../tests/dither/dispatch/0023_none_float_prepared_options.t) |
| DP-03 | Stored configuration survives request reuse: fs byte prepared options | [tests/dither/dispatch/0024_fs_byte_prepared_options.t](../../../tests/dither/dispatch/0024_fs_byte_prepared_options.t) |
| DP-04 | Stored configuration survives request reuse: fs float prepared options | [tests/dither/dispatch/0025_fs_float_prepared_options.t](../../../tests/dither/dispatch/0025_fs_float_prepared_options.t) |
| DP-05 | Stored configuration survives request reuse: atkinson byte prepared options | [tests/dither/dispatch/0026_atkinson_byte_prepared_options.t](../../../tests/dither/dispatch/0026_atkinson_byte_prepared_options.t) |
| DP-06 | Stored configuration survives request reuse: atkinson float prepared options | [tests/dither/dispatch/0027_atkinson_float_prepared_options.t](../../../tests/dither/dispatch/0027_atkinson_float_prepared_options.t) |
| DP-07 | Stored configuration survives request reuse: jajuni byte prepared options | [tests/dither/dispatch/0028_jajuni_byte_prepared_options.t](../../../tests/dither/dispatch/0028_jajuni_byte_prepared_options.t) |
| DP-08 | Stored configuration survives request reuse: jajuni float prepared options | [tests/dither/dispatch/0029_jajuni_float_prepared_options.t](../../../tests/dither/dispatch/0029_jajuni_float_prepared_options.t) |
| DP-09 | Stored configuration survives request reuse: stucki byte prepared options | [tests/dither/dispatch/0030_stucki_byte_prepared_options.t](../../../tests/dither/dispatch/0030_stucki_byte_prepared_options.t) |
| DP-10 | Stored configuration survives request reuse: stucki float prepared options | [tests/dither/dispatch/0031_stucki_float_prepared_options.t](../../../tests/dither/dispatch/0031_stucki_float_prepared_options.t) |
| DP-11 | Stored configuration survives request reuse: burkes byte prepared options | [tests/dither/dispatch/0032_burkes_byte_prepared_options.t](../../../tests/dither/dispatch/0032_burkes_byte_prepared_options.t) |
| DP-12 | Stored configuration survives request reuse: burkes float prepared options | [tests/dither/dispatch/0033_burkes_float_prepared_options.t](../../../tests/dither/dispatch/0033_burkes_float_prepared_options.t) |
| DP-13 | Stored configuration survives request reuse: sierra1 byte prepared options | [tests/dither/dispatch/0034_sierra1_byte_prepared_options.t](../../../tests/dither/dispatch/0034_sierra1_byte_prepared_options.t) |
| DP-14 | Stored configuration survives request reuse: sierra1 float prepared options | [tests/dither/dispatch/0035_sierra1_float_prepared_options.t](../../../tests/dither/dispatch/0035_sierra1_float_prepared_options.t) |
| DP-15 | Stored configuration survives request reuse: sierra2 byte prepared options | [tests/dither/dispatch/0036_sierra2_byte_prepared_options.t](../../../tests/dither/dispatch/0036_sierra2_byte_prepared_options.t) |
| DP-16 | Stored configuration survives request reuse: sierra2 float prepared options | [tests/dither/dispatch/0037_sierra2_float_prepared_options.t](../../../tests/dither/dispatch/0037_sierra2_float_prepared_options.t) |
| DP-17 | Stored configuration survives request reuse: sierra3 byte prepared options | [tests/dither/dispatch/0038_sierra3_byte_prepared_options.t](../../../tests/dither/dispatch/0038_sierra3_byte_prepared_options.t) |
| DP-18 | Stored configuration survives request reuse: sierra3 float prepared options | [tests/dither/dispatch/0039_sierra3_float_prepared_options.t](../../../tests/dither/dispatch/0039_sierra3_float_prepared_options.t) |
| DP-19 | Stored configuration survives request reuse: lso2 byte prepared options | [tests/dither/dispatch/0040_lso2_byte_prepared_options.t](../../../tests/dither/dispatch/0040_lso2_byte_prepared_options.t) |
| DP-20 | Stored configuration survives request reuse: lso2 float prepared options | [tests/dither/dispatch/0041_lso2_float_prepared_options.t](../../../tests/dither/dispatch/0041_lso2_float_prepared_options.t) |
| DP-21 | Stored configuration survives request reuse: a dither byte prepared options | [tests/dither/dispatch/0042_a_dither_byte_prepared_options.t](../../../tests/dither/dispatch/0042_a_dither_byte_prepared_options.t) |
| DP-22 | Stored configuration survives request reuse: a dither float prepared options | [tests/dither/dispatch/0043_a_dither_float_prepared_options.t](../../../tests/dither/dispatch/0043_a_dither_float_prepared_options.t) |
| DP-23 | Stored configuration survives request reuse: x dither byte prepared options | [tests/dither/dispatch/0044_x_dither_byte_prepared_options.t](../../../tests/dither/dispatch/0044_x_dither_byte_prepared_options.t) |
| DP-24 | Stored configuration survives request reuse: x dither float prepared options | [tests/dither/dispatch/0045_x_dither_float_prepared_options.t](../../../tests/dither/dispatch/0045_x_dither_float_prepared_options.t) |
| DP-25 | Stored configuration survives request reuse: bluenoise byte prepared options | [tests/dither/dispatch/0046_bluenoise_byte_prepared_options.t](../../../tests/dither/dispatch/0046_bluenoise_byte_prepared_options.t) |
| DP-26 | Stored configuration survives request reuse: bluenoise float prepared options | [tests/dither/dispatch/0047_bluenoise_float_prepared_options.t](../../../tests/dither/dispatch/0047_bluenoise_float_prepared_options.t) |
| DP-27 | Prepared strength controls the actual lookup candidate: a dither prepared apply | [tests/dither/dispatch/0048_a_dither_prepared_apply.t](../../../tests/dither/dispatch/0048_a_dither_prepared_apply.t) |
| DP-28 | Prepared strength controls the actual lookup candidate: x dither prepared apply | [tests/dither/dispatch/0049_x_dither_prepared_apply.t](../../../tests/dither/dispatch/0049_x_dither_prepared_apply.t) |
| DP-29 | Prepared strength controls the actual lookup candidate: bluenoise prepared apply | [tests/dither/dispatch/0050_bluenoise_prepared_apply.t](../../../tests/dither/dispatch/0050_bluenoise_prepared_apply.t) |

### Indexed subgraph equivalence

| ID | Contract | Owning test |
| --- | --- | --- |
| IE-01 | none CPU RGB preserves legacy stream bytes. | [tests/encoder/indexed/0026_none_cpu_rgb_bytes.t](../../../tests/encoder/indexed/0026_none_cpu_rgb_bytes.t) |
| IE-02 | none CPU RGB preserves legacy retained pixels and validity. | [tests/encoder/indexed/0027_none_cpu_rgb_history.t](../../../tests/encoder/indexed/0027_none_cpu_rgb_history.t) |
| IE-03 | bluenoise CPU RGB preserves legacy stream bytes. | [tests/encoder/indexed/0028_bluenoise_cpu_rgb_bytes.t](../../../tests/encoder/indexed/0028_bluenoise_cpu_rgb_bytes.t) |
| IE-04 | bluenoise CPU RGB preserves legacy retained pixels and validity. | [tests/encoder/indexed/0029_bluenoise_cpu_rgb_history.t](../../../tests/encoder/indexed/0029_bluenoise_cpu_rgb_history.t) |
| IE-05 | fs CPU RGB preserves legacy stream bytes. | [tests/encoder/indexed/0030_fs_cpu_rgb_bytes.t](../../../tests/encoder/indexed/0030_fs_cpu_rgb_bytes.t) |
| IE-06 | fs CPU RGB preserves legacy retained pixels and validity. | [tests/encoder/indexed/0031_fs_cpu_rgb_history.t](../../../tests/encoder/indexed/0031_fs_cpu_rgb_history.t) |
| IE-07 | none CPU HLS preserves legacy stream bytes. | [tests/encoder/indexed/0032_none_cpu_hls_bytes.t](../../../tests/encoder/indexed/0032_none_cpu_hls_bytes.t) |
| IE-08 | none CPU HLS preserves legacy retained pixels and validity. | [tests/encoder/indexed/0033_none_cpu_hls_history.t](../../../tests/encoder/indexed/0033_none_cpu_hls_history.t) |
| IE-09 | none GPU RGB preserves legacy stream bytes. | [tests/encoder/indexed/0034_none_gpu_rgb_bytes.t](../../../tests/encoder/indexed/0034_none_gpu_rgb_bytes.t) |
| IE-10 | none GPU RGB preserves legacy retained pixels and validity. | [tests/encoder/indexed/0035_none_gpu_rgb_history.t](../../../tests/encoder/indexed/0035_none_gpu_rgb_history.t) |
| IE-11 | bluenoise GPU RGB preserves legacy stream bytes. | [tests/encoder/indexed/0036_bluenoise_gpu_rgb_bytes.t](../../../tests/encoder/indexed/0036_bluenoise_gpu_rgb_bytes.t) |
| IE-12 | bluenoise GPU RGB preserves legacy retained pixels and validity. | [tests/encoder/indexed/0037_bluenoise_gpu_rgb_history.t](../../../tests/encoder/indexed/0037_bluenoise_gpu_rgb_history.t) |
| IB-01 | Wire RGB percentages determine retained bytes. | [tests/encoder/indexed/0038_wire_rgb_rounding.t](../../../tests/encoder/indexed/0038_wire_rgb_rounding.t) |
| IB-02 | DEC blue-zero HLS determines retained bytes. | [tests/encoder/indexed/0039_wire_hls_rounding.t](../../../tests/encoder/indexed/0039_wire_hls_rounding.t) |
| IB-03 | Failed import leaves both source allocations with the caller. | [tests/encoder/indexed/0040_indexed_take_failure.t](../../../tests/encoder/indexed/0040_indexed_take_failure.t) |
| IB-04 | The body encoder refuses rows the producer has not published. | [tests/encoder/indexed/0041_core_unpublished_rows.t](../../../tests/encoder/indexed/0041_core_unpublished_rows.t) |
| IB-05 | The body encoder refuses an incomplete producer at finish. | [tests/encoder/indexed/0042_core_early_finish.t](../../../tests/encoder/indexed/0042_core_early_finish.t) |
| IB-06 | The normal factory publishes the indexed body interface. | [tests/encoder/indexed/0043_core_normal_factory.t](../../../tests/encoder/indexed/0043_core_normal_factory.t) |
| IB-07 | The ormode factory publishes the indexed body interface. | [tests/encoder/indexed/0044_core_ormode_factory.t](../../../tests/encoder/indexed/0044_core_ormode_factory.t) |

| ID | Contract | Owning test |
| --- | --- | --- |
| NATIVE-01 | `none` live palettes and positional consumers remain isolated. | [tests/lookup/none/0007_gpu_interleaved_consumers.t](../../../tests/lookup/none/0007_gpu_interleaved_consumers.t) |
| NATIVE-02 | `5bit` live palettes and positional consumers remain isolated. | [tests/lookup/5bit/0066_gpu_interleaved_consumers.t](../../../tests/lookup/5bit/0066_gpu_interleaved_consumers.t) |
| NATIVE-03 | `6bit` live palettes and positional consumers remain isolated. | [tests/lookup/6bit/0066_gpu_interleaved_consumers.t](../../../tests/lookup/6bit/0066_gpu_interleaved_consumers.t) |
| NATIVE-04 | `fhedt` live palettes and positional consumers remain isolated. | [tests/lookup/fhedt/0173_gpu_interleaved_consumers.t](../../../tests/lookup/fhedt/0173_gpu_interleaved_consumers.t) |
| NATIVE-05 | `eytzinger` live palettes and positional consumers remain isolated. | [tests/lookup/eytzinger/0063_gpu_interleaved_consumers.t](../../../tests/lookup/eytzinger/0063_gpu_interleaved_consumers.t) |
| NATIVE-06 | `ordered` live palettes and positional consumers remain isolated. | [tests/lookup/ordered/0088_gpu_interleaved_consumers.t](../../../tests/lookup/ordered/0088_gpu_interleaved_consumers.t) |
| NATIVE-07 | `vptree` live palettes and positional consumers remain isolated. | [tests/lookup/vptree/0058_gpu_interleaved_consumers.t](../../../tests/lookup/vptree/0058_gpu_interleaved_consumers.t) |
| NATIVE-08 | `rbc` live palettes and positional consumers remain isolated. | [tests/lookup/rbc/0085_gpu_interleaved_consumers.t](../../../tests/lookup/rbc/0085_gpu_interleaved_consumers.t) |
| NATIVE-09 | `mahalanobis` live palettes and positional consumers remain isolated. | [tests/lookup/mahalanobis/0085_gpu_interleaved_consumers.t](../../../tests/lookup/mahalanobis/0085_gpu_interleaved_consumers.t) |
| NATIVE-10 | `certlut` live palettes and positional consumers remain isolated. | [tests/lookup/certlut/0087_gpu_interleaved_consumers.t](../../../tests/lookup/certlut/0087_gpu_interleaved_consumers.t) |
| NATIVE-11 | `gridlut` live palettes and positional consumers remain isolated. | [tests/lookup/gridlut/0043_gpu_interleaved_consumers.t](../../../tests/lookup/gridlut/0043_gpu_interleaved_consumers.t) |
| NATIVE-12 | `blockcull` live palettes and positional consumers remain isolated. | [tests/lookup/blockcull/0048_gpu_interleaved_consumers.t](../../../tests/lookup/blockcull/0048_gpu_interleaved_consumers.t) |
| NATIVE-13 | `delaunay` live palettes and positional consumers remain isolated. | [tests/lookup/delaunay/0121_gpu_interleaved_consumers.t](../../../tests/lookup/delaunay/0121_gpu_interleaved_consumers.t) |
| NATIVE-14 | `none` scalar and matrix consumers agree. | [tests/lookup/none/0008_gpu_scalar_equivalence.t](../../../tests/lookup/none/0008_gpu_scalar_equivalence.t) |
| NATIVE-15 | `blockcull` scalar and matrix consumers agree. | [tests/lookup/blockcull/0049_gpu_scalar_equivalence.t](../../../tests/lookup/blockcull/0049_gpu_scalar_equivalence.t) |
| IXGPU-01 | GPU `force` omits CPU lookup; the complete output agrees with CPU encoding. | [tests/encoder/indexed/0045_gpu_force_omits_cpu_lookup.t](../../../tests/encoder/indexed/0045_gpu_force_omits_cpu_lookup.t) |
| IXGPU-02 | GPU `auto` omits CPU lookup; the complete output agrees with CPU encoding. | [tests/encoder/indexed/0046_gpu_auto_omits_cpu_lookup.t](../../../tests/encoder/indexed/0046_gpu_auto_omits_cpu_lookup.t) |
| IXGPU-03 | Frames below the GPU threshold prepare CPU lookup and match CPU encoding. | [tests/encoder/indexed/0047_gpu_threshold_prepares_cpu_lookup.t](../../../tests/encoder/indexed/0047_gpu_threshold_prepares_cpu_lookup.t) |
| IXGPU-04 | GPU `off` prepares CPU lookup and matches CPU encoding. | [tests/encoder/indexed/0048_gpu_off_prepares_cpu_lookup.t](../../../tests/encoder/indexed/0048_gpu_off_prepares_cpu_lookup.t) |
| IXGPU-05 | GPU-ineligible dithering prepares CPU lookup and matches CPU encoding. | [tests/encoder/indexed/0049_gpu_unsupported_prepares_cpu_lookup.t](../../../tests/encoder/indexed/0049_gpu_unsupported_prepares_cpu_lookup.t) |
| IXGPU-06 | FHEDT force no cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0134_gpu_force_no_cpu_grid.t](../../../tests/lookup/fhedt/0134_gpu_force_no_cpu_grid.t) |
| IXGPU-07 | FHEDT auto no cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0135_gpu_auto_no_cpu_grid.t](../../../tests/lookup/fhedt/0135_gpu_auto_no_cpu_grid.t) |
| IXGPU-08 | FHEDT threshold cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0136_gpu_threshold_cpu_grid.t](../../../tests/lookup/fhedt/0136_gpu_threshold_cpu_grid.t) |
| IXGPU-09 | FHEDT off cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0137_gpu_off_cpu_grid.t](../../../tests/lookup/fhedt/0137_gpu_off_cpu_grid.t) |
| IXGPU-10 | FHEDT diffusion cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0138_gpu_diffusion_cpu_grid.t](../../../tests/lookup/fhedt/0138_gpu_diffusion_cpu_grid.t) |
| IXGPU-11 | FHEDT cache cpu grid; complete stream equals CPU. | [tests/lookup/fhedt/0139_gpu_cache_cpu_grid.t](../../../tests/lookup/fhedt/0139_gpu_cache_cpu_grid.t) |

### Injected lookup ownership tests

Lifetime and admission cases use opaque test-device allocations and run without GPU hardware. Injected-program and complete-encoder cases require Metal. Each case fixes one provider and one observation; policy-specific tests cover shader indexes and delta behavior.

| ID | Contract | Owning test |
| --- | --- | --- |
| GPUL-01 | vptree palette snapshot. | [tests/encoder/indexed/0050_vptree_palette_snapshot.t](../../../tests/encoder/indexed/0050_vptree_palette_snapshot.t), [tests/encoder/indexed/0050_vptree_palette_snapshot.c](../../../tests/encoder/indexed/0050_vptree_palette_snapshot.c) |
| GPUL-02 | vptree cache reuse. | [tests/encoder/indexed/0051_vptree_cache_reuse.t](../../../tests/encoder/indexed/0051_vptree_cache_reuse.t), [tests/encoder/indexed/0051_vptree_cache_reuse.c](../../../tests/encoder/indexed/0051_vptree_cache_reuse.c) |
| GPUL-03 | vptree device identity. | [tests/encoder/indexed/0052_vptree_device_identity.t](../../../tests/encoder/indexed/0052_vptree_device_identity.t), [tests/encoder/indexed/0052_vptree_device_identity.c](../../../tests/encoder/indexed/0052_vptree_device_identity.c) |
| GPUL-04 | vptree live plan isolation. | [tests/encoder/indexed/0053_vptree_live_plan_isolation.t](../../../tests/encoder/indexed/0053_vptree_live_plan_isolation.t), [tests/encoder/indexed/0053_vptree_live_plan_isolation.c](../../../tests/encoder/indexed/0053_vptree_live_plan_isolation.c) |
| GPUL-05 | vptree busy lease. | [tests/encoder/indexed/0054_vptree_busy_lease.t](../../../tests/encoder/indexed/0054_vptree_busy_lease.t), [tests/encoder/indexed/0054_vptree_busy_lease.c](../../../tests/encoder/indexed/0054_vptree_busy_lease.c) |
| GPUL-06 | vptree completed reuse. | [tests/encoder/indexed/0055_vptree_completed_reuse.t](../../../tests/encoder/indexed/0055_vptree_completed_reuse.t), [tests/encoder/indexed/0055_vptree_completed_reuse.c](../../../tests/encoder/indexed/0055_vptree_completed_reuse.c) |
| GPUL-07 | vptree aborted rebuild. | [tests/encoder/indexed/0056_vptree_aborted_rebuild.t](../../../tests/encoder/indexed/0056_vptree_aborted_rebuild.t), [tests/encoder/indexed/0056_vptree_aborted_rebuild.c](../../../tests/encoder/indexed/0056_vptree_aborted_rebuild.c) |
| GPUL-08 | vptree double finish. | [tests/encoder/indexed/0057_vptree_double_finish.t](../../../tests/encoder/indexed/0057_vptree_double_finish.t), [tests/encoder/indexed/0057_vptree_double_finish.c](../../../tests/encoder/indexed/0057_vptree_double_finish.c) |
| GPUL-09 | vptree finished view. | [tests/encoder/indexed/0058_vptree_finished_view.t](../../../tests/encoder/indexed/0058_vptree_finished_view.t), [tests/encoder/indexed/0058_vptree_finished_view.c](../../../tests/encoder/indexed/0058_vptree_finished_view.c) |
| GPUL-10 | vptree provider lifetime. | [tests/encoder/indexed/0059_vptree_provider_lifetime.t](../../../tests/encoder/indexed/0059_vptree_provider_lifetime.t), [tests/encoder/indexed/0059_vptree_provider_lifetime.c](../../../tests/encoder/indexed/0059_vptree_provider_lifetime.c) |
| GPUL-11 | vptree binding lifetime. | [tests/encoder/indexed/0060_vptree_binding_lifetime.t](../../../tests/encoder/indexed/0060_vptree_binding_lifetime.t), [tests/encoder/indexed/0060_vptree_binding_lifetime.c](../../../tests/encoder/indexed/0060_vptree_binding_lifetime.c) |
| GPUL-12 | vptree float decline. | [tests/encoder/indexed/0061_vptree_float_decline.t](../../../tests/encoder/indexed/0061_vptree_float_decline.t), [tests/encoder/indexed/0061_vptree_float_decline.c](../../../tests/encoder/indexed/0061_vptree_float_decline.c) |
| GPUL-13 | ordered palette snapshot. | [tests/encoder/indexed/0062_ordered_palette_snapshot.t](../../../tests/encoder/indexed/0062_ordered_palette_snapshot.t), [tests/encoder/indexed/0062_ordered_palette_snapshot.c](../../../tests/encoder/indexed/0062_ordered_palette_snapshot.c) |
| GPUL-14 | ordered cache reuse. | [tests/encoder/indexed/0063_ordered_cache_reuse.t](../../../tests/encoder/indexed/0063_ordered_cache_reuse.t), [tests/encoder/indexed/0063_ordered_cache_reuse.c](../../../tests/encoder/indexed/0063_ordered_cache_reuse.c) |
| GPUL-15 | ordered device identity. | [tests/encoder/indexed/0064_ordered_device_identity.t](../../../tests/encoder/indexed/0064_ordered_device_identity.t), [tests/encoder/indexed/0064_ordered_device_identity.c](../../../tests/encoder/indexed/0064_ordered_device_identity.c) |
| GPUL-16 | ordered live plan isolation. | [tests/encoder/indexed/0065_ordered_live_plan_isolation.t](../../../tests/encoder/indexed/0065_ordered_live_plan_isolation.t), [tests/encoder/indexed/0065_ordered_live_plan_isolation.c](../../../tests/encoder/indexed/0065_ordered_live_plan_isolation.c) |
| GPUL-17 | ordered busy lease. | [tests/encoder/indexed/0066_ordered_busy_lease.t](../../../tests/encoder/indexed/0066_ordered_busy_lease.t), [tests/encoder/indexed/0066_ordered_busy_lease.c](../../../tests/encoder/indexed/0066_ordered_busy_lease.c) |
| GPUL-18 | ordered completed reuse. | [tests/encoder/indexed/0067_ordered_completed_reuse.t](../../../tests/encoder/indexed/0067_ordered_completed_reuse.t), [tests/encoder/indexed/0067_ordered_completed_reuse.c](../../../tests/encoder/indexed/0067_ordered_completed_reuse.c) |
| GPUL-19 | ordered aborted rebuild. | [tests/encoder/indexed/0068_ordered_aborted_rebuild.t](../../../tests/encoder/indexed/0068_ordered_aborted_rebuild.t), [tests/encoder/indexed/0068_ordered_aborted_rebuild.c](../../../tests/encoder/indexed/0068_ordered_aborted_rebuild.c) |
| GPUL-20 | ordered double finish. | [tests/encoder/indexed/0069_ordered_double_finish.t](../../../tests/encoder/indexed/0069_ordered_double_finish.t), [tests/encoder/indexed/0069_ordered_double_finish.c](../../../tests/encoder/indexed/0069_ordered_double_finish.c) |
| GPUL-21 | ordered finished view. | [tests/encoder/indexed/0070_ordered_finished_view.t](../../../tests/encoder/indexed/0070_ordered_finished_view.t), [tests/encoder/indexed/0070_ordered_finished_view.c](../../../tests/encoder/indexed/0070_ordered_finished_view.c) |
| GPUL-22 | ordered provider lifetime. | [tests/encoder/indexed/0071_ordered_provider_lifetime.t](../../../tests/encoder/indexed/0071_ordered_provider_lifetime.t), [tests/encoder/indexed/0071_ordered_provider_lifetime.c](../../../tests/encoder/indexed/0071_ordered_provider_lifetime.c) |
| GPUL-23 | ordered binding lifetime. | [tests/encoder/indexed/0072_ordered_binding_lifetime.t](../../../tests/encoder/indexed/0072_ordered_binding_lifetime.t), [tests/encoder/indexed/0072_ordered_binding_lifetime.c](../../../tests/encoder/indexed/0072_ordered_binding_lifetime.c) |
| GPUL-24 | ordered float decline. | [tests/encoder/indexed/0073_ordered_float_decline.t](../../../tests/encoder/indexed/0073_ordered_float_decline.t), [tests/encoder/indexed/0073_ordered_float_decline.c](../../../tests/encoder/indexed/0073_ordered_float_decline.c) |
| GPUL-25 | auto unsupported fallback. | [tests/encoder/indexed/0074_auto_unsupported_fallback.t](../../../tests/encoder/indexed/0074_auto_unsupported_fallback.t), [tests/encoder/indexed/0074_auto_unsupported_fallback.c](../../../tests/encoder/indexed/0074_auto_unsupported_fallback.c) |
| GPUL-26 | force unsupported no fallback. | [tests/encoder/indexed/0075_force_unsupported_no_fallback.t](../../../tests/encoder/indexed/0075_force_unsupported_no_fallback.t), [tests/encoder/indexed/0075_force_unsupported_no_fallback.c](../../../tests/encoder/indexed/0075_force_unsupported_no_fallback.c) |
| GPUL-27 | runtime no fallback. | [tests/encoder/indexed/0076_runtime_no_fallback.t](../../../tests/encoder/indexed/0076_runtime_no_fallback.t), [tests/encoder/indexed/0076_runtime_no_fallback.c](../../../tests/encoder/indexed/0076_runtime_no_fallback.c) |
| GPUL-28 | allocation no fallback. | [tests/encoder/indexed/0077_allocation_no_fallback.t](../../../tests/encoder/indexed/0077_allocation_no_fallback.t), [tests/encoder/indexed/0077_allocation_no_fallback.c](../../../tests/encoder/indexed/0077_allocation_no_fallback.c) |
| GPUL-29 | off cpu only. | [tests/encoder/indexed/0078_off_cpu_only.t](../../../tests/encoder/indexed/0078_off_cpu_only.t), [tests/encoder/indexed/0078_off_cpu_only.c](../../../tests/encoder/indexed/0078_off_cpu_only.c) |
| GPUL-30 | cutoff cpu only. | [tests/encoder/indexed/0079_cutoff_cpu_only.t](../../../tests/encoder/indexed/0079_cutoff_cpu_only.t), [tests/encoder/indexed/0079_cutoff_cpu_only.c](../../../tests/encoder/indexed/0079_cutoff_cpu_only.c) |
| GPUL-31 | A program absent from production registration builds and selects exact indexes through the unchanged fused consumer. | [tests/encoder/indexed/0080_injected_gpu_program.t](../../../tests/encoder/indexed/0080_injected_gpu_program.t), [tests/encoder/indexed/0080_injected_gpu_program.c](../../../tests/encoder/indexed/0080_injected_gpu_program.c) |
| GPUL-32 | An invalid provider index fails execution before output is published. | [tests/encoder/indexed/0081_invalid_gpu_index.t](../../../tests/encoder/indexed/0081_invalid_gpu_index.t), [tests/encoder/indexed/0081_invalid_gpu_index.c](../../../tests/encoder/indexed/0081_invalid_gpu_index.c) |
| GPUL-33 | Forced VP-tree GPU execution avoids CPU lookup construction and preserves the complete stream. | [tests/encoder/indexed/0082_vptree_force_no_cpu.t](../../../tests/encoder/indexed/0082_vptree_force_no_cpu.t), [tests/encoder/indexed/0082_vptree_force_no_cpu.c](../../../tests/encoder/indexed/0082_vptree_force_no_cpu.c) |
| GPUL-34 | Admitted automatic VP-tree GPU execution avoids CPU lookup construction and preserves the complete stream. | [tests/encoder/indexed/0083_vptree_auto_no_cpu.t](../../../tests/encoder/indexed/0083_vptree_auto_no_cpu.t), [tests/encoder/indexed/0083_vptree_auto_no_cpu.c](../../../tests/encoder/indexed/0083_vptree_auto_no_cpu.c) |
| GPUL-35 | A prepared CPU lookup retains its palette bytes independently of later caller mutation. | [tests/encoder/indexed/0084_cpu_palette_snapshot.t](../../../tests/encoder/indexed/0084_cpu_palette_snapshot.t), [tests/encoder/indexed/0084_cpu_palette_snapshot.c](../../../tests/encoder/indexed/0084_cpu_palette_snapshot.c) |
| RG-01 | A resident history lease avoids repeated RGB upload. | [tests/encoder/retained/0026_gpu_resident_rgb_upload.t](../../../tests/encoder/retained/0026_gpu_resident_rgb_upload.t) |

The fractional cases use bounded fixtures at fixed settings. Approximate-policy references check their documented rule rather than exhaustive-nearest equivalence. Device-dependent cases skip without Metal. These checks do not rank perceived quality or establish throughput.

| ID | Contract | Owning test |
| --- | --- | --- |
| FRAC-01 | Batch zero tile. | [tests/dither/lso2-gpu/0075_batch_zero_tile.t](../../../tests/dither/lso2-gpu/0075_batch_zero_tile.t) |
| FRAC-02 | Batch thread overflow. | [tests/dither/lso2-gpu/0076_batch_thread_overflow.t](../../../tests/dither/lso2-gpu/0076_batch_thread_overflow.t) |
| FRAC-03 | Batch invalid index. | [tests/dither/lso2-gpu/0077_batch_invalid_index.t](../../../tests/dither/lso2-gpu/0077_batch_invalid_index.t) |
| FRAC-04 | Blockcull batch opt in. | [tests/lookup/blockcull/0045_blockcull_batch_opt_in.t](../../../tests/lookup/blockcull/0045_blockcull_batch_opt_in.t) |

### Feedback placement tests

The unit tests drive the planner with synthetic costs and loads and need no device. The WebGPU case runs only with a thread-disabled WebGPU build and a WebGPU runtime.

| ID | Contract | Owning test |
| --- | --- | --- |
| FP-01 | Paced placement discards the cold measurement, admits the device above the floor, tolerates one slow device frame, parks after two or a failure, restarts on a new working set and ignores stale reports; `force` and `offload` never measure. | [tests/encoder/placement/0001_planner_feedback_paced.t](../../../tests/encoder/placement/0001_planner_feedback_paced.t) |
| FP-02 | WebGPU body placement under `auto` measures warm frames before the device, and the headroom pin isolates the size floor from the cost comparison. | [tests/platform/webgpu/0005_body_spell_equivalence.t](../../../tests/platform/webgpu/0005_body_spell_equivalence.t) |
| FP-03 | Load placement admits the Vulkan stages one window at a time in order, returns the last admitted first under load, never places a later stage on the device ahead of an earlier one, and ignores repeated clock readings and `off`. | [tests/encoder/placement/0002_planner_feedback_loaded.t](../../../tests/encoder/placement/0002_planner_feedback_loaded.t) |
| FP-04 | Band history is shared across cores: light frames widen the jobs, an expensive frame narrows them at once, and an incomplete frame returns to single-band jobs. | [tests/encoder/placement/0003_planner_feedback_bands.t](../../../tests/encoder/placement/0003_planner_feedback_bands.t) |
