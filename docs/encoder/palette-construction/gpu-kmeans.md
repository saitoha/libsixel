# GPU K-means

## Selection and platform requirements

`-Qkmeans:backend=cpu|gpu|auto` selects the implementation of the primary Lloyd iteration. The default is `cpu`. `backend=gpu` (compact spelling `Ggpu`) explicitly prefers GPU iteration; `backend=auto` (`Gauto`) additionally requires already initialized pipelines and sufficient construction workload. CPU remains the default: calibration establishes selected warm wins on one machine, not universal acceleration or playback validation. `SIXEL_PALETTE_KMEANS_BACKEND=cpu|gpu|auto` supplies the equivalent environment setting, with the suboption taking precedence. Other quantizers do not accept this suboption. `--gpu-policy` is the upper-level control for GPU execution, including this construction stage and palette application. Its default is `off`, so `backend=gpu` alone does not enable GPU execution. CLI GPU policy overrides `SIXEL_GPU_POLICY` independently of option order.

The GPU backend requires Metal or Vulkan support and an available device. Both Autotools and Meson use the selected backend's feature detection. Builds without either backend keep the same CLI grammar. The effective behavior is:

| GPU policy | `backend=cpu` (default) | `backend=gpu` | `backend=auto` |
| --- | --- | --- | --- |
| `off` (default) | CPU | CPU, without a GPU attempt | CPU |
| `auto` | CPU | GPU when supported; otherwise CPU from unchanged initial centers | GPU for initialized pipelines and eligible workloads above the construction floor; otherwise CPU |
| `force` | CPU | GPU required; incompatible policy, platform, numeric range or execution failure returns an error | Cold pipelines, small eligible workloads and unavailable devices stay on CPU; incompatible policies, unsafe numeric inputs and failed GPU attempts return an error |

`force` does not select GPU k-means by itself. GPU palette construction can feed CPU native float application, including named destinations and playback. For FP32 frames in named working spaces, Vulkan also attempts palette application under `offload` and `force`. The force requirement still applies to construction. An unsupported mapping configuration keeps CPU application. The CPU owns the native representation and output conversion. Byte palette application retains its own eligibility and FORCE rules. For an end-to-end forced GPU conversion, use a supported application configuration such as `--lookup-policy=none -dnone`. The `:palette_threshold` suboption governs only AUTO palette application; it does not gate an explicitly selected GPU k-means iteration. A forced construction failure also prevents the legacy byte dispatcher from silently trying another CPU quantizer.

```sh
img2sixel --gpu-policy=auto -Qkmeans:backend=gpu:seed=1 image.png
# Inspect the backend that actually ran, rather than only its configuration.
SIXEL_TRACE_TOPIC=kmeans_backend img2sixel -Gauto -Qkmeans:Ggpu -o /dev/null image.png
```

The `kmeans_backend` trace emits one `LSXKMEANS1` record per completed primary restart, or `effective=rejected` with a reason when FORCE rejects the request. `requested=cpu|gpu|auto` records the option; `effective=cpu|metal|vulkan` and `gpu_used=0|1` record execution. `reason` distinguishes `eligible`, `cpu-requested`, `policy-off`, `workload-small`, `pipeline-cold`, `feedback`, `iteration-snap`, `explicit-prune`, `numeric-domain`, `device-unavailable`, `gpu-init`, `buffer-allocation` and `command-or-numeric-failure`. `M` is the binned point count, `K` the internal center count, `restart` the one-based restart index, `prune` the effective assignment algorithm, `iterations` the executed count, `limit` the resolved cap, `cpu_workspace` whether CPU pruning storage has been allocated, and `sse` the CPU double score. `speedup=unmeasured` explicitly separates GPU use from evidence of acceleration. `status=0x1000` means no supported GPU attempt completed, including an intentional policy or platform fallback; it is not the conversion's exit status. A successful GPU attempt reports `status=0x0000`.

With `SIXEL_TRACE_TOPIC=kmeans_backend`, `LSXKMTIME1` reports the Metal attempt wall time, device, executed iterations and empty repairs. `LSXKMPHASE1` separates CPU initialization, allocation, upload, command encoding, submission, wait, validation, publication and release. `LSXKMSTAGE1` reports command-buffer `GPUStartTime`/`GPUEndTime` after completion; unavailable timestamps have `gpu_valid=0` and `gpu_ms=-1`. `LSXKMCALL1` includes request validation and the complete backend call; `LSXKMRESTART1` separates CPU seed selection, solving and double-precision restart scoring. No CPU center reduction or convergence readback occurs between iterations. Buffers are allocated per restart and released after the attempt; pipeline compilation is cached per process.

For Metal phase diagnosis, additionally set `SIXEL_KMEANS_GPU_PROFILE=stages`: each assignment, partial sum, reduction and repair/convergence dispatch gets its own command buffer, committed in queue order without explicit intermediate completion waits. Acquiring a command buffer can still block when the queue has no free command-buffer slot; stage `encode_ms` includes this acquisition time. This diagnostic mode changes submission overhead; its timings must not determine AUTO admission. The [measurement script](../../../tools/measure-gpu-kmeans.sh) first runs untraced calibration for throughput, then normal batch tracing and separate stage tracing, and prints per-phase totals while preserving per-iteration records. CPU encoding/submission overlaps GPU execution in stage mode, so CPU and GPU times are not additive. `--full` also runs staticcheck and the complete test suite; `--baseline COMMIT` measures an instrumented source archive inside the same build directory before the current sources. A missing device produces no calibration table and exits 77.

## Vulkan FP32 execution

Vulkan uses [bounded windows](../../../src/palette-kmeans-vulkan-float32-staged.c) for staged FP32 histogram construction. Hard and soft bins preserve source order within a key and carry the previous window’s totals into the next reduction. `SIXEL_KMEANS_GPU_PROFILE=cpu-stages` gives the CPU-stage control for binning, PCA ordering and final scoring. Lloyd can still run on the device. The [resident route](../execution-map/README.md) combines grid sampling, hard bins, PCA, Lloyd, restart scoring, optional Ward refinement and point mapping in a single submission. Trace `palette_resident` for `LSXKMF32RES1` and `kmeans_backend` for staged execution.

## Pipeline boundary

The staged backend consumes the weighted point set in the selected `-X` clustering coordinates. Spatial sampling, transparency exclusion and color conversion precede refinement. Under explicit force or offload, Metal can aggregate nominal uniform hard bins with 4 through 8 bits per axis from 16384 to 1048576 FP32 samples. The 6- through 8-bit route shares resident key sorting and contiguous-run reduction. Its Metal buffers scale with the sample count and use about 64 MiB at the sample ceiling. Each coordinate must be in [0, 1] and exactly representable at Q32, which keeps all bin sums exact in FP64. The host inserts the exact integer moments as FP64 values in source first-occurrence order. Active range adaptation uses the same Metal histogram on eligible nominal grids. The CPU plans the range and derives each subdivision’s first representable binary32 value using the FP64 reference predicate. The GPU reads the original sample for its nominal cell and compares the corresponding safe-tone coordinate against the exact thresholds. Nonuniform and out-of-domain hard grids retain CPU binning. Resource failures and a reference histogram that would need to grow also use the CPU.

Metal can also aggregate staged soft bins for nominal uniform grids with 4 through 8 bits per axis, starting at 16384 unit-weight FP32 samples. The fixed-point reduction uses prepared coordinates in [0, 1] that are integer multiples of 2⁻¹⁰. The CPU selects the smallest common fractional precision, $q$. The Metal kernel spreads each sample to up to eight corners using the reference trilinear weights. It accumulates unsigned numerators at scales $2^{3q}$ for weights and $2^{4q}$ for color sums. Every product is exact in FP64. The kernel checks that each final numerator is at most $2^{53}$, which also bounds every intermediate sum because all contributions are nonnegative. The CPU publishes bins in first sample and corner order after the entire histogram passes.

At 4 through 6 bits, Metal uses dense cells with a ceiling of 1048576 samples. Its scratch uses 36 bytes per grid cell and 38 bytes per sample plus a four-byte status word, reaching about 47 MiB at 6 bits. At 7 and 8 bits, each sample supplies up to eight keys to the staged hard-bin tile sort and merge. Keys use the bin address, sample index and corner index. Metal reduces each occupied run and scatters the certified moments to its first contributing sample and corner. The sparse Q10 reducer uses about 53 MiB of Metal scratch at 131072 samples, independently of the grid size. Larger sparse requests use the Q31 route below.

The Q31 sparse route accepts coordinates that are exact multiples of 2⁻³¹ in [0, 1], including binary32 RGB888 channels divided by 255. It runs when the Q10 precision or either Q10 sample budget is exceeded. It covers 4 through 8 bits per axis and 16384–33554432 samples. The device derives the trilinear axes exactly and uses integer products to reproduce the reference binary64 rounding of the first pair of axes and the third-axis product. For singleton bins, it also rounds the three weighted color products on Metal. The host probes the compiled CPU moment update with a halfway case to identify fused or separate rounding for each color. A second dispatch visits each repeated bin in source sample and corner order. It emulates binary64 addition for the weight sum and applies the detected rounding to the color sums.

Runs of up to 1024 contributions finish in the first command. Longer runs are queued on Metal and reduced by a second command in slices of 4096. The host reads only the pending run count and maximum length before scheduling those slices. Four SIMD groups per run carry the weight and color accumulators across GPU dispatches. Inside a single exponent range, each positive input has an integer increment for each incoming mantissa parity. Only an exact halfway tie distinguishes the two increments. The lanes compose these transitions in source order and accept the prefix whose cumulative mantissa stays in that exponent range. A scalar FP64 update crosses the boundary before parallel composition resumes. Identical consecutive inputs still use the constant-increment recurrence within an exponent range. Both routes preserve the first-occurrence hash insertion order. Through 524288 samples, a single global sort preserves the sample and corner order across the frame and uses up to about 230 MiB of Metal scratch.

The continuation covers the full admitted sample range, with at most one contribution per sample to a given bin. The single-sort route retains CPU replay of the Metal weights if the ordered pipelines or run queue are unavailable. A failed command uses the reference histogram without partial publication. The single-sort run queue uses at most 192 KiB of additional shared storage.

Above 524288 samples, the same Q31 shaders sort contiguous 65536-sample batches with about 44.8 MiB of reusable Metal scratch, including the seed buffer. Full HD (1920 × 1080) uses 32 batches, with 41984 samples in the last batch. 4K UHD (3840 × 2160) uses 127 batches, with 36864 samples in the last batch. 8K UHD (7680 × 4320) uses 507 batches, with 16384 samples in the last batch. The Metal scratch size stays constant through the 33554432-sample ceiling. After sorting a batch, the host reserves new hash slots in first sample and corner order and copies any existing FP64 accumulators into the GPU seed buffer. Metal starts each run with those exact bits and applies its contributions in order, including singletons and runs that continue over GPU dispatches. The host stores only the finished moments in those slots before the next batch. A failed batch clears the in-progress histogram before the full reference retry.

For explicitly selected soft binning with packed RGB FP32 input, the staged builder borrows the prepared sample buffer when a full FP64 copy would exceed the 128 MiB single-allocation limit. Metal packs each batch from those binary32 coordinates and carries the FP64 moments in the histogram between batches. CPU reference binning reads the same stream in raster order. The input buffer and the reference hash table use separate storage.

For K-means with explicitly selected soft bins and Metal force or offload, opaque unprofiled RGB888 can promote directly to one shared sRGB FP32 working frame through 33554432 pixels. This uses the built-in allocator and requires a Metal device that admits the working buffer. Its 8K UHD size is about 380 MiB. Only this prepared frame is exempt from the ordinary 128 MiB single-allocation limit. Full-frame sampling borrows it and Q31 aggregation uses the fixed batch scratch. Full 8K encoding needs a palette application path that can borrow the prepared storage. For ordinary opaque sRGB SIXEL with a native K-means palette, `--lookup-policy=none -dnone` reads it with the existing CPU FP64 palette scan and writes indexes without replacing source pixels.

With `--lookup-policy=none`, FS, Burkes, and Sierra variants 1 and 2 each use two mutable RGB FP32 rows per active work band. Atkinson, Jarvis–Judice–Ninke, Stucki, Sierra variant 3, and LSO2 each use three. The CPU reads the shared frame for clamp bounds and loads each working row before its first incoming tap. Each tap updates the destination sample in the same scan order and FP32 arithmetic as writable diffusion. The work-band split, warm-up rows and scan direction follow the existing CPU plan. A-dither, X-dither and blue noise read the frame and bias local lookup queries without diffusion rows. Blue noise retains its existing optional gradient map. The shared path covers ordinary sRGB SIXEL with a native K-means palette. Retained updates and gamut-aim feedback use their existing paths. Metal 6-bit lookup with no dither also supports the shared frame. Paths that copy the working frame still use the ordinary allocation limit.

Ordinary masked sRGB SIXEL with `--lookup-policy=none` can unpack gamma RGB or gray alpha directly into the shared RGB FP32 frame and keep the byte omission mask. Zero-alpha pixels do not enter the soft histogram. Fractional alpha retains the CPU background blend and FP32 rounding. CPU binning reads visible coordinates in raster order. Metal stages only the next 65536 visible samples into its existing Q31 input buffer, preserving bin first occurrences and FP64 accumulation across batches. A fully hidden frame keeps the single black construction candidate. During palette application, the existing CPU omission key, band warm-up and per-pixel mask rules govern lookup, error feedback and SIXEL writing. Explicit soft cover reads visible samples directly from the shared frame in raster order on the CPU. Hard cover uses the existing fixed-anchor rules without inspecting the source histogram.

Nominal FP32 soft K-means uses the largest CPU hash table permitted by the existing allocator when the theoretical contribution count would require a larger allocation. The single-sort route checks actual occupancy before publication. The batched route bounds each new slot reservation before processing that batch. Both require space for every first occurrence without rehashing. This keeps the same native table order as the CPU. On the measured 64-bit build the table has 2097152 slots, with 1468005 occupied bins admitted to Metal under the CPU load constraint. High-occupancy inputs can still hit the CPU allocation limit.

