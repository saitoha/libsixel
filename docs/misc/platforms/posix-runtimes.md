# POSIX Runtime Compatibility

## Scope

This document records libc and kernel-interface exceptions within otherwise POSIX-oriented builds. It owns `__linux__`, `__ANDROID__`, `__GLIBC__`, `__OpenBSD__`, `__NetBSD__`, `__FreeBSD__`, `__DragonFly__`, `_BSD_SOURCE`, `_DEFAULT_SOURCE`, `_GNU_SOURCE`, `_NETBSD_SOURCE`, `_POSIX_C_SOURCE`, `_POSIX_VERSION`, `_SC_NPROCESSORS_ONLN`, and `_XOPEN_SOURCE`. Darwin-specific SDK rules are in [macOS compatibility](macos.md), and the complete inventory is in the [platform compatibility ledger](README.md).

## Feature-test macro contract

Feature-test macros must be set before the first affected system header. Generic build configuration uses `_POSIX_C_SOURCE`, `_XOPEN_SOURCE`, `_DEFAULT_SOURCE`, or `_GNU_SOURCE` according to the APIs being probed. `src/threading.c` locally enables `_BSD_SOURCE` on OpenBSD and `_NETBSD_SOURCE` on NetBSD for declarations hidden by strict POSIX namespaces. DragonFly's headers do not recognize `_DRAGONFLY_SOURCE` as a namespace override.

These macros are declaration controls, not capability proof. Continue to gate calls through configure or Meson results, because a visible prototype can still require a library or differ across libc families.

## Runtime-specific contracts

The builds probe the libfetch header for `fetchIO`. NetBSD and MINIX use the `fetchIO_read` and `fetchIO_close` operations on that stream type. The `FILE *` interface uses `fread` and `fclose`. FreeBSD and DragonFly retain their `gettimeofday` declaration accommodation and avoid the `posix_spawnp` thumbnailer path because the shared-library link cannot rely on an exported `environ` under the project's no-undefined policy.

In the FreeBSD x86-64 amalgamation, Clang can diagnose inline helpers as unused when the generator places them directly in the translation unit. The reverse bit scan follows the same little-endian AArch64 NEON guard as its decoder callers. The [minimal C build](../../../tests/_static/sh/buildcheck-c-minimal-build.sh) checks the serial library with SIMD and GPU backends disabled. The scheduling tests still use the band and FIFO helpers in a serial test runner.

OpenBSD needs the BSD namespace for sysctl types and avoids assumptions around generic prototypes and x86 intrinsic headers. Each [DragonFly BSD CI attempt](../../ci/design.md#dependency-and-infrastructure-policy) exports `MAKE=gmake` before configure because dependency setup already invokes make. DragonFly x86 AVX selection retains the operating-system-state guard before using AVX state. Linux uses `_GNU_SOURCE` where GNU pthread affinity or the GNU `strerror_r` result contract is selected. Android participates in the signal-context branch used by abort tracing but must not be assumed to provide every glibc extension.

`_SC_NPROCESSORS_ONLN` and `_POSIX_VERSION` are runtime-capability markers used for fallback selection. Preserve fallback ordering instead of turning one libc's preferred query into a universal requirement.

Ubuntu 24.04 ships a PCC build that can fail during brace initialization when a conditional pointer is converted to `void *`. See the [PCC initializer compatibility rule](../../build/support-scripts.md#pcc-translate-compiler-identity-and-selected-preprocessing) for the source pattern and its static check. The [Vulkan staged histogram](../../../src/palette-kmeans-vulkan-float32-staged.c) selects the key buffer, its byte count and the previous histogram input in locals before constructing the dispatch descriptors. PCC can also corrupt its debug argument table beyond 16 parameters and report the error at the next function. The [C AST checker](../../../tests/_static/python/staticcheck_c_ast.py) counts parameters on definitions and records existing larger signatures by path, function and count. The [TIFF alpha helper](../../loader/libtiff.md#original-integer-alpha-and-composition) illustrates grouping related arguments. The configured `HAVE_FUNC_ATTRIBUTE_ALWAYS_INLINE` probe excludes PCC because accepting the attribute does not guarantee that inlining succeeds.

The same parser checks nested declarations against visible parameters and local variables, including in the embedded JPEG reader. Sibling blocks and alternative preprocessor branches do not share local declarations. The check does not infer which conditional declarations survive after `#endif`. Calls to the two LSO2 byte table initializers require an explicit `int32_t (*)[6]` row pointer because PCC diagnoses the implicit adjustment of the array typedef. These source checks run under `staticcheck` when tree-sitter-c is available. The separate `buildcheck` probes use the host toolchain. Native PCC builds still verify debug information and target-specific diagnostics.

## Maintenance checklist

- Place feature-test definitions before system headers and retain separate capability probes.
- Check API types and ownership, not only symbol names, when sharing code across libc implementations.
- Keep skips and fallbacks scoped to the unavailable observation or ABI mismatch.
- Run at least the affected BSD or Android target before removing a branch that appears redundant on Linux.

## Test coverage

<!-- test-coverage: enforced -->

| ID | Contract | Owning test |
| --- | --- | --- |
| POSIX-01 | BSD feature namespaces remain defined before sysctl headers, and platform macros stay classified. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |
| POSIX-02 | NetBSD libfetch retains its `fetchIO` API, while FreeBSD and DragonFly remain excluded from the affected `posix_spawnp` path. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |

### Coverage boundary

The static check confirms type names and branch guards in source. It cannot prove header visibility, symbol export, kernel CPU-state behavior, or signal frame layout for a particular libc release; those require target builds and runtime tests.
