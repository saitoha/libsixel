# Dithering: `fs` on the GPU

The RGB8 GPU components for `fs` (`dither/fs.<backend>.8bit`) run the Floyd-Steinberg kernel as a spatial error-diffusion solver for RGB8 images in gamma RGB. They are separate components from the CPU `fs` dither and from every other GPU diffusion component. The [dithering reference](README.md) owns the general separation between dither and palette lookup.

## Selection and supported inputs

```sh
img2sixel --gpu-policy=auto --precision-policy=8bit \
  --lookup-policy=ordered -d fs image.png
```

The encoder selects this component when the GPU policy admits an available GPU and the image is RGB8 gamma. Otherwise `fs` stays on its CPU component. The dither keeps `method_for_diffuse` as `fs` and marks the frame's diffusion as running on the GPU; the trace reports `diffuse=fs` with `diffuse_on_gpu=1`. The component accepts raster and serpentine scans and keeps the CPU raster default.

A GPU device of the build's backend (Metal, Vulkan or WebGPU), gamma RGB8 source storage and the indexed output component path are required. `off` selects CPU FS. If the GPU component is unavailable or declines the configuration, `auto` and `offload` may use CPU FS and `force` reports an error. All named GPU lookup policies accept its fractional corrected queries under their [declared search semantics](../lookup-policy/README.md).

Metal also provides FP32 FS. With an eligible explicit lookup, `offload`
solves the entire frame on Metal and publishes the indexes to the encoder
workers. If the GPU attempt is declined, CPU diffusion can use parallel bands.

## Kernel and carry

The kernel weights over the denominator 16 are baked into the component's shader:

| dx | dy | weight |
| --- | --- | --- |
| 1 | 0 | 7/16 |
| -1 | 1 | 3/16 |
| 0 | 1 | 5/16 |
| 1 | 1 | 1/16 |

A fixed 64×64 blue-noise rank mask assigns pixels to four equally sized phases, and two cycles perform eight subpasses with two state generations. Each pixel gathers the residuals of the senders of its taps: a sender lies `dy` rows above and `dx` columns behind along the sender row's scan direction, mirrored on odd rows only for a serpentine scan. Out-of-image senders are omitted, and transparent pixels absorb incoming error and transmit zero residual.

Incoming error follows the CPU carry contract: a correction whose RGB length is below the deadzone is discarded, the configured clamp limits the corrected sample (soft preserves direction, hard clips each component, and none keeps the extended value), and RGB8 rounds the sample to the nearest integer with ties to even. RGB8 lookup sees the byte projection, and the residual is measured from
the rounded sample before projection. With nonzero `perturb`, the gather
evaluates the [paired coefficients](README.md#paired-coefficient-perturbation)
at the sender coordinates with `perturb_seed`, including on serpentine rows. Because the phased schedule and the fractional lookup differ from the sequential CPU scan, output is not byte-identical to the CPU kernel.

The final display decision against retained history, the deferred solve and resolve facets, and the plan lifetime follow the same contracts as the [GPU LSO2 component](lso2-gpu.md#delta-and-execution-ownership), implemented independently inside this component.

## Test coverage

<!-- test-coverage: enforced -->

### Behavioral contract tests

| ID | Contract | Owning test |
| --- | --- | --- |
| FSG-01 | Raster scan accepts soft clamp threshold 1.01 and deadzone 5. | [tests/dither/fs-gpu/0001_accept_raster_soft.t](../../../../tests/dither/fs-gpu/0001_accept_raster_soft.t) |
| FSG-02 | Serpentine scan accepts hard clamp threshold 1 and zero deadzone. | [tests/dither/fs-gpu/0002_accept_serpentine_hard.t](../../../../tests/dither/fs-gpu/0002_accept_serpentine_hard.t) |
| FSG-03 | A different fixed-tap method is rejected with `SIXEL_BAD_ARGUMENT`. | [tests/dither/fs-gpu/0003_reject_other_method.t](../../../../tests/dither/fs-gpu/0003_reject_other_method.t) |
| FSG-04 | `lso2` is rejected with `SIXEL_BAD_ARGUMENT`. | [tests/dither/fs-gpu/0004_reject_lso2_method.t](../../../../tests/dither/fs-gpu/0004_reject_lso2_method.t) |
| FSG-05 | RGB8 accepts unbounded clamp. | [tests/dither/fs-gpu/0005_accept_unbounded_clamp.t](../../../../tests/dither/fs-gpu/0005_accept_unbounded_clamp.t) |
| FSG-06 | RGB8 accepts nonzero perturbation. | [tests/dither/fs-gpu/0006_accept_perturbation.t](../../../../tests/dither/fs-gpu/0006_accept_perturbation.t) |
| FSG-07 | Clamp threshold 0.5 is rejected with `SIXEL_BAD_ARGUMENT`. | [tests/dither/fs-gpu/0007_reject_low_clamp.t](../../../../tests/dither/fs-gpu/0007_reject_low_clamp.t) |
| FSG-08 | A negative deadzone is rejected with `SIXEL_BAD_ARGUMENT`. | [tests/dither/fs-gpu/0008_reject_negative_deadzone.t](../../../../tests/dither/fs-gpu/0008_reject_negative_deadzone.t) |
| FSG-09 | Discarding every carry gives equal raster and serpentine indexes. | [tests/dither/fs-gpu/0009_deadzone_scan_parity.t](../../../../tests/dither/fs-gpu/0009_deadzone_scan_parity.t) |
| FSG-10 | Live carry changes indexes relative to the same fixture with carry discarded. | [tests/dither/fs-gpu/0010_live_carry_changes_indexes.t](../../../../tests/dither/fs-gpu/0010_live_carry_changes_indexes.t) |
| FSG-11 | WebGPU offloads RGB8 FS with perturbation and unbounded clamp, separately and together, and its SIXEL output matches native Vulkan. | [tests/platform/webgpu/0003_diffusion_equivalence.t](../../../../tests/platform/webgpu/0003_diffusion_equivalence.t) |
| FSG-12 | Vulkan runs RGB8 FS with nonzero perturbation under `offload`. | [tests/dither/fs-gpu/0032_vulkan_offload_perturb.t](../../../../tests/dither/fs-gpu/0032_vulkan_offload_perturb.t) |
| FSG-13 | Vulkan runs RGB8 FS with unbounded clamp under `offload`. | [tests/dither/fs-gpu/0033_vulkan_offload_unbounded_clamp.t](../../../../tests/dither/fs-gpu/0033_vulkan_offload_unbounded_clamp.t) |
| FSG-14 | Vulkan runs RGB8 FS with perturbation and unbounded clamp together under `offload`. | [tests/dither/fs-gpu/0034_vulkan_offload_perturb_unbounded_clamp.t](../../../../tests/dither/fs-gpu/0034_vulkan_offload_perturb_unbounded_clamp.t) |

### Quality and verification limits

The carry fixture checks the configuration contract and that carry changes
the solve. Its Metal cases skip when Metal is unavailable.

The Vulkan CLI tests require a completed Vulkan FS run and verify the effective
options in the dither trace. They skip when no Vulkan device is available.
The native Vulkan CI job requires all three cases to pass on Lavapipe.

These tests establish component behavior. Perceptual quality and throughput
require separate measurements.
