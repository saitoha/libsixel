# Acceleration ledger

This ledger is for contributors who look for a missing SIMD or GPU port, or who add one. It lists each accelerated operation with its state on every backend, in one table for SIMD backends and one for GPU backends. The states, the `Accel:` tags that back them, and the static check are defined in [Acceleration backends](README.md).

## Ledger

Operations are split into a SIMD table and a GPU table, so neither grows too wide to read. Each table is sorted by ID. An operation appears in every table that has a backend for it, and its Scalar state is the same in both; an operation with no accelerated backend at all, such as a portable table lookup, stays in the SIMD table. A backend column that a table does not show is `n/a` for its operations. The prefix names the stage: `COLORSPACE` for byte transfer conversion, `DITHER` for palette dithering, `LOOKUP` for palette search, `PROGRESSIVE` for progressive repair, `SCALE` for resampling, `DECODE` for the SIXEL decoder, `SAMPLE` for adaptive sample extraction, `HECKBERT` for median-cut palette construction, `KMEANS` for k-means palette construction and application, `PALETTE` for other palette construction, `ICC` for color management, `REFRESH` for spatial refresh detection, `RETAINED` for the retained canvas, `PUBLISH` for indexed-frame publication, `EMIT` for CPU SIXEL emission, and `BODY` for GPU SIXEL body composition.

### SIMD

<!-- accel-ledger simd -->

| ID | Operation | Scalar | NEON | SSE2 | AVX2 | WASM | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| COLORSPACE-GAMMA-LUT | Apply gamma and linear transfer tables to byte pixels | done | done | done | planned | planned | |
| DECODE-BAND-WORDS | Band-word decoder helpers: load sixels, run extents, plane updates, gathers and RGBA blends | done | done | planned | planned | planned | The NEON helpers need AArch64 table lookups. |
| DECODE-BODY-SPLIT | Find the end of a SIXEL payload run and collect chunk boundaries for GPU parsing | done | done | planned | planned | n/a | x86 needs it only with a Vulkan `DECODE-BAND-PARSE`. |
| DECODE-FINALIZE | Final column pass of a decode, including the alpha test | done | done | planned | planned | planned | |
| DECODE-LITERAL-RUN | Parse literal runs sixteen bytes at a time and short numbers without a branch per digit | done | done | planned | planned | planned | |
| DECODE-SIMILARITY | Find the minimum palette distance for k-undither | done | done | planned | planned | planned | |
| EMIT-BAND-CLASSIFY | Classify the colors present in each band | done | done | done | planned | planned | |
| EMIT-COUNT-TABLE | Spell decimal counts and color selectors from a constant byte table | done | n/a | n/a | n/a | n/a | Portable scalar table lookup; GPU body spelling is covered by BODY-SPELL. |
| EMIT-PUT-NODE | Copy node cells and find long runs while emitting a node | done | done | done | rejected | planned | A 32-lane AVX2 scan measured slower than SSE2: nodes are short and most lanes stay idle. |
| HECKBERT-BOX-BOUNDS | Box bounds and weight over RGB tuples | done | done | planned | done | planned | |
| HECKBERT-BOX-SCORE | Squared-error score of a box over RGB tuples | done | done | planned | done | planned | |
| ICC-PRODUCT-RESIDUAL | Recover the double-precision product residual for ICC arithmetic | done | n/a | done | n/a | n/a | The x86 128-bit implementation requires FMA3 and OS AVX support. |
| LOOKUP-DELAUNAY | Walk Delaunay neighbors and score cold candidates | done | done | done | planned | done | |
| LOOKUP-ORDERED | Scan packed candidates for hinted ordered lookup | done | done | planned | planned | planned | AArch64 DotProd uses `UABD` and `UDOT` to score four RGB8 candidates per query. |
| LOOKUP-VPTREE | Compute VP-tree distances and score cold candidates | done | done | done | planned | planned | AArch64 DotProd uses `UABD` and `UDOT` for four candidates in packed RGB8 refinement rows and for eight RGB8 memo misses in the row mapper. |
| PUBLISH-INDEX-SCAN | Check published index rows for bytes that need correction | done | done | done | planned | planned | |
| REFRESH-COARSE | Reduce the activity map to 4x4 tiles | done | planned | planned | done | planned | |
| REFRESH-LUMA | Compute luma for spatial refresh | done | planned | planned | done | planned | |
| REFRESH-SOBEL | Sobel magnitude for spatial refresh | done | done | planned | done | planned | |
| RETAINED-ROWS | Gather retained rows through the palette table | done | done | planned | done | planned | |
| SAMPLE-SOLID-ADD | Add solid sample points to their histogram cells | done | done | planned | rejected | planned | The AVX2 RGB update raised self Ir from 25 to 32 instructions/point; the sample worker plus its AVX2 helper used 5.6% more instructions (Core Ultra 5 235). |
| SAMPLE-VARY-POINTS | Test whether sample points lie in a solid region | done | done | done | done | planned | |
| SAMPLE-VARY-RGB | Test RGB sample points through channel planes and table lookups | done | done | n/a | done | planned | SSE2 has no byte shuffle; the AVX2 port uses `vpshufb`. |
| SCALE-RESAMPLE | Accumulate and normalize separable resampling passes for byte and float pixels | done | done | done | done | planned | The 256-bit resampler uses AVX and runs at the AVX runtime level. |
| SCALE-YCBCR-RGB8 | Convert filtered YCbCr rows to RGB888 | done | done | planned | planned | planned | Signal-domain output without a transfer callback. |

