# macOS Compatibility

## Scope

This document owns the `__APPLE__` and `_DARWIN_C_SOURCE` compatibility boundary. Generic POSIX and BSD libc variants are described in [POSIX runtime compatibility](posix-runtimes.md), and the complete inventory is in the [platform compatibility ledger](README.md).

## SDK and runtime contract

Autotools and Meson define `_DARWIN_C_SOURCE` before platform headers so Darwin SDK declarations and BSD-flavored types remain visible when `_POSIX_C_SOURCE` is also active. `src/threading.c` repeats a guarded definition before including `sys/sysctl.h`; moving it below a system header is ineffective.

Apple Clang can expose `vsnprintf` through a fortified macro. The compatibility implementation undefines that macro before defining its wrapper to avoid macro expansion changing the declaration or function body.

Hardware-concurrency detection uses Darwin `sysctl` with `HW_AVAILCPU` and `HW_NCPU` fallbacks. pthread naming follows Apple's one-argument `pthread_setname_np` signature rather than the two-argument variants found elsewhere.

For a baseline AArch64 build, the [ordered lookup](../../encoder/palette-application/lookup-policy/ordered.md) and [VP-tree row lookup](../../encoder/palette-application/lookup-policy/vptree.md) check `hw.optional.arm.FEAT_DotProd` before selecting its separately targeted DotProd scan. If the kernel does not expose the capability through `sysctlbyname`, queries use the baseline NEON scan.

On macOS ARM64, [blockcull](../../encoder/palette-application/lookup-policy/blockcull.md) uses `hw.optional.arm.FEAT_I8MM` for its separately targeted matrix-product scan and `hw.optional.arm.FEAT_DotProd` when DotProd also needs runtime dispatch.