The nominal soft-bin routes use the reference histogram for byte inputs, nonuniform or expanded grids, a rounding mode other than nearest-even for Q31, an unrecognized CPU contraction mode, or coordinates requiring more than 31 fractional bits. Masked 7- and 8-bit ICC soft bins have separate [Metal admission](#masked-icc-soft-bins). The reference path also handles requests outside the sample limits, failed Q10 sum checks, resource failures and insufficient table capacity, subject to the CPU allocation limit.

PCA initialization keeps projection arithmetic, bucket sums and snap on CPU in FP64. Metal sorts the original binary64 projection bits as integer keys once a staged request has at least 16384 weighted points. Equal keys or a declined sort use the platform’s reference comparator. The legacy initializer stays on CPU.

Assignment, weighted reduction, empty-cluster repair and convergence run on Metal throughout Lloyd iteration when selected. For at least 4096 weighted points and 64 centers, Metal can append a certified nearest-center search to the final Lloyd command. The CPU preserves FP64 objective and moment accumulation in the original sample order and runs the original search for uncertified owners. A single candidate reuses the assignment when the search provider is the same. Ward merging, polishing, cover and export follow the respective staged policies.

For comparison, set `SIXEL_KMEANS_GPU_PROFILE=cpu-stages` with `SIXEL_TRACE_TOPIC=kmeans_backend`. This runs staged binning, PCA sorting and final assignment on CPU with the same Metal Lloyd solve. On Apple M3 Max, eight interleaved pairs of six-frame processes with 128 colors, six iterations, sRGB FP32 and a two-worker budget produced identical SIXEL streams and FP64 objectives. Warm medians exclude the first frame. Synthetic RGB512 with 5-bit hard bins took 19.67/4.39 ms for binning, 4.05/1.85 ms for seeding and 23.70/0.45 ms for host scoring (CPU stages/Metal stages). The earlier Snake measurement with 8-bit hard bins used CPU binning and took 8.15/3.13 ms for seeding and 45.95/0.91 ms for host scoring. Full six-frame wall medians, including cold initialization, were 1789/1549 ms and 2050/1746 ms respectively. RGB512 is an unprofiled 512-by-512 PPM with components `(13*i + 17*(i >> 8), 29*i + 7*(i >> 5), 41*i + 3*(i >> 2)) modulo 256` in raster order. The other fixture is `images/snake.png`. Both use full-frame sampling, uniform hard bins, PCA, and no Ward, snap, cover or dither.

A wide-bin comparison on the same Apple M3 Max used RGB512 in seven interleaved pairs of five-frame processes with the preceding settings. At each of 6, 7 and 8 bits, the FP64 objective and SIXEL bytes matched between CPU-stage reference and Metal-stage runs. Warm CPU/Metal binning medians were 31.11/11.31 ms, 41.76/12.60 ms and 38.87/12.39 ms. These timings include transfer, completion and histogram publication. First-frame binning took 35.64/18.97 ms, 41.49/45.34 ms and 37.84/21.85 ms including cold initialization. The profile switch also changes PCA sort and final assignment, so the binning phase is the direct comparison for the wide histogram. An 8-bit encode with 1048576 samples from nearest-neighbor upscaling of the 64-pixel Snake fixture also matched the CPU objective and SIXEL bytes.

An adaptive-range comparison used 512 × 512 unprofiled RGB with all three channels equal to `(x+y) modulo 24` and the last 24 columns split into eight-column stripes of 244, 250 and 255. Eight interleaved pairs of six-frame processes used 64 requested colors, two Lloyd iterations, and `auto:strength=100` binning. The FP64 objectives and SIXEL streams matched with CPU and Metal aggregation. On Apple M3 Max, warm total binning, including unchanged range planning, took 91.23/54.00 ms at 5 bits and 95.05/71.10 ms at 6 bits, in CPU/Metal order. The Metal aggregation portions took 3.77 and 17.28 ms respectively. Frame-specific planning and safe-tone generation remain CPU work. Use of the adaptive path additionally requires aligned finite FP32 safe-tone samples and the nominal uniform mapping. Byte samples, expanded ranges, adaptive probes and out-of-domain hard-bin inputs remain on the reference path.

A soft-bin comparison on the same Apple M3 Max used seven interleaved pairs of five-frame processes. Each frame was a 512 × 512 unprofiled RGB binary32 TIFF. With raster index $i$ and row $y$, the channels were $((13i+17y) \mathrm{mod} 1024)/1024$, $((29i+7y) \mathrm{mod} 1024)/1024$, and $((41i+3y) \mathrm{mod} 1024)/1024$. The first pixel was $(0,1,0.5)$. Settings used full-frame sampling, uniform soft bins, 64 colors, PCA, two Lloyd iterations, sRGB working and clustering, no lookup table, dither, Ward, snap or cover, and a two-worker budget. FP64 objectives and SIXEL bytes matched the CPU-stage reference for each depth. Binning times include host validation, transfer, completion and publication. Metal Lloyd ran in both profiles at 4 and 5 bits. At 6 bits the weighted point set used CPU Lloyd in both profiles. Process wall time includes the PCA sort and final-assignment eligibility checks controlled by the same profile.

| Soft bits per axis | First binning, CPU / Metal (ms) | Warm binning, CPU / Metal (ms) | Five-frame wall, CPU / Metal (ms) |
| ---: | ---: | ---: | ---: |
| 4 | 71.37 / 17.93 | 71.64 / 9.16 | 1107 / 781 |
| 5 | 79.98 / 18.21 | 76.90 / 10.34 | 1207 / 793 |
| 6 | 137.15 / 41.90 | 133.18 / 31.19 | 3567 / 3087 |

A separate 6-bit run with 1048576 Q8 samples also matched the CPU-stage reference objective and SIXEL bytes. A concentrated Q10 input exceeded the FP64 sum bound and returned the CPU reference output.

For sparse 7- and 8-bit soft bins, the same Apple M3 Max comparison used the preceding Q10 pattern at 129 × 129 and 256 × 256, with seven interleaved pairs of four-frame processes per case. The FP64 objectives and SIXEL byte streams matched for every pair. Both profiles used CPU Lloyd on these prepared point sets. The smaller inputs spent more time in Metal binning, including submission and publication. At 256 × 256, warm binning was 8–10% faster on Metal, and the four-frame wall medians differed by less than 1%.

| Frame | Soft bits per axis | First binning, CPU / Metal (ms) | Warm binning, CPU / Metal (ms) | Four-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| 129 × 129 | 7 | 9.52 / 18.16 | 8.24 / 9.32 | 995 / 1013 |
| 129 × 129 | 8 | 10.33 / 18.20 | 9.16 / 10.33 | 1010 / 1033 |
| 256 × 256 | 7 | 51.91 / 55.18 | 50.82 / 45.50 | 3537 / 3566 |
| 256 × 256 | 8 | 56.09 / 60.02 | 52.66 / 48.58 | 3854 / 3849 |

Both sparse Q10 depths also matched the CPU reference at their then-current 131072-sample ceiling. Separate runs with 131584 samples and a bin outside the Q10 FP64 prefix-sum bound used CPU aggregation and matched the reference FP64 objectives and SIXEL bytes.

An earlier normalized-RGB888 comparison, with only singleton moments completed on Metal, used five interleaved pairs of four-frame processes for each setting. The 256 × 256 unprofiled PPM used the same channel formula as the Q10 pattern with the result reduced modulo 256 and without replacing the first pixel. The second input was `tests/data/inputs/snake_192.png`. The encoder used the preceding soft-bin settings. CPU-stage and Metal-stage runs matched in FP64 objective and SIXEL bytes. The synthetic input had no singleton bins. For Snake at 8 bits, Metal finished 76290 of 111723 bins, with 35433 repeated bins replayed by the CPU. The measured binning phase includes upload, completion, ordered replay and publication.

| Frame | Soft bits per axis | First binning, CPU / Metal (ms) | Warm binning, CPU / Metal (ms) | Four-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| RGB256 | 4 | 19.11 / 22.27 | 19.17 / 13.18 | 301 / 275 |
| RGB256 | 5 | 21.99 / 24.47 | 21.57 / 16.31 | 503 / 502 |
| RGB256 | 6 | 38.65 / 32.83 | 38.55 / 27.14 | 1102 / 1080 |
| RGB256 | 7 | 46.90 / 42.73 | 42.78 / 32.07 | 1710 / 1753 |
| RGB256 | 8 | 49.36 / 41.08 | 47.45 / 31.35 | 2126 / 2095 |
| Snake192 | 8 | 19.25 / 22.49 | 17.76 / 14.42 | 881 / 878 |

An 8-bit run with 131072 normalized RGB888 samples also matched the CPU-stage reference. In the original Q31 implementation, separate runs with 131584 samples and with a native FP32 coordinate of 2⁻³² used CPU aggregation and matched the respective FP64 objectives and SIXEL bytes.

The earlier ordered reduction with a 64-contribution limit and a contraction-independent check repeated the same fixtures and settings in five interleaved sets of four-frame processes for each configuration. CPU-stage binning, the previous singleton-only Metal route, and ordered Metal reduction produced identical FP64 objectives and SIXEL bytes in every case. Times include device completion and CPU publication or replay. The repeated-bin counts show which bins the new dispatch completed and which the CPU replayed.

| Frame | Soft bits per axis | Warm binning, CPU / previous Metal / ordered Metal (ms) | Repeated bins, Metal / CPU |
| --- | ---: | ---: | ---: |
| RGB256 | 4 | 18.09 / 12.10 / 12.80 | 2 / 4094 |
| RGB256 | 5 | 19.57 / 14.04 / 16.00 | 1613 / 30653 |
| RGB256 | 6 | 22.54 / 21.32 / 21.84 | 46201 / 65932 |
| RGB256 | 7 | 30.51 / 27.55 / 22.66 | 154548 / 40272 |
| RGB256 | 8 | 34.53 / 30.47 / 23.22 | 259087 / 0 |
| Snake192 | 8 | 14.22 / 13.35 / 14.08 | 19344 / 16089 |

Compared with the previous Metal route, warm RGB256 binning improved by 18% at 7 bits and 24% at 8 bits. The four-frame wall medians moved from 1580 to 1547 ms and from 1977 to 1955 ms, respectively. Warm binning grew by 2–14% at 4 through 6 bits and by 6% for Snake192. Compared with CPU aggregation, first-frame binning was slower for RGB256 at 4 through 6 bits and for Snake192.

The earlier CPU-mode-aware reduction with a 1024-contribution limit repeated the normalized RGB888 measurements in five interleaved sets of four-frame processes. CPU-stage binning and both Metal implementations produced identical FP64 objectives and SIXEL streams. The new route completed every bin on both fixtures. The 4-bit RGB256 case included 3918 bins with more than 64 contributions, and Snake192 included 232. The table includes device completion and host publication or replay.

| Frame | Soft bits per axis | Warm binning, CPU / previous Metal / current Metal (ms) | Four-frame wall, CPU / previous Metal / current Metal (ms) |
| --- | ---: | ---: | ---: |
| RGB256 | 4 | 18.04 / 12.88 / 9.16 | 277 / 259 / 242 |
| RGB256 | 5 | 19.93 / 16.17 / 12.03 | 471 / 460 / 460 |
| RGB256 | 6 | 23.64 / 22.21 / 15.17 | 995 / 999 / 976 |
| RGB256 | 7 | 40.86 / 23.62 / 20.71 | 1644 / 1594 / 1579 |
| RGB256 | 8 | 39.21 / 23.74 / 24.23 | 2020 / 2022 / 1988 |
| Snake192 | 8 | 15.60 / 14.05 / 12.89 | 842 / 840 / 845 |

Warm RGB256 binning improved by 12–32% at 4 through 7 bits compared with previous Metal and took 2% longer at 8 bits, where the previous route already completed every bin. Snake192 binning improved by 8%, and its wall time changed by less than 1% against previous Metal. First-frame binning remained slower than CPU aggregation for RGB256 at 4 and 5 bits and for Snake192.

The standard build selected fused updates on Apple M3 Max. A separate build with the histogram source compiled using `-ffp-contract=off` selected separate rounding and matched its own CPU histogram moments at 4 through 8 bits, FP64 objective and SIXEL bytes. A cap fixture placed 1024 and 1025 contributions in separate runs. Metal completed the former and CPU replay completed the latter, with matching FP64 objective and SIXEL bytes.

The earlier serial continuation comparison used the same Apple M3 Max and encoder settings in five interleaved sets of four-frame processes. Hot256 begins with 32768 pixels of RGB (13, 29, 41). Hot512×256 begins with 122880 of that color. Mixed256 replaces the Hot256 prefix with a cycle of (13, 29, 41), (14, 30, 42), and (12, 28, 40). Each suffix uses the RGB256 pattern with its index restarted at zero and its own frame width. All three routes produced identical FP64 objectives and SIXEL streams. The new route finished every bin on Metal for all fixtures.

| Frame | Soft bits per axis | Longest run | Warm binning, CPU / previous Metal / current Metal (ms) | Four-frame wall, CPU / previous Metal / current Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| Hot256 | 8 | 32769 | 30.47 / 25.92 / 23.94 | 1995 / 1973 / 1954 |
| Hot512×256 | 8 | 122882 | 31.25 / 27.15 / 20.93 | 593 / 588 / 551 |
| Mixed256 | 4 | 32838 | 16.09 / 13.07 / 43.57 | 260 / 247 / 376 |
| RGB256 | 8 | ≤1024 | 44.50 / 25.52 / 26.42 | 2090 / 2034 / 2044 |
| Snake192 | 8 | ≤1024 | 16.11 / 13.63 / 13.58 | 864 / 856 / 871 |

Both solid-color cases completed eight queued bins and reduced warm binning by 8% and 23% against the previous Metal route. In Mixed256, warm binning took 3.3 times as long because changing contributions require serial FP64 emulation. These binning times include both Metal commands, the queue read, and histogram publication or CPU replay. These cases submitted a separate continuation command only when a run exceeded 1024 contributions.

An 8-bit cap fixture verified the switch from the initial reducer at 1024 contributions to continuation at 1025, with matching FP64 objective and SIXEL output and no CPU replay. The histogram and encoder tests also matched their CPU references across the 4096-contribution slice boundary in both the normal build and a histogram build using `-ffp-contract=off`.

The SIMD continuation comparison used the same Apple M3 Max, encoder options, and five interleaved sets of four-frame processes. Mixed256 reproduces the earlier mixed-color regression. MixedMax512×256 replaces the monochrome Hot512×256 prefix with 122880 pixels drawn from red 10–15 and green 25–32, with blue zero, using consecutive Python Random(2026) draws. CPU stages, serial Metal continuation, and SIMD Metal continuation produced identical FP64 objectives and SIXEL bytes. The SIMD route completed all bins on Metal, including the 122892-contribution run in MixedMax512×256.

| Frame | Soft bits per axis | Warm binning, CPU / serial Metal / SIMD Metal (ms) | Four-frame wall, CPU / serial Metal / SIMD Metal (ms) |
| --- | ---: | ---: | ---: |
| Mixed256 | 4 | 18.12 / 43.91 / 7.62 | 289 / 382 / 241 |
| MixedMax512×256 | 4 | 23.19 / 137.71 / 12.51 | 408 / 885 / 387 |
| Hot512×256 | 8 | 34.21 / 21.31 / 19.93 | 646 / 599 / 572 |
| RGB256 | 8 | 47.62 / 24.50 / 25.52 | 2309 / 2224 / 2220 |
| Snake192 | 8 | 18.29 / 14.41 / 13.96 | 948 / 943 / 965 |

Warm mixed-color binning fell by 83–91% versus serial continuation and by 46–58% versus CPU binning. RGB256 and Snake192 had no queued bin, and their warm binning differed from serial Metal by +4% and −3%. The ordered dependency persists across GPU slices and scalar exponent transitions, and the work per bin still depends on the distribution of weights and colors. The direct 4- through 8-bit histogram comparison and mixed-color SIXEL comparison also passed with the CPU histogram compiled using `-ffp-contract=off`.

The enlarged Q31 route was measured on Apple M3 Max in five interleaved sets of four-frame processes with 32 colors and one Lloyd iteration. Each unprofiled RGB888 PPM begins with the lesser of one quarter of the frame or 65536 pixels of RGB (13, 29, 41). Its suffix follows the RGB256 pattern with the index restarted at zero and the corresponding frame width. All successful routes produced identical FP64 objectives and SIXEL bytes. Current Metal completed all bins for every measured depth and size.

| Frame | Soft bits per axis | Warm binning, CPU / previous / current Metal (ms) | Four-frame wall, CPU / previous / current Metal (ms) |
| --- | ---: | ---: | ---: |
| 512 × 257 | 8 | 56.22 / 56.29 / 34.04 | 1099 / 1118 / 1018 |
| 512 × 512 | 7 | 102.81 / unavailable / 42.81 | 1269 / unavailable / 1043 |
| 512 × 512 | 8 | 111.85 / unavailable / 49.56 | 1517 / unavailable / 1275 |
| 1024 × 512 | 4 | 146.70 / 145.38 / 47.99 | 1286 / 1287 / 920 |
| 1024 × 512 | 8 | 192.41 / unavailable / 73.99 | 2167 / unavailable / 1719 |

The previous build used CPU aggregation at 512 × 257 and at 1024 × 512 with 4-bit bins. Its wide-bin requests marked unavailable hit the conservative CPU allocation bound. A high-occupancy 8-bit fixture exceeded the actual table capacity and both CPU and Metal-selected executions returned the allocation error without SIXEL output. In that earlier implementation, an input of 525312 samples used CPU aggregation with matching objective and bytes. An endpoint-only input of 196608 samples exercised promotion from Q10 to Q31.

The bounded-batch comparison used the preceding Apple M3 Max and CLI settings in five interleaved sets of three-frame processes. The comparison build was revision `21b4dc79b6`. The 524288-sample control uses the preceding 1024 × 512 input. Sliced frames use local index $i$ and batch index $b$. For the first 16384 samples of each batch, even positions use RGB (13, 29, 41) and odd positions add `b modulo 3` to each channel. The remainder follows the RGB256 pattern with the global raster index and the frame width. The CPU, comparison build and batched Metal all produced identical FP64 objectives and SIXEL bytes.

| Frame | Soft bits | Samples | Batches | Warm binning, CPU / comparison / current Metal (ms) | Three-frame wall, CPU / comparison / current Metal (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1024 × 512 | 8 | 524288 | 1 | 194.14 / 76.96 / 72.07 | 1634 / 1332 / 1299 |
| 733 × 717 | 8 | 525561 | 9 | 218.48 / 215.39 / 166.01 | 1857 / 1817 / 1703 |
| 1024 × 1024 | 4 | 1048576 | 16 | 423.62 / 371.37 / 176.96 | 2648 / 2572 / 1984 |
| 1024 × 1024 | 8 | 1048576 | 16 | 493.04 / 482.68 / 301.22 | 3495 / 3544 / 3003 |

The comparison build used CPU aggregation above 524288 samples. The batched route finished all bins on Metal, reducing warm binning by 23–52% versus that build and by 24–58% versus the CPU-stage runs. Each batch still synchronizes for slot reservation, seed transfer, and moment publication, with an additional command when long runs need continuation. At that revision, a 1049600-sample check used CPU aggregation and preserved the objective and bytes. A high-occupancy frame that exhausted the CPU table after a valid batch returned the allocation error without SIXEL output.

The Full HD comparison used the same Apple M3 Max, encoder settings, and five interleaved sets of three-frame processes. It used the sliced RGB pattern above and a second RGB888 PPM made from `tests/data/inputs/snake_192.png` with ImageMagick `-filter Triangle -resize '1920x1080!' -depth 8 -type TrueColor -strip`. The comparison build at `269b377f79` used CPU binning at this size. The current Metal route finished all bins in 32 batches without CPU replay. Each case matched the CPU-stage and comparison runs in FP64 objective and all SIXEL bytes. Warm binning includes host validation, transfer, synchronization and publication. Process wall time also includes the encoder stages independently controlled by the CPU-stage profile.

| Full HD input | Soft bits | Metal bins | Warm binning, CPU / comparison / Metal (ms) | Three-frame wall, CPU / comparison / Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| Sliced RGB pattern | 4 | 4096 | 562.36 / 563.09 / 208.49 | 3547 / 3587 / 2486 |
| Sliced RGB pattern | 8 | 259100 | 606.71 / 607.82 / 340.78 | 4166 / 4250 / 3427 |
| Resized Snake | 8 | 619298 | 689.08 / 679.00 / 446.30 | 4846 / 4944 / 4172 |

At revision `c8fc5f51a6`, the 2048 × 1024 boundary case ran in 32 Metal batches and the 2048 × 1025 case used CPU aggregation. Both preserved the CPU FP64 objective and SIXEL bytes. A Full HD frame using only RGB endpoints exercised promotion from dense Q10 to Q31 at 4 bits. The Full HD histogram also matched the CPU bit for bit with floating-point contraction disabled. A Full HD input above the reference table occupancy limit returned the allocation error without SIXEL output.

The 4K UHD comparison used three interleaved pairs of two-frame processes on Apple M3 Max with the preceding encoder settings. The two RGB888 PPM inputs used the sliced RGB pattern and the same Triangle resize of Snake at 3840 × 2160. The CPU-stage and Metal-stage runs matched in FP64 objective and all SIXEL bytes. Metal completed all bins in 127 batches without CPU replay. Revision `c8fc5f51a6` returned an allocation error on these inputs before binning because its full FP64 copy of the 4K samples required about 190 MiB.

| 4K UHD input | Soft bits | Metal bins | Warm binning, CPU / Metal (ms) | Two-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| Sliced RGB pattern | 4 | 4096 | 2495.54 / 1259.21 | 10056 / 8008 |
| Sliced RGB pattern | 8 | 259100 | 2463.52 / 1686.72 | 10206 / 8741 |
| Resized Snake | 8 | 782495 | 2865.87 / 1757.27 | 10867 / 8655 |

Single-frame checks on the 4K sliced RGB input at 5, 6 and 7 bits also matched the CPU FP64 objective and SIXEL bytes in 127 Metal batches. A 2359296-sample frame exercised the retained FP64 input adapter and matched the CPU-stage and comparison-build results. At revision `864e0b74b9` the 4096 × 2048 boundary frame used 128 Metal batches, and at 4096 × 2049 CPU aggregation preserved the objective and bytes. The 4K histogram held exact FP64 moments and table order with CPU floating-point contraction disabled as well. A 4K 8-bit fixture that exceeded the allowed table occupancy returned the reference allocation error without SIXEL output.

The 8K UHD comparison used three interleaved pairs of single-frame processes on Apple M3 Max. It used 16 colors, one Lloyd iteration, full-frame sampling, staged Metal offload, sRGB working and clustering, 6-bit palette lookup, no dither, Ward, snap or cover, and a two-worker budget. The synthetic RGB888 PPM repeats the 4K sliced RGB pixel stream four times under an 8K header. The other RGB888 PPM uses a Triangle resize of Snake at 7680 × 4320. Both profiles produced identical FP64 objectives and SIXEL bytes. Metal finished every bin in 507 batches without CPU replay. Revision `864e0b74b9` reached the ordinary single-allocation limit during FP32 frame promotion on both inputs.

| 8K UHD input | Soft bits | Metal bins | Binning, CPU / Metal (ms) | One-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: | ---: |
| Repeated sliced RGB | 4 | 4096 | 9662.30 / 3714.88 | 17194 / 11343 |
| Resized Snake | 8 | 872635 | 9656.58 / 5460.10 | 16548 / 12376 |

A frame of 8192 × 4096 pixels reached the 33554432-sample ceiling in 512 Metal batches and matched the CPU objective and bytes. A frame of 8192 × 4097 pixels exceeded the shared FP32 frame limit and failed before binning. A separate 8K UHD histogram check matched every CPU bin slot, weight and FP64 color sum with floating-point contraction disabled.

The 8K UHD exhaustive-lookup comparison repeated the preceding measurements with `--lookup-policy=none`, using three interleaved pairs of single-frame processes. Both the CPU-stage and Metal-stage runs applied the palette with the same CPU FP64 scan over the shared working frame. The FP64 objectives and SIXEL bytes matched across the two configurations. Revision `41e10e98de` finished binning and then hit the ordinary allocation limit when output tried to copy the working frame.

| 8K UHD input | Soft bits | Binning, CPU / Metal (ms) | One-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: |
| Repeated sliced RGB | 4 | 9679.57 / 3747.76 | 15427 / 9381 |
| Resized Snake | 8 | 9865.78 / 5147.77 | 14686 / 10034 |

A 4K UHD sliced RGB control with 4-bit Metal soft bins used the same exhaustive lookup. Over three interleaved pairs, the one-frame median was 2384 ms at revision `41e10e98de` and 2282 ms with the borrowed frame. The FP64 objective and SIXEL bytes matched the copying baseline. The 8K configurations reported zero bytes copied from the prepared FP32 frame. A CPU component test also verifies that the read-only apply preserves the original sample values, indexes and row notifications.

The 8K UHD FS comparison repeated the exhaustive-lookup measurements with `-dfs` and the default soft clamp. Two work bands each used two FP32 rows (184320 bytes per active band). The 2160-row split and six warm-up rows were the same in each configuration. The CPU-stage and Metal-stage runs matched each other and the full-copy CPU reference in FP64 objective and every SIXEL byte. The full-copy reference used the pre-change CPU FS kernel and a local build that admitted the specific 8K output and clamp allocations for comparison. The ordinary build at `56af97b5b5` failed at the 8K output copy.

| 8K UHD FS input | Soft bits | Binning, CPU / Metal (ms) | One-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: |
| Repeated sliced RGB | 4 | 9595.09 / 3945.55 | 15325 / 9700 |
| Resized Snake | 8 | 10156.04 / 5382.72 | 15602 / 10847 |

A 4K UHD control used 4-bit Metal soft bins and the same CPU FS options. Both versions matched in objective and SIXEL bytes. The median was 2407 ms with the ordinary copying build and 2403 ms with the two-row application. A hard-clamp run with serpentine scan, perturbed taps and overlapping bands also matched the prior CPU output, as did a serial raster run with unlimited feedback.

The 8K UHD Atkinson comparison repeated the three interleaved pairs with `-datkinson` and the default soft clamp. Each active work band used three FP32 rows (276480 bytes). All configurations used two bands of 2160 rows with six warm-up rows at the seam. The FP64 objective and all SIXEL bytes matched the full-copy CPU reference, which used the pre-change Atkinson kernel and a local build admitting the required 8K output and clamp allocations. The ordinary build at `2a04a64003` failed at the output copy.

| 8K UHD Atkinson input | Soft bits | Binning, CPU / Metal (ms) | One-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: |
| Repeated sliced RGB | 4 | 9747.90 / 3973.01 | 15336 / 9920 |
| Resized Snake | 8 | 10669.30 / 5484.67 | 15751 / 10579 |

A 4K UHD 4-bit Atkinson control matched the copying build in objective and SIXEL bytes. The end-to-end medians were 2453 ms with the copying build and 2522 ms with the shared frame. In those runs the Metal binning medians were 945 and 1100 ms, respectively. These end-to-end measurements include the variation in palette construction. Further 4K checks matched the copying build for hard-clamped serpentine scanning with overlapping bands and for serial raster scanning without a clamp.

The 8K UHD Jarvis–Judice–Ninke comparison repeated the three interleaved pairs with `-djajuni` and the default soft clamp. Each active band used 276480 bytes for three FP32 rows. Two 2160-row bands kept six warm-up rows at the seam. Both profiles used CPU diffusion and matched the full-copy CPU reference in FP64 objective and every SIXEL byte. The reference used the pre-change kernel and a comparison build admitting the 8K output and clamp allocations. The ordinary build at `e3bea8ea8b` failed at the output copy.

| 8K UHD Jarvis–Judice–Ninke input | Soft bits | Binning, CPU / Metal (ms) | One-frame wall, CPU / Metal (ms) |
| --- | ---: | ---: | ---: |
| Repeated sliced RGB | 4 | 10568.83 / 4999.19 | 19258 / 13709 |
| Resized Snake | 8 | 12562.41 / 7694.68 | 22925 / 17089 |

The 4K UHD control with 4-bit Metal soft bins matched the copying build in FP64 objective and SIXEL bytes. Over three interleaved pairs, one-frame medians were 6080 ms with the copying build and 5412 ms with the shared frame. Additional 4K checks matched the copying build with hard-clamped serpentine scanning and overlapping bands, and with unclamped serial raster scanning.

The remaining exhaustive CPU methods on Apple M3 Max matched the FP64 objective and every SIXEL byte of the copying CPU palette application from `677b0e9cf6`. The ordinary baseline hit the output-copy limit at 8K. The 8K reference relaxed the RGB FP32 copy allocation limit in a comparison build and used the same Metal binning as the shared Metal-stage run. The 4K control used the ordinary baseline. The tests used 16 colors, one Lloyd iteration and a two-worker budget. Each 8K Metal run processed 507 batches without CPU bin replay. Times below are seconds.

The 4-bit repeated RGB timings are medians of two interleaved CPU-stage and Metal-stage pairs for each 8K case. The full-copy 8K and ordinary 4K controls are single runs per configuration. Each 8K diffusion band used 180 KiB for two rows or 270 KiB for three rows, with no frame copy. Positional methods used no diffusion rows. Blue noise used its existing separate gradient preparation.

| 8K RGB dither | FP32 rows per band | 8K binning CPU / Metal | 8K wall CPU / Metal | 8K wall copy with Metal | 4K wall copy / shared with Metal |
| --- | ---: | ---: | ---: | ---: | ---: |
| Sierra 1 | 2 | 9.65 / 3.53 | 15.70 / 9.44 | 10.52 | 2.60 / 2.48 |
| Sierra 2 | 2 | 9.73 / 3.58 | 16.11 / 10.13 | 10.94 | 2.72 / 2.54 |
| Sierra 3 | 3 | 9.67 / 3.95 | 16.68 / 10.99 | 11.55 | 2.97 / 2.58 |
| LSO2 | 3 | 9.64 / 3.47 | 15.76 / 9.70 | 10.47 | 2.71 / 2.58 |
| A-dither | 0 | 9.66 / 3.53 | 13.74 / 7.70 | 7.63 | 1.91 / 2.00 |
| X-dither | 0 | 9.80 / 3.49 | 13.96 / 7.62 | 7.67 | 1.88 / 1.95 |
| Blue noise with `gradient_factor=0.5` | 0 | 9.89 / 3.60 | 15.93 / 9.75 | 9.41 | 2.38 / 2.33 |

A single CPU-stage and Metal-stage pair on 8-bit resized Snake also matched the full-copy CPU reference for the four spatial methods.

| 8K Snake dither | Binning CPU / Metal (s) | Wall CPU / Metal (s) |
| --- | ---: | ---: |
| Sierra 1 | 10.19 / 5.04 | 15.67 / 10.68 |
| Sierra 2 | 10.59 / 5.08 | 16.84 / 11.35 |
| Sierra 3 | 11.00 / 4.95 | 17.92 / 11.85 |
| LSO2 | 10.00 / 4.75 | 15.47 / 10.20 |

The 8K masked controls used unprofiled RGBA PNG fixtures with 24883200 visible samples out of 33177600. Both CPU stages and Metal stages matched the FP64 objective and SIXEL bytes of the copying application at `8df1725c68`. The ordinary baseline hit its allocation limit. The comparison build allowed the packed visible FP32 sample array and the full-frame and band copies. The 4K control used the ordinary baseline with both profiles running Metal binning. All tests used 16 palette slots including the omission key, one Lloyd iteration and two workers on Apple M3 Max. The 8K Metal path used 380 batches without CPU bin replay.

| Masked fixture | Soft bits | Binning, CPU / Metal (s) | Wall, CPU / Metal (s) | Copy-backed wall with Metal (s) |
| --- | ---: | ---: | ---: | ---: |
| 8K binary alpha, Stucki | 4 | 5.76 / 2.17 | 10.24 / 6.67 | 7.04 |
| 8K zero, fractional and opaque alpha, FS | 8 | 6.91 / 2.62 | 11.12 / 6.03 | 8.83 |

CPU and Metal figures are medians of three interleaved pairs. The copy-backed 8K timings are single comparison runs. The 4K mixed-alpha FS control took 2.07 s with copying and 2.53 s with the shared frame over three interleaved pairs. Binning medians were 0.84 s and 1.28 s, respectively. FP64 objectives and SIXEL matched. The masked route uses the existing built-in allocator and Metal shared frame limit of 33554432 pixels. Retained output and gamut-target feedback use their existing preparation paths.

With explicit cover enabled, the same masked fixtures matched the compact-visible-array implementation at `330d799493` in FP64 objective and every SIXEL byte. The 8K comparison build admitted the legacy 298598400-byte visible sample array. The shared path builds no such array. Soft cover uses the existing 4096-cell CPU histogram and preserves the visible sample order in its FP64 sums. Hard cover uses the palette alone. Both modes changed the emitted register definitions relative to cover off. In the soft case the emitted register count grew from 15 to 23.

| 8K masked cover fixture | Binning, CPU / Metal (s) | Wall, CPU / Metal (s) | Wall, compact array with Metal (s) |
| --- | ---: | ---: | ---: |
| Binary alpha, Stucki, 4-bit, `faces:Whard:V0` | 5.99 / 2.18 | 10.56 / 6.84 | 7.08 |
| Mixed alpha, FS, 8-bit, `edges:Wsoft:V1` | 5.88 / 2.28 | 16.00 / 12.45 | 12.81 |

The shared CPU-stage and Metal-stage measurements are medians of three interleaved pairs on Apple M3 Max. The 8K compact-array controls are single runs. For the 4K mixed-alpha soft-cover control with Metal binning on both paths, total medians over three pairs were 3.24 s with the compact array and 3.26 s with the shared frame. The fully hidden 8K input matched in soft and hard modes with an objective of zero.

### Masked ICC soft bins

With a matrix/TRC clustering ICC (`-X icc`), bounds and soft bins convert each visible sample through the same FP32 linear sRGB intermediate as the compact CPU path. CPU binning preserves raster and corner order and accumulates the existing FP64 moments. Soft cover reads the same visible source coordinates before the ICC transform, and hard cover uses its fixed anchors after decoding the palette to linear sRGB. The shared route stores neither a compact sample array nor an ICC copy. With a working ICC (`-W icc`), the shared frame holds linear sRGB. Exhaustive application converts each work row or local query on the CPU. Spatial methods retain their existing two or three FP32 rows per band and use the transformed original triplet when clamping. An output-only ICC (`-U icc`) with source diffusion and clustering leaves the nominal RGB888 Metal soft-bin path eligible.

On Apple M3 Max, the mixed-alpha 8K fixture used 24883200 visible samples, five bin bits, 16 palette slots including the omission key, one Lloyd iteration, two workers, FS and soft edge cover. The copying reference at `2e319ced44` admitted the otherwise oversized 8K FP32 planes, visible ICC arrays and clamp snapshots. Both paths used the CPU histogram and Lloyd solver for this narrow-P3 ICC profile. FP64 SSE was `322470.26392784464` in every run and every SIXEL byte matched within each option. FS retained 184320 bytes of FP32 work rows per band. The table reports medians of three interleaved pairs. Binning time excludes separate ICC preparation in the copying path and includes conversion during histogram accumulation in the shared path.

| ICC option | Wall, copy / shared (s) | Binning, copy / shared (s) | Maximum RSS, copy / shared (GiB) |
| --- | ---: | ---: | ---: |
| `-X icc` | 19.08 / 16.66 | 5.70 / 6.24 | 1.98 / 0.59 |
| `-W icc`, with clustering following the working profile | 27.79 / 19.10 | 5.83 / 6.18 | 2.26 / 0.59 |

Soft cover grew the 8K mixed-alpha palettes from 15 to 22 emitted registers in both modes. The CPU reference also matched the shared 8K output for clustering and output ICC together, separate working and clustering ICC profiles with binary alpha and hard face cover using Stucki, and a fully hidden input with a black-offset working profile and zero objective. A 64×64 mixed-alpha control matched for all 13 admitted no-dither, spatial and positional modes, including gradient-modulated blue noise.

An output-only Display P3 ICC comparison retained 380 Metal Q31 batches and matched the CPU-stage SSE of `334818.3775611734` and every SIXEL byte. This single comparison measured 6.35 s CPU and 3.31 s Metal for binning, and 16.73 s and 13.77 s end to end.

The nominal 8-bit Display P3 clustering ICC matched the CPU objective and SIXEL bytes at 8K. Expanded 7- and 8-bit ICC grids can now grow the existing CPU hash table from observed occupancy when the full capacity estimate exceeds the allocator cap. A bit set records the legacy linear-probe slot on the first positive contribution. The histogram still accumulates visible samples and trilinear corners in raster order with the same FP64 update. Table growth copies the stored moments and reference slot. Publishing in reference slot order preserves the weighted point order seen by K-means.

On the same 8K mixed-alpha FS and soft edge cover fixture, the narrow-P3 clustering ICC matched every SIXEL byte and the FP64 objective of the copying CPU reference at both bit depths. For that control, the reference allocator also admitted the full legacy histogram. Both sparse tables used 8192 physical entries. The working sets below include the histogram entries and any reference occupancy bit set. They exclude publication, solver and application storage.

| Bin bits | Occupied bins | FP64 SSE | Full table (MiB) | Sparse table and bit set (MiB) |
| ---: | ---: | ---: | ---: | ---: |
| 7 | 3410 | `359554.2533703649` | 160 | 0.8125 |
| 8 | 4479 | `337004.0750946154` | 1280 | 4.3125 |

To isolate the table change, a second CPU reference retained the shared FP32 frame and the same ICC path at `64dd7a12c4`. Its allocator admitted the two full reference table sizes. The ordinary build at that revision failed at both depths. One full/sparse pair per depth on Apple M3 Max also matched the FP64 objective and every SIXEL byte. CPU seconds are process user plus system time. Concurrent host work was present during both wall-time measurements.

| Bin bits | CPU time, full / sparse (s) | Wall, full / sparse (s) | Binning wall, full / sparse (s) | Maximum RSS, full / sparse (MiB) |
| ---: | ---: | ---: | ---: | ---: |
| 7 | 44.14 / 39.92 | 76.04 / 105.61 | 24.02 / 24.21 | 719.16 / 559.92 |
| 8 | 40.75 / 36.77 | 63.72 / 60.40 | 19.30 / 23.87 | 1839.25 / 603.28 |

Metal admits 7- and 8-bit staged soft bins from the masked shared FP32 stream from 16384 visible samples. Each window reads that frame in raster order. An exact RGB FP32 dictionary shares ICC-converted coordinates, trilinear keys and binary64 weights across equal visible source triplets. Consecutive equal visible pixels share one source record. The CPU converts and prepares independent dictionary entries in parallel within the thread budget, using the caller's FP environment. This leaves the order of source records unchanged.

A window holds up to 32768 distinct colors, 32768 source records or 1048576 raster pixels. If at least seven eighths of the records have distinct colors, a sparse Metal hash groups contributions by bin and restores raster and corner order within each bin. Lists up to 64 contributions use insertion ordering. For longer lists, the bin leader merges ascending runs in place using the same window's links. At 7 bits, long lists can use a bitmap based on the current window size. Other bins and later windows remain eligible for the hash. If hash insertion fails within the 64-attempt probe bound, the window retries with the stable Metal sort before the host seeds any bin. The stable sort then handles the remaining windows. Repeated-color windows also use the stable sort, which can combine consecutive identical contributions within each bin with a binade-limited recurrence.

Each Metal lane rounds one weight or signed color moment in CPU order. Integer significand arithmetic handles separate products and fused updates according to the CPU probe. The host carries four FP64 accumulators per occupied bin across windows and reserves new bins in first-occurrence order. Final publication follows the CPU hash slot order, including virtual slots for expanded grids. The host samples the ordinal table before seeding. Sparse tables skip empty spans of eight positions during seeding and publication. Dense tables use the ordinary sequential scan. Consecutive bitmap dispatches reuse their encoder bindings where the inputs are unchanged. The reusable Metal buffers take up to 19.75 MiB with the hash path. Bitmaps add up to 2 MiB and a small job record at 7 bits. The CPU dictionary and physical-slot scratch take another 2 MiB. The frame and omission mask are borrowed.

On Apple M3 Max, the narrow-P3 8K mixed-alpha fixture with FS and soft edge cover matched the preceding sparse CPU implementation at `b1c62a7830` in FP64 SSE and every SIXEL byte. The original Metal path at `e9514e4095` aggregated all 24883200 visible samples in 51 windows using 207410 records, with zero CPU bin replay. The table reports three interleaved pairs per depth with the shared frame on both paths. Binning includes the CPU ICC window preparation and Metal readback. Each working-ICC control also matched its CPU reference at both depths. A binary-alpha 8K control with separate working and clustering profiles, Stucki and hard face cover matched at 8 bits. A signed histogram control matched every FP64 moment and reference slot with fused and separate CPU products on the same device.

| Bin bits | Binning, CPU / Metal (s) | Wall, CPU / Metal (s) | Maximum RSS, CPU / Metal (MiB) |
| ---: | ---: | ---: | ---: |
| 7 | 6.47 / 0.33 | 17.00 / 10.78 | 604 / 612 |
| 8 | 6.65 / 0.36 | 17.03 / 10.82 | 607 / 615 |

An interleaved 8K control with the same profile, alpha, FS and cover produces 24883200 source records. An instrumented run of the original 4096-record Metal path used 6075 windows. It spent 10.61 s preparing ICC taps and 7.39 s in Metal submission, waits and histogram publication. The dictionary path uses 760 windows on the same input. It prepares 243024 dictionary entries across those windows.

The comparisons on Apple M3 Max use the same shared frame, narrow-P3 clustering ICC, FS and soft edge cover on all paths. The CPU reference disables Metal stages, and the original Metal build is `e9514e4095`. The 7-bit figures are one triplet and the 8-bit figures are medians of three interleaved triplets. At each depth every SIXEL byte matches. FP64 SSE is `359554.2533703649` at 7 bits and `337004.0750946154` at 8 bits.

| Bin bits | Binning, CPU / original Metal / dictionary Metal (s) | Wall, CPU / original Metal / dictionary Metal (s) | Maximum RSS, CPU / original Metal / dictionary Metal (MiB) |
| ---: | ---: | ---: | ---: |
| 7 | 15.73 / 20.58 / 3.10 | 34.70 / 39.00 / 23.63 | 592 / 624 / 624 |
| 8 | 15.41 / 20.25 / 3.11 | 33.66 / 39.20 / 21.17 | 618 / 627 / 628 |

The 8K 8-bit control with consecutive repeated colors matched all three outputs as well. The Metal window count fell from 51 to 32. Binning took 0.40 s on original Metal and 0.39 s on dictionary Metal in that triplet. Its total times were 12.76 and 15.31 s.

A high-color-count control with the same narrow-P3 profile, FS, mixed alpha, explicit soft edge cover and `--lookup-policy=none` prepares one dictionary entry per visible sample. The RGB channels of raster index `i` are `24 + 3*(i & 63)`, `25 + 3*((i >> 6) & 63)` and `27 + 3*((i >> 12) & 63)`. Alpha is zero every fourth pixel, 129 for the remaining multiples of 13, and 255 elsewhere. The 8K frame repeats the Full HD raster 16 times. The previous Metal build at `40667d6cd3` used 380 Full HD windows and 6075 8K windows because it capped each window at 4096 distinct colors. With the larger windows, those counts are 48 and 760 at both depths.

The Full HD rows are medians of three interleaved CPU, Metal at `40667d6cd3` and Metal at `3e25b1aa2d` on Apple M3 Max. The 8K rows are one triplet per bit depth on the same host. The CPU control disables Metal stages. All runs use a 16-color budget and one Lloyd iteration. Binning includes profile conversion, grouping, moment accumulation and publication. At `3e25b1aa2d`, the hash handles every 8-bit window and the 7-bit case uses the stable sort. Both Metal paths complete all bin accumulation on the device.

| Frame | Bin bits | Binning, CPU / `40667d6cd3` / `3e25b1aa2d` (s) | Wall, CPU / `40667d6cd3` / `3e25b1aa2d` (s) | Maximum RSS, CPU / `40667d6cd3` / `3e25b1aa2d` (MiB) |
| --- | ---: | ---: | ---: | ---: |
| Full HD | 7 | 1.44 / 2.05 / 1.18 | 2.89 / 3.52 / 2.65 | 166 / 175 / 181 |
| Full HD | 8 | 2.00 / 2.80 / 1.68 | 3.71 / 4.50 / 3.44 | 278 / 285 / 286 |
| 8K | 7 | 23.79 / 33.48 / 16.90 | 42.85 / 54.04 / 34.96 | 741 / 695 / 736 |
| 8K | 8 | 29.32 / 40.52 / 21.67 | 47.98 / 59.12 / 40.28 | 771 / 780 / 775 |

For the 8K 8-bit triplet, CPU preparation on the Metal path fell from 11.96 s to 6.23 s. Submission, synchronization and histogram transfers fell from 28.28 s to 15.18 s.

All three configurations produced identical FP64 objectives and SIXEL bytes at both depths. The Full HD SSE is `103383.5106649706` at 7 bits and `103462.03081144555` at 8 bits. The 8K SSE is `1654079.8869419079` and `1655384.4850808075`, respectively. The 8K trace records shared masked clustering input and zero FP32 frame copy bytes for exhaustive apply with FS. Cover continues to use only visible samples.

On the high-color 7-bit control, the first Full HD window at `3e25b1aa2d` found one bin above 64 contributions and no probe exhaustion. That single bin made the entire frame use the stable sort. With local merges, the hash handles all 48 Full HD windows and all 760 8K windows. Only 8 and 48 bin lists, respectively, require local merges. The three interleaved Full HD comparisons at each depth give previous/current binning medians of 1.21/1.15 s at 7 bits and 1.74/1.72 s at 8 bits.

At 8K and 7 bits, three interleaved triplets on Apple M3 Max use the same shared frame, narrow-P3 clustering ICC, mixed alpha, FS and explicit soft edge cover with `--lookup-policy=none`. The CPU, `3e25b1aa2d` and local-merge Metal paths all produce FP64 SSE `1654079.8869419079` and the same 23739663 SIXEL bytes. Both Metal builds complete binning without CPU replay. The apply trace reports zero FP32 frame-copy bytes.

| 8K, 7 bits | CPU | Metal at `3e25b1aa2d` | Metal with local merges |
| --- | ---: | ---: | ---: |
| Binning (s) | 23.15 | 18.37 | 16.21 |
| Total wall time (s) | 42.42 | 38.63 | 34.74 |
| Maximum RSS (MiB) | 742 | 734 | 750 |

Time in Metal submission, waits and histogram transfers decreased from 11.79 to 9.88 s. The reusable buffer sizes are identical.

The 7-bit bitmap path marks source and corner ordinals directly. The first set bit determines the encounter position, and a SIMD group composes FP64 transitions in that order within the current signed binade. Each lane computes the rounded increments for an even and an odd incoming mantissa. The group commits only the prefix that remains in that binade. The scalar recurrence handles exponent boundaries, opposite-sign terms and compressed records. The supported Metal pipelines use 32-lane SIMD groups.

A window with at most 32 distinct colors and 64 occupied bins can build the bitmaps directly if it has at least 2048 records and no more than one collapsed repeat per eight records. Windows above 16384 source records reserve bitmap jobs for hash lists with at least 1025 contributions. At most 255 such lists fit in the 262144 contribution slots of a window. Metal reuses the same 64 planes for up to four groups of jobs. Before any group accumulates, Metal finds the first ordinal of every job and the host seeds all bins in CPU encounter order. Each group processes different bins, so reusing the planes does not change the order of updates within a bin. Shorter lists retain insertion ordering or local merges. The separate small-dictionary path still requires all of its bins to fit in one group.

The concentrated 8K control uses the same mask, ICC, cover, lookup and dither settings as the high-color control. For raster index `i` within the repeated Full HD pattern, let `j = i ^ (i >> 5)`. Red, green and blue are 127, 131 and 143 plus bits 0, 1 and 2 of `j`, respectively. Positions 1 and 2 in every 1024 pixels use RGB 10 and 246 as range anchors. The 7-bit histogram has 40 occupied bins. Metal uses 760 windows on both revisions. The bitmap path orders and accumulates 30400 bin lists across those windows without CPU replay.

The table reports three interleaved triplets on Apple M3 Max. The CPU stage control, Metal at `5fb74918e9`, and bitmap Metal all produced FP64 SSE `25.738162891577748` and identical 24050375-byte SIXEL output. The shared-frame trace reports zero FP32 frame copy bytes with FS.

| Concentrated 8K, 7 bits | CPU | Metal at `5fb74918e9` | Bitmap Metal |
| --- | ---: | ---: | ---: |
| Binning (s) | 14.75 | 28.11 | 6.44 |
| Total wall time (s) | 32.85 | 46.49 | 24.62 |
| Maximum RSS (MiB) | 635 | 643 | 643 |
| GPU ordering commands (s) | | 0.250 | 0.032 |
| GPU accumulation commands (s) | | 26.59 | 5.15 |

The concentrated hash test keeps the other bins sparse while alternating signed coordinates in the long lists. In two interleaved comparisons against `5fb74918e9`, the GPU ordering command decreased from 63.21 ms to 0.69 ms and the GPU accumulation command decreased from 29.76 ms to 22.93 ms. The 16 long bin lists use bitmaps across two windows and the other bins keep their existing hash path. Every weight, color moment and CPU slot matches.

An 8K mixed control replaces pixels at positions 5 modulo 16 or 9 modulo 32 of the high-color raster with the close RGB colors from the concentrated control. In one CPU/previous Metal/bitmap Metal triplet, binning took 21.19/25.44/19.16 s and total time was 39.78/44.04/38.75 s. Both Metal paths used the hash for all 760 windows. The bitmap path replaced 10322 of the previous 13728 local merges and kept 3406. All three configurations produced FP64 SSE `1419272.3171911244` and identical 29012623-byte SIXEL output, with zero FP32 frame copy bytes.

The bitmap-page control uses an RGBA8888 raster with a 65536-pixel period. Pixel `i` within the period has index `v = 3*(i/4) + max(i%4 - 1, 0)` using integer division. With `b = v%16` and `j = v/16`, red and green are `13 + (j & 63)` and `13 + ((j >> 6) & 63)`. Blue is `0.07 + 0.055*b` encoded with the sRGB transfer and rounded to a byte. Positions 1 and 2 modulo 4096 use black and white. Alpha is zero at multiples of four, 129 at remaining multiples of 13, and 255 elsewhere.

The clustering profile replaces the narrow-P3 control's XYZ columns with D50-adapted sRGB columns rounded to s15Fixed16. The RGB columns are (0.4360747, 0.2225045, 0.0139322), (0.3850649, 0.7168786, 0.0971045) and (0.1430804, 0.0606169, 0.7141733). Its red, green and blue parametric type-0 TRCs have gamma 0.2, 0.2 and 1.0, respectively, rounded to the same representation. This concentrates many distinct RGB888 inputs in 16 blue neighborhoods. The native regression exercises four pages of distinct bins in each of two windows and compares all four FP64 moments and reference slots.

At 8K, three interleaved triplets on Apple M3 Max use the clustering profile above, `--lookup-policy=none`, mixed alpha, FS, and explicit soft edge cover. All 760 windows use the sparse hash on both Metal builds. Revision `ab31fc94ca` sends 48704 bin lists to the local merge. Pages replace 48576 of those merges, processing 97152 lists in 1518 pages. The final partial window still has 128 shorter lists. Metal records zero CPU bin replay. The two Metal builds and CPU produce the same FP64 SSE `18708.161508273908` and all 34005504 SIXEL bytes. The trace shows shared masked input and zero FP32 frame-copy bytes.

| Bitmap-page control at 8K, 7 bits | CPU | Metal at `ab31fc94ca` | Metal with pages |
| --- | ---: | ---: | ---: |
| Binning (s) | 13.97 | 18.23 | 12.38 |
| Total wall time (s) | 32.22 | 36.27 | 30.60 |
| Maximum RSS (MiB) | 676 | 685 | 685 |
| GPU ordering commands (s) | | 6.20 | 0.28 |
| GPU accumulation commands (s) | | 4.59 | 4.57 |

The bitmap storage stays at 2 MiB. The job metadata increases by 1536 bytes. Later pages scan the same window's contribution metadata again, with a device barrier before reusing the planes. The previous 64-bin limit remains the number of planes in a page. The separate small-dictionary route still requires one page, and the hash keeps its existing arithmetic and probe limits.

For hash windows with at most 16384 source records, the 7-bit bitmap minimum is the larger of 705 and one plus the number of contribution slots divided by 129, rounded down before adding one. This admits no more than 128 lists, so shorter windows use at most two bitmap pages. The threshold is 763 for the 12288-record tail of the bitmap-page control. Shorter lists keep insertion ordering or local merges. The full-size threshold and the bitmap allocation stay the same.

The threshold accounts for building the bit planes and accumulating the selected lists. In six paired runs of each native 12288-record tail on Apple M3 Max, an experimental 513-list minimum reduced the median tail from 6.70 to 4.75 ms with 768 contributions per bin. At about 614 contributions the times were 4.79 and 4.55 ms. At about 534 contributions the same experiment took 4.59 ms versus 4.22 ms for local merges. The final rule keeps both shorter controls on local merges and limits repeat scans of the window.

For the 8K bitmap-page control, the final rule replaces all 128 local merges in the tail with two bitmap pages. The tail timings include building and clearing the bitmaps, ordered accumulation, and host waits and publication. Three runs per configuration on Apple M3 Max all matched FP64 SSE `18708.161508273908` and the full 34005504-byte SIXEL output. Both Metal builds used all 760 hash windows without CPU bin replay. The trace confirmed shared masked input and zero frame-copy bytes with explicit cover, FS and `--lookup-policy=none`.

| 8K bitmap-page control, median | CPU | Metal at `dc6729158a` | Metal with the short-window rule |
| --- | ---: | ---: | ---: |
| Tail GPU ordering command (ms) | | 2.69 | 0.29 |
| Tail GPU accumulation command including later bitmap pages (ms) | | 1.18 | 2.16 |
| Tail batch including synchronization and publication (ms) | | 5.31 | 3.14 |
| Full-frame binning (s) | 14.46 | 13.65 | 12.30 |
| Total wall time (s) | 33.21 | 33.23 | 30.87 |

The full-frame figures include other windows and host work. The final build ran in a separate measurement block from the CPU and previous Metal controls. The directly instrumented tail measures the effect of the rule. The bitmap storage remains 2 MiB, and the new rule does not add any buffers.

The 7-bit compact route handles hash windows of at most 16384 source records and selects lists of at least 513 contributions. It marks record positions for all selected bins in one pass. At most one nonzero corner of a record belongs to a particular bin, so each bit identifies one contribution. Metal scans each record bitmap in order, recovers the corner, and packs source/corner ordinals into a contiguous list. The host still seeds each bin using its first ordinal across the entire window. The SIMD accumulator consumes adjacent list entries and uses the same parity transitions, with the same scalar updates across signed binades.

The compact route uses the existing 2 MiB of storage. The record bitmaps use up to 512 KiB. The ordinal array uses up to 512 KiB and the compact bin ranges use about 2 KiB. This path needs 32-lane SIMD groups and a 128-thread packing group. The shorter-window threshold and paging rule remain available if this pipeline is unavailable. Lists below 513 contributions use the existing local ordering. Full-size windows and the direct tap-dictionary route retain their bitmap paths.

The compact 8K control uses the bitmap-page profile, mask, anchors and FS cover settings. It changes the raster to 23 blue neighborhoods, with `b = v%23`, `j = v/23` and blue derived from the linear value `0.045 + 0.041*b`. The 12288-record tail produces 184 lists of about 534 contributions. The native control also moves one group across a cell boundary so a bin receives either of two different corners. In 12 interleaved pairs, this native tail's median time fell from 4.88 to 2.87 ms with all moments and slots equal to the CPU reference.

Three interleaved 8K triplets on Apple M3 Max match the CPU FP64 SSE `23303.843480854302` and all 62990543 SIXEL bytes. Both Metal builds use all 760 hash windows with no CPU replay. The updated build compacts the remaining 184 lists in the tail. The mask, explicit cover, FS and `--lookup-policy=none` use shared masked input with zero FP32 frame-copy bytes.

| 8K compact control, median | CPU | Metal at `efd1a425f9` | Metal with compact lists |
| --- | ---: | ---: | ---: |
| Tail GPU ordering and preparation (ms) | | 1.79 | 0.27 |
| Tail GPU accumulation (ms) | | 0.73 | 0.06 |
| Tail batch including preparation, waits and publication (ms) | | 4.01 | 1.53 |
| Full-frame binning (s) | 14.11 | 12.91 | 13.12 |
| Total wall time (s) | 32.43 | 31.22 | 31.48 |
| Maximum process RSS range (MiB) | 711–712 | 655–720 | 720 |

The median tail saves 2.49 ms in a frame with 759 larger windows. Full-frame medians increased in these triplets, so the measured speedup applies to the tail. The 2 MiB allocation and the larger-window threshold are the same.

The earlier 12.91/13.12 s full-frame comparison used Metal at `efd1a425f9` and `99f2831ea9`, respectively. Across those three runs per build, median CPU tap preparation was 6.22/6.30 s. Median submission and histogram transfer time was 6.66/6.82 s. GPU timestamp durations decreased from 5.61 to 5.52 s. The remaining part of submission and transfer time increased from 1.05 to 1.27 s. That residual includes host submission, synchronization and histogram publication. Tap preparation is timed separately. The increase is concentrated in the host measurements. A follow-up measures the 759 full-size windows separately from their tail. Each normal-window measurement separates tap preparation, command encoding, commit-through-completion time, GPU timestamp duration, and histogram seeding and publication. The host portion of command completion is its measured duration minus the GPU duration. Seeding and publication include the adjacent command-status and statistics bookkeeping. The CPU-stage control reports the same full-frame binning boundary.

For the same control, the ordinal table can have only a few hundred starts out of 262144 positions per normal window. The host samples 32 spans of eight positions. When at most eight sampled spans contain a start, it skips verified empty spans in seeding, slot refresh after table growth, and publication. Each skipped span is checked in full. Batches with higher sampled occupancy keep the single-position scan. The scan changes no allocation, seed value, or encounter order.

Three rotated measurements on Apple M3 Max put the compact build's full-frame difference from its predecessor between −3.21 and +0.15 s. CPU tap preparation alone varied between 6.23 and 9.13 s on the predecessor. The median normal-window GPU durations differ by less than 1 ms, and command encoding medians differ by under 1 ms. This reproduces host-side variation without a repeatable increase in GPU work or command encoding.

The following medians use the 8K compact control. The CPU and two reference builds were measured in rotated order. The final build was measured in a separate block after choosing the sparse scan. All twelve runs produced FP64 SSE `23303.843480854302` and identical 62990543-byte SIXEL output. The shared masked frame, zero FP32 frame-copy bytes, explicit soft edge cover, FS and `--lookup-policy=none` are present in the traces. All Metal runs report zero CPU bin replay.

| 8K compact control, median | CPU | Metal at `efd1a425f9` | Metal at `99f2831ea9` | Metal with sparse ordinal scans |
| --- | ---: | ---: | ---: | ---: |
| Normal-window tap preparation (s) | | 6.446 | 6.189 | 6.099 |
| Normal-window command encoding (ms) | | 39.0 | 38.1 | 33.4 |
| Normal-window GPU execution (s) | | 5.639 | 5.640 | 5.634 |
| Normal-window completion outside GPU execution (ms) | | 620 | 497 | 610 |
| Normal-window seeding and publication (ms) | | 481 | 468 | 139 |
| Final window including preparation of its bin lists (ms) | | 3.81 | 1.22 | 1.27 |
| Full-frame binning (s) | 14.09 | 13.35 | 13.01 | 12.56 |
| Total wall time (s) | 32.43 | 32.54 | 31.20 | 30.86 |

The final build selects the sparse scan in all 759 normal windows of this control. The measured seeding and publication savings are 326–340 ms across the three comparisons with `99f2831ea9`. Tap preparation and command-completion waits still vary. The schedule still synchronizes after ordering and after accumulation. On the high-color Full HD control, all 47 full-size windows retain the sequential scan. Palette objectives and SIXEL bytes match in its three pairs, with binning medians of 1.18 and 1.13 s on the compact build and final build, respectively.

The ICC route uses the built-in allocator and the same 33554432-pixel shared Metal frame limit. The CPU allocator cap still applies to the table of occupied bins and solver storage. An expanded job with enough distinct occupied bins can reach that cap. The signed Metal reducer requires nearest-even rounding, a recognized CPU contraction mode, zero or normal binary32 coordinates and nonzero weights of at least 2⁻²⁵⁶. Unsupported coordinates, unsupported arithmetic modes and Metal resource failures retry the complete CPU histogram. When no bitmap is available, a concentrated bin still orders its list and accumulates each channel serially within the bounded window. ICC conversion, bounds, trilinear preparation, cover and exhaustive application run on the CPU. The solver keeps its ordinary numeric-domain checks. Input-profile decoding, gamut-aimed diffusion and construction, and retained output keep their existing preparation paths.

The separate [forced resident palette path](../execution-map/README.md#forced-resident-palette-path) also runs sampling, binning, initialization and lookup on the device. Its Metal RGB888 configuration can include Ward merging, snap and cover. Metal FP32 admits explicit `-Gforce -Qkmeans:backend=gpu:inittype=pca:binbits=B:iter=N -5hard` with adaptive-grid sampling without solid samples, uniform hard bins with `B` from 4 through 8, up to 32 restarts and 100 primary iterations per restart, 32768 sampled pixels and 256 palette colors. The 7-bit and 8-bit paths sort sample keys and compact occupied bins without a dense histogram. For multiple restarts the first uses the ordinary PCA buckets and later restarts use seeded shifts of the internal bucket boundaries. Metal scores converged centers by weighted SSE and keeps the earliest lowest-scoring candidate before Ward, snap, cover and palette application.

The FP32 resident path requires sRGB working, clustering and output. Final nearest or reversible snap and certified soft or hard cover run after construction and before lookup on the same command. Both cover modes can grow the palette and positional dither strength uses the resulting palette count. Earlier snap hooks and ambiguous snap or cover decisions use staged execution. Both Metal precisions accept `none`, `5bit`, `6bit`, `gridlut`, and `delaunay` with no dither, A-dither, X-dither, or blue noise without gradient correction. Both Metal precisions can append Ward with up to 768 provisional centers and up to 30 post-merge Lloyd passes before lookup. The FP32 route carries weighted color sums through merge replay and keeps the resulting means at native precision. The application uses the final palette and count written on the same command.

FP32 resolves numerically uncertain winners from a bounded list after final completion and uses the staged route if that list overflows. A successful command reads the Metal frame and returns just the completed FP32 palette and index plane. An uncertified linear-sRGB transfer first retries with a bounded set of CPU-rounded values. A retry that cannot complete uses the staged converter. Other declined cases return to staged K-means. The `palette_resident` trace reports the route, uploaded bytes, executed iterations and submission count for each command. With multiple restarts it also reports the completed count, winning restart and first and best SSE.

The Metal and Vulkan solvers use exhaustive nearest-center assignment, deterministic two-stage weighted sums and the same farthest-weighted-residual empty-cluster repair strategy as CPU Lloyd. Each 512-point tile builds ordered membership lists in 14 KiB of threadgroup storage, adds each weighted point once in ascending sample order, and writes one partial sum per center. The second reduction adds tiles in ascending order. Empty repair scans one maximum-residual candidate per tile and refreshes only the consumed donor's tile; equal residuals still select the lowest sample index, including when every residual is zero. It does not allocate a point-by-center distance matrix or require floating-point atomics. Explicit `prune=elkan|yinyang|aabb`, including environment settings, requires CPU iteration under AUTO policy and conflicts with GPU selection under FORCE. The default `prune=auto` permits GPU selection and chooses AABB or Hamerly when CPU iteration starts; `none` and `hamerly` also permit GPU execution, which uses a full center scan. CPU pruning tables are allocated only when CPU iteration actually starts, including fallback and post-Ward polishing. The iteration cap, minimum iteration count, threshold, primary polish count and restart policy remain active. Byte solvers retain bounded half-up rounding of centers; native float coordinates retain signed and extended values.

Residual histogram feedback (`feedback=1`) and active output-grid snap during the quantizer-iteration stage retain CPU execution with `auto`, and return an error with `force` plus `backend=gpu|auto`. These policies are not silently disabled. Snap at other stages does not prevent primary GPU iteration. In particular, final output snap and CPU merge polishing remain independent of this selection.

The current GPU resource and numeric domain is at most 1048576 weighted points and 1024 internal centers, at most 116 primary iterations including polish, finite coordinate magnitudes no greater than 65536, nonnegative weights no greater than 4294967295 with at least one positive weight, and a finite nonnegative threshold no greater than 4294967295.

Positive weights below $2^{-16}$, nonzero coordinate magnitudes below $2^{-24}$, total positive weight divided by the minimum positive weight above $2^{24}$, and positive thresholds below `FLT_MIN` are unsupported. A nonconstant coordinate range smaller than `64 * FLT_EPSILON` times its largest magnitude is rejected to avoid collapsing a narrow cloud at a large offset. The lower bounds keep squared FP32 differences and weighted residuals away from underflow. GPU assignment also rejects a nonzero FP32 difference whose squared distance or positive weighted residual underflows to zero.

Before publication, centers must be finite and lie within the coordinate envelope of samples and seeds, allowing the rounding margin and a relative envelope allowance of 0.0001. Limits apply to the prepared point set and internal center count, which can exceed the requested output palette size when final merging is enabled. Unsupported requests leave the initial centers unchanged; AUTO falls back and FORCE returns an error.

## Numerical and performance expectations

The GPU stores and accumulates FP32 coordinates and weights; the CPU uses double arithmetic. Arithmetic order and precision can change assignments near Voronoi boundaries, convergence and final palette entries. Fixed seeds require repeatability only on the same machine and build, not bit-identical CPU/GPU output. Assignment keeps the previous membership on an exact tie; only a strictly smaller distance switches owners, without an epsilon. The first assignment uses the lowest center index. Equal repair residuals pick the lowest sample index, and equal restart scores retain the earlier restart. More centers than unique colors may leave duplicate centers or empty clusters; finite output and the requested color-count bound are required, not a nonempty cluster for every center. The first use in a process also prepares GPU pipelines, so small images and short-lived CLI invocations can be slower than CPU execution. Compare cold and warm operation separately and measure the complete encoding as well as primary iteration. Point-set size, internal center count and iteration count determine the available work more directly than source image dimensions.

The exact numeric fixtures use representable integer or binary-fraction coordinates and weights whose sums remain exactly representable in FP32. Their assignment margins are large and their expected centroids follow independent weighted-mean calculations, so exact comparisons are justified. The weighted fixture crosses reduction-tile boundaries. Image output is tested separately against the standard `snake_192.png` input at 256 colors and MS-SSIM 0.98, following the [quality measurement policy](../../quality/measurement-policy.md) and [testing guide](../../testing/guide.md).

Image-loss regressions use one native 16 by 16 RGB image and one backend per test, with `(K, iterations, seed)` settings `(16, 4, 1)`, `(64, 12, 7)` and `(64, 24, 42)`. CPU and GPU observations independently compare per-component MSE against frozen references in [`tests/data/palette/kmeans/references.json`](../../../tests/data/palette/kmeans/references.json), with a 0.25% regression margin. The scalar oracle sums the squared distance from each input pixel to its nearest final center in double and divides by three times the pixel count. Each quality test builds one palette and evaluates this loss once; CPU execution is not a runtime reference for GPU execution. The frozen scores are fixture regression anchors calibrated on CPU, Metal and Vulkan, not mathematical optimality or all-input error bounds. Exact numerical fixtures establish correctness separately. Fixed-seed repeat observations build twice on the selected GPU and compare center storage without calculating image loss.

The opt-in AUTO construction floor requires all of `M >= 12288`, `K >= 64`, `I >= 12` and `M * K * I >= 67108864`. `M` is the prepared point count, `K` the internal center count, and `I` the guaranteed minimum iteration count after primary polish and clamping to the resolved cap. The maximum iteration setting alone cannot establish this work: convergence may stop much earlier. AUTO never changes sampling, binning, restart count, pruning or convergence settings.

AUTO additionally requires the process's four GPU pipelines to have been fully initialized. A nonblocking readiness probe returns CPU while initialization is absent or in progress, including under GPU policy FORCE, with trace reason `pipeline-cold`. It neither starts compilation nor waits for another caller to finish it. An explicit `backend=gpu` request can initialize the process cache; an AUTO-only process stays on CPU. No speculative warm-up, persistent disk cache or future-frame prediction is involved.

The following historical calibration uses the original larger measurement fixtures, not the ordinary 16 by 16 regression inputs. Calibration on 2026-11-09 used Mac15,10 (`sysctl -n hw.model`), Apple M3 Max (`sysctl -n machdep.cpu.brand_string`), macOS 27.0.1, and `./build-gpu-kmeans/measure-gpu-kmeans.sh --baseline 422f2b19d --full` (now `tools/measure-gpu-kmeans.sh`). The baseline is `422f2b19d`; the measured optimized kernels are `e9f5cbbaf`. The script preserves raw `KMCAL` and per-iteration timestamps. The table uses only its untraced construction timings, including CPU preprocessing, seed selection, restart scoring and export. CPU uses Hamerly. Each fixture uses all loaded samples with binning disabled, one restart, and `(K, minimum = maximum iterations, seed)` of `(16, 4, 1)`, `(64, 12, 7)` and `(256, 24, 42)`.

| Fixture | M | K | I | CPU ms | Baseline GPU warm ms | GPU first at K ms | GPU warm ms | Relative SSE | Warm AUTO |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| snake | 4096 | 16 | 4 | 1.592 | 2.900 | 99.428 | 4.244 | +1.43899377e-08 | CPU |
| snake | 4096 | 64 | 12 | 3.021 | 5.818 | 7.861 | 4.671 | -4.75370809e-09 | CPU |
| snake | 4096 | 256 | 24 | 14.145 | 13.196 | 11.974 | 12.195 | +1.71708524e-04 | CPU |
| gradient | 12288 | 16 | 4 | 1.641 | 2.218 | 8.230 | 2.980 | +4.23182946e-05 | CPU |
| gradient | 12288 | 64 | 12 | 7.820 | 6.221 | 9.221 | 5.340 | +1.28508501e-05 | CPU |
| gradient | 12288 | 256 | 24 | 35.330 | 21.318 | 21.612 | 19.984 | +2.36142402e-05 | GPU |
| rare | 270000 | 16 | 4 | 29.409 | 84.581 | 32.231 | 22.798 | -9.11548498e-05 | CPU |
| rare | 270000 | 64 | 12 | 115.673 | 555.412 | 84.180 | 85.099 | +7.49274882e-05 | GPU |
| rare | 270000 | 256 | 24 | 477.391 | 4382.464 | 336.713 | 335.109 | -1.80184749e-03 | GPU |

Only the first K=16 call in each fixture process is process-cold; the K=64 and K=256 first-at-K calls already reuse pipelines. The 99.428 ms startup cannot be extrapolated into a measured cold win for large inputs. Cold AUTO therefore always uses CPU. GPU SSE was bit-identical before/after optimization in all nine cases in each of the three trace modes, and repeated output passed the fixed-seed check.

The admission floor excludes K=16 and the small M=4096 cases, including the modest snake K=256 win. The gradient K=64 warm win is also excluded because its first-at-K call (9.221 ms) loses to CPU (7.820 ms). Its work is 9437184, below the chosen conservative power-of-two floor of 67108864; gradient K=256 has 75497472 and passes. The three admitted samples win in both first-at-K and repeated measurements, with warm speedups of 1.768x, 1.359x and 1.425x. These floors interpolate a sparse calibration, not a fitted universal crossover: other chips, input distributions and unmeasured sizes remain unverified. AUTO stays opt-in and the default remains CPU.

For rare K=256, stage tracing of the second GPU call (attempt 6, 24 iterations, 192 empty repairs) localizes the improvement to empty repair. Times are GPU milliseconds summed over dispatches; stage tracing and normal batch tracing are separate runs and must not be added together.

| Phase | Baseline GPU ms | Optimized GPU ms |
| --- | ---: | ---: |
| Assignment | 7.002874 | 7.940874 |
| Tile partial sums | 6.187751 | 9.157289 |
| Center reduction | 3.647793 | 3.627708 |
| Update / repair / convergence | 3959.012041 | 28.029750 |
| Normal batch command, separate run | 4079.743208 | 46.503250 |

The first update alone accounts for 3956.877000 ms before and 26.016833 ms after optimization. The ordered tile reduction preserves addition order; these measurements do not establish a speedup for that phase. Normal batch CPU phases before/after are allocation 0.078/0.068 ms, upload 0.407/0.387 ms, encode 0.060/0.063 ms, submission 0.008/0.009 ms, completion wait 4081.860/47.181 ms, validation 0.378/1.040 ms and publication 0.067/0.083 ms. There is one submission per restart and no per-iteration CPU reduction, convergence check or readback. Optimized CPU seed selection and restart scoring take 146.440 and 69.928 ms in that batch-traced call; the complete untraced construction table is the performance decision boundary.

In stage mode, attempt 6's iteration-17 update has `encode_ms=26.019`, matching iteration 1's 26.017 ms GPU update; attempt 5 similarly has 24.880 versus 24.781 ms. This is consistent with command-buffer acquisition waiting behind the long first update when the queue fills, rather than 25 ms of CPU update arithmetic. The ordinary batch encodes in 0.063 ms. Acquisition is included in the encode timer, so this attribution is an inference from timing and submission order, not a separately timed API call.

A started GPU iteration batch is drained to completion. Result adoption and palette-store publication retain their cancellation/epoch checks; a cancelled or obsolete result cannot become the active palette. LATEST selects from completed snapshots through the existing store. Exact sequence equality across unconstrained CPU/GPU timings is not established: completion order can change which snapshot is available at selection time.

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

| ID | Contract | Owning test |
| --- | --- | --- |
| GK-01 | Weighted signed coordinates and fractional centroids across reduction tiles. | [tests/palette/kmeans/0001_weighted_lloyd.t](../../../tests/palette/kmeans/0001_weighted_lloyd.t) |
| GK-02 | Half-up byte-center rounding. | [tests/palette/kmeans/0002_byte_rounding.t](../../../tests/palette/kmeans/0002_byte_rounding.t) |
| GK-03 | Farthest-residual repair of an empty cluster. | [tests/palette/kmeans/0003_empty_cluster.t](../../../tests/palette/kmeans/0003_empty_cluster.t) |
| GK-04 | Minimum iteration count despite zero movement. | [tests/palette/kmeans/0004_iteration_floor.t](../../../tests/palette/kmeans/0004_iteration_floor.t) |
| GK-05 | Unsupported numeric input leaves centers and iteration output unchanged. | [tests/palette/kmeans/0005_range_fallback_atomicity.t](../../../tests/palette/kmeans/0005_range_fallback_atomicity.t) |
| GK-06 | Invalid backend syntax leaves the previously accepted option intact. | [tests/palette/kmeans/0006_option_atomicity.t](../../../tests/palette/kmeans/0006_option_atomicity.t) |
| GK-07 | An ordinary k-means request executes CPU by default. | [tests/palette/kmeans/0007_default_cpu.t](../../../tests/palette/kmeans/0007_default_cpu.t) |
| GK-08 | Explicit CPU selection overrides a GPU environment setting. | [tests/palette/kmeans/0008_cli_precedence.t](../../../tests/palette/kmeans/0008_cli_precedence.t) |
| GK-09 | AUTO executes an opted-in GPU iteration even below the palette-apply threshold. | [tests/palette/kmeans/0009_gpu_dispatch.t](../../../tests/palette/kmeans/0009_gpu_dispatch.t) |
| GK-10 | Residual feedback retains CPU execution. | [tests/palette/kmeans/0010_feedback_fallback.t](../../../tests/palette/kmeans/0010_feedback_fallback.t) |
| GK-11 | Active iteration snap retains CPU execution. | [tests/palette/kmeans/0011_snap_fallback.t](../../../tests/palette/kmeans/0011_snap_fallback.t) |
| GK-12 | An unavailable GPU device retains CPU execution. | [tests/palette/kmeans/0012_platform_fallback.t](../../../tests/palette/kmeans/0012_platform_fallback.t) |
| GK-14 | Convergence state is isolated between requests. | [tests/palette/kmeans/0014_request_isolation.t](../../../tests/palette/kmeans/0014_request_isolation.t) |
| GK-15 | Native float Oklab palette generation executes the selected GPU backend. | [tests/palette/kmeans/0015_native_float_dispatch.t](../../../tests/palette/kmeans/0015_native_float_dispatch.t) |
| GK-16 | Compact and environment backend settings reach the same stored option and image output. | [tests/cli/quantizer-options/0152_quantize_kmeans_backend_image_regression.t](../../../tests/cli/quantizer-options/0152_quantize_kmeans_backend_image_regression.t) |
| GK-17 | CLI OFF vetoes the GPU backend and a FORCE environment default. | [tests/palette/kmeans/0016_policy_off.t](../../../tests/palette/kmeans/0016_policy_off.t) |
| GK-18 | FORCE rejects feedback without a byte median-cut fallback. | [tests/palette/kmeans/0017_force_feedback.t](../../../tests/palette/kmeans/0017_force_feedback.t) |
| GK-19 | FORCE rejects an unavailable GPU without a byte median-cut fallback. | [tests/palette/kmeans/0018_force_platform.t](../../../tests/palette/kmeans/0018_force_platform.t) |
| GK-20 | FORCE executes a supported GPU construction and application. | [tests/palette/kmeans/0019_force_dispatch.t](../../../tests/palette/kmeans/0019_force_dispatch.t) |
| GK-21 | The default OFF policy vetoes an explicit GPU backend. | [tests/palette/kmeans/0020_policy_default_off.t](../../../tests/palette/kmeans/0020_policy_default_off.t) |
| GK-22 | An AUTO environment default enables the GPU backend. | [tests/palette/kmeans/0021_policy_env_auto.t](../../../tests/palette/kmeans/0021_policy_env_auto.t) |
| GK-23 | FORCE leaves an explicitly selected CPU k-means backend on CPU. | [tests/palette/kmeans/0022_force_cpu_backend.t](../../../tests/palette/kmeans/0022_force_cpu_backend.t) |
| GK-24 | FORCE rejects active quantizer-iteration snap. | [tests/palette/kmeans/0023_force_iteration_snap.t](../../../tests/palette/kmeans/0023_force_iteration_snap.t) |
| GK-0047 | Plain assignment keeps the previous owner on an exact tie. | [tests/palette/kmeans/0047_plain_ties.t](../../../tests/palette/kmeans/0047_plain_ties.t) |
| GK-0048 | Hamerly assignment keeps the previous owner on an exact tie. | [tests/palette/kmeans/0048_hamerly_ties.t](../../../tests/palette/kmeans/0048_hamerly_ties.t) |
| GK-0049 | Elkan assignment keeps the previous owner on an exact tie. | [tests/palette/kmeans/0049_elkan_ties.t](../../../tests/palette/kmeans/0049_elkan_ties.t) |
| GK-0050 | Yinyang assignment keeps the previous owner on an exact tie. | [tests/palette/kmeans/0050_yinyang_ties.t](../../../tests/palette/kmeans/0050_yinyang_ties.t) |
| GK-0051 | GPU iteration keeps the previous owner after a center update creates a tie. | [tests/palette/kmeans/0051_gpu_ties.t](../../../tests/palette/kmeans/0051_gpu_ties.t) |
| GK-0052 | Tiny coordinates are rejected without modifying caller outputs. | [tests/palette/kmeans/0052_tiny_coordinate.t](../../../tests/palette/kmeans/0052_tiny_coordinate.t) |
| GK-0053 | Tiny positive weights are rejected without modifying caller outputs. | [tests/palette/kmeans/0053_tiny_weight.t](../../../tests/palette/kmeans/0053_tiny_weight.t) |
| GK-0054 | A narrow cloud at a large offset is rejected atomically. | [tests/palette/kmeans/0054_narrow_range.t](../../../tests/palette/kmeans/0054_narrow_range.t) |
| GK-0055 | An all-zero-weight request is rejected atomically. | [tests/palette/kmeans/0055_zero_weights.t](../../../tests/palette/kmeans/0055_zero_weights.t) |
| GK-0056 | Excessive total-to-minimum weight ratio is rejected atomically. | [tests/palette/kmeans/0056_weight_condition.t](../../../tests/palette/kmeans/0056_weight_condition.t) |
| GK-0057 | Zero residuals and duplicate centers remain finite. | [tests/palette/kmeans/0057_zero_residual.t](../../../tests/palette/kmeans/0057_zero_residual.t) |
| GK-0058 | Zero-weight members do not corrupt GPU reduction or repair. | [tests/palette/kmeans/0058_zero_weight_members.t](../../../tests/palette/kmeans/0058_zero_weight_members.t) |
| GK-0059 | More centers than unique colors and many empty clusters remain bounded. | [tests/palette/kmeans/0059_many_empty.t](../../../tests/palette/kmeans/0059_many_empty.t) |
| GK-0060 | Injected GPU initialization failure falls back and a later request recovers. | [tests/palette/kmeans/0060_init_auto_recovery.t](../../../tests/palette/kmeans/0060_init_auto_recovery.t) |
| GK-0061 | FORCE rejects injected initialization failure and a later request recovers. | [tests/palette/kmeans/0061_init_force_recovery.t](../../../tests/palette/kmeans/0061_init_force_recovery.t) |
| GK-0062 | Partial buffer allocation failure falls back atomically and recovers. | [tests/palette/kmeans/0062_buffer_auto_recovery.t](../../../tests/palette/kmeans/0062_buffer_auto_recovery.t) |
| GK-0063 | FORCE rejects partial buffer allocation failure and recovers. | [tests/palette/kmeans/0063_buffer_force_recovery.t](../../../tests/palette/kmeans/0063_buffer_force_recovery.t) |
| GK-0064 | A completed command whose result is rejected falls back atomically. | [tests/palette/kmeans/0064_command_auto_recovery.t](../../../tests/palette/kmeans/0064_command_auto_recovery.t) |
| GK-0065 | FORCE rejects an injected command failure and recovers. | [tests/palette/kmeans/0065_command_force_recovery.t](../../../tests/palette/kmeans/0065_command_force_recovery.t) |
| GK-0066 | Mixed CPU/GPU restarts preserve the seeded CPU result. | [tests/palette/kmeans/0066_mixed_restarts.t](../../../tests/palette/kmeans/0066_mixed_restarts.t) |
| GK-0067 | AUTO admission respects each M/K/I floor and the product boundary. | [tests/palette/kmeans/0067_workload_boundary.t](../../../tests/palette/kmeans/0067_workload_boundary.t) |
| GK-0068 | Snake CPU and GPU image MSE independently stays within its frozen fixture regression ceiling. | [tests/palette/kmeans/0068_snake_gpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0068_snake_gpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0112_snake_cpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0112_snake_cpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0092_snake_gpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0092_snake_gpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0113_snake_cpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0113_snake_cpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0094_snake_gpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0094_snake_gpu_mse_k64_i24_s42.t), [tests/palette/kmeans/0114_snake_cpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0114_snake_cpu_mse_k64_i24_s42.t) |
| GKR-0068 | Snake GPU center arrays repeat exactly for each fixed seed and iteration limit. | [tests/palette/kmeans/0091_snake_repeat_k16_i4_s1.t](../../../tests/palette/kmeans/0091_snake_repeat_k16_i4_s1.t), [tests/palette/kmeans/0093_snake_repeat_k64_i12_s7.t](../../../tests/palette/kmeans/0093_snake_repeat_k64_i12_s7.t), [tests/palette/kmeans/0095_snake_repeat_k64_i24_s42.t](../../../tests/palette/kmeans/0095_snake_repeat_k64_i24_s42.t) |
| GK-0069 | Gradient CPU and GPU image MSE independently stays within its frozen fixture regression ceiling. | [tests/palette/kmeans/0069_gradient_gpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0069_gradient_gpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0106_gradient_cpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0106_gradient_cpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0097_gradient_gpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0097_gradient_gpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0108_gradient_cpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0108_gradient_cpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0099_gradient_gpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0099_gradient_gpu_mse_k64_i24_s42.t), [tests/palette/kmeans/0109_gradient_cpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0109_gradient_cpu_mse_k64_i24_s42.t) |
| GKR-0069 | Gradient GPU center arrays repeat exactly for each fixed seed and iteration limit. | [tests/palette/kmeans/0096_gradient_repeat_k16_i4_s1.t](../../../tests/palette/kmeans/0096_gradient_repeat_k16_i4_s1.t), [tests/palette/kmeans/0098_gradient_repeat_k64_i12_s7.t](../../../tests/palette/kmeans/0098_gradient_repeat_k64_i12_s7.t), [tests/palette/kmeans/0100_gradient_repeat_k64_i24_s42.t](../../../tests/palette/kmeans/0100_gradient_repeat_k64_i24_s42.t) |
| GK-0070 | Rare-color CPU and GPU image MSE independently stays within its frozen fixture regression ceiling. | [tests/palette/kmeans/0070_rare_gpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0070_rare_gpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0107_rare_cpu_mse_k16_i4_s1.t](../../../tests/palette/kmeans/0107_rare_cpu_mse_k16_i4_s1.t), [tests/palette/kmeans/0102_rare_gpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0102_rare_gpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0110_rare_cpu_mse_k64_i12_s7.t](../../../tests/palette/kmeans/0110_rare_cpu_mse_k64_i12_s7.t), [tests/palette/kmeans/0104_rare_gpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0104_rare_gpu_mse_k64_i24_s42.t), [tests/palette/kmeans/0111_rare_cpu_mse_k64_i24_s42.t](../../../tests/palette/kmeans/0111_rare_cpu_mse_k64_i24_s42.t) |
| GKR-0070 | Rare-color GPU center arrays repeat exactly for each fixed seed and iteration limit. | [tests/palette/kmeans/0101_rare_repeat_k16_i4_s1.t](../../../tests/palette/kmeans/0101_rare_repeat_k16_i4_s1.t), [tests/palette/kmeans/0103_rare_repeat_k64_i12_s7.t](../../../tests/palette/kmeans/0103_rare_repeat_k64_i12_s7.t), [tests/palette/kmeans/0105_rare_repeat_k64_i24_s42.t](../../../tests/palette/kmeans/0105_rare_repeat_k64_i24_s42.t) |
| GK-0071 | A small AUTO workload stays on CPU and reports its selection reason. | [tests/palette/kmeans/0071_auto_small.t](../../../tests/palette/kmeans/0071_auto_small.t) |
| GK-0072 | The backend environment setting accepts AUTO. | [tests/palette/kmeans/0072_auto_environment.t](../../../tests/palette/kmeans/0072_auto_environment.t) |
| GK-0073 | GPU policy OFF vetoes AUTO backend selection. | [tests/palette/kmeans/0073_auto_policy_off.t](../../../tests/palette/kmeans/0073_auto_policy_off.t) |
| GK-0074 | Explicit Elkan uses CPU under AUTO GPU policy. | [tests/palette/kmeans/0074_elkan_auto.t](../../../tests/palette/kmeans/0074_elkan_auto.t) |
| GK-0075 | Explicit Yinyang uses CPU under AUTO GPU policy. | [tests/palette/kmeans/0075_yinyang_auto.t](../../../tests/palette/kmeans/0075_yinyang_auto.t) |
| GK-0076 | FORCE rejects explicit Elkan with GPU backend selection. | [tests/palette/kmeans/0076_elkan_force.t](../../../tests/palette/kmeans/0076_elkan_force.t) |
| GK-0077 | FORCE rejects explicit Yinyang with AUTO backend selection. | [tests/palette/kmeans/0077_yinyang_force.t](../../../tests/palette/kmeans/0077_yinyang_force.t) |
| GK-0078 | FORCE plus AUTO backend rejects feedback without changing settings. | [tests/palette/kmeans/0078_auto_force_feedback.t](../../../tests/palette/kmeans/0078_auto_force_feedback.t) |
| GK-0079 | Named output retains native CPU application with GPU construction enabled. | [tests/palette/kmeans/0079_named_application.t](../../../tests/palette/kmeans/0079_named_application.t) |
| GK-0080 | Native float output retains CPU application with GPU construction enabled. | [tests/palette/kmeans/0080_float_application.t](../../../tests/palette/kmeans/0080_float_application.t) |
| GK-0081 | An explicit AUTO suboption overrides a GPU backend environment setting. | [tests/palette/kmeans/0081_auto_cli_precedence.t](../../../tests/palette/kmeans/0081_auto_cli_precedence.t) |
| GK-0082 | Unsafe native coordinates fall back to the identical CPU result. | [tests/palette/kmeans/0082_numeric_auto_fallback.t](../../../tests/palette/kmeans/0082_numeric_auto_fallback.t) |
| GK-0083 | FORCE rejects unsafe native coordinates without publishing a result. | [tests/palette/kmeans/0083_numeric_force_rejection.t](../../../tests/palette/kmeans/0083_numeric_force_rejection.t) |
| GK-0084 | Completed GPU palettes retain the controlled LATEST selection frontier. | [tests/palette/kmeans/0084_gpu_latest_frontier.t](../../../tests/palette/kmeans/0084_gpu_latest_frontier.t) |
| GK-0085 | Cancelled or obsolete GPU results cannot be published by the palette store. | [tests/palette/kmeans/0085_gpu_cancel_publication.t](../../../tests/palette/kmeans/0085_gpu_cancel_publication.t) |
| GK-0086 | Empty repair retains sample-index ties across tile boundaries and repeatedly selected zero residuals. | [tests/palette/kmeans/0086_repair_tile_ties.t](../../../tests/palette/kmeans/0086_repair_tile_ties.t) |
| GK-0087 | Reduction handles 1024 centers, sparse tiles, signed samples and a partial final tile. | [tests/palette/kmeans/0087_wide_tile_reduction.t](../../../tests/palette/kmeans/0087_wide_tile_reduction.t) |
| GK-0088 | A cold AUTO request stays on CPU under FORCE and leaves pipelines uninitialized. | [tests/palette/kmeans/0088_auto_cold.t](../../../tests/palette/kmeans/0088_auto_cold.t) |
| GK-0089 | An eligible AUTO request executes the selected GPU backend after explicit pipeline initialization. | [tests/palette/kmeans/0089_auto_warm.t](../../../tests/palette/kmeans/0089_auto_warm.t) |
| GK-0090 | A high iteration cap with a low minimum stays on CPU, including with warm pipelines. | [tests/palette/kmeans/0090_auto_minimum.t](../../../tests/palette/kmeans/0090_auto_minimum.t) |
| GK-0148 | The staged Metal Q10 soft histogram preserves the CPU FP64 objective and SIXEL output. | [tests/palette/kmeans/0148_metal_staged_soft_bins_exact.t](../../../tests/palette/kmeans/0148_metal_staged_soft_bins_exact.t) |
| GK-0149 | Sparse Metal 7-bit soft bins preserve the CPU FP64 objective and SIXEL output. | [tests/palette/kmeans/0149_metal_staged_7bit_soft_bins_exact.t](../../../tests/palette/kmeans/0149_metal_staged_7bit_soft_bins_exact.t) |
| GK-0150 | Sparse Metal 8-bit soft bins preserve the CPU FP64 objective and SIXEL output. | [tests/palette/kmeans/0150_metal_staged_8bit_soft_bins_exact.t](../../../tests/palette/kmeans/0150_metal_staged_8bit_soft_bins_exact.t) |
| GK-0151 | For normalized RGB888 at 4 through 8 bits, every Metal-assisted bin matches the CPU table order, weight and FP64 moments. | [tests/palette/kmeans/0151_metal_staged_q31_soft_moments.t](../../../tests/palette/kmeans/0151_metal_staged_q31_soft_moments.t) |
| GK-0152 | A normalized RGB888 encode with a mixed-color run crossing the Metal continuation boundary preserves the CPU FP64 objective and SIXEL output. | [tests/palette/kmeans/0152_metal_staged_q31_soft_sixel.t](../../../tests/palette/kmeans/0152_metal_staged_q31_soft_sixel.t) |
| GK-0153 | An 8-bit Q31 histogram above the original sample and conservative CPU allocation bounds preserves the FP64 objective and SIXEL output. | [tests/palette/kmeans/0153_metal_staged_large_q31_soft_sixel.t](../../../tests/palette/kmeans/0153_metal_staged_large_q31_soft_sixel.t) |
| GK-0154 | An 8-bit Q31 histogram matches every CPU weight, moment and slot across nine Metal input batches. | [tests/palette/kmeans/0154_metal_staged_batched_q31_soft_moments.t](../../../tests/palette/kmeans/0154_metal_staged_batched_q31_soft_moments.t) |
| GK-0155 | A Full HD 8-bit Q31 histogram matches every CPU weight, FP64 moment and slot across 32 Metal input batches. | [tests/palette/kmeans/0155_metal_staged_full_hd_q31_soft_moments.t](../../../tests/palette/kmeans/0155_metal_staged_full_hd_q31_soft_moments.t) |
| GK-0156 | A 4K UHD 8-bit Q31 histogram sourced from packed FP32 matches every CPU weight, FP64 moment and slot across 127 Metal input batches. | [tests/palette/kmeans/0156_metal_staged_4k_q31_soft_moments.t](../../../tests/palette/kmeans/0156_metal_staged_4k_q31_soft_moments.t) |
| GK-0157 | A 4K UHD encode above the FP64 copy allocation limit preserves the FP64 objective and SIXEL bytes when staged soft binning uses Metal. | [tests/palette/kmeans/0157_metal_staged_4k_q31_soft_sixel.t](../../../tests/palette/kmeans/0157_metal_staged_4k_q31_soft_sixel.t) |
| GK-0158 | An 8K UHD 8-bit Q31 histogram matches every CPU weight, FP64 moment and slot across 507 Metal input batches. | [tests/palette/kmeans/0158_metal_staged_8k_q31_soft_moments.t](../../../tests/palette/kmeans/0158_metal_staged_8k_q31_soft_moments.t) |
| GK-0159 | An 8K UHD encode above the ordinary FP32 frame limit preserves the CPU FP64 objective and SIXEL bytes when staged soft binning uses Metal. | [tests/palette/kmeans/0159_metal_staged_8k_q31_soft_sixel.t](../../../tests/palette/kmeans/0159_metal_staged_8k_q31_soft_sixel.t) |
| GK-0160 | An 8K UHD soft K-means encode with exhaustive lookup reads the shared FP32 frame without copying and matches the CPU reference objective and SIXEL bytes. | [tests/palette/kmeans/0160_metal_staged_8k_q31_soft_lookup_none.t](../../../tests/palette/kmeans/0160_metal_staged_8k_q31_soft_lookup_none.t) |
| GK-0161 | An 8K UHD soft K-means encode with exhaustive lookup and FS uses two FP32 working rows per band and matches the CPU-stage reference objective and SIXEL bytes. | [tests/palette/kmeans/0161_metal_staged_8k_q31_soft_lookup_none_fs.t](../../../tests/palette/kmeans/0161_metal_staged_8k_q31_soft_lookup_none_fs.t) |
| GK-0162 | An 8K UHD soft K-means encode with exhaustive lookup and Atkinson uses three FP32 working rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0162_metal_staged_8k_q31_soft_lookup_none_atkinson.t](../../../tests/palette/kmeans/0162_metal_staged_8k_q31_soft_lookup_none_atkinson.t) |
| GK-0163 | An 8K UHD soft K-means encode with exhaustive lookup and Jarvis–Judice–Ninke uses three FP32 working rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0163_metal_staged_8k_q31_soft_lookup_none_jajuni.t](../../../tests/palette/kmeans/0163_metal_staged_8k_q31_soft_lookup_none_jajuni.t) |
| GK-0164 | An 8K UHD soft K-means encode with exhaustive lookup and Stucki uses three FP32 working rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0164_metal_staged_8k_q31_soft_lookup_none_stucki.t](../../../tests/palette/kmeans/0164_metal_staged_8k_q31_soft_lookup_none_stucki.t) |
| GK-0165 | An 8K UHD soft K-means encode with exhaustive lookup and Burkes uses two FP32 working rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0165_metal_staged_8k_q31_soft_lookup_none_burkes.t](../../../tests/palette/kmeans/0165_metal_staged_8k_q31_soft_lookup_none_burkes.t) |
| GK-0166 | 8K exhaustive lookup with Sierra variant 1 borrows the FP32 frame with two FP32 rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0166_metal_staged_8k_q31_soft_lookup_none_sierra1.t](../../../tests/palette/kmeans/0166_metal_staged_8k_q31_soft_lookup_none_sierra1.t) |
| GK-0167 | 8K exhaustive lookup with Sierra variant 2 borrows the FP32 frame with two FP32 rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0167_metal_staged_8k_q31_soft_lookup_none_sierra2.t](../../../tests/palette/kmeans/0167_metal_staged_8k_q31_soft_lookup_none_sierra2.t) |
| GK-0168 | 8K exhaustive lookup with Sierra variant 3 borrows the FP32 frame with three FP32 rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0168_metal_staged_8k_q31_soft_lookup_none_sierra3.t](../../../tests/palette/kmeans/0168_metal_staged_8k_q31_soft_lookup_none_sierra3.t) |
| GK-0169 | 8K exhaustive lookup with LSO2 borrows the FP32 frame with three FP32 rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0169_metal_staged_8k_q31_soft_lookup_none_lso2.t](../../../tests/palette/kmeans/0169_metal_staged_8k_q31_soft_lookup_none_lso2.t) |
| GK-0170 | 8K exhaustive lookup with A-dither borrows the FP32 frame with zero diffusion rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0170_metal_staged_8k_q31_soft_lookup_none_a_dither.t](../../../tests/palette/kmeans/0170_metal_staged_8k_q31_soft_lookup_none_a_dither.t) |
| GK-0171 | 8K exhaustive lookup with X-dither borrows the FP32 frame with zero diffusion rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0171_metal_staged_8k_q31_soft_lookup_none_x_dither.t](../../../tests/palette/kmeans/0171_metal_staged_8k_q31_soft_lookup_none_x_dither.t) |
| GK-0172 | 8K exhaustive lookup with gradient-modulated blue noise borrows the FP32 frame with zero diffusion rows per band and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0172_metal_staged_8k_q31_soft_lookup_none_bluenoise.t](../../../tests/palette/kmeans/0172_metal_staged_8k_q31_soft_lookup_none_bluenoise.t) |
| GK-0173 | An 8K masked soft K-means encode with exhaustive FS lookup borrows the FP32 frame, bins only visible samples and matches the CPU-stage objective and SIXEL bytes with omission. | [tests/palette/kmeans/0173_metal_staged_8k_q31_soft_lookup_none_masked_fs.t](../../../tests/palette/kmeans/0173_metal_staged_8k_q31_soft_lookup_none_masked_fs.t) |
| GK-0174 | An 8K masked soft K-means encode with exhaustive FS lookup and explicit soft cover borrows the FP32 frame and matches the CPU-stage objective and SIXEL bytes. | [tests/palette/kmeans/0174_metal_staged_8k_q31_soft_lookup_none_masked_cover.t](../../../tests/palette/kmeans/0174_metal_staged_8k_q31_soft_lookup_none_masked_cover.t) |
| GK-0175 | An 8K masked soft K-means encode with working ICC, exhaustive FS lookup and explicit soft cover matches the FP64 objective and SIXEL bytes across stage profiles using the shared FP32 frame. | [tests/palette/kmeans/0175_metal_staged_8k_soft_lookup_none_masked_icc.t](../../../tests/palette/kmeans/0175_metal_staged_8k_soft_lookup_none_masked_icc.t) |
| GK-0176 | Sparse soft bins preserve every FP64 moment and reference slot through physical table growth. | [tests/palette/kmeans/0176_sparse_soft_bin_reference_slots.t](../../../tests/palette/kmeans/0176_sparse_soft_bin_reference_slots.t) |
| GK-0177 | An expanded 7-bit ICC grid uses sparse Metal bins and preserves masked 8K soft cover and exhaustive FS output. | [tests/palette/kmeans/0177_staged_8k_expanded_icc_soft_7bit.t](../../../tests/palette/kmeans/0177_staged_8k_expanded_icc_soft_7bit.t) |
| GK-0178 | An expanded 8-bit ICC grid uses sparse Metal bins and preserves masked 8K soft cover and exhaustive FS output. | [tests/palette/kmeans/0178_staged_8k_expanded_icc_soft_8bit.t](../../../tests/palette/kmeans/0178_staged_8k_expanded_icc_soft_8bit.t) |
| GK-0179 | Signed Metal ICC moments and reference slots match the CPU across window boundaries, cancellation, and table growth. | [tests/palette/kmeans/0179_metal_icc_soft_signed_moments.t](../../../tests/palette/kmeans/0179_metal_icc_soft_signed_moments.t) |
| GK-0180 | Interleaved and high-color ICC samples use five bounded Metal windows at each depth, including one hash window, and reproduce CPU moments and slots. | [tests/palette/kmeans/0180_metal_icc_interleaved_moments.t](../../../tests/palette/kmeans/0180_metal_icc_interleaved_moments.t) |
| GK-0181 | Concentrated ICC bins use local merges in two hash windows at both depths and match the CPU FP64 moments and slots. | [tests/palette/kmeans/0181_metal_icc_selective_moments.t](../../../tests/palette/kmeans/0181_metal_icc_selective_moments.t) |
| GK-0182 | Concentrated 7-bit ICC bins use ordinal bitmaps in two hash windows and match CPU FP64 moments and slots across mixed signs and windows. | [tests/palette/kmeans/0182_metal_icc_concentrated_moments.t](../../../tests/palette/kmeans/0182_metal_icc_concentrated_moments.t) |
| GK-0183 | Two 7-bit hash windows with 240 long bin lists each reuse four bitmap pages per window and preserve every CPU FP64 moment and slot. | [tests/palette/kmeans/0183_metal_icc_bitmap_pages.t](../../../tests/palette/kmeans/0183_metal_icc_bitmap_pages.t) |
| GK-0184 | The 7-bit hash processes the dense lists in a 12288-record tail, retains eight shorter local merges, and reproduces CPU moments and slots. | [tests/palette/kmeans/0184_metal_icc_short_bitmap_tail.t](../../../tests/palette/kmeans/0184_metal_icc_short_bitmap_tail.t) |
| GK-0185 | The 7-bit compact path preserves CPU FP64 moments and slots for lists of about 534 contributions, including a bin reached by two different corners. | [tests/palette/kmeans/0185_metal_icc_compact_short_lists.t](../../../tests/palette/kmeans/0185_metal_icc_compact_short_lists.t) |
| GK-0187 | Staged Vulkan Lloyd iteration feeds the native OKLab phase solver under force. | [tests/palette/kmeans/0187_vulkan_float32_lloyd_apply.t](../../../tests/palette/kmeans/0187_vulkan_float32_lloyd_apply.t) |

### Quality regression tests

| ID | Contract | Owning test |
| --- | --- | --- |
| GK-13 | An observed GPU execution meets MS-SSIM 0.98 at 256 colors. | [tests/palette/kmeans/0013_gpu_quality.t](../../../tests/palette/kmeans/0013_gpu_quality.t) |

### Coverage boundary

GPU-specific tests skip only when a GPU device is unavailable, and fail when an available device cannot execute the implementation. Platform fallback is exercised separately by a build or machine without a GPU backend. The fixtures establish their stated contracts, not bitwise agreement with CPU arithmetic on arbitrary images or universal GPU speedups. Initialization, buffer-allocation and command failures are injected separately, with AUTO seed-preserving fallback, FORCE failure, recovery and mixed CPU/GPU restarts. Device-dependent cases skip when the selected GPU is unavailable. The measured SSE and performance scope is the Mac15,10 calibration above. The warm AUTO dispatch test needs an actual GPU device; cold selection, minimum-work selection and pure workload boundaries also run without one. Playback sequence equality under changed completion timing remains unverified.