<!-- accel-ledger-end -->

### GPU

The `8bit` entries identify GPU implementations awaiting an FP32 data path. See [backends and states](README.md#backends-and-states) for the completion criteria.

<!-- accel-ledger gpu -->

| ID | Operation | Scalar | Metal | Vulkan | WebGPU | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| BODY-COMPOSE | Build occupancy, spans, cell values, and first-seen register order for SIXEL body bands on the GPU | done | 8bit | 8bit | 8bit | WebGPU composes on the serial consumer of thread-disabled builds, which have no body workers. |
| BODY-RESIDENT | Scan span offsets and spell RGB palette definitions before the resident SIXEL body | done | 8bit | 8bit | planned | |
| BODY-SPELL | Spell composed SIXEL spans into body bytes on the GPU, so encode workers only copy bands | done | 8bit | 8bit | 8bit | The grouped order stage looks up the next span start from a column table when the encoded width is at most 2048. Vulkan starts on the CPU and is the first stage the planner admits from the shared device load window ([load headroom](../encoder/execution-map/README.md#gpu-construction-and-load-headroom)): windows of at least 8 observations and 20 ms, averaged load below 0.50 to admit and above 0.70 to return to CPU emission. GPU policy off keeps CPU emission. WebGPU runs in thread-disabled builds only and binds the palette indexes it kept on the device. Under `auto`, frames of at least `body_threshold` pixels (default 262,144) use the device when the planner's [feedback placement](../encoder/execution-map/README.md#feedback-placement) measures a warm CPU chain, index readback plus emission, of at least 4 ms, and fall back to the CPU for fifteen frames after two device frames that are not faster. |
| DECODE-BAND-PARSE | Parse kept band-column bodies in chunks on the GPU under the decoder GPU policy | done | 8bit | 8bit | planned | Vulkan implements the 8-bit path under the force GPU policy. The borrowed-device API keeps band columns in an owned storage buffer and downloads only parser flags. |
| DECODE-DEQUANT-FAST4 | Reconstruct RGB with the fast4 dequantizer | done | 8bit | 8bit | planned | |
| DITHER-A-DITHER | Apply arithmetic positional dither during palette mapping | done | done | 8bit | 8bit | Metal FP32 uses exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB frames. The CPU resolves overlapping distance bounds in double precision. |
| DITHER-ATKINSON | Apply Atkinson diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB. Metal FP32 applies unit-scale carry directly for in-bounds queries. The equivalent RGB888 shortcut can increase application time on large frames with 256 colors. |
| DITHER-BLUENOISE | Apply blue-noise dither during palette mapping | done | done | 8bit | 8bit | Metal FP32 uses the 64×64 tile and optional gradient attenuation on opaque gamma RGB frames with exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup. The CPU resolves overlapping distance bounds in double precision. |
| DITHER-BURKES | Apply Burkes diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, or gridlut lookup on opaque gamma RGB. |
| DITHER-FS | Apply Floyd–Steinberg diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB. Block culling groups nearby positions within the active phase. The 5bit, 6bit, gridlut, and certlut paths reuse the candidate table across equally sized frames with identical FP32 palettes and use Metal-resident input when available. |
| DITHER-JAJUNI | Apply Jarvis–Judice–Ninke diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB. Both Metal precisions unroll the 12-tap accumulation in the same tap order. |
| DITHER-LSO2 | Apply LSO2 diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, or gridlut lookup on opaque gamma RGB. Residual magnitudes select the coefficient rows and support both gain curves. |
| DITHER-NONE | Apply plain lookup without dither during palette mapping | done | done | 8bit | 8bit | Metal FP32 uses exhaustive lookup on opaque gamma RGB frames. |
| DITHER-SIERRA1 | Apply one-row Sierra diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, or gridlut lookup on opaque gamma RGB. |
| DITHER-SIERRA2 | Apply two-row Sierra diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, or gridlut lookup on opaque gamma RGB. |
| DITHER-SIERRA3 | Apply three-row Sierra diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, or gridlut lookup on opaque gamma RGB. |
| DITHER-STUCKI | Apply Stucki diffusion during palette mapping | done | done | 8bit | 8bit | Metal FP32 runs two cycles of four spatial phases with exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB. Both Metal precisions unroll the 12-tap accumulation in the same tap order. |
| DITHER-X-DITHER | Apply XOR positional dither during palette mapping | done | done | 8bit | 8bit | Metal FP32 uses exhaustive, ordered, block-culling, 5bit, 6bit, gridlut, or certlut lookup on opaque gamma RGB frames. The CPU resolves overlapping distance bounds in double precision. |
| HECKBERT-MEDIAN-CUT | Solve the median cut on the GPU | done | 8bit | 8bit | planned | Vulkan uses a separate compute queue when available and the shared measured GPU headroom rule, with CPU median cut as the fallback. |
| HECKBERT-RESIDENT-REP | Build the reversible RGB888 histogram, order SSE boxes, and compute representatives in the resident palette path | done | 8bit | 8bit | planned | |
| KMEANS-LLOYD | Assign weighted samples and reduce and update Lloyd centers | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-COVER | Select soft or hard RGB888 anchors and repair the palette before lookup | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-HISTOGRAM | Sample the adaptive grid and compact weighted RGB888 histogram bins | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-LOOKUP | Assign final pixel indexes with the resident 6bit palette table | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-OBJECTIVE | Score final weighted samples against the resident centers | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-PACK | Pack final byte centers into a resident RGB888 palette | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-PCA | Compute the principal axis and seed centers from weighted projection buckets | done | 8bit | 8bit | planned | |
| KMEANS-RESIDENT-SNAP | Apply the final byte snap map before RGB888 cover repair | done | 8bit | 8bit | planned | |
| LOOKUP-5BIT | Build or query 5-bit cell tables on the GPU | done | done | 8bit | 8bit | Metal FP32 supports plain mapping, A-dither, X-dither, blue-noise dither, and four-phase spatial diffusion with conservative candidate cells. Plain and positional mapping use FP64 repair for ambiguous distances. Spatial diffusion resolves FP32 distances and feeds the selected register back on the GPU in each phase. The candidate table can be reused across equal-sized frames with identical FP32 palettes. Eligible static PNG frames generate FP32 pixels directly in Metal shared storage for palette application. |
| LOOKUP-6BIT | Build or query 6-bit cell tables on the GPU | done | done | 8bit | 8bit | Metal FP32 supports plain mapping, A-dither, X-dither, blue-noise dither, and four-phase spatial diffusion with conservative candidate cells. Plain and positional mapping use FP64 repair for ambiguous distances. Spatial diffusion resolves FP32 distances and feeds the selected register back on the GPU in each phase. The candidate table can be reused across equal-sized frames with identical FP32 palettes. Eligible static PNG frames generate FP32 pixels directly in Metal shared storage for palette application. |
| LOOKUP-BLOCKCULL | Build or query block culling on the GPU | done | done | 8bit | 8bit | Metal accepts dense opaque gamma RGBFLOAT32 frames and FP32 palettes with plain, positional, blue-noise, and four-phase spatial diffusion. For palettes above 32 colors the GPU prunes candidates using conservative bounds on groups of effective queries. Plain and positional application resolve ambiguous distances on the CPU in double precision. Spatial diffusion resolves ties within FP32 on the GPU to feed residuals into the next phase. The feedback lookup scans small palettes with independent minima and merges ties in palette order. On supported 32-lane Metal GPUs, 8-bit diffusion also searches and updates residuals in the same dispatch using fractional RGB8 queries. |
| LOOKUP-CERTLUT | Build or query certified lookup tables on the GPU | done | done | 8bit | 8bit | Metal uses a dedicated plain RGB888 kernel with page borrowing. It can prepare the plain and positional RGB888 pipelines during input loading. The RGB888 candidate scan reduces its independent integer minima after traversing the row. Avoiding the RGB888 positional upload requires a Metal-backed byte frame producer or a fused input binding that can address both borrowed pages and a staged tail. Metal maps opaque RGBFLOAT32 with no dithering, A-dither, X-dither, or blue-noise dither using affine cell certificates and cached candidate tables. The positional kernels account for rounding in the dithered query. Plain and positional ambiguity checks use FP64 and preserve the CPU certlut tie order. Floyd–Steinberg, Atkinson, Jarvis–Judice–Ninke, and Stucki use the cached table inside each FP32 GPU phase and preserve the exhaustive phase kernel’s FP32 distance and tie order. Metal RGB888 diffusion reuses its fractional candidate table separately from the byte-query table. For large palettes the FP32 diffusion grid has 32 cells per axis. RGB888 diffusion uses 16 cells per axis and stores each candidate as a packed color, so a finer RGB888 grid would require more storage or a different row layout. |
| LOOKUP-DELAUNAY | Build or query Delaunay lookup on the GPU | done | 8bit | 8bit | 8bit | |
| LOOKUP-EYTZINGER | Build or query Eytzinger lookup on the GPU | done | 8bit | 8bit | 8bit | |
| LOOKUP-FHEDT | Build or query FHEDT lookup on the GPU | done | 8bit | 8bit | 8bit | |
| LOOKUP-GRIDLUT | Build or query grid lookup tables on the GPU | done | done | 8bit | 8bit | Metal RGB888 uses integer cell bounds and a dedicated plain mapping kernel that can borrow aligned input pages. The 8-bit Metal diffusion path reuses a completed fractional candidate table across plans with the same palette. Metal FP32 builds and reuses a 16×16×16 conservative candidate grid for plain mapping, A-dither, X-dither, blue-noise dither, and four-phase spatial diffusion on RGBFLOAT32 frames. Plain and positional mapping resolve ambiguous distances on the CPU in double precision. Spatial diffusion searches the grid inside each GPU phase using the corresponding exhaustive Metal path’s FP32 distance and tie order. |
| LOOKUP-MAHALANOBIS | Build or query Mahalanobis lookup on the GPU | done | 8bit | 8bit | 8bit | |
| LOOKUP-NONE | Build or query exhaustive palette search on the GPU | done | done | 8bit | 8bit | Metal accepts FP32 queries and palette entries. The CPU resolves ambiguous FP32 distances in double precision. |
| LOOKUP-ORDERED | Build or query ordered lookup on the GPU | done | done | 8bit | 8bit | Metal builds FP32 distance rows and a seed grid for dense RGBFLOAT32 palette application. For plain, positional, and blue-noise mapping, the CPU resolves ambiguous distances in double precision. The positional and blue-noise shaders return byte indexes and a bounded recheck list for palettes below 256 colors, with a bitmap at 256 colors. On unified-memory devices, those components can share complete pages of aligned FP32 input and private byte index output, and copy the remaining pixels. File encoding can prepare their ordered Metal pipelines while input is loading. Spatial diffusion components use the FP32 query inside each device phase. |
| LOOKUP-RBC | Build or query random ball cover lookup on the GPU | done | 8bit | 8bit | 8bit | |
| LOOKUP-VPTREE | Build or query VP-tree lookup on the GPU | done | 8bit | 8bit | 8bit | |
| PALETTE-MAP | Set up palette mapping queries and write GPU palette indexes | done | done | n/a | 8bit | Metal maps RGBFLOAT32 with `offload` or `force` using exhaustive lookup with no dithering, A-dither, X-dither, blue-noise dither, or spatial error diffusion. Ordered, block-culling, 5bit, 6bit, and gridlut lookup support the same dither methods. Metal certlut supports plain RGBFLOAT32 mapping, A-dither, X-dither, blue-noise dither, and four-phase diffusion with Floyd–Steinberg, Atkinson, Jarvis–Judice–Ninke, and Stucki. |
| PALETTE-WARD | Select ordered Ward merge pairs for byte RGB palette construction | done | 8bit | 8bit | planned | Native GPU backends return the ordered pairs for FP64 centroid and representative-statistics updates. |
| PALETTE-WARD-RESIDENT | Apply byte Ward merges, refine integer moments and export resident representatives | done | 8bit | 8bit | planned | |
| PROGRESSIVE-REPAIR-LOOKUP | Map samples selected by progressive repair to palette indexes | done | 8bit | 8bit | planned | |
| PROGRESSIVE-REPAIR-SCAN | Score progressive repair candidates, reduce error and select samples | done | 8bit | 8bit | planned | |
| RETAINED-EXPAND | Expand retained canvas rows on the GPU | done | 8bit | 8bit | planned | |
| SAMPLE-VARY-POINTS | Test whether sample points lie in a solid region | done | 8bit | 8bit | 8bit | Metal scans large frames on the device; Vulkan scans when recent GPU busy time leaves clear headroom, uploads a separate palette source when needed, and shares the input upload with dither when possible. With GPU-backed RGB frames, Vulkan reads the existing buffer for the solid scan and the adaptive grid, returning only the histogram and the sampled colors. WebGPU scans unmasked RGB888 clips of at least 1,048,576 pixels and reads the histogram back for the shared CPU color selection. |
| SCALE-YCBCR-RGB8 | Convert filtered YCbCr rows to RGB888 | done | 8bit | 8bit | planned | Signal-domain I420 and NV12 resize with host upload. Vulkan can return RGB888 in device-local memory for direct palette application. |

<!-- accel-ledger-end -->

## Maintenance

Add a row when a new operation gets its first accelerated backend, and mark every other backend that should follow as `planned`. Add the row to the SIMD table for a CPU vector backend and to the GPU table for a GPU backend; an operation that gains a backend of the other kind gets a second row with the same ID.
