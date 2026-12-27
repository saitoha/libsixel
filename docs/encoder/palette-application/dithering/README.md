# Dithering

## Purpose

A finite palette cannot represent every input color. Dithering controls how the resulting quantization error is distributed across pixels or animation frames. [Dithering, step by step](../../../tutorial/dithering/README.md) is a tutorial in which you write the basic methods yourself. Dithering operates while a completed palette is applied:

```text
pixels + palette -> dither adjustment -> palette lookup -> indexed pixels
```

It answers **how should representation error be shaped**. It does not build the palette, and it does not define the data structure used to search that palette.

## CLI surface

`img2sixel` selects a method with:

```text
-d METHOD
--diffusion=METHOD
```

The option retains the historical name `diffusion`, although some available
methods are ordered or positionally stable dithers rather than error-diffusion
kernels. The current base methods are:

- `auto` selects the normal automatic method;
- `none` maps the original pixel without diffusing error;
- `fs`, `atkinson`, `jajuni`, `stucki`, `burkes`, `sierra`, and `lso2` diffuse
  error to later pixels;
- each of those error-diffusion methods also has its own GPU component that solves it in four spatial phases when the GPU policy admits an RGB8 gamma image: [`lso2`](lso2-gpu.md), [`fs`](fs-gpu.md), [`atkinson`](atkinson-gpu.md), [`jajuni`](jajuni-gpu.md), [`stucki`](stucki-gpu.md), [`burkes`](burkes-gpu.md) and the `sierra` variants [1](sierra1-gpu.md), [2](sierra2-gpu.md) and [3](sierra3-gpu.md);
- `a_dither`, `x_dither`, and `bluenoise` use positionally stable
  perturbations.

The byte GPU components use `dither/<method>.<backend>.8bit` class IDs for Metal, Vulkan, and WebGPU. Vulkan provides synchronous dense RGBFLOAT32 components `dither/none.vulkan.float32`, `dither/a_dither.vulkan.float32`, `dither/x_dither.vulkan.float32`, and `dither/bluenoise.vulkan.float32` with exhaustive lookup. The Vulkan FP32 diffusion shader handles FS, Atkinson, Jajuni, Stucki, Burkes, Sierra 1–3 and LSO2. It initializes residuals from the original samples and exchanges residuals between four spatial phases twice. Each sender uses its own row direction. The factory provides synchronous dense Metal RGBFLOAT32 components as `dither/none.metal.float32`, `dither/a_dither.metal.float32`, `dither/x_dither.metal.float32`, `dither/bluenoise.metal.float32`, and separate `dither/<method>.metal.float32` classes for `fs`, `atkinson`, `jajuni`, `stucki`, `burkes`, `sierra1`, `sierra2`, `sierra3`, and `lso2`. Each uses exhaustive lookup. The Metal FP32 diffusion classes use the same spatial phase order as their byte GPU counterparts and keep the source, palette, and error in float32. The byte GPU components own their query code, configuration and prepared-plan lifetime. Like the GPU error-diffusion components, they implement `IGPUDitherPreparer` and `IGPUDitherPlan`; PaletteApply owns output validation and row publication. Native runtime code composes and executes supplied dither and lookup programs without a dither-mode branch. Compiled-code identity includes both programs, while lookup tables retain their lookup-specific ownership. Reconfiguring a preparer or dispatching another dither does not change an existing plan. Gradient-modulated blue noise continues through the synchronous source-map adapter.