CoreGraphics color management, Metal output, Quick Look integration, and clipboard support are selected through SDK/framework probes. Apple paravirtual GPUs can run Metal kernels without supporting residency sets. The [LSO2 plan](../../../src/dither-policy-lso2-metal-8bit.m) counts a residency request only after obtaining a set and issuing the request. On devices without a set, the [reuse test](../../encoder/palette-application/dithering/lso2-gpu.md#test-coverage) still checks the first frame against the reference indexes before reporting that residency is unavailable. The [float32 byte-cost header](../../../src/dither-cost-metal-float32.h) guards its Metal buffer types because amalgamation can place it before the Objective-C implementation. Host-name checks alone are insufficient: keep Autotools and Meson dependency gates synchronized and retain fallback behavior when a framework or deployment target does not expose the required API.

For static linking, use `pkg-config --libs --static libsixel`. The generated
`Libs.private` records the frameworks for the enabled library features, including
the selected clipboard backend. `QuickLookThumbnailing` appears when the Quick
Look preview loader builds with the thumbnailing API. The standalone Quick Look
extension has its own framework dependencies.

An Autotools build can use GCC for C and Apple Clang for Objective-C. Autotools and Meson probe Objective-C support for the GCC analyzer pragma separately from C support.

Abort-trace signal context requires both `__APPLE__` and the `__MACH__` environment. Executable-path discovery uses dyld APIs; neither rule should be generalized to all Unix-like targets.

Metal validates the buffer arguments of a compute kernel even when a dispatch takes a branch that skips the corresponding loads or stores. The SIXEL body span count pass binds a placeholder for each write-pass output until the counts determine its required size. Grouped span ordering requires the compiled pipeline to fit the device’s threadgroup memory and thread-count limits. Shader validation can increase the memory requirement. The serial Metal ordering kernel handles all bands when grouped ordering is unavailable.

Metal palette lookup and dequantization wrap a caller's output as a no-copy buffer only when its address and length are page-aligned. Other outputs use a Metal-owned buffer and copy back after completion.

The RGB888-to-OKLab and retained OKLab Metal shaders use precise fused multiply-adds to fix the rounding points in compensated sums and products. Preserving the residual keeps Intel Metal frame coordinates and near-tie retained updates consistent with the CPU.

The FP32 linear-to-sRGB shader emits one CPU repair mask per 32-thread workgroup. It combines the masks from every SIMD group because an Intel Metal pipeline can report a width of 32 while the shader runs with eight lanes per SIMD group.

The undithered RGB888 Delaunay graph builders use the SIMD group indexes and counts reported inside the shader. Cell bounds and adjacency counts include every SIMD group in the workgroup on 8-, 16-, and 32-lane devices.

Metal 8-bit Blockcull diffusion uses the shader's actual SIMD width for inline fractional lookup. An 8-, 16-, or 32-lane group has its own ordered candidate list, even when the pipeline reports a different width. The dither workgroup keeps its fixed dispatch geometry.

The Metal RGB888 `none` and Blockcull matrix kernels support 8-, 16-, and 32-lane SIMD groups. Apple7 devices use native SIMD matrix instructions when the shader runs with 32 lanes. Portable matrix scores use ordinary Metal operations on Intel and with narrower SIMD groups.

Metal FP32 Blockcull keeps the image tiles and repair words at fixed logical sizes. Hardware SIMD groups calculate bounds and contribute repair bits for their part of each tile. Forced playback tests probe the lookup pipeline before encoding. Playback failures after a successful probe still fail the test.

Metal can apply an FP32 palette in linear sRGB, OKLab, CIELAB D65, or DIN99d to opaque full-update frames with a supported lookup and dither. A transparent output margin affects SIXEL placement only. Each rectangle paints independently without allocating a retained display plane. Forced Metal FP32 Delta validates the [FHEDT settings for the working space](../../encoder/palette-application/lookup-policy/fhedt.md) before frame output.

Metal FP32 Floyd–Steinberg offload solves the full frame before publishing
indexes to the encoder workers. The CPU band settings remain available when
Metal declines the request. [GPU Floyd–Steinberg](../../encoder/palette-application/dithering/fs-gpu.md)

The Metal SIXEL body encoder uses manual reference counting. Each body context takes ownership of the device, command queue, pipelines, and buffers returned by the Create and new methods. It releases those references when the context is destroyed, including after a partial initialization. A leaked queue can make IOGPU print a diagnostic to standard error. In an interactive terminal the diagnostic’s newline can scroll the displayed image.

Intel macOS CI runs TAP cases serially to isolate Metal command-buffer failures across test processes. Within each test, concurrency and byte assertions still exercise the same dispatches. The GPU body equivalence test keeps Metal API Validation enabled on macOS and exercises shader validation on ARM64. Its Intel macOS runs disable shader validation because pipeline creation can hang in the virtual GPU's Metal compiler. Both configurations compare the CPU and GPU output and record Metal pipeline creation, command submission, and completion in the test log. If its native `test_runner` process is still running after 60 seconds, the test uses `sample` to capture all thread stacks in `test_runner.sample.txt` under the test's artifact directory. The single-slot playback, Eytzinger wire, and GPU decoder palette map tests enable Metal API Validation for their dispatches and check the resulting bytes or pixels. On failed macOS CI jobs, the artifacts include available Darwin crash reports for `test_runner` under `test-runner-crashes/`.

Intel macOS Meson jobs install Meson and Ninja in the CI Python virtual environment to avoid collisions between Homebrew's Python dependency and the runner's Python.org installation. Before installing other matrix packages with Homebrew, CI clears matching Python.org command symlinks from Homebrew's bin directory.

macOS ThreadSanitizer jobs use the [TAP timeout supervisor](../../../tools/tap-timeout-retry.py) in Autotools and Meson. The supervisor retries a test once after its deadline expires and the first attempt's processes have stopped. The first attempt's output remains in the diagnostic log, and the retry writes its artifacts in a separate subdirectory.

macOS coverage jobs use the runner's Python 3.14 to create a virtual
environment and install `gcovr==8.8` with pip. gcovr reads Apple Clang's
counters through the SDK's `llvm-cov gcov` and writes `coverage.info` in
LCOV format for upload. Homebrew supplies the matrix's build dependencies.

Intel macOS jobs save their LCOV files for the Linux Coveralls job, which uploads them together under the `macos-intel` flag before finalizing the report. The Linux uploader uses a prebuilt reporter, avoiding the Intel runner's Homebrew build of the reporter and its dependencies.

## Maintenance checklist

- Define Darwin feature-test macros before any affected system header.
- Test the deployment target as well as the current SDK when changing framework gates.
- Preserve Apple-specific pthread and dyld signatures instead of papering over them with casts.
- Keep native framework paths optional unless the public build configuration explicitly requires them.

## Test coverage

<!-- test-coverage: enforced -->

| ID | Contract | Owning test |
| --- | --- | --- |
| MAC-01 | Both build systems and the threading translation unit retain `_DARWIN_C_SOURCE` before Darwin headers. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |
| MAC-02 | Apple formatting and hardware-concurrency adapters retain their SDK-specific handling. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |

### Coverage boundary

The static check does not link against multiple SDK or deployment-target versions and cannot exercise framework availability. macOS CI remains required for those checks.
