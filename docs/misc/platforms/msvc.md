# MSVC Compatibility

## Scope

This document owns `_MSC_VER`, `_MT`, and `_USE_32BIT_TIME_T` behavior for MSVC and clang-cl builds. Shared Win32 behavior belongs to [Windows compatibility](windows.md). Cygwin/MSYS-driven `cl`, `clang-cl`, and `clang --driver-mode=cl` builds and their path handoffs belong to [Windows cross-runtime and path compatibility](windows-paths.md). The overall mapping is in the [platform compatibility ledger](README.md).

## Toolchain and CRT contract

Autotools detects an MSVC-style compiler before generic compiler discovery, infers the Windows-MSVC host when the user did not supply one, and chooses the matching `link`, `lib` through `ar-lib`, `dumpbin`, strip, and ranlib behavior. Reordering that inference behind `AC_PROG_CC` can make configure select Unix companion tools or misclassify compiler diagnostics.

The libsixel DLL and its consumers must share the same CRT when exchanging `FILE *`, descriptors or allocations. Separate static CRT instances retain separate stream state even when built by the same compiler; passing a stream from a compatibility adapter to the caller's `fread`, `fwrite` or `fclose` can terminate the process. Use matching `/MD` or `/MDd` settings across this boundary, as described by Microsoft's [CRT object ownership guidance](https://learn.microsoft.com/cpp/c-runtime-library/potential-errors-passing-crt-objects-across-dll-boundaries). A static libsixel archive can instead join a consumer's static CRT. [Meson](../../build/meson.md#independent-configuration) defaults to the shared CRT and checks the effective `_DLL` compiler definition for shared-library configurations.

Autotools adds `-MD` for a shared MSVC-style build when `CPPFLAGS` and `CFLAGS` contain no explicit CRT selection. It then compiles an `_DLL` probe with the effective flags and rejects incompatible overrides. `--disable-shared` permits a static CRT; the probe applies equally to cl and clang-cl through the existing compiler-mode detection.

The secure CRT formatting adapter is a deliberate two-pass implementation: `_vscprintf` determines the required size and `_vsnprintf_s` performs the bounded write. File, temporary-name, local-time, and open wrappers use the secure CRT signatures instead of relying on POSIX prototypes that MSVC does not expose.

`sixel_compat_tmpfile()` reserves a name in the user's temporary directory with the wide Windows APIs and opens it with `_wfopen_s` in binary update mode with deletion on final close. It avoids `tmpfile_s`, which creates files in the drive root and can require administrator privileges. A failed open removes the reserved file. Callers obtain descriptors through `sixel_fileno()` and retain stream ownership, as described by the [test harness](../../build/test-harness.md#shared-discovery-and-c-test-dispatch).

MSVC maps `struct stat` to different concrete layouts depending on `_USE_32BIT_TIME_T`. The compatibility call must use `_stat32` for the 32-bit-time mapping and `_stat64i32` otherwise so the callee writes the same layout seen by the caller. `_MT` identifies the multithreaded CRT assumptions used by affected declarations.

Native thread creation uses `_beginthreadex`, not raw `CreateThread`, so CRT thread-local state is initialized. CPU feature detection may use MSVC intrinsics selected by `_M_AMD64` and `_M_X64`; these architecture macros are inventoried separately from platform selectors because they describe generated code, not a C runtime.

Analyzer-driven initialization and casts should be retained when they make ownership or narrowing explicit. Do not turn an `/analyze` suppression into a semantic branch merely to silence a warning. MSVC's `/W4` also emits C4127 for intentional constant conditions such as `sizeof` ABI checks and macro-generated variants of the carry kernels and parallel decoder. The source suppresses C4127 at those checks and macro instantiations.

## Maintenance checklist

- Exercise both MSVC and clang-cl discovery when changing configure ordering or companion-tool selection.
- Keep secure CRT adapters centralized and preserve their exact destination-size and error contracts.
- Check both `_USE_32BIT_TIME_T` layouts when touching `stat` wrappers.
- Use CRT-aware thread startup for code that may call libc or use thread-local state.

## Test coverage

<!-- test-coverage: enforced -->

| ID | Contract | Owning test |
| --- | --- | --- |
| MSVC-01 | MSVC intent is inferred before generic compiler discovery and retains its companion-tool defaults. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |
| MSVC-02 | Secure formatting, `stat` layout selection, and CRT-aware thread startup retain their MSVC-specific calls. | [tests/_static/sh/staticcheck-platform-compat.sh](../../../tests/_static/sh/staticcheck-platform-compat.sh) |
| MSVC-03 | Default-output capture can create, write and read a temporary stream through the compatibility adapters; Windows execution exercises the user-temporary-directory branch. | [tests/encoder/progressive-refinement/0070_public_default_destination.t](../../../tests/encoder/progressive-refinement/0070_public_default_destination.t) |
| MSVC-04 | Both build systems retain shared CRT defaults and reject shared-library configurations without the effective `_DLL` definition for MSVC and clang-cl. | [tests/_static/sh/staticcheck-msvc-shared-crt.sh](../../../tests/_static/sh/staticcheck-msvc-shared-crt.sh) |

### Coverage boundary

The [minimal C build](../../../tests/_static/sh/staticcheck-c-minimal-build.sh) checks the library and the combined test runner with host Clang. Conditional initialization, integer narrowing, lost qualifiers and shadowing diagnostics overlap with MSVC C4701, C4244, C4090 and C4459. Only the two embedded stb implementations are exempt from the additional integer narrowing warning. The [C AST check](../../../tests/_static/python/staticcheck_c_ast.py) also detects direct positive integer literals outside the signed byte range cast to `char` or `signed char` (C4310), including inside disabled SIMD branches. Macro expansion and general constant folding are outside this rule. Windows builds remain authoritative for the Universal CRT, ABI, linking and path-sensitive `/analyze` diagnostics such as C6001.

The capture test validates stream usability, not filesystem deletion or cleanup after a failed open. Those resource-lifetime properties require native Windows observation.