The [dither clamp policy](../clamp-policy.md) controls signed error-feedback headroom independently of the selected kernel. With `-U ...:diffusion=aim`, the residual is measured against the [gamut aim](../../output/gamut-mapping.md#gamut-aims-for-diffusion-and-clustering), the color the receiver shows, instead of the source.

Methods have suboptions for concerns such as scan order, kernel variants,
and strength. Use `img2sixel -H` or the
[`img2sixel(1)` manual](../../../../converters/img2sixel.1) as the detailed option
reference. The policy chapters below explain the algorithms rather than
repeating that option inventory. As starting points, use `auto` for the normal
compatibility rule, `none` for an undithered control, and `bluenoise` when a
stateless low-overhead spatial method is worth testing.
The checked-in one-image sweep is evidence about those exact commands, not a
universal ranking.

`-U display-p3` accepts `none`, the CPU spatial error-diffusion methods below, and `auto`. There, and on the ordinary sRGB float path that uses the same preparation, these kernels compute their residual against the unrounded working palette; integer output codes are cached separately; see [Output color space](../../output/output-colorspace.md#display-p3-selected-cpu-float-path).

## Mathematical model

Let `x[p]` be the source color at pixel `p`, `b[p]` a position-dependent
bias, and `e[p]` error accumulated from already processed pixels. A broad model of palette application is:

```text
y[p] = x[p] + b[p] + e[p]
i[p] = nearest_palette_index(y[p])
r[p] = y[p] - palette[i[p]]
```

The dither method defines `b[p]`, how `e[p]` is formed, and whether some
fraction of residual `r[p]` is sent to future samples. The lookup policy
implements `nearest_palette_index`. This separation is important: a dither
method shapes the spatial spectrum of quantization error, while
lookup solves the nearest-neighbor problem for the current candidate.

For a causal error-diffusion kernel with downstream offsets `delta` and
coefficients `a[delta]`:

```text
e[p + delta] += a[delta] * r[p]
```

The diagrams below show a left-to-right raster scan. `*` is the pixel being
quantized, numbers are coefficient numerators, and the caption gives the
common denominator. A serpentine scan mirrors the stencil on alternate rows.
At an image boundary, libsixel omits out-of-range taps instead of renormalizing
the remaining weights. Consequently, the stated coefficient sum describes an
interior pixel, not an edge pixel.

## Byte spatial diffusion

FS, Atkinson, Jarvis--Judice--Ninke, Stucki, Burkes and Sierra keep the source byte image immutable. Each application owns an int32 ring of the current row and one or two future rows. Carry units are 1/16 for FS, 1/8 for Atkinson, 1/48 for Jarvis--Judice--Ninke, 1/42 for Stucki, 1/32 for Burkes and Sierra 3, 1/4 for Sierra 1, and 1/16 for Sierra 2. Perturbed FS uses 1/(16×256). Burkes doubles its displayed numerator and denominator to use the 1/32 storage unit.

Each incoming tap adds the integer residual times its numerator without division or saturation. Integer sums are independent of contribution order as long as dependency scheduling and race-free ownership are preserved. A ring is allocated once per band; allocation failure returns `SIXEL_BAD_ALLOCATION`, with no alternate rendering fallback.

Before lookup, a correction whose RGB Euclidean length is strictly below `deadzone` is discarded. The unit is one byte RGB level; `-d fs:deadzone=5` and `-d fs:D5` are equivalent. The default is 5, 0 disables it, and nonnegative finite decimal values are accepted. `SIXEL_DITHER_DEADZONE` supplies the environment default; explicit CLI suboptions win. The suboption belongs to `auto` and these spatial families. `auto` receives the same default after resolving to FS or Atkinson. Float32 keeps its existing behavior without a deadzone; no float default changes with this setting.

The [clamp policy](../clamp-policy.md) then limits the combined correction once per pixel. Default `auto` selects `soft:threshold=1.01`: the largest common RGB ratio puts the candidate inside the denominator-dependent bounds defined by the [byte clamp numeric contract](../clamp-policy.md#byte-carry-arithmetic), preserving correction direction before rounding. A correction already inside the bounds has scale 1 without a boundary-ratio division. Candidates round to the nearest integer with exact half ties to even, symmetrically for positive and negative values. Lookup receives a 0–255 projection; diffusion uses the rounded candidate before projection minus the selected palette color. `hard` clips channels independently before rounding. `none` permits accumulated error to grow; int32 overflow returns `SIXEL_BAD_INPUT` instead of wrapping.

Default soft clamping bounds the residual by 258 levels. Fixed incoming numerator sums are at most 48. Perturbed FS can receive independently varied weights totaling at most 28×256, giving a carry bound of 1,849,344. At the largest allowed soft threshold (16), every residual is at most 4080 levels and every partial carry sum is bounded by 4080×7168 = 29,245,440. The specialized RGB soft/hard loops therefore add int32 contributions without overflow checks. `none` and other channel counts use the generic loop with checked int64 intermediates.

The RGB fast path prepares common absolute numerator bounds and the deadzone limit once per band. For `N = source*D + carry`, every channel uses the same inclusive interval `[-M,255*D+M]`; unsigned subtraction checks both ends with one comparison. The numerator is reused for rounding, without source-indexed bound tables. Its squared norm is at most 3×29,245,440², below 2^53, so integer and binary double norms are exact. For the squared radius R, `norm < R` is equivalent to `norm <= ceil(R)-1`; limits above the reachable domain saturate safely. Other floating evaluation models retain the original double deadzone comparison only. Soft bounds, ratio selection and candidate rounding use the same integer contract in specialized RGB and generic channel loops. Scale-one candidates use quotient/remainder rounding with an even positive offset preserving negative half ties. Power-of-two denominators reduce to shifts/masks; 42 and 48 remain constant divisions. Out-of-bound soft vectors use exact rational scaling; hard retains independent clipping. Compile-time stencil expansion, rotating row pointers, separate edge spans and mask variants preserve scan, retained-color and band ownership rules.

Serpentine rows mirror horizontal offsets using absolute row parity. A transparent destination absorbs incoming error without lookup or propagation; a stencil may still jump across that destination. A retained 6delta pixel uses the rounded carry candidate minus its retained display color when `error=diffuse`; `error=skip` stops its residual. Lookup and keep decisions receive the byte projection. Each band starts with zero carry, processes its supplied overlap rows to warm up, and notifies the pipeline only for owned output rows. Downstream encoding consumes indices and palette entries; it does not require mutated source pixels.

Deadzone suppression trades fine-scale integration accuracy for less flat-field grain and smaller streams. A threshold of 5 is an explicit default, not a guarantee that all images or metrics improve. Atkinson distributes only 6/8 of its residual, so its inherent tone bias cannot be removed merely by making rounding symmetric. The unit-sum kernels' tone preservation and Atkinson's attenuation must be evaluated separately.

### Historical integer carry measurements

The 2026-10-20 gamma RGB comparison uses baseline `bcec0359b` and the carry implementation through `306219591`, with the scoped deadzone registry correction recorded by source hash in [run metadata](measurements/carry-run.json). Both are Meson release builds on an Apple M3 Max (14 cores), macOS 27.0.1. Preflight confirms `work=rgb888` and `lookup/vptree.8bit`; the separate float experiment confirms `work=rgb-f32` and `lookup/vptree.float32`. These are CPU, off-screen measurements.

The quality corpus contains `photo-001` through `photo-010` and `chart-001` through `chart-010` at 640×480, plus the supplied 1920×1080 `photo-001-fhd` and `photo-011-fhd` rasters, all identified by SHA-256. Commands use `-=balanced:B1 -Goff --precision-policy=auto -Xsrgb -Wsrgb -Usrgb -d METHOD -p COLORS`. The same baseline `sixel2png` and `lsqa` decode and score both versions. MS-SSIM at approximately 64 ppd uses 2×2 gamma RGB box means, rounded to 8-bit samples before scoring. Flat grain is the mean output luma standard deviation over 8×8 tiles whose reference standard deviation is below 1, using byte-domain luma coefficients 0.2126, 0.7152 and 0.0722; images without such tiles are omitted for that metric rather than counted as zero.

Each table cell gives before → after and improved/equal/worse image counts. Higher MS-SSIM is better; lower S-CIELAB is better. All 22 images are equally weighted. [Per-image results](measurements/carry-quality-main.csv) retain all eight metrics; [class summaries](measurements/carry-summary-main.csv) separate photographs and charts, including ΔE00 mean/maximum, flat grain, byte counts, and valid sample counts.

| Kernel | Colors | MS-SSIM 32 | MS-SSIM ~64 | S-CIELAB 60 | S-CIELAB 30 | Bytes |
| --- | --- | --- | --- | --- | --- | --- |
| fs | 16 | 0.97332 → 0.97464 (12/0/10) | 0.99294 → 0.99346 (14/0/8) | 2.88791 → 2.59185 (20/0/2) | 3.31532 → 3.09568 (20/0/2) | -1.4% |
| fs | 256 | 0.99728 → 0.99693 (2/6/14) | 0.99912 → 0.99899 (2/6/14) | 0.69012 → 0.61977 (13/6/3) | 0.84378 → 0.82653 (10/6/6) | -4.3% |
| atkinson | 16 | 0.97153 → 0.97301 (15/0/7) | 0.98816 → 0.99041 (21/0/1) | 3.11825 → 2.95165 (22/0/0) | 3.61775 → 3.48211 (22/0/0) | +5.0% |
| atkinson | 256 | 0.99713 → 0.99713 (3/9/10) | 0.99885 → 0.99886 (9/9/4) | 0.74444 → 0.74096 (10/7/5) | 0.93088 → 0.92812 (9/7/6) | -0.0% |
| JaJuNi | 16 | 0.96587 → 0.96858 (16/0/6) | 0.99013 → 0.99081 (13/0/9) | 2.82809 → 2.77396 (14/0/8) | 3.48246 → 3.41415 (14/0/8) | +0.8% |
| JaJuNi | 256 | 0.99683 → 0.99685 (9/7/6) | 0.99896 → 0.99887 (2/7/13) | 0.61667 → 0.69073 (1/6/15) | 0.83352 → 0.89871 (1/6/15) | -2.4% |
| stucki | 16 | 0.97425 → 0.97095 (0/0/22) | 0.99248 → 0.99151 (5/0/17) | 2.79299 → 2.74557 (17/0/5) | 3.31846 → 3.32997 (13/0/9) | -2.6% |
| stucki | 256 | 0.99729 → 0.99689 (1/7/14) | 0.99904 → 0.99889 (1/7/14) | 0.65427 → 0.68451 (2/6/14) | 0.83736 → 0.89107 (1/6/15) | -3.7% |
| burkes | 16 | 0.97169 → 0.97264 (12/0/10) | 0.99175 → 0.99233 (14/0/8) | 3.19416 → 2.66889 (20/0/2) | 3.61194 → 3.22525 (20/0/2) | -2.1% |
| burkes | 256 | 0.99722 → 0.99690 (2/7/13) | 0.99902 → 0.99892 (2/6/14) | 0.76619 → 0.65890 (14/6/2) | 0.91705 → 0.86693 (11/6/5) | -4.2% |
| Sierra 1 | 16 | 0.97033 → 0.97406 (15/0/7) | 0.99250 → 0.99352 (15/0/7) | 2.87145 → 2.57663 (20/0/2) | 3.32968 → 3.09302 (20/0/2) | -1.4% |
| Sierra 1 | 256 | 0.99697 → 0.99690 (4/6/12) | 0.99910 → 0.99900 (4/6/12) | 0.72938 → 0.60793 (15/6/1) | 0.87634 → 0.81585 (13/6/3) | -4.6% |
| Sierra 2 | 16 | 0.97329 → 0.97057 (7/0/15) | 0.99100 → 0.99181 (15/0/7) | 2.96698 → 2.68746 (22/0/0) | 3.50336 → 3.29247 (21/0/1) | +2.7% |
| Sierra 2 | 256 | 0.99720 → 0.99686 (1/7/14) | 0.99894 → 0.99891 (0/8/14) | 0.69558 → 0.66254 (13/6/3) | 0.88364 → 0.87277 (11/6/5) | -1.6% |
| Sierra 3 | 16 | 0.96626 → 0.96917 (16/0/6) | 0.99023 → 0.99103 (14/0/8) | 2.83595 → 2.75166 (15/0/7) | 3.47836 → 3.38557 (15/0/7) | +0.9% |
| Sierra 3 | 256 | 0.99678 → 0.99686 (13/6/3) | 0.99895 → 0.99888 (2/7/13) | 0.62310 → 0.68574 (2/6/14) | 0.83882 → 0.89420 (2/6/14) | -2.2% |

The coefficient corrections and carry feedback improve tone conservation but do not uniformly improve structural scores. The largest MS-SSIM 32 loss is `photo-001-fhd`, Sierra 2, 16 colors: 0.987604 → 0.967475. Other material losses include `photo-008`, Sierra 2 (0.964660 → 0.950836), and `photo-008`, Stucki (0.962016 → 0.952096). Stucki at 16 colors loses MS-SSIM 32 on all 22 images. In `photo-001-fhd`, Sierra 2 raises flat grain from 2.414 to 6.163 while lowering S-CIELAB 60 from 2.882 to 2.558. These are measured costs, not a basis for lowering quality test thresholds. No single Sierra variant is a universal winner.

The fixed-palette probe uses 512×512 flat fields, palette levels 51 and 204, serpentine scan, and gray levels 64 through 192 in steps of 16. Values below are maximum absolute mean bias in byte levels; [all gray results](measurements/carry-gray-bias.csv) retain the signs and individual tones.

| Kernel | Byte maximum absolute bias | Float32 maximum absolute bias |
| --- | --- | --- |
| fs | 3.7297 → 0.1265 | 0.1043 → 0.1043 |
| atkinson | 15.8187 → 13.0000 | 13.0000 → 13.0000 |
| JaJuNi | 1.0483 → 0.2085 | 0.2056 → 0.2056 |
| stucki | 8.7345 → 0.1953 | 7.9927 → 0.1910 |
| burkes | 6.4483 → 0.1605 | 0.1541 → 0.1541 |
| Sierra 1 | 2.4398 → 0.0938 | 0.0996 → 0.0996 |
| Sierra 2 | 15.8420 → 0.1884 | 15.3628 → 0.1624 |
| Sierra 3 | 0.6813 → 0.1971 | 0.1922 → 0.1922 |
| lso2 | 13.0000 → 13.0000 | 13.0000 → 13.0000 |

Atkinson retains its intentional 6/8 attenuation; its absolute bias is not a rounding-only defect. LSO2 retains its error-dependent attenuation and per-tap byte update, and is unchanged here. The [high-color probe](measurements/carry-highcolor-bias.csv) uses 17 gray levels (64, 67, 80, 83, 96, 99, 112, 115, 128, 131, 144, 147, 160, 163, 176, 179, 192) through the low-level API with the encoder's native dynamic 15-bit palette. The CLI `-I` disables palette-space diffusion, so the kernel probe explicitly sets the low-level diffusion method. It cannot be interpreted as the same fixed 51/204 palette experiment. SIXEL palette serialization also contributes to its decoded mean bias. The observed ranges below show a high-color Sierra 2 bias increase after its coefficient correction; the byte carry implementation does not apply to this low-level path.

| Kernel | Before bias range | After bias range |
| --- | --- | --- |
| fs | -1.0000 to +1.0000 | -1.0000 to +1.0000 |
| atkinson | -1.0000 to +1.0000 | -1.0000 to +1.0000 |
| jajuni | -1.0000 to +1.0000 | -1.0000 to +1.0000 |
| stucki | -1.0000 to +1.0000 | -1.0000 to +1.0000 |
| burkes | -1.0000 to +1.0000 | -1.0000 to +1.0000 |
| Sierra 1 | -1.0000 to +3.4927 | -1.0000 to +3.4927 |
| Sierra 2 | -1.0000 to +1.0000 | -1.0000 to +3.2558 |
| Sierra 3 | -1.0000 to +2.1758 | -1.0000 to +2.1758 |

The [deadzone sweep](measurements/carry-quality-sweep.csv) evaluates 3, 4, 5 and 6 for FS and Stucki on the same corpus. Smaller values favor spatial color integration; larger values reduce flat grain and bytes. Neither kernel shows a universal optimum across these metrics. Five remains a common compromise, with per-image and per-color-count results available for choosing another value explicitly.

The [float experiment](measurements/carry-quality-float.csv) compares correction deadzones 0 and 5 in an isolated gamma RGB float build; [its summaries](measurements/carry-summary-float.csv) include every metric and improved/equal/worse counts. Five lowers mean grain and bytes but increases mean S-CIELAB at both palette sizes for all eight kernels. It is not a shipped float option or a change to the float default.

Speed uses centered resize/crop versions of `photo/original/photo-001.jpg` at 1920×1080 and 3840×2160, 16/256 colors, and `-=balanced:B1`/`-=balanced:B8`. Each condition has one excluded warmup and five alternating baseline/carry samples. No builds or tests run during measurement. Total time includes startup and JSONL tracing; the dither stage is the wall-clock window from earliest dither-worker start to latest finish. Reported minima for stage and total are independent minima. The host's recorded one-minute load ranges from 2.83 to 5.03 on 14 cores; this is not an isolated-machine claim.

The table gives the range of after/before ratios across those eight conditions; values above 1 mean slower. [All condition summaries](measurements/carry-speed-summary.csv), [individual timing samples](measurements/carry-timings.csv), and [distinct lookup colors](measurements/carry-lookup-colors.csv) are retained. Distinct RGB24 colors are counted by a separately instrumented bitset run; its timing is excluded.

| Kernel | Dither time ratio | Total time ratio |
| --- | --- | --- |
| fs | 1.30–2.20× | 1.11–1.82× |
| atkinson | 1.33–2.93× | 1.11–2.18× |
| JaJuNi | 1.20–1.94× | 1.09–1.71× |
| stucki | 1.33–2.13× | 1.13–1.82× |
| burkes | 1.27–2.15× | 1.10–1.80× |
| Sierra 1 | 1.33–2.29× | 1.12–1.84× |
| Sierra 2 | 1.30–2.20× | 1.11–1.84× |
| Sierra 3 | 1.24–2.23× | 1.10–1.89× |

Every measured condition was slower in the recorded implementation before RGB candidate and stencil specialization. The common candidate path adds vector-norm evaluation, soft-bound checks, symmetric rounding, and checked wide scatter arithmetic. Distinct lookup color counts alone do not explain the differences: they decrease in some conditions while time still rises. This supports arithmetic/control overhead as an additional cost, but is not a profiler attribution. These historical measurements establish the fidelity/quality tradeoff; they do not measure the specialized RGB loops.

### Historical measurement boundary

The spatial spectra, one-image tables and figures elsewhere on this page were recorded before integer carry diffusion and the canonical Stucki/Two-row Sierra coefficients. They describe that recorded implementation and are historical measurements, not a ranking of the current kernels. Their original command and fixture provenance remains with the artifacts. Current carry measurements are identified separately by revision and input set.

## `auto`: palette-size selection

```text
img2sixel -d auto ...
```

`auto` is a selector, not a separate dither algorithm. When the policy is
created, libsixel resolves it from the completed palette size `K`:

```text
K <= 16  -> atkinson
K >  16  -> fs
```

The decision is constant-time and is made once, not independently for every
pixel. After resolution, quality, size, state, and arithmetic are exactly
those of the selected policy. This rule explains why `auto` is excluded from
the measured policy sweep: including it would duplicate Atkinson at `K=8` and
`K=16`, then Floyd--Steinberg at the remaining measured sizes.

The encoder applies `-G` after selecting the effective method. Eligible gamma RGB8 frames can run the selected method's GPU component under `-G auto` or `-G force`. GPU admission uses the same options as an explicit request for that method. If GPU preparation declines under `-G auto`, the same method can run on the CPU before output or retained history changes. An exact palette can skip diffusion for the current frame, with [lookup selected for that frame](../lookup-policy/README.md#options).

Use `auto` when the palette-size selection is desired. Select a concrete policy to keep the same method as the palette size crosses 16.

## `none`: nearest color without error shaping

```text
img2sixel -d none ...
```

`none` sets both the positional bias and propagated error to zero:

```text
y[p] = x[p]
i[p] = nearest_palette_index(x[p])
```

Every pixel is assigned a palette index, with repeated colors eligible for reuse. Do not confuse this with `--lookup-policy=none`, which selects a direct palette scan. The two options control different pipeline stages and can be used independently.

The byte and float CPU paths map complete rows through the lookup policy's [bulk operation](../lookup-policy/auto.md#bulk-mapping-contract) when there is no active transparent fence, 6delta is disabled, the band's origin is nonnegative and at or after `output_start`, and the prepared policy supplies bulk mapping. The generic loop retains all conditional behavior otherwise. Raster and serpentine order are preserved, including approximate lookup cache insertion order. Every completed output row still triggers its producer notification. Float work pixels are replaced by the selected native palette values after mapping each row; retained pixels keep the generic path's behavior. Neither path calls a no-op diffusion kernel.

This policy has no dither dependency between pixels, introduces no dither
state, and adds only `Theta(P)` traversal work around the palette queries. It
is useful for already-indexed artwork, exact palette experiments, and the
control arm of a dither comparison. In the recorded historical static-image benchmark it
is also the smallest encoded stream at every measured `K`, because it tends to
preserve longer runs of the same palette index. Its lack of error shaping can,
however, expose contouring in smooth gradients.

## `fs`: Floyd--Steinberg error diffusion

```text
img2sixel -d fs ...

          *  7
       3  5  1    / 16
```

Floyd--Steinberg sends all of the interior-pixel residual to four future
pixels: `7/16` forward, `3/16` down and backward, `5/16` down, and `1/16` down
and forward. The weights sum to one, so the filter preserves the residual's
DC component away from boundaries and clipping. It is the narrowest
full-residual fixed kernel in this set: four taps over the current and next
scanlines.

The method originates in Robert W. Floyd and Louis Steinberg's 1976 paper,
*An Adaptive Algorithm for Spatial Greyscale*. Its short stencil limits
arithmetic and state, but causality makes output depend on scan direction and
on the incoming error at a parallel-band boundary.

On the checked-in true 8-bit fixture, `fs` raises MS-SSIM relative to `none`
at every measured `K`, and produces streams 2.493x and 1.259x as large at
`K=8` and `K=256`. It is therefore a conventional general-purpose choice, not
a guarantee of better quality or smaller output for every image or precision.

### Paired coefficient perturbation

`img2sixel -d fs:perturb=0.5:perturb_seed=1:scan=serpentine` enables paired coefficient perturbation in the FS policy. `perturb` (`U`) is a finite fraction from 0.0 through 1.0, with default 0.0. `perturb_seed` (`R`) is a signed 32-bit integer, with default 0. `SIXEL_DITHER_PERTURB` and `SIXEL_DITHER_PERTURB_SEED` provide environment defaults; explicit suboptions win. Invalid environment values are ignored, while invalid CLI values are rejected. A repeated `-d` resets its settings before reapplying the environment and the new argument.

The forward/down pair `(7, 5)` receives opposite deltas with amplitude `5 * perturb`; the backward-down/forward-down pair `(3, 1)` receives opposite deltas with amplitude `perturb`. Each pair retains its coefficient sum and all weights remain nonnegative. This preserves the ideal interior filter's DC gain, but does not guarantee exact image-mean preservation after integer rounding, clipping, or omitted edge taps. Perturbation can break periodic textures; a spectral improvement is image- and scan-dependent, not guaranteed.

The lowbias32 coordinate hash uses the absolute image row, horizontal position, seed, and pair number. Serpentine scanning mirrors horizontal offsets while retaining the pairs. Overlapping bands therefore use the same coefficients for the same absolute pixel. Different band boundaries can still change incoming diffusion error and output; position-hash determinism does not remove that existing dependency. The 8bit path rounds amplitudes once to eight fractional bits and truncates signed deltas toward zero. The float32 path uses the same hash samples without fixed-point amplitude rounding.

Zero, including an omitted `perturb`, retains the original arithmetic and output. Only FS applies these settings, including `auto` when the palette-size rule selects FS. The [GPU FS components](fs-gpu.md) also apply these settings. Other kernels and positional methods accept them without applying them. The public setters are `sixel_dither_set_diffusion_perturb()` and `sixel_dither_set_diffusion_perturb_seed()`; both return a status, and the amount setter rejects non-finite or out-of-range values without changing the previous setting.

Use perturbation as an opt-in texture adjustment when regular FS patterns are objectionable. The [coefficient perturbation measurements](perturb/README.md) pair per-tone RAPSD curves with native-resolution and enlarged comparisons of flat fields, gradients, and photographic regions. They support weaker periodic structure in the tested cases, while also showing residual grain, scan-dependent results, and small differences in the 256-color photograph. `perturb=0.5` is a measured comparison point, not a universal optimum; larger values can introduce more conspicuous clumps. The default remains `0.0`.

## `atkinson`: partial-residual diffusion

```text
img2sixel -d atkinson ...

          *  1  1
       1  1  1       / 8
          1
```

Atkinson distributes six equal `1/8` contributions over a compact three-row
neighborhood. Their sum is `6/8`: one quarter of the residual is deliberately
not propagated. This attenuation limits long error chains and tends to retain
local contrast, but it also means the local mean is not conserved as strictly
as with a unit-sum kernel. The algorithm is attributed to Bill Atkinson and is
associated with the original Macintosh image pipeline; the libsixel source is
the normative definition of this implementation.

Six fixed taps keep the dither work `Theta(P)`. It remains causal and
scan-order dependent, while reaching one row farther than Floyd--Steinberg.
`auto` selects it when `K <= 16`.

In the controlled sweep, Atkinson improves MS-SSIM over `none` at every
measured palette size. At `K=8` it reaches 0.932078 versus 0.913809 for
`none`, while increasing size to 1.681x and latency to 1.03x. This is a useful
example of why visual quality, encoded size, and CPU time must be evaluated as
separate objectives.

## `jajuni`: Jarvis--Judice--Ninke diffusion

```text
img2sixel -d jajuni ...

             *  7  5
       3  5  7  5  3
       1  3  5  3  1    / 48
```

Jarvis--Judice--Ninke diffuses the complete residual through 12 future
neighbors over three scanlines. The broad, symmetric-looking footprint moves
error farther from its source than Floyd--Steinberg, but each pixel performs
three times as many tap updates. The coefficients sum to `48/48` for an
interior pixel.

The kernel comes from Jarvis, Judice, and Ninke's 1976 paper
[*A Survey of Techniques for the Display of Continuous Tone Pictures on
Bilevel Displays*](https://doi.org/10.1016/S0146-664X(76)80003-2). The wider
dependency footprint increases overlap requirements when work is divided
into bands and gives more opportunities for rounding and clipping to affect
later pixels.

On the measured fixture, `jajuni` is among the slower fixed policies at `K=8`
(1.11x the `none` end-to-end time), produces a 2.277x stream, and has
lower MS-SSIM than `none`. These are fixture-specific results, but they rule
out the assumption that a wider unit-sum kernel is automatically superior.

## `stucki`: wide diffusion

```text
img2sixel -d stucki ...

             *  8  4
       2  4  8  4  2
       1  2  4  2  1    / 42
```

Stucki updates the same 12 positions as Jarvis--Judice--Ninke, with larger weight near the current column. The numerators sum to the denominator 42, so an interior pixel distributes the full residual. Byte, float, and high-color implementations share these coefficients.

Peter Stucki described the underlying approach in the 1981 IBM research
report [*MECCA: A Multiple-Error Correction Computation Algorithm for Bi-Level
Image Hardcopy Reproduction*](https://dominoweb.draco.res.ibm.com/1319c04d395da62c85257568004f2ab3.html).

Stucki has 12 fixed taps and a two-row forward reach, so its asymptotic work
is `Theta(P)` but its constant and band-boundary dependency are relatively
large. It improves MS-SSIM at every measured `K`; at `K=8` that comes with a
2.060x stream and 1.11x latency.

## `burkes`: two-scanline wide diffusion

```text
img2sixel -d burkes ...

             *  4  2
       1  2  4  2  1    / 16
```

Burkes removes the far row from a Stucki-shaped neighborhood. Seven taps
carry the complete `16/16` residual across the current and next scanlines.
The smaller vertical reach reduces arithmetic and the amount of prior context
needed by a band compared with the 12-tap wide kernels, while retaining a
five-pixel next-row footprint.

The policy is attributed to Daniel Burkes' unpublished 1988 description.
Because that origin is not a stable archival specification, the coefficient
matrix above and
[`dither-policy-burkes-cpu-float32.c`](../../../../src/dither-policy-burkes-cpu-float32.c) define the
libsixel behavior.

On the true 8-bit fixture, Burkes improves MS-SSIM over `none` at every
measured `K`. At `K=8` it takes 1.10x the baseline time and emits 2.288x as
many bytes. Its shorter stencil is a computational tradeoff, not evidence of
a universally smaller SIXEL stream.

## `sierra`: three selectable kernels

```text
img2sixel -d sierra:variant=1 ...  # default
img2sixel -d sierra:variant=2 ...
img2sixel -d sierra:variant=3 ...
```

The Sierra policy is one CLI policy with three variants, selected with `sierra:variant=N` as shown above. `sierra1`, `sierra2`, and `sierra3` identify the concrete kernels in the measurement CSV. Each variant is causal and mirrors under serpentine scan.

Variant 1 is the three-tap Sierra Lite, also known as Sierra-2-4A:

```text
          *  2
       1  1       / 4
```

It propagates the full residual using the smallest fixed stencil in this
document. That explains its low arithmetic cost, but not its output quality
or compressibility: at `K=8` it is only 1.02x slower than `none`, yet has the
lowest MS-SSIM of the three Sierra variants and the largest measured stream,
2.563x the baseline.

Variant 2 is the seven-tap Two-row Sierra matrix:

```text
             *  4  3
       1  2  3  2  1    / 16
```

Its numerators sum to 16 and it reaches only the next scanline. The byte, float, and high-color implementations use this same matrix. Historical measurements of the three-row, denominator-32 implementation do not rank this kernel against the other Sierra variants.

Variant 3 uses the original full Sierra-shaped matrix:

```text
             *  5  3
       2  4  5  4  2
          2  3  2       / 32
```

Its ten coefficients sum to `32/32`. It has a larger vertical footprint than
variant 2 but conserves the complete interior residual. On the fixture its
MS-SSIM is below `none` at `K=8` but above it at `K=256`, and its `K=8`
stream is 2.305x the baseline. The contrast with variant 2 is another reason
to evaluate the exact coefficient set rather than choosing by family name
alone.

## `lso2`: error-magnitude-dependent diffusion

```text
img2sixel -d lso2 ...

             *  w0  w1
          w2  w3  w4
              w5          / D
```

`lso2` is libsixel's nonlinear variable-coefficient policy. For each channel,
it first computes the absolute quantization error

```text
d = clamp(abs(candidate - selected_palette_value), 0, 255)
```

and uses `d` to select one of 256 rows. That row supplies six weights and a
denominator for the forward offsets shown above. The sign of the original
residual is retained when the selected weights are applied. Large and small
errors can therefore have different spatial transfer functions even at
adjacent pixels.

The tracked table [`lso2.h`](../../../../src/lso2.h) is generated from a small set
of control rows in [`lso2.key`](../../../../src/lso2.key) by
[`gen_varcoefs.awk`](../../../../tools/gen_varcoefs.awk). The generator sorts the
control rows, linearly interpolates them over the 8-bit error domain,
normalizes their shape, and searches for integer approximations. This is an
offline fixed cost: runtime selection and six-tap application are `O(1)` per
channel and `Theta(P)` per image.

The design is influenced by variable-coefficient error diffusion, especially
Victor Ostromoukhov's
[*A Simple and Efficient Error-Diffusion Algorithm*](https://doi.org/10.1145/383259.383326)
and Zhou and Fang's
[*Improving Mid-Tone Quality of Variable-Coefficient Error Diffusion Using
Threshold Modulation*](https://doi.org/10.1145/882262.882289). The coefficients
and six-position stencil are libsixel-specific; `lso2` is not an alias for
either published algorithm. It defaults to serpentine scan, unlike the other
spatial policies.

`lso2` has the highest MS-SSIM at both endpoints of the recorded historical sweep. That
quality comes with a size and CPU cost: 1.994x the `none` bytes and 1.13x the
latency at `K=8`, then 1.321x and 1.07x at `K=256`.

## Positional candidate precision

The three positional methods (`a_dither`, `x_dither`, `bluenoise`) perturb a candidate before lookup without propagating residuals. The [feedback clamp policy](../clamp-policy.md) does not limit this bias. Their float32 kernels compute `candidate = source + strength * noise * (32/255)` in the current typed working coordinates, retaining negative, above-range and fractional values. This amplitude is unchanged across gamma, linear and Lab-family workspaces; it is not a perceptually normalized noise magnitude. Zero strength preserves the input coordinates numerically. The source buffer is not modified. Byte kernels retain truncation of `32 * strength * noise` toward zero followed by saturation to `0..255`.

Noise uses absolute image coordinates, including the band origin. Raster/serpentine scan and parallel band subdivision do not restart its pattern. A/X residues and blue-noise phase wrapping are evaluated with defined unsigned modular arithmetic, so large coordinates do not invoke signed overflow. Blue-noise channel offsets, phase, strength and gradient attenuation retain their existing meanings. The [selected float palette path](../../output/output-colorspace.md#display-p3-selected-cpu-float-path) admits these methods for ordinary sRGB and Display P3 output, retaining the native working palette separately from its rounded wire cache. Its other restrictions still apply.

Native sRGB/gamma [delta encoding](../../output/delta-encoding.md#native-float-comparison-and-retained-precision) compares retained colors against the original source after the noisy lookup. The delta guide owns its retained-plane, mask and band contracts and their value tests; the candidate formulas here remain unchanged.

### Numeric validation

Direct tests observe the candidate passed to lookup. A/X references use wider integer modular equations; blue-noise references freeze the sums of the two fixed texture taps, without using production noise or conversion helpers. The float budget is `2e-6 + 2e-7 * abs(expected)` working-coordinate units, starting from the exact stored source: the absolute term covers bias arithmetic and the relative term covers rounding when adding that bias to an extended source. Exact byte tests use strength `0.5`; nonzero blue-noise truncation boundaries have at least `1/255` byte-unit margin, while A/X residues use binary-exact factors. Encoder centroid tests allow `3e-5` working-coordinate units for independent transfer/matrix/opponent transforms and float stores. Their wire triples have more than `0.03` RGB101 unit of rounding margin. Parallel tests independently calculate nearest-color distances from the retained palette and coordinate formula; they require a distance gap above `1e-5` and assert actual two-worker application, six-row bands and two-row overlap. These are value/dispatch contracts, separate from perceptual image comparisons.

### Automatic positional strength

When neither the `strength=VALUE` suboption nor its method-specific strength environment variable supplies a numeric value, positional strength is automatic. Let `K` be the actual number of paintable palette entries, excluding an appended reserved omission key. For `2 <= K <= 256`, the amplitude is `base + growth * (sqrt(256 / K) - 1)`:

| Method | Base at 256 colors | Growth | At 64 colors | At 16 colors |
| --- | --- | --- | --- | --- |
| `a_dither` | 0.150 | 0.100 | 0.250 | 0.450 |
| `x_dither` | 0.100 | 0.050 | 0.150 | 0.250 |
| `bluenoise` | 0.055 | 0.080 | 0.135 | 0.295 |

Zero or one paintable entry uses zero automatic amplitude; counts above 256 use the 256-color baseline. This continuous, inexpensive heuristic increases the chance of crossing a palette boundary at low color counts. It preserves the 256-color defaults without analyzing the image. It is not an image-specific optimum: stronger noise can reduce quality in flat artwork or UI images and can increase output size. Numeric strength, including zero, fixes the amplitude without any count scaling. The suboption takes precedence over the environment; an unset or invalid environment value leaves automatic selection active. `strength` accepts numeric values; automatic selection is requested by omitting the setting, not by a literal `auto` value.

CPU byte, CPU float and GPU A/X/blue-noise application resolve the same count rule. The value is recomputed from the current palette for each application, including encoder reuse and parallel bands, without overwriting the requested configuration or storing process-global state. It changes only the positional bias, not CMS, working-space conversion or feedback clamp policy. The workspace-unit amplitude described above still applies; this heuristic does not normalize perceptual distances between workspaces.

The automatic-strength candidate tests use independent literal amplitudes for 256, 64, 16, 2 and 1 entries, including a reserved entry and a return to 256 entries. Their float tolerance is the candidate budget above. They also distinguish numeric zero, environment override, and bound numeric override from automatic selection.

## `a_dither`: addition-based positional dither

```text
img2sixel -d a_dither:strength=0.150 ...
```

`a_dither` does not feed quantization error to a neighbor. It computes a
deterministic perturbation from coordinates `(x, y)` and channel `c`:

```text
m = (((x + 67c + 236y) * 119) mod 256) / 128 - 1
b = strength * m
candidate_8bit = source + 32b
```

The arithmetic generates a repeatable, spatially stable threshold pattern without storing a matrix or mutable error buffer. At 256 colors the automatic strength is 0.150; other counts follow the [automatic strength rule](#automatic-positional-strength). Increasing it makes palette decisions easier to perturb but also increases local color error; zero reduces the policy to the same candidates as `none`.

Øyvind Kolås introduced this policy to libsixel. Its name and formula come
from his [*a dither*](https://pippin.gimp.org/a_dither/) work, which searched
small procedural expressions and “magic numbers” using statistical measures
and perceptual preference. It is related to ordered dithering by its
coordinate-derived threshold, but it generates that threshold arithmetically
instead of reading a Bayer matrix.

The policy is `Theta(P)`, positionally reproducible, and nearly baseline in
CPU time. It is not necessarily cheap to transmit: in the recorded historical sweep it
emits 1.174x the `none` size at `K=8` and the largest `K=256` stream, 1.360x,
despite taking only 1.03x the baseline time at both endpoints.

## `x_dither`: xor-based positional dither

```text
img2sixel -d x_dither:strength=0.100 ...
```

`x_dither` has the same stateless structure as `a_dither`, but replaces the
coordinate addition with xor and uses a 512-state residue:

```text
m = ((((x + 29c) xor (149y)) * 1234) mod 512) / 256 - 1
b = strength * m
candidate_8bit = source + 32b
```

At 256 colors the automatic strength is 0.100; other counts follow the [automatic strength rule](#automatic-positional-strength). The xor changes the pattern's correlations; it does not make the result random. The same input coordinates, channel, and strength always produce the same candidate, and no preceding pixel can change it. The formula shares the origin and design motivation documented on the [*a dither*](https://pippin.gimp.org/a_dither/) page.

This is also `Theta(P)` with constant state. It improves MS-SSIM over `none`
at every measured `K` and is effectively baseline speed in the endpoint
measurements. Its encoded-size overhead grows from 1.079x at `K=8` to 1.202x
at `K=256`, so spatial stability does not imply stable SIXEL compression.

## `bluenoise`: tiled blue-noise perturbation

```text
img2sixel -d bluenoise:strength=0.055:channel=mono ...
```

Blue noise suppresses low spatial frequencies and concentrates energy at
higher frequencies, where patterning is generally less conspicuous. The
libsixel policy samples an embedded 64-by-64 tile twice at decorrelated
offsets, converts both samples to `[0, 1]`, and adds them to obtain a centered
triangular perturbation:

```text
u = (mask(x + phase_x,      y + phase_y)      + 1) / 2
v = (mask(x + phase_x + 13, y + phase_y + 29) + 1) / 2
b = strength * (u + v - 1)
candidate_8bit = source + 32b
```

At 256 colors the automatic strength is 0.055; other counts follow the [automatic strength rule](#automatic-positional-strength). `phase=X,Y` moves the tile without changing its values, while `seed=N` deterministically derives a phase when no explicit phase is present. `channel=mono` shares the spatial perturbation across color channels; `channel=rgb` applies fixed channel offsets to decorrelate them. `gradient_factor=G` can attenuate noise using the prepared gradient map, and `size` currently accepts the embedded size 64.

Like the arithmetic positional methods, `bluenoise` has no neighbor-to-neighbor
feedback. Its table is fixed-size, so lookup and perturbation are `O(1)` per
pixel and the image cost is `Theta(P)`. The 64-pixel period can still become
visible on adversarial content or under scaling; changing phase changes the
placement, not that period.

The spectral motivation follows blue-noise mask work. The embedded static tile
is the CC0 64-by-64 texture from
[Moments in Graphics](https://momentsingraphics.de/BlueNoise.html), as recorded
in [`bluenoise_64x64.h`](../../../../src/bluenoise_64x64.h).

In the recorded historical static sweep, `bluenoise` improves MS-SSIM over `none` at every
measured `K`, takes 1.03x and 1.05x the baseline time at the endpoints, and
has the smallest size overhead through `K=64`: 1.032x at `K=8`. At `K=256`
its size is 1.045x the no-dither stream, while Atkinson is smaller at 1.013x.

## Cost model and asymptotic order

Use these variables when discussing dither cost:

- `W` and `H`: output width and height;
- `P = W H`: processed pixels in one frame;
- `T`: downstream taps in an error-diffusion stencil;
- `K`: palette entries;
- `L(K)`: cost of one query under the selected lookup policy.

RGB dimensionality and the largest stencil are fixed constants in the current
implementation. The dither-only work is therefore:

| Method family | Dither work | Persistent state | Main dependency |
| --- | --- | --- | --- |
| `none` | `Theta(P)` traversal with no adjustment | `O(1)` | One lookup remains for every pixel |
| Fixed-stencil diffusion | `Theta(P T) = Theta(P)` | Row or band error buffers | Causal dependency on scan order |
| `lso2` | `Theta(P)` | Error buffers plus a fixed 256-entry table | Constant-bounded, data-selected stencil |
| `a_dither`, `x_dither`, `bluenoise` | `Theta(P)` | `O(1)` per worker plus fixed tables | Coordinate-derived bias |

The current `auto` rule selects Floyd-Steinberg above 16 palette colors and
Atkinson at 16 or fewer, so it inherits the fixed-stencil `Theta(P)` dither
cost.

Palette application must add lookup cost. For one frame its useful high-level
bound is:

```text
Theta(P * (constant dither work + L(K)))
```

Thus a fixed-stencil method remains linear in pixel count, but pairing it with
direct `--lookup-policy=none` gives `Theta(P K)` total application work. A
constant-time prepared lookup gives `Theta(P)` application instead. The
lookup-policy document separates preparation from those per-pixel queries.

No current `-d` method is logarithmic or quadratic in `P` when `P` is the
independent variable. Terminology can otherwise mislead: on a square image
whose side length is `n`, linear pixel work is `Theta(n^2)` because
`P = n^2`. Likewise, the 64-by-64 blue-noise mask and the 256-entry `lso2`
coefficient table are fixed precomputed data, not image-sized preprocessing.

## Interaction with lookup

The dither method calls the selected lookup policy to turn its current color
candidate into a palette index. For error diffusion, the difference between
that candidate and the selected palette entry is propagated according to the
kernel. Ordered methods derive a perturbation from position instead.

The two `none` values have different meanings:

- `-d none` means no error propagation or ordered perturbation; lookup still
  chooses a palette entry;
- `--lookup-policy=none` means direct palette scanning; the selected dither
  method still runs.

Changing the lookup backend can change performance and, for policies that
discretize the query space, may change the selected entry. That can also alter
the error fed back by an error-diffusion method. Evaluate combinations rather
than assuming the options are performance-isolated.

## Scan order and parallelism

Error diffusion is order-dependent because one pixel changes the input seen by
later pixels. Raster and serpentine scans therefore have distinct output
contracts. Parallel bands need enough context to reproduce the intended error
state at their boundaries; merely assigning rows to workers is not equivalent
to sequential diffusion.

The current encoder can recompute overlap rows as local warm-up and discard
their output before committing a work band. This reduces a sharp state reset
but does not import the complete preceding error history, so a banded encode
can differ slightly from a one-worker full-frame scan. The distinction between
SIXEL's six-row output bands and these larger palette-application work bands,
including the seam-quality measurement protocol, is documented in the
[Threading overview](../../../threading/overview.md#work-band-seams-and-image-quality).

The constant `T` in the cost model limits arithmetic per pixel but does not
remove this dependency chain. Error diffusion is asymptotically linear while
remaining harder to parallelize than positionally stable methods.

Positionally stable methods are easier to split because their adjustment is
derived from coordinates instead of mutable neighboring error.

## Quality and tests

Byte-for-byte output is appropriate when deterministic algorithm behavior is
the contract. Perceptual metrics are appropriate when implementations may vary
but image quality must not regress. Inspect flat regions, gradients, edges,
alpha boundaries, and animation stability separately because an aggregate
score can hide structured artifacts.

Keep fixtures small for routine tests and use larger images only when the
quality characteristic needs spatial context. Follow the
[Testing Guide](../../../testing/guide.md) and
[Quality Measurement Policy](../../../quality/measurement-policy.md) for thresholds
and shell TAP conventions.

## Measured spatial error spectra

These spectra use the historical coefficients and byte feedback implementation. They have not been regenerated for integer carry or canonical Stucki/Sierra 2, so they do not rank the current spatial kernels.

### What the figures measure

The following figures isolate the spatial arrangement of luma error on flat
fields. They are modeled after the comparative presentation in de Goes et
al.'s [*Blue Noise through Optimal Transport*](https://www.geometry.caltech.edu/pubs/dGBOD12.pdf),
but they measure a different random field. That paper analyzes sampling-point
processes; this experiment analyzes the decoded luma error produced by each
libsixel dither policy. The figures are original outputs from the scripts in
this repository, not reproductions of a figure from the paper.

![Overview of all measured dither error spectra](measurements/dither-policy-spectrum-overview.png)

The upper row groups all concrete static methods into three readable radial
power plots. The lower matrix gives the same run's scalar descriptors so that
all methods can be compared in one image. Cell shade ranks values within a
column and does not mean “better” or “worse.” In particular, RMS error and
spectral shape answer different questions.

![Detailed spatial error spectrum atlas for every measured dither method](measurements/dither-policy-spectrum-atlas.png)

Each atlas row contains:

1. the signed luma-error texture for the middle gray threshold;
2. the mean two-dimensional periodogram, with DC at the center;
3. the radial mean power as a function of spatial frequency; and
4. angular power variance as a function of spatial frequency.

Bright energy near the center of a periodogram is slowly varying error that
can appear as broad bands or blotches. Energy near the outside is finer error.
A circular spectrum is isotropic. A streak, ellipse, lattice, or discrete peak
reveals orientation or periodicity; a spectral direction is perpendicular to
the corresponding stripe orientation in the image domain.

For each input tone `t`, the script forms the central-crop error field

```text
E_t(x, y) = decoded_luma_t(x, y) - input_luma_t
```

subtracts its mean, applies a separable Hann window `w`, and computes

```text
P_t(f_x, f_y) = |FFT(w (E_t - mean(E_t)))|^2
```

Every non-constant `P_t` is normalized to unit AC energy before the 15 tones
are averaged. This prevents a tone with a larger error amplitude from
dominating the shape comparison. RMS luma error is retained separately so the
normalization does not hide amplitude.

The low-frequency ratio is the fraction of circular-spectrum energy below
0.25 Nyquist. The reported anisotropy is

```text
A = 10 log10(variance_theta(P) / mean_theta(P)^2) dB
```

over angular sectors above 0.05 Nyquist. More-negative values have less
angular variation and are therefore more isotropic under this definition.
Spectral flatness is the geometric-to-arithmetic mean power ratio. It helps
distinguish a broadly filled spectrum from sparse periodic peaks, even when
both have similar radial averages or anisotropy.

### Results of the controlled flat-field run

The true 8-bit results at revision `f2c138d8f` establish several distinct
properties:

- Low-frequency suppression is not separated cleanly by policy family.
  Burkes and Sierra-1 put only 0.053 and 0.056 percent of their AC energy
  below 0.25 Nyquist, while Atkinson and `lso2` put 4.355 and 3.125 percent
  there. The three positional methods range from 1.370 through 4.637 percent.
  Kernel family alone therefore does not predict the measured spectrum.
- `bluenoise` has the lowest aggregate anisotropy, -20.5 dB. Its low spectral
  flatness, 0.002, and visible frequency comb also expose the embedded
  64-by-64 tile. Isotropy does not imply aperiodicity.
- `a_dither` has substantial angular variance, 5.8 dB, and near-zero spectral
  flatness because its arithmetic threshold rule produces a sparse oriented
  lattice. `x_dither` is more angularly balanced at -9.7 dB and has high
  measured flatness, 0.398, although its two-dimensional spectrum
  still exposes deterministic structure.
- Raster-scan diffusion spans from -6.8 dB for Atkinson through 7.4 dB for
  Burkes. Broad kernels are not uniformly more isotropic: Sierra-3 measures
  -0.2 dB, while Jarvis--Judice--Ninke measures 4.9 dB. Precision, rounding,
  coefficients, and scan order all contribute to the realized pattern.
- `none` maps each constant input to one constant palette entry. Subtracting
  the mean removes all of its error energy, so its AC spectrum and isotropy
  are undefined rather than zero. It has the smallest RMS luma error in this
  experiment; shaping error spatially is not the same as minimizing
  independent per-pixel error.

The complete scalar values are in
[`dither-spectrum-summary.csv`](measurements/dither-spectrum-summary.csv),
the 64-bin radial curves are in
[`dither-spectrum-curves.csv`](measurements/dither-spectrum-curves.csv),
and exact commands, hashes, tool versions, and build configuration are in
[`dither-spectrum-run.json`](measurements/dither-spectrum-run.json).

### Controlled spectrum protocol

The script generates 512-by-512 constant RGB P6 fields in memory at the 15
integer tones nearest the decision thresholds of the fixed 16-level `gray4`
palette. It analyzes the central 256-by-256 crop to reduce image-boundary
effects. All methods use an 8-bit gamma-RGB palette-application path, direct
`--lookup-policy=none`, one worker, raster scan, and disabled GPU assistance.
The output is captured as palette-preserving PNG and decoded in memory.

Explicit raster order makes the comparison about the selected policy rather
than its default scan setting. Fixed palette construction removes palette
generation as another variable. The protocol does not measure color-channel
interactions, natural-image gradients and edges, serpentine scan, parallel
band seams, GPU behavior, animation, or temporal spectra. The natural-image
MS-SSIM, Delta E00, size, and latency sweep below remains necessary.

### Reproducing the spectrum figures

Configure an Autotools build, install Python NumPy, Pillow, and Matplotlib,
commit the implementation to be measured, and run this one command from a
tracked-clean worktree:

```sh
PYTHON=.venv/bin/python tools/reproduce_dither_spectrum_measurements.sh
```

The shell runner rebuilds `img2sixel`, generates the synthetic inputs in
memory, executes all 13 methods over all 15 tones, writes the two PNG figures
and both CSV files, records provenance, and runs the completeness checker. An
optional first argument selects another output directory. To validate existing
artifacts without measuring again, run:

```sh
.venv/bin/python tools/check_dither_spectrum_measurements.py \
  docs/encoder/palette-application/dithering/measurements
```

The runner refuses to publish measurements from a dirty tracked worktree, and
the checker independently rejects such provenance. Rerun the one-shot command
after changes to a dither policy, scan behavior, palette application, fixed
palette values, image output, or the spectral-analysis scripts. Review the
plots, CSV values, metadata, and prose together before committing regenerated
results.

## Measured static-image quality, size, and speed

These figures and tables are historical, before integer carry and canonical Stucki/Sierra 2 coefficients. See [integer carry measurements](#historical-integer-carry-measurements) for the separately recorded integer-carry implementation.

### Questions and scope

The checked-in comparison asks how each concrete spatial `-d` method changes:

1. spatially pooled decoded-image quality across palette sizes;
2. mean per-pixel color error as a secondary diagnostic; and
3. encoded SIXEL byte size; and
4. end-to-end single-image latency.

MS-SSIM is the primary quality metric because dithering deliberately trades
independent per-pixel error for spatially distributed error. Mean Delta E00 is
retained as a reference value, but a lower mean Delta E00 does not establish a
better dither pattern.

The sweep covers `none`, `fs`, `atkinson`, `jajuni`, `stucki`, `burkes`, all
three Sierra variants, `lso2`, `a_dither`, `x_dither`, and `bluenoise`.
`auto` is excluded because it selects another method according to palette
size.

Thirteen overlapping lines would make exact comparisons difficult. Each
figure therefore uses shared-scale small multiples: one panel compares one
method with the no-dither reference.

### MS-SSIM: primary quality view

![MS-SSIM for each spatial dither method compared with no dithering](measurements/dither-policy-ms-ssim.png)

Higher is better. The values are stored with the Delta E00 reference values in
[`dither-policy-quality.csv`](measurements/dither-policy-quality.csv).

### Mean Delta E00: reference view

![Mean Delta E00 for each spatial dither method compared with no dithering](measurements/dither-policy-delta-e00.png)

Lower is better, but this spatially unpooled mean penalizes the local color
changes used to shape error. Read it as a diagnostic alongside MS-SSIM, not as
the primary dither ranking.

### Encoded SIXEL size

![Encoded SIXEL size for each spatial dither method compared with no dithering](measurements/dither-policy-size.png)

Lower is smaller. Each value is the exact byte length of the same SIXEL stdout
stream decoded for the quality measurement, including the DCS envelope,
palette definitions, and image data. The values and ratios to `none` are in
[`dither-policy-size.csv`](measurements/dither-policy-size.csv).

### End-to-end speed

![Median end-to-end runtime for each spatial dither method compared with no dithering](measurements/dither-policy-speed.png)

Each point is the median of nine fresh processes after two warm-up rounds; the
bars show the interquartile range. The complete samples and command templates
are in
[`dither-policy-speed.csv`](measurements/dither-policy-speed.csv).

### Observed tradeoffs

The two ends of the measured palette-size range are summarized below. The CSV
retains more digits; rounding here is for readability.

| Method | MS-SSIM, `K=8` | Mean Delta E00, `K=8` | MS-SSIM, `K=256` | Mean Delta E00, `K=256` |
| --- | ---: | ---: | ---: | ---: |
| `none` | 0.913809 | 5.7147 | 0.989294 | 1.9048 |
| `fs` | 0.916997 | 7.1031 | 0.992358 | 2.1621 |
| `atkinson` | 0.932078 | 5.9910 | 0.989313 | 1.9201 |
| `jajuni` | 0.881341 | 7.0512 | 0.990272 | 2.1140 |
| `stucki` | 0.930779 | 6.2858 | 0.991722 | 1.9975 |
| `burkes` | 0.917406 | 6.8457 | 0.991449 | 2.1335 |
| `sierra1` | 0.906065 | 7.2963 | 0.992230 | 2.2692 |
| `sierra2` | 0.927969 | 6.0785 | 0.989960 | 1.9492 |
| `sierra3` | 0.882446 | 7.0870 | 0.990129 | 2.1531 |
| `lso2` | 0.936901 | 6.2211 | 0.992889 | 2.2148 |
| `a_dither` | 0.922389 | 5.7429 | 0.991945 | 2.1713 |
| `x_dither` | 0.917538 | 5.7221 | 0.991342 | 2.0103 |
| `bluenoise` | 0.914826 | 5.7162 | 0.990088 | 1.9112 |

At `K=8`, `lso2`, Atkinson, Stucki, and Sierra-2 improve MS-SSIM over
`none` by 0.023092, 0.018269, 0.016970, and 0.014160 respectively. Floyd--
Steinberg, Burkes, and all three positional methods also improve it, while
Jarvis--Judice--Ninke and Sierra variants 1 and 3 reduce it. At `K=256`, every
measured dither is above `none`, although Atkinson's margin is only 0.000019.
This is a reason to test a broader fixture set, not enough evidence to change
the default.

Mean Delta E00 is higher than `none` for every dither in both endpoint rows.
That result is expected rather than contradictory: direct lookup selects the
nearest palette entry in its own lookup metric, while dithering may accept more
local color error to make its spatial arrangement less objectionable. The
blue-noise result at `K=256`, for example, moves mean Delta E00 from 1.9048 to
1.9112 while moving MS-SSIM from 0.989294 to 0.990088.

| Method | Size, `K=8` | Relative to `none` | Size, `K=256` | Relative to `none` |
| --- | ---: | ---: | ---: | ---: |
| `none` | 45.1 KiB | 1.000x | 254.3 KiB | 1.000x |
| `fs` | 112.5 KiB | 2.493x | 320.3 KiB | 1.259x |
| `atkinson` | 75.9 KiB | 1.681x | 257.7 KiB | 1.013x |
| `jajuni` | 102.8 KiB | 2.277x | 290.8 KiB | 1.143x |
| `stucki` | 93.0 KiB | 2.060x | 289.2 KiB | 1.137x |
| `burkes` | 103.3 KiB | 2.288x | 307.1 KiB | 1.207x |
| `sierra1` | 115.7 KiB | 2.563x | 335.0 KiB | 1.317x |
| `sierra2` | 82.5 KiB | 1.827x | 272.1 KiB | 1.070x |
| `sierra3` | 104.0 KiB | 2.305x | 290.8 KiB | 1.144x |
| `lso2` | 90.0 KiB | 1.994x | 336.1 KiB | 1.321x |
| `a_dither` | 53.0 KiB | 1.174x | 345.9 KiB | 1.360x |
| `x_dither` | 48.7 KiB | 1.079x | 305.7 KiB | 1.202x |
| `bluenoise` | 46.6 KiB | 1.032x | 265.8 KiB | 1.045x |

Every measured dither produces a larger stream than `none` at every measured
`K`. Blue noise has the smallest size overhead through `K=64`, starting at
3.2 percent for `K=8`; Atkinson is smallest at `K=128` and `K=256`, reaching
1.3 percent at the latter endpoint. Sierra-1 is largest through `K=64`,
reaching 2.563x at `K=8`; `a_dither` is largest at `K=128` and `K=256`,
reaching 1.360x at the latter endpoint.

The size curve materially changes the quality-only interpretation. `lso2` has
the best MS-SSIM at both endpoints, but costs 99.4 percent more bytes at `K=8`
and 32.1 percent more at `K=256`. The positional methods are inexpensive in
CPU time, but that does not make them uniformly inexpensive to transmit:
`a_dither` is nearly baseline speed while producing the largest `K=256`
stream. Dithering changes the spatial sequence of palette indices, which in
turn changes SIXEL plane selection and run-length opportunities.

| Method | Median, `K=8` | Relative to `none` | Median, `K=256` | Relative to `none` |
| --- | ---: | ---: | ---: | ---: |
| `none` | 56.5 ms | 1.00x | 142.2 ms | 1.00x |
| `fs` | 58.8 ms | 1.04x | 147.0 ms | 1.03x |
| `atkinson` | 58.3 ms | 1.03x | 146.0 ms | 1.03x |
| `jajuni` | 62.9 ms | 1.11x | 152.9 ms | 1.08x |
| `stucki` | 62.9 ms | 1.11x | 152.0 ms | 1.07x |
| `burkes` | 62.1 ms | 1.10x | 148.9 ms | 1.05x |
| `sierra1` | 57.7 ms | 1.02x | 147.5 ms | 1.04x |
| `sierra2` | 61.1 ms | 1.08x | 150.4 ms | 1.06x |
| `sierra3` | 62.8 ms | 1.11x | 150.6 ms | 1.06x |
| `lso2` | 64.1 ms | 1.13x | 152.6 ms | 1.07x |
| `a_dither` | 58.0 ms | 1.03x | 146.2 ms | 1.03x |
| `x_dither` | 56.5 ms | 1.00x | 146.1 ms | 1.03x |
| `bluenoise` | 58.2 ms | 1.03x | 149.5 ms | 1.05x |

The positional methods remain within five percent of `none` at both
endpoints. Fixed-stencil and table-driven diffusion cost more: at `K=8` their
measured slowdown ranges from 1.02x for Sierra-1 to 1.13x for `lso2`. The
relative gap generally shrinks at `K=256` because the
controlled direct lookup is `Theta(P K)` and dominates more of the total as
the palette grows. For example, `lso2` adds about 7.6 ms at `K=8` and
10.4 ms at `K=256`, although its displayed ratio changes from 1.13x to 1.07x.
The figure therefore measures user-visible end-to-end latency; it is not an
isolated comparison of kernel arithmetic.

### Controlled protocol

The curves were measured on 2026-09-06 from a clean Autotools build of revision
`f2c138d8f` on macOS 26.5.1 arm64. The input is
[`images/snake.png`](../../../../images/snake.png), and the sweep uses `K = 8, 16,
32, 64, 128, 256`. Palette generation is controlled with seeded K-means, Ward
final merging, and OKLab clustering. Palette application remains in gamma RGB.
Direct `--lookup-policy=none` avoids adding an approximate lookup policy to the
quality comparison. GPU assistance is disabled, and one worker avoids
parallel-band seams and scan-history differences.

The requested `--precision-policy=auto` is required to resolve to `work=rgb888`; a
float-promoted command is a different experiment. The matched precision
cross-section in [Encoder Working Precision](../../precision/README.md#dither-policies)
shows why this matters: dither residual arithmetic changes quality, size, and
speed rather than merely changing an internal representation.

Every spatial method uses explicit raster order so the figure compares kernels under one scan contract. This intentionally overrides `lso2`'s normal serpentine default. The positional-method strengths are pinned to explicit fixed values, and the blue-noise phase and channel mode are explicit. The command shape is:

```text
img2sixel \
  --threading-policy=greedy:global_budget=1 --precision-policy=auto --quality=full \
  --loaders=libpng! \
  --quantize-model=kmeans:seed=1 --merge-policy=ward -Xoklab -Wsrgb \
  --diffusion=METHOD:scan=raster \
  --gpu-policy=off --lookup-policy=none -p K \
  images/snake.png
```

The Sierra, positional, and blue-noise rows add their explicit variant or
parameter tokens. The exact commands, source revision, executable hashes,
input hash, build configuration, and timing protocol are recorded in
[`dither-policy-run.json`](measurements/dither-policy-run.json).

### Reproducing the curves

Configure an Autotools build with libpng and the assessment tools, install
Python Matplotlib, commit the implementation being measured, and run from a
tracked-clean worktree:

```sh
PYTHON=.venv/bin/python tools/reproduce_dither_policy_measurements.sh
```

The Python override is only an example. The runner rebuilds `img2sixel` and
`lsqa`, removes inherited `SIXEL_*` variables, generates all figures and CSVs,
records provenance, and validates the complete quality, size, and speed
Cartesian sets of 13 methods and six palette sizes. The size is taken from the
same in-memory stream sent to `lsqa`; no second size-only encode is used.
`DITHER_POLICY_WARMUPS` and `DITHER_POLICY_RUNS` change the timing budget; a run
with different values is a different protocol.

Rerun the complete command after changes to dither kernels, scan order,
palette application, quantization, loading, SIXEL decoding, `lsqa`, compiler
optimization, or the measurement scripts. Review the CSV, plots, and written
interpretation together.

### Interpretation limits

- One natural image does not characterize gradients, flat fills, edges, alpha
  boundaries, or every spatial frequency. Do not choose a default from this
  fixture alone.
- MS-SSIM is spatially pooled but does not itself measure temporal stability,
  SIXEL size, palette-index chatter, or band seams.
- Mean Delta E00 hides worst-case pixels and the spatial spectrum of error.
- Encoded size is content- and encoder-dependent. It does not predict a
  transport's compression ratio, latency, or terminal rendering cost.
- The speed curve includes loading, palette generation, direct lookup, and
  SIXEL encoding. It is not an isolated kernel microbenchmark.
- The explicit raster sweep compares kernels, not their complete default
  configurations. Scan order and positional strength need separate sweeps.

## Implementation and tests

Policy selection and application are coordinated in
[`dither.c`](../../../../src/dither.c). Dispatch is in
[`dither-policy.c`](../../../../src/dither-policy.c), with implementations in the
`src/dither-policy-*.c` files and shared behavior in
[`dither-common-pipeline.c`](../../../../src/dither-common-pipeline.c). Focused tests
are under [`tests/dither`](../../../../tests/dither).

For the full context, read [Encoding Pipeline](../../pipeline/README.md) and
[Lookup Policy](../lookup-policy/README.md).

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

The positional migration is covered by the following focused value and dispatch tests. The broader method comparisons above are image-quality measurements, not substitutes for these arithmetic contracts.

| ID | Contract | Owning test |
| --- | --- | --- |
| POS-01 | a zero gamma | [tests/dither/a-dither/0011_a_zero_gamma.t](../../../../tests/dither/a-dither/0011_a_zero_gamma.t) |
| POS-02 | a zero linear | [tests/dither/a-dither/0012_a_zero_linear.t](../../../../tests/dither/a-dither/0012_a_zero_linear.t) |
| POS-03 | a zero oklab | [tests/dither/a-dither/0013_a_zero_oklab.t](../../../../tests/dither/a-dither/0013_a_zero_oklab.t) |
| POS-04 | a zero cielab | [tests/dither/a-dither/0014_a_zero_cielab.t](../../../../tests/dither/a-dither/0014_a_zero_cielab.t) |
| POS-05 | a zero din99d | [tests/dither/a-dither/0015_a_zero_din99d.t](../../../../tests/dither/a-dither/0015_a_zero_din99d.t) |
| POS-06 | a bias gamma | [tests/dither/a-dither/0016_a_bias_gamma.t](../../../../tests/dither/a-dither/0016_a_bias_gamma.t) |
| POS-07 | a bias lab | [tests/dither/a-dither/0017_a_bias_lab.t](../../../../tests/dither/a-dither/0017_a_bias_lab.t) |
| POS-08 | a byte saturation | [tests/dither/a-dither/0018_a_byte_saturation.t](../../../../tests/dither/a-dither/0018_a_byte_saturation.t) |
| POS-09 | a absolute band | [tests/dither/a-dither/0019_a_absolute_band.t](../../../../tests/dither/a-dither/0019_a_absolute_band.t) |
| POS-10 | a large coordinates | [tests/dither/a-dither/0020_a_large_coordinates.t](../../../../tests/dither/a-dither/0020_a_large_coordinates.t) |
| POS-11 | a reprepare | [tests/dither/a-dither/0021_a_reprepare.t](../../../../tests/dither/a-dither/0021_a_reprepare.t) |
| POS-12 | x zero gamma | [tests/dither/x-dither/0008_x_zero_gamma.t](../../../../tests/dither/x-dither/0008_x_zero_gamma.t) |
| POS-13 | x zero linear | [tests/dither/x-dither/0009_x_zero_linear.t](../../../../tests/dither/x-dither/0009_x_zero_linear.t) |
| POS-14 | x zero oklab | [tests/dither/x-dither/0010_x_zero_oklab.t](../../../../tests/dither/x-dither/0010_x_zero_oklab.t) |
| POS-15 | x zero cielab | [tests/dither/x-dither/0011_x_zero_cielab.t](../../../../tests/dither/x-dither/0011_x_zero_cielab.t) |
| POS-16 | x zero din99d | [tests/dither/x-dither/0012_x_zero_din99d.t](../../../../tests/dither/x-dither/0012_x_zero_din99d.t) |
| POS-17 | x bias gamma | [tests/dither/x-dither/0013_x_bias_gamma.t](../../../../tests/dither/x-dither/0013_x_bias_gamma.t) |
| POS-18 | x bias lab | [tests/dither/x-dither/0014_x_bias_lab.t](../../../../tests/dither/x-dither/0014_x_bias_lab.t) |
| POS-19 | x byte saturation | [tests/dither/x-dither/0015_x_byte_saturation.t](../../../../tests/dither/x-dither/0015_x_byte_saturation.t) |
| POS-20 | x absolute band | [tests/dither/x-dither/0016_x_absolute_band.t](../../../../tests/dither/x-dither/0016_x_absolute_band.t) |
| POS-21 | x large coordinates | [tests/dither/x-dither/0017_x_large_coordinates.t](../../../../tests/dither/x-dither/0017_x_large_coordinates.t) |
| POS-22 | x reprepare | [tests/dither/x-dither/0018_x_reprepare.t](../../../../tests/dither/x-dither/0018_x_reprepare.t) |
| POS-23 | blue zero gamma | [tests/dither/bluenoise/0023_blue_zero_gamma.t](../../../../tests/dither/bluenoise/0023_blue_zero_gamma.t) |
| POS-24 | blue zero linear | [tests/dither/bluenoise/0024_blue_zero_linear.t](../../../../tests/dither/bluenoise/0024_blue_zero_linear.t) |
| POS-25 | blue zero oklab | [tests/dither/bluenoise/0025_blue_zero_oklab.t](../../../../tests/dither/bluenoise/0025_blue_zero_oklab.t) |
| POS-26 | blue zero cielab | [tests/dither/bluenoise/0026_blue_zero_cielab.t](../../../../tests/dither/bluenoise/0026_blue_zero_cielab.t) |
| POS-27 | blue zero din99d | [tests/dither/bluenoise/0027_blue_zero_din99d.t](../../../../tests/dither/bluenoise/0027_blue_zero_din99d.t) |
| POS-28 | blue bias gamma | [tests/dither/bluenoise/0028_blue_bias_gamma.t](../../../../tests/dither/bluenoise/0028_blue_bias_gamma.t) |
| POS-29 | blue bias lab | [tests/dither/bluenoise/0029_blue_bias_lab.t](../../../../tests/dither/bluenoise/0029_blue_bias_lab.t) |
| POS-30 | blue byte saturation | [tests/dither/bluenoise/0030_blue_byte_saturation.t](../../../../tests/dither/bluenoise/0030_blue_byte_saturation.t) |
| POS-31 | blue absolute band | [tests/dither/bluenoise/0031_blue_absolute_band.t](../../../../tests/dither/bluenoise/0031_blue_absolute_band.t) |
| POS-32 | blue large coordinates | [tests/dither/bluenoise/0032_blue_large_coordinates.t](../../../../tests/dither/bluenoise/0032_blue_large_coordinates.t) |
| POS-33 | blue reprepare | [tests/dither/bluenoise/0033_blue_reprepare.t](../../../../tests/dither/bluenoise/0033_blue_reprepare.t) |
| POS-34 | blue gradient endpoints | [tests/dither/bluenoise/0034_blue_gradient_endpoints.t](../../../../tests/dither/bluenoise/0034_blue_gradient_endpoints.t) |
| POS-35 | a encoder gamma | [tests/dither/a-dither/0022_a_encoder_gamma.t](../../../../tests/dither/a-dither/0022_a_encoder_gamma.t) |
| POS-36 | a encoder linear | [tests/dither/a-dither/0023_a_encoder_linear.t](../../../../tests/dither/a-dither/0023_a_encoder_linear.t) |
| POS-37 | a encoder oklab | [tests/dither/a-dither/0024_a_encoder_oklab.t](../../../../tests/dither/a-dither/0024_a_encoder_oklab.t) |
| POS-38 | a encoder cielab | [tests/dither/a-dither/0025_a_encoder_cielab.t](../../../../tests/dither/a-dither/0025_a_encoder_cielab.t) |
| POS-39 | a encoder din99d | [tests/dither/a-dither/0026_a_encoder_din99d.t](../../../../tests/dither/a-dither/0026_a_encoder_din99d.t) |
| POS-40 | a encoder p3 | [tests/dither/a-dither/0027_a_encoder_p3.t](../../../../tests/dither/a-dither/0027_a_encoder_p3.t) |
| POS-41 | a encoder byte | [tests/dither/a-dither/0028_a_encoder_byte.t](../../../../tests/dither/a-dither/0028_a_encoder_byte.t) |
| POS-42 | a encoder workers | [tests/dither/a-dither/0029_a_encoder_workers.t](../../../../tests/dither/a-dither/0029_a_encoder_workers.t) |
| POS-43 | x encoder gamma | [tests/dither/x-dither/0019_x_encoder_gamma.t](../../../../tests/dither/x-dither/0019_x_encoder_gamma.t) |
| POS-44 | x encoder linear | [tests/dither/x-dither/0020_x_encoder_linear.t](../../../../tests/dither/x-dither/0020_x_encoder_linear.t) |
| POS-45 | x encoder oklab | [tests/dither/x-dither/0021_x_encoder_oklab.t](../../../../tests/dither/x-dither/0021_x_encoder_oklab.t) |
| POS-46 | x encoder cielab | [tests/dither/x-dither/0022_x_encoder_cielab.t](../../../../tests/dither/x-dither/0022_x_encoder_cielab.t) |
| POS-47 | x encoder din99d | [tests/dither/x-dither/0023_x_encoder_din99d.t](../../../../tests/dither/x-dither/0023_x_encoder_din99d.t) |
| POS-48 | x encoder p3 | [tests/dither/x-dither/0024_x_encoder_p3.t](../../../../tests/dither/x-dither/0024_x_encoder_p3.t) |
| POS-49 | x encoder byte | [tests/dither/x-dither/0025_x_encoder_byte.t](../../../../tests/dither/x-dither/0025_x_encoder_byte.t) |
| POS-50 | x encoder workers | [tests/dither/x-dither/0026_x_encoder_workers.t](../../../../tests/dither/x-dither/0026_x_encoder_workers.t) |
| POS-51 | blue encoder gamma | [tests/dither/bluenoise/0035_blue_encoder_gamma.t](../../../../tests/dither/bluenoise/0035_blue_encoder_gamma.t) |
| POS-52 | blue encoder linear | [tests/dither/bluenoise/0036_blue_encoder_linear.t](../../../../tests/dither/bluenoise/0036_blue_encoder_linear.t) |
| POS-53 | blue encoder oklab | [tests/dither/bluenoise/0037_blue_encoder_oklab.t](../../../../tests/dither/bluenoise/0037_blue_encoder_oklab.t) |
| POS-54 | blue encoder cielab | [tests/dither/bluenoise/0038_blue_encoder_cielab.t](../../../../tests/dither/bluenoise/0038_blue_encoder_cielab.t) |
| POS-55 | blue encoder din99d | [tests/dither/bluenoise/0039_blue_encoder_din99d.t](../../../../tests/dither/bluenoise/0039_blue_encoder_din99d.t) |
| POS-56 | blue encoder p3 | [tests/dither/bluenoise/0040_blue_encoder_p3.t](../../../../tests/dither/bluenoise/0040_blue_encoder_p3.t) |
| POS-57 | blue encoder byte | [tests/dither/bluenoise/0041_blue_encoder_byte.t](../../../../tests/dither/bluenoise/0041_blue_encoder_byte.t) |
| POS-58 | blue encoder workers | [tests/dither/bluenoise/0042_blue_encoder_workers.t](../../../../tests/dither/bluenoise/0042_blue_encoder_workers.t) |
| POS-59 | a byte band | [tests/dither/a-dither/0030_a_byte_band.t](../../../../tests/dither/a-dither/0030_a_byte_band.t) |
| POS-60 | x byte band | [tests/dither/x-dither/0027_x_byte_band.t](../../../../tests/dither/x-dither/0027_x_byte_band.t) |
| POS-61 | blue byte band | [tests/dither/bluenoise/0043_blue_byte_band.t](../../../../tests/dither/bluenoise/0043_blue_byte_band.t) |
| POS-62 | a auto float, palette reuse and reserved-entry count | [tests/dither/a-dither/0032_a_auto_float.t](../../../../tests/dither/a-dither/0032_a_auto_float.t) |
| POS-63 | x auto float, palette reuse and reserved-entry count | [tests/dither/x-dither/0029_x_auto_float.t](../../../../tests/dither/x-dither/0029_x_auto_float.t) |
| POS-64 | blue auto float, palette reuse and reserved-entry count | [tests/dither/bluenoise/0045_blue_auto_float.t](../../../../tests/dither/bluenoise/0045_blue_auto_float.t) |
| POS-65 | a auto byte, palette reuse and reserved-entry count | [tests/dither/a-dither/0033_a_auto_byte.t](../../../../tests/dither/a-dither/0033_a_auto_byte.t) |
| POS-66 | x auto byte, palette reuse and reserved-entry count | [tests/dither/x-dither/0030_x_auto_byte.t](../../../../tests/dither/x-dither/0030_x_auto_byte.t) |
| POS-67 | blue auto byte, palette reuse and reserved-entry count | [tests/dither/bluenoise/0046_blue_auto_byte.t](../../../../tests/dither/bluenoise/0046_blue_auto_byte.t) |
| POS-68 | a strength env, palette reuse and reserved-entry count | [tests/dither/a-dither/0034_a_strength_env.t](../../../../tests/dither/a-dither/0034_a_strength_env.t) |
| POS-69 | x strength env, palette reuse and reserved-entry count | [tests/dither/x-dither/0031_x_strength_env.t](../../../../tests/dither/x-dither/0031_x_strength_env.t) |
| POS-70 | blue strength env, palette reuse and reserved-entry count | [tests/dither/bluenoise/0047_blue_strength_env.t](../../../../tests/dither/bluenoise/0047_blue_strength_env.t) |
| POS-71 | a strength override, palette reuse and reserved-entry count | [tests/dither/a-dither/0035_a_strength_override.t](../../../../tests/dither/a-dither/0035_a_strength_override.t) |
| POS-72 | x strength override, palette reuse and reserved-entry count | [tests/dither/x-dither/0032_x_strength_override.t](../../../../tests/dither/x-dither/0032_x_strength_override.t) |
| POS-73 | blue strength override, palette reuse and reserved-entry count | [tests/dither/bluenoise/0048_blue_strength_override.t](../../../../tests/dither/bluenoise/0048_blue_strength_override.t) |
| AX-12 | CPU/Metal a candidates matches independent coordinate and palette-distance oracles. | [tests/dither/a-dither/0036_a_candidates.t](../../../../tests/dither/a-dither/0036_a_candidates.t) |
| AX-13 | CPU/Metal x candidates matches independent coordinate and palette-distance oracles. | [tests/dither/x-dither/0042_x_candidates.t](../../../../tests/dither/x-dither/0042_x_candidates.t) |
| AX-14 | CPU/Metal a auto strength matches independent coordinate and palette-distance oracles. | [tests/dither/a-dither/0037_a_auto_strength.t](../../../../tests/dither/a-dither/0037_a_auto_strength.t) |
| AX-15 | CPU/Metal x auto strength matches independent coordinate and palette-distance oracles. | [tests/dither/x-dither/0043_x_auto_strength.t](../../../../tests/dither/x-dither/0043_x_auto_strength.t) |
| AX-16 | CPU/Metal a strength precedence matches independent coordinate and palette-distance oracles. | [tests/dither/a-dither/0038_a_strength_precedence.t](../../../../tests/dither/a-dither/0038_a_strength_precedence.t) |
| AX-17 | CPU/Metal x strength precedence matches independent coordinate and palette-distance oracles. | [tests/dither/x-dither/0044_x_strength_precedence.t](../../../../tests/dither/x-dither/0044_x_strength_precedence.t) |
| POS-74 | GPU auto strength matches independently specified CPU amplitudes across palette reuse and a reserved omission entry | [tests/dither/bluenoise/0050_auto_strength_p256_cold.t](../../../../tests/dither/bluenoise/0050_auto_strength_p256_cold.t), [tests/dither/bluenoise/0057_auto_strength_p64_after_p256.t](../../../../tests/dither/bluenoise/0057_auto_strength_p64_after_p256.t), [tests/dither/bluenoise/0058_auto_strength_reserved65_after_p64.t](../../../../tests/dither/bluenoise/0058_auto_strength_reserved65_after_p64.t), [tests/dither/bluenoise/0059_auto_strength_p16_after_reserved65.t](../../../../tests/dither/bluenoise/0059_auto_strength_p16_after_reserved65.t), [tests/dither/bluenoise/0060_auto_strength_p2_after_p16.t](../../../../tests/dither/bluenoise/0060_auto_strength_p2_after_p16.t), [tests/dither/bluenoise/0061_auto_strength_p1_after_p2.t](../../../../tests/dither/bluenoise/0061_auto_strength_p1_after_p2.t), [tests/dither/bluenoise/0062_auto_strength_p256_after_p1.t](../../../../tests/dither/bluenoise/0062_auto_strength_p256_after_p1.t) |
| POS-75 | GPU none: prepared settings remain frozen and match a scalar byte oracle | [tests/dither/gpu-direct/0017_gpu_none_snapshot.t](../../../../tests/dither/gpu-direct/0017_gpu_none_snapshot.t) |
| POS-76 | GPU none: wrong-method configuration preserves the prior settings | [tests/dither/gpu-direct/0018_gpu_none_reject_method.t](../../../../tests/dither/gpu-direct/0018_gpu_none_reject_method.t) |
| POS-77 | GPU none: intervening policy dispatch preserves a live plan and byte indexes | [tests/dither/gpu-direct/0019_gpu_none_isolation.t](../../../../tests/dither/gpu-direct/0019_gpu_none_isolation.t) |
| POS-78 | GPU a: prepared settings remain frozen and match a scalar byte oracle | [tests/dither/a-dither/0040_gpu_a_snapshot.t](../../../../tests/dither/a-dither/0040_gpu_a_snapshot.t) |
| POS-79 | GPU a: wrong-method configuration preserves the prior settings | [tests/dither/a-dither/0041_gpu_a_reject_method.t](../../../../tests/dither/a-dither/0041_gpu_a_reject_method.t) |
| POS-80 | GPU a: intervening policy dispatch preserves a live plan and byte indexes | [tests/dither/a-dither/0042_gpu_a_isolation.t](../../../../tests/dither/a-dither/0042_gpu_a_isolation.t) |
| POS-81 | GPU x: prepared settings remain frozen and match a scalar byte oracle | [tests/dither/x-dither/0046_gpu_x_snapshot.t](../../../../tests/dither/x-dither/0046_gpu_x_snapshot.t) |
| POS-82 | GPU x: wrong-method configuration preserves the prior settings | [tests/dither/x-dither/0047_gpu_x_reject_method.t](../../../../tests/dither/x-dither/0047_gpu_x_reject_method.t) |
| POS-83 | GPU x: intervening policy dispatch preserves a live plan and byte indexes | [tests/dither/x-dither/0048_gpu_x_isolation.t](../../../../tests/dither/x-dither/0048_gpu_x_isolation.t) |
| POS-84 | GPU blue: prepared settings remain frozen and match a scalar byte oracle | [tests/dither/bluenoise/0053_gpu_blue_snapshot.t](../../../../tests/dither/bluenoise/0053_gpu_blue_snapshot.t) |
| POS-85 | GPU blue: wrong-method configuration preserves the prior settings | [tests/dither/bluenoise/0054_gpu_blue_reject_method.t](../../../../tests/dither/bluenoise/0054_gpu_blue_reject_method.t) |
| POS-86 | GPU blue: intervening policy dispatch preserves a live plan and byte indexes | [tests/dither/bluenoise/0055_gpu_blue_isolation.t](../../../../tests/dither/bluenoise/0055_gpu_blue_isolation.t) |
| POS-87 | GPU none: a reused context can return to FS after the positional component | [tests/dither/gpu-direct/0020_gpu_none_reconfigure.t](../../../../tests/dither/gpu-direct/0020_gpu_none_reconfigure.t) |
| POS-88 | GPU a: a reused context can return to FS after the positional component | [tests/dither/a-dither/0043_gpu_a_reconfigure.t](../../../../tests/dither/a-dither/0043_gpu_a_reconfigure.t) |
| POS-89 | GPU x: a reused context can return to FS after the positional component | [tests/dither/x-dither/0049_gpu_x_reconfigure.t](../../../../tests/dither/x-dither/0049_gpu_x_reconfigure.t) |
| POS-90 | GPU blue: a reused context can return to FS after the positional component | [tests/dither/bluenoise/0056_gpu_blue_reconfigure.t](../../../../tests/dither/bluenoise/0056_gpu_blue_reconfigure.t) |

### Option routing

| ID | Contract | Owning test |
| --- | --- | --- |
| DOPT-01 | Unknown `-d` base values are rejected. | [tests/cli/dither-options/0003_option_matching_diffusion_unknown_base_value_rejected.t](../../../../tests/cli/dither-options/0003_option_matching_diffusion_unknown_base_value_rejected.t) |

### Quality regression tests

The following 64x64 snake comparisons pin the admitted float path and verify actual positional dispatch, then evaluate MS-SSIM with explicit sRGB interpretation and linear float luminance. Their threshold follows the [shared quality policy](../../../quality/measurement-policy.md); exact candidate and palette arithmetic belongs to the behavioral contracts above.

| ID | Contract | Owning test |
| --- | --- | --- |
| POSQ-1 | Native a positional quality | [tests/dither/a-dither/0031_a_native_quality.t](../../../../tests/dither/a-dither/0031_a_native_quality.t) |
| POSQ-2 | Native x positional quality | [tests/dither/x-dither/0028_x_native_quality.t](../../../../tests/dither/x-dither/0028_x_native_quality.t) |
| POSQ-3 | Native blue positional quality | [tests/dither/bluenoise/0044_blue_native_quality.t](../../../../tests/dither/bluenoise/0044_blue_native_quality.t) |

### Coverage limits

These tests cover opaque three-channel CPU candidates and the selected native float palette path. The GPU controls cover arithmetic candidates, automatic amplitudes, environment/numeric precedence and exclusion of a reserved omission key from the count. Metal admits gamma RGB888 with none, a_dither, x_dither or bluenoise and direct or Eytzinger lookup under AUTO; unsupported shapes fall back to CPU. FORCE retains its explicit error contract. A/X coordinate arithmetic, byte truncation and saturation match the CPU kernels. No neighbor error buffer or blue-noise texture sampling is needed for A/X. These tests do not establish temporal history, general transparency handling, or every blue-noise phase/gradient combination. Byte controls protect the serial candidate rule, which uses absolute image coordinates so that output does not depend on band boundaries. The [quality measurements](#a_dither-addition-based-positional-dither) describe their recorded configurations and do not cover every combination of candidate path, palette path, and dither method.

### Undithered bulk rows

| ID | Contract | Owning test |
| --- | --- | --- |
| DNONE-01 | Bulk and generic rows agree in byte and float modes, retain work-buffer and notification behavior, and honor transparent, clipped and 6delta pixels. | [tests/lookup/none/0003_lookup_none_batch_fences.c](../../../../tests/lookup/none/0003_lookup_none_batch_fences.c), [tests/lookup/none/0003_lookup_none_batch_fences.t](../../../../tests/lookup/none/0003_lookup_none_batch_fences.t) |

### Byte carry numeric contracts

| ID | Contract | Owning test |
| --- | --- | --- |
| BC-01 | Kernel coefficients. | [tests/dither/carry/0001_carry_kernel_coefficients.t](../../../../tests/dither/carry/0001_carry_kernel_coefficients.t) |
| BC-02 | Deadzone below. | [tests/dither/carry/0002_carry_deadzone_below.t](../../../../tests/dither/carry/0002_carry_deadzone_below.t) |
| BC-03 | Deadzone boundary. | [tests/dither/carry/0003_carry_deadzone_boundary.t](../../../../tests/dither/carry/0003_carry_deadzone_boundary.t) |
| BC-04 | Deadzone disabled. | [tests/dither/carry/0004_carry_deadzone_disabled.t](../../../../tests/dither/carry/0004_carry_deadzone_disabled.t) |
| BC-05 | Soft direction. | [tests/dither/carry/0005_processing_dither_carry_carry_soft_direction.t](../../../../tests/dither/carry/0005_processing_dither_carry_carry_soft_direction.t) |
| BC-06 | Soft inside. | [tests/dither/carry/0006_carry_soft_inside.t](../../../../tests/dither/carry/0006_carry_soft_inside.t) |
| BC-07 | Hard channels. | [tests/dither/carry/0007_carry_hard_channels.t](../../../../tests/dither/carry/0007_carry_hard_channels.t) |
| BC-08 | None extended. | [tests/dither/carry/0008_carry_none_extended.t](../../../../tests/dither/carry/0008_carry_none_extended.t) |
| BC-09 | Signed conservation. | [tests/dither/carry/0009_carry_signed_conservation.t](../../../../tests/dither/carry/0009_carry_signed_conservation.t) |
| BC-10 | Symmetric rounding. | [tests/dither/carry/0010_carry_symmetric_rounding.t](../../../../tests/dither/carry/0010_carry_symmetric_rounding.t) |
| BC-11 | Gray fs. | [tests/dither/carry/0011_carry_gray_fs.t](../../../../tests/dither/carry/0011_carry_gray_fs.t) |
| BC-12 | Atkinson complementary-tone symmetry; 6/8 attenuation remains. | [tests/dither/carry/0012_carry_gray_atkinson_symmetry.t](../../../../tests/dither/carry/0012_carry_gray_atkinson_symmetry.t) |
| BC-13 | Gray jajuni. | [tests/dither/carry/0013_carry_gray_jajuni.t](../../../../tests/dither/carry/0013_carry_gray_jajuni.t) |
| BC-14 | Gray stucki. | [tests/dither/carry/0014_carry_gray_stucki.t](../../../../tests/dither/carry/0014_carry_gray_stucki.t) |
| BC-15 | Gray burkes. | [tests/dither/carry/0015_carry_gray_burkes.t](../../../../tests/dither/carry/0015_carry_gray_burkes.t) |
| BC-16 | Gray sierra1. | [tests/dither/carry/0016_carry_gray_sierra1.t](../../../../tests/dither/carry/0016_carry_gray_sierra1.t) |
| BC-17 | Gray sierra2. | [tests/dither/carry/0017_carry_gray_sierra2.t](../../../../tests/dither/carry/0017_carry_gray_sierra2.t) |
| BC-18 | Gray sierra3. | [tests/dither/carry/0018_carry_gray_sierra3.t](../../../../tests/dither/carry/0018_carry_gray_sierra3.t) |
| BC-19 | Deadzone CLI, compact spelling and environment produce identical output; explicit CLI wins. | [tests/cli/dither-options/0042_diffusion_deadzone_image_regression.t](../../../../tests/cli/dither-options/0042_diffusion_deadzone_image_regression.t) |
| BC-20 | All spatial option scopes accept decimals, reject invalid values and reset defaults. | [tests/dither/carry/0019_carry_option_scope.t](../../../../tests/dither/carry/0019_carry_option_scope.t) |
| BC-21 | Carry allocation failure returns an error before output or source changes. | [tests/dither/carry/0020_carry_allocation_failure.t](../../../../tests/dither/carry/0020_carry_allocation_failure.t) |
| BC-22 | Retained feedback with incoming carry (keep_early_incoming). | [tests/dither/carry/0021_carry_keep_early_incoming.t](../../../../tests/dither/carry/0021_carry_keep_early_incoming.t) |
| BC-23 | Retained feedback with incoming carry (keep_lookup_incoming). | [tests/dither/carry/0022_carry_keep_lookup_incoming.t](../../../../tests/dither/carry/0022_carry_keep_lookup_incoming.t) |
| BC-24 | Integer candidate rounding matches an independent exact rational reference at every bounded half tie and adjacent numerator for all kernel denominators, plus deterministic full-range samples. | [tests/dither/carry/0023_carry_rational_rounding.t](../../../../tests/dither/carry/0023_carry_rational_rounding.t) |
| BC-25 | Prepared integer soft bounds and spherical double deadzone decisions match the independent reference, including adjacent representable thresholds and all byte source values. | [tests/dither/carry/0024_carry_rational_bounds.t](../../../../tests/dither/carry/0024_carry_rational_bounds.t) |
| BC-26 | Specialized stencil candidates and indices match the generic scan with exact rational candidate arithmetic for narrow edges, bottom rows, absolute parity, warm-up rows, masks, perturbed FS and retained-color skip/diffuse. | [tests/dither/carry/0025_carry_rational_stencil.t](../../../../tests/dither/carry/0025_carry_rational_stencil.t) |
| BC-27 | Hard candidates match the frozen double reference. | [tests/dither/carry/0026_carry_hard_double.t](../../../../tests/dither/carry/0026_carry_hard_double.t) |
| BC-28 | Rational soft scaling preserves correction direction within rounding. | [tests/dither/carry/0027_processing_dither_carry_carry_soft_direction.t](../../../../tests/dither/carry/0027_processing_dither_carry_carry_soft_direction.t) |
| BC-29 | The limiting component reaches its rounded integer boundary. | [tests/dither/carry/0028_carry_soft_boundary.t](../../../../tests/dither/carry/0028_carry_soft_boundary.t) |
| BC-30 | Equal positive and negative ratios preserve nearest-even half ties. | [tests/dither/carry/0029_carry_soft_tied_ratios.t](../../../../tests/dither/carry/0029_carry_soft_tied_ratios.t) |
