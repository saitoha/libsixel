# GPU policy

This reference is for CLI users and library integrators configuring `-G` / `--gpu-policy` in `img2sixel` and `sixel2png`. It owns the policy values, the size thresholds, which speed checks `auto` applies at each GPU stage, and when a stage falls back to the CPU or reports an error. The stage documents own what each GPU stage computes: [GPU k-means](../encoder/palette-construction/gpu-kmeans.md), [lookup policy](../encoder/palette-application/lookup-policy/README.md#options), [dequantization](../decoder/dequantization/README.md), and the [encoder execution map](../encoder/execution-map/README.md#gpu-construction-and-load-headroom), which owns the Vulkan load headroom rule.

## Options

```sh
img2sixel -G auto image.png
img2sixel -G auto:P100000:B0 animation.gif
img2sixel --gpu-policy=offload animation.gif
sixel2png -G auto:dequant_threshold=300 -d lso_undither:Vlight < image.six > image.png
```

| Value | Library constant | Meaning |
| --- | --- | --- |
| `off` (default) | `SIXEL_GPU_POLICY_OFF` | Every stage runs on the CPU. |
| `auto` | `SIXEL_GPU_POLICY_AUTO` | A stage uses the GPU when it supports the input and its speed checks expect the GPU to be faster; otherwise it runs on the CPU. |
| `offload` | `SIXEL_GPU_POLICY_OFFLOAD` | A stage uses the GPU whenever it supports the input, even when the GPU is slower, so that the CPU is left free for other work; unsupported input and GPU failures run on the CPU. |
| `force` | `SIXEL_GPU_POLICY_FORCE` | The selected stages must run on the GPU; unsupported input and GPU failures are errors. |

`SIXEL_GPU_POLICY` sets the default value; `-G` takes precedence. The encoder accepts two size suboptions and the decoder one. Each is a minimum pixel count for `auto` and has an environment counterpart that the suboption overrides:

| Suboption | Short form | Environment | Default | Stage |
| --- | --- | --- | --- | --- |
| `palette_threshold=PIXELS` | `PPIXELS` | `SIXEL_GPU_PALETTE_THRESHOLD` | 262144 | Positional palette application and progressive refinement |
| `body_threshold=PIXELS` | `BPIXELS` | `SIXEL_GPU_BODY_THRESHOLD` | 262144 | SIXEL body spelling in thread-disabled WebGPU builds |
| `dequant_threshold=PIXELS` | `DPIXELS` | `SIXEL_GPU_DEQUANT_THRESHOLD` | 262144 | Decoder dequantization |

## Contract

`auto` and `offload` differ only in how a supported stage chooses the device. Both fall back to the CPU, without an error and without changing the output contract of the CPU path, when the stage does not support the input, no device is available, or a GPU attempt fails before it publishes output. `force` reports those cases as errors; the [GPU k-means](../encoder/palette-construction/gpu-kmeans.md) and [dequantization](../decoder/dequantization/README.md) documents list the stage-specific rejections. Indexed still-image encoding applies the palette completely before it opens the SIXEL image under `force`, so a refused request emits no partial image. Macro definitions and animation control sequences precede palette application and can remain in the stream. On Metal, `force` with `--precision-policy=float32` and sRGB working coordinates requires an explicit lookup policy; the encoder reports a missing one before it opens the `-o` file. A refusal that depends on the generated palette comes after that file has been truncated.

With Vulkan, `--precision-policy=float32` enables native FP32 palette application for full frames and opaque delta frames under `-Goffload` or `-Gforce`. The working space can be sRGB, linear sRGB, OKLab, Lab D65 or DIN99d. The output uses the legacy sRGB palette. Masked pixels use the reserved omission index and send no error to their neighbors. All 13 named lookup policies are available. Automatic lookup selects `certlut` for byte-weighted diffusion and the VP-tree otherwise. FHEDT accepts resolutions 64, 128 and 256, default or uniform weights, in-range palette sites and `cache=0`. Point methods include `none`, `a_dither`, `x_dither` and `bluenoise`. FS, Atkinson, Jajuni, Stucki, Burkes, all three Sierra variants and serpentine LSO2 use two cycles of four spatial phases. Their output can differ from serial CPU diffusion. The device reads the source and palette as packed RGB triples, with no byte conversion. For ordinary point mapping the CPU resolves uncertain distances before publication. A retained comparison resolves them on the device. Automatic GPU selection does not use this path.

On Vulkan devices with `shaderFloat64`, opaque RGB888 conversion to the five working spaces, linear sRGB transfer, and spatial refresh activity can run on the GPU. With `--precision-policy=float32` and `-Zdelta`, Vulkan playback checks retained colors against the emitted palette and the working coordinates. Damage origins address the retained canvas while the adaptive deadline uses frame-local coordinates. Diffusion compares corrected samples. Positional methods honor `compare=query`. The Vulkan mapping command also resolves ambiguous point lookups and compares the previous canvas on the device. It writes the shared index and omission planes directly. For diffusion with a positive `-Zdelta:W` weight, a six-row band scan prices nearby registers and retained colors while propagating the resulting error in the working space. ICC working, clustering, or output profiles generally use CPU palette application and keep decisions.

On Metal, opaque playback with FP32 OKLab, default FHEDT, A-dither, legacy sRGB wire color and a temporal delta mask resolves palette application and keep decisions on the device under `force` and `offload`. Opaque unprofiled RGB888 input can be converted directly into the Metal OKLab workspace, with sparse exact rounding repairs in the same allocation. The retained-plane update consumes the same Metal index and omission buffers. Under `force` and `offload` on Metal, opaque legacy-path frames commit selected wire colors with the Metal retained-plane kernel. The commit consumes indexes, the omission mask and the emitted palette, so it is independent of the working coordinates and the profile transform. CPU commit remains available when this stage cannot run. Independent GPU stages follow the requested policy.

`offload` ignores every speed check in the next section, including explicitly set size thresholds: a suboption such as `offload:B1048576` is accepted and has no effect. `offload` and `force` resolve an automatic working space and precision to gamma RGB888 byte application; an explicit precision, working colorspace, native output or GPU k-means construction is preserved. With high-bit-depth input this can make `offload` output differ from `auto` output. On Metal, `--precision-policy=float32 -Wsrgb -Xsrgb --lookup-policy=none` supports FP32 palette application with `-dnone`, `-d a_dither`, `-d x_dither`, `-d bluenoise`, or spatial diffusion with `fs`, `atkinson`, `jajuni`, `stucki`, `burkes`, `sierra` (all three variants), or `lso2` under `offload` and `force` for opaque frames without 6delta. Metal FP32 diffusion uses the four-phase spatial solve on whole frames. LSO2 uses serpentine scanning and accepts both gain curves. The phase order can change indexes relative to CPU scan order. The same Metal FP32 options admit `--lookup-policy=ordered` and `--lookup-policy=blockcull` with each dither method listed above. `auto` uses CPU FP32 palette application.

## Speed checks

Under `auto`, each GPU stage applies the checks in this table before it uses the device. `offload` skips every one of them. `force` skips some and keeps the others, as its column shows.

| Stage | Checks under `auto` | Under `force` |
| --- | --- | --- |
| Palette application, progressive refinement | At least `palette_threshold` pixels | Skipped |
| Decoder dequantization | At least `dequant_threshold` pixels | Skipped |
| Solid sample-region scan | At least 1048576 clipped pixels on WebGPU and 524288 elsewhere, or the `-j` `sample_min` value; Vulkan also requires load headroom | Kept |
| Heckbert median cut (Vulkan) | Load headroom | Skipped |
| Ward merge-pair selection | At least 384 clusters, a prepared device pipeline, and at least 64 merges | Skipped |
| K-means with `backend=auto` | A workload large enough to amortize submission and an already initialized device pipeline | Kept |
| SIXEL body (Vulkan) | Load headroom decides between spelling the body on the device and composing it only | Kept |
| SIXEL body (WebGPU) | At least `body_threshold` pixels, and the CPU/GPU chain comparison described in [feedback placement](../encoder/execution-map/README.md#feedback-placement) | Skipped |

Load headroom is the [Vulkan device load rule](../encoder/execution-map/README.md#gpu-construction-and-load-headroom): the stage uses the device only while the measured device load stays low. Under `offload` it always selects the device.

## Limitations

The fused resident palette path described in the [encoder execution map](../encoder/execution-map/README.md#forced-resident-palette-path) runs only under `force`. Under `offload` the same frames use the ordinary GPU stages. Stages without a GPU implementation for the current backend run on the CPU under every policy; the [acceleration ledger](../acceleration/ledger.md) lists them.

## Implementation map

- [`include/sixel.h.in`](../../include/sixel.h.in) defines the policy constants; the [option registry](../../src/options-registry.c) maps the values and suboptions.
- [`src/gpu-statistics.c`](../../src/gpu-statistics.c) implements the load window step, and [`src/planner-feedback.c`](../../src/planner-feedback.c) places the load-headroom stages from it, selecting the device at once under `offload`.
- [`src/gpu-palette.c`](../../src/gpu-palette.c), [`src/gpu-dequant.c`](../../src/gpu-dequant.c), [`src/progressive.c`](../../src/progressive.c) and [`src/progressive-repair.c`](../../src/progressive-repair.c) apply the size thresholds and fallback rules.
- [`src/filter-sample.c`](../../src/filter-sample.c), [`src/palette-common-merge.c`](../../src/palette-common-merge.c) and [`src/palette-kmeans-build.c`](../../src/palette-kmeans-build.c) apply the sampling, Ward and k-means checks.
- [`src/encoder-core-indexed.inc.h`](../../src/encoder-core-indexed.inc.h) admits GPU body spelling; [`src/encoder.c`](../../src/encoder.c) resolves byte application and the body threshold.

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

| ID | Contract | Owning test |
| --- | --- | --- |
| GP-01 | `offload` selects the device before any load observation and keeps it under full device load. | [tests/palette/sampling/0107_gpu_headroom.t](../../tests/palette/sampling/0107_gpu_headroom.t) |
| GP-02 | `force` and `offload` send a zero body threshold to the body stage; the `auto` default is 262144. | [tests/cli/option-syntax/0095_gpu_body_threshold_image_regression.t](../../tests/cli/option-syntax/0095_gpu_body_threshold_image_regression.t) |
| GP-03 | WebGPU palette application under `offload` runs on the device below the palette threshold and matches CPU bytes. | [tests/platform/webgpu/0001_palette_byte_equivalence.t](../../tests/platform/webgpu/0001_palette_byte_equivalence.t) |
| GP-04 | `auto` and `offload` fall back to CPU-identical output for outputs the WebGPU path does not support. | [tests/platform/webgpu/0004_auto_output_fallback.t](../../tests/platform/webgpu/0004_auto_output_fallback.t) |
| GP-05 | WebGPU body spelling under `force` and `offload` runs on every eligible frame regardless of size and threshold, while `auto` measures the CPU chain. | [tests/platform/webgpu/0005_body_spell_equivalence.t](../../tests/platform/webgpu/0005_body_spell_equivalence.t) |
| GP-06 | Forced Metal FP32 palette application runs the FP32 kernel and produces the same SIXEL stream as CPU application. | [tests/lookup/none/0009_metal_rgbf32_wire.t](../../tests/lookup/none/0009_metal_rgbf32_wire.t) |
| GP-07 | A `force` request that palette application refuses writes no SIXEL bytes, with any worker count. | [tests/cli/option-syntax/0096_gpu_force_fp32_auto_lookup_no_dcs.t](../../tests/cli/option-syntax/0096_gpu_force_fp32_auto_lookup_no_dcs.t) |
| GP-08 | Forced Metal FP32 sRGB application without an explicit lookup policy leaves an existing `-o` file unchanged. | [tests/cli/option-syntax/0099_gpu_force_keeps_output_file.t](../../tests/cli/option-syntax/0099_gpu_force_keeps_output_file.t) |
| GP-09 | Two encoder workers can offload FP32 FS with explicit CPU band settings. | [tests/cli/option-syntax/0097_gpu_offload_fp32_fs_workers.t](../../tests/cli/option-syntax/0097_gpu_offload_fp32_fs_workers.t) |
| GP-10 | Forced Metal RGB8 FS executes with nonzero perturbation and an explicit seed. | [tests/cli/option-syntax/0098_gpu_force_byte_fs_perturb.t](../../tests/cli/option-syntax/0098_gpu_force_byte_fs_perturb.t) |
| GP-11 | Forced Vulkan FP32 A-dither honors an explicit strength and matches CPU output. | [tests/dither/a-dither/0051_vulkan_float32_wire.t](../../tests/dither/a-dither/0051_vulkan_float32_wire.t) |
| GP-12 | Offloaded Vulkan FP32 X-dither uses automatic strength and matches CPU output. | [tests/dither/x-dither/0057_vulkan_float32_wire.t](../../tests/dither/x-dither/0057_vulkan_float32_wire.t) |
| GP-13 | Vulkan FP32 blue noise preserves RGB offsets, signed phase and gradient attenuation. | [tests/dither/bluenoise/0069_vulkan_float32_wire.t](../../tests/dither/bluenoise/0069_vulkan_float32_wire.t) |

### Coverage boundary

The WebGPU tests run only with a thread-disabled WebGPU build and a WebGPU runtime, and skip otherwise. Metal and Vulkan stage choices under `offload` are covered by the headroom unit test and by each stage's own suite, not by a device-level test per stage.
