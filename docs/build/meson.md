# Meson Configuration and Build Graph

## Independent configuration

The root [meson.build](../../meson.build) and [meson_options.txt](../../meson_options.txt) own Meson's feature selection, compiler and function probes, target dependencies, and configuration summary. Per-directory `meson.build` files define the library, converters, assessment tools, extensions, language packages, and tests.

DragonFly BSD retains its default feature namespace instead of receiving the generic `_POSIX_C_SOURCE=200809L` target flag. Its headers hide `_SC_NPROCESSORS_ONLN` under strict POSIX settings, causing CPU discovery to fall back to one and balanced threading to select serial execution. [tests/_static/sh/staticcheck-dragonfly-feature-namespace.sh](../../tests/_static/sh/staticcheck-dragonfly-feature-namespace.sh) protects this exception together with the amalgamation prologue; runtime CPU availability still requires platform execution.

Meson creates `config.h` using `configuration_data()` and `configure_file()`. It configures public headers before consumers such as binding constant generators and builds target relationships directly through library dependencies and generated targets. It does not read the configured Autotools Makefiles or reproduce their recursive phase driver.

The `clock_gettime` probe defines `_POSIX_C_SOURCE=200809L` before including `<time.h>`, matching the timer implementation's declaration requirements in C99 mode. It tries `librt` when the function is not in the default link environment. A missing declaration must not silently disable a working monotonic clock: adaptive palette playback uses that clock to advance its observation history. The existing playback observations exercise this consequence in a configured build.

| Clock-dependent observation | Test |
| --- | --- |
| Adaptive playback completes both probe transitions. | [tests/encoder/planning/0086_palette_auto_serial.t](../../tests/encoder/planning/0086_palette_auto_serial.t), [tests/encoder/planning/0145_palette_auto_ahead.t](../../tests/encoder/planning/0145_palette_auto_ahead.t) |
| Frame probes preserve a completed palette for reuse. | [tests/encoder/planning/0091_palette_store_short_serial_d0.t](../../tests/encoder/planning/0091_palette_store_short_serial_d0.t), [tests/encoder/planning/0146_palette_store_short_ahead_d0.t](../../tests/encoder/planning/0146_palette_store_short_ahead_d0.t), [tests/encoder/planning/0147_palette_store_probe_serial_d0.t](../../tests/encoder/planning/0147_palette_store_probe_serial_d0.t), [tests/encoder/planning/0148_palette_store_probe_ahead_d0.t](../../tests/encoder/planning/0148_palette_store_probe_ahead_d0.t), [tests/encoder/planning/0149_palette_store_long_serial_d0.t](../../tests/encoder/planning/0149_palette_store_long_serial_d0.t), [tests/encoder/planning/0150_palette_store_long_ahead_d0.t](../../tests/encoder/planning/0150_palette_store_long_ahead_d0.t), [tests/encoder/planning/0151_palette_store_short_serial_d1.t](../../tests/encoder/planning/0151_palette_store_short_serial_d1.t), [tests/encoder/planning/0152_palette_store_short_ahead_d1.t](../../tests/encoder/planning/0152_palette_store_short_ahead_d1.t), [tests/encoder/planning/0153_palette_store_probe_serial_d1.t](../../tests/encoder/planning/0153_palette_store_probe_serial_d1.t), [tests/encoder/planning/0154_palette_store_probe_ahead_d1.t](../../tests/encoder/planning/0154_palette_store_probe_ahead_d1.t), [tests/encoder/planning/0155_palette_store_long_serial_d1.t](../../tests/encoder/planning/0155_palette_store_long_serial_d1.t), [tests/encoder/planning/0156_palette_store_long_ahead_d1.t](../../tests/encoder/planning/0156_palette_store_long_ahead_d1.t) |
| Profile changes invalidate retained palettes. | [tests/encoder/planning/0092_palette_store_profile_serial_d0.t](../../tests/encoder/planning/0092_palette_store_profile_serial_d0.t), [tests/encoder/planning/0157_palette_store_profile_ahead_d0.t](../../tests/encoder/planning/0157_palette_store_profile_ahead_d0.t), [tests/encoder/planning/0158_palette_store_profile_serial_d1.t](../../tests/encoder/planning/0158_palette_store_profile_serial_d1.t), [tests/encoder/planning/0159_palette_store_profile_ahead_d1.t](../../tests/encoder/planning/0159_palette_store_profile_ahead_d1.t) |

```sh
# Start at the source root.
export PATH="$PWD/.local/bin:$PATH"
meson setup builddir
meson compile -C builddir
meson compile -C builddir staticcheck
meson test -C builddir --suite tap --print-errorlogs
```

Feature options use `enabled`, `disabled`, or `auto` where declared as Meson feature values; boolean options such as `tests` and `amalgamated_lib` use `true` or `false`. Do not translate an Autotools spelling mechanically. The complete list is in [build.md](../../build.md#meson-build-options), and `meson configure builddir` shows the selected configuration.

MSVC and clang-cl use `b_vscrt=md` by default, including `buildtype=plain`. Meson's `from_buildtype` value omits CRT flags for a plain build, allowing separate static CRT instances in the DLL and executable. Shared and both-library configurations therefore link a small probe requiring `_DLL`; a compile-only probe does not receive Meson's CRT selection flags. An incompatible explicit override fails setup with guidance to select a shared CRT or a static libsixel archive. Existing build directories can select the default explicitly with `meson configure builddir -Db_vscrt=md`. The [MSVC reference](../misc/platforms/msvc.md#toolchain-and-crt-contract) owns stream and allocation ownership across the DLL boundary.

## Generated inputs and dependencies

The root build generates the embedded completion header once, before converters and optional amalgamation consume it. When `amalgamated_lib` or `amalgamated_tools` is enabled, [amalgamation/meson.build](../../amalgamation/meson.build) invokes the shared generator. [src/meson.build](../../src/meson.build) then chooses the normal or amalgamated library inputs, while [converters/meson.build](../../converters/meson.build) chooses the converter inputs.

Meson's dependency graph replaces the need for Autotools' explicit recursive phases, but it still needs complete source and generator input lists. A new C implementation can compile under Autotools and remain absent from the Meson library or amalgamation list. Selected source-list static checks guard known boundaries; source review remains necessary for the full graph.

Compiler and runtime adapters are still part of this build. Examples include compiler identity wrappers for PCC and Cosmopolitan, Emscripten configuration and executable sidecars, Windows DLL lookup, and the MSVC tool and path setup in CI. Native MSVC code generation does not remove the POSIX-shell dependencies of this repository's generators and TAP suite. Read the owning [platform compatibility document](../misc/platforms/README.md) before generalizing a successful compiler probe into an end-to-end platform claim.

[Build support scripts and toolchain adapters](support-scripts.md) explains the exact behavior of `pcc-meson`, `cosmocc-meson`, `emcc-meson`, and `ape-wrapper`, including which setup checks are bypassed and which commands still use the real compiler. It also follows Emscripten outputs through Node launchers and sidecar installation, and distinguishes the MSVC native file from Autotools' `ar-lib` integration.

## Test registration and execution

[tests/meson.build](../../tests/meson.build) discovers runnable scripts through the same `read-check-test-list.sh` helper used by Autotools. It separately scans test C and header files, excludes `*.inc.c` fragments and private environment/artifact trees, and constructs a single `test_runner` executable. That executable also includes selected converter and extension helper sources and depends on `libsixel_dep`.

The C case inventory is compiled into the private `test_runner_cases` static library and linked whole into the runner. This keeps the executable link command bounded even with older Meson/LLD combinations that do not put object paths into response files. The archiver retains Meson's own response-file handling. This changes neither translation-unit boundaries nor dispatch registration; the separately flagged float lookup tests remain separate objects. The archive is built only when the runner is requested. Native build validation must check the generated archive and executable links, since source-list checks alone cannot establish a platform's command-length limit.

For Cosmopolitan Meson builds, put the repository's `build-aux` directory and the SDK's `bin` directory on `PATH` and select `AR=cosmoar-meson` alongside `CC=cosmocc-meson`. The four Cosmopolitan Meson CI entries use this adapter; other toolchains and the Autotools `cosmoar` setting are unchanged. The adapter advertises response-file support and invokes the SDK's x86-64 and AArch64 GNU archivers with separate file inventories. The [test-harness command-length contract](test-harness.md#command-length-and-record-length-boundaries) explains why upstream `cosmoar` cannot consume Meson's response file and owns the adapter's syntax, failure handling and regression checks.

Each discovered script becomes a separate Meson `test()` registration in the `tap` suite, with a 90-second per-file timeout. Meson schedules and parses ordinary TAP tests itself. The configured [meson-python-tap-wrapper.sh](../../tests/meson-python-tap-wrapper.sh), despite its historical name, prepares shell tests and multiple binding languages: it selects executable paths, handles runtime environments, and lazily prepares shared binding environments and large fixtures with coordination between workers.

In a standalone build, common environment exports are stored once in the `ci` test setup, which is also the default, and inherited by the `installcheck` setup. The artifact directory and small timing-registration metadata are stored on each test. This avoids interpreting and serializing the same feature and tool settings thousands of times during setup. When libsixel is a Meson subproject, each test retains a copy of the common environment so the parent project keeps control of its default test setup. Test names, individual scheduling, dependencies, timeouts, and expected-failure handling are the same in both cases.

Expected-failure cases add [meson-tap-exitcode-wrapper.sh](../../tests/meson-tap-exitcode-wrapper.sh). The adapter maps `not ok` to failure status, a passing observation to success, and a whole-file skip to status 77. These cases use Meson's `exitcode` protocol with `should_fail`, so an unexpected pass remains a failure of the expectation. The tests themselves retain the repository's TAP assertion contract.

The common registration wraps the original shell/adapter command with a build-machine executor when supported. The [testing guide](../testing/guide.md#measurement-boundaries-and-logs) owns the child/outer timing boundaries, timeout delegation, metadata validation and explicit outer-only fallback. Meson remains the TAP/result authority.

Meson writes its own logs under `meson-logs/`. It does not execute the custom Automake `check-TESTS` collector and does not use its `.trs` summary format. [meson-test-with-failures.sh](../../build-aux/meson-test-with-failures.sh) is a reporting adapter that runs `meson test`, preserves its status, and prints failed names from its JSON log; it is not another scheduler.

The float lookup case archive explicitly disables unity. Its cases embed differently configured copies of production code, whose private types and static helpers cannot share a C translation unit. The [test harness](test-harness.md) owns this boundary and its source check.

The colorspace fault-injection source can share a unity unit when it reads ordinary API declarations before introducing aliases for its private implementation copy. The [declaration-order check](../../tests/_static/sh/staticcheck-colorspace-test-declarations.sh) prevents an include guard from hiding those declarations from later cases; the [test harness](test-harness.md) owns the contract.

## Discovery and regeneration

Both runtime script discovery and C test-source discovery run during Meson setup. A new or renamed file may not appear in an existing configured graph until Meson is reconfigured:

```sh
meson setup --reconfigure builddir
meson compile -C builddir
meson test -C builddir --list
```

Automatic C source discovery does not create a C dispatch-table entry or a TAP wrapper. Those still belong to the test's implementation. It also differs from the explicit Autotools C source list and amalgamated runner defines; see [test registration](test-harness.md#shared-discovery-and-c-test-dispatch).

## Static checks, installed commands, and documentation

The [tests/_static/sh/staticcheck-test-runner-link.sh](../../tests/_static/sh/staticcheck-test-runner-link.sh) source check rejects flattening the case archive into the executable, losing whole-archive linking, or diverging compile dependencies. It tests mutations of the production graph without compiling C; actual archive creation and linking remain build observations.

The [tests/_static/sh/staticcheck-msvc-shared-crt.sh](../../tests/_static/sh/staticcheck-msvc-shared-crt.sh) source check protects the CRT default and the shared-build link probe, including both MSVC-style compilers and fatal failure propagation. It does not execute Windows stream operations or validate external consumers' CRT choices.

The `staticcheck` and `buildcheck` run targets select source and compiler checks respectively from the shared `tests/_static/sh/staticcheck-suite.sh`. The source-level invariant set is shared, but checks that require configured Autotools Makefiles can skip in a Meson build. That is a coverage boundary, not proof that a skipped compiler or linkage contract passed.

After installation, `meson compile -C builddir installcheck` runs the regular TAP suite using the `installcheck` test setup and installed command locations. The root run target prepares the relevant paths, while the test wrapper permits them to override build-tree defaults. The [remaining differences](meson-history.md#remaining-differences-and-gaps) describe why this should not be confused with complete equivalence of packaging behavior.

`meson compile -C builddir docs` delegates to the same optional `tools/build-docs` program as Autotools. Documentation navigation and private Python dependencies are shared; there is no second maintained Meson documentation tree.

## Relationship to Autotools + Libtool

The reason to maintain both systems is their [complementary coverage](README.md#why-maintain-two-build-systems): Meson addresses the orchestration cost of Autotools + Libtool on Windows, while the latter preserves distribution, portable library linking, and adaptation capabilities needed on other platforms. Matching the library's behavior across both paths does not require using the same build mechanisms.

Meson supports the main library, converter, binding, extension, test, analyzer, sanitizer, and amalgamation surfaces. The maintained build descriptions nevertheless differ in concrete details, including static consumer metadata, extension deployment, and the construction of the C runner when amalgamated tools are selected. [Meson adoption and remaining differences](meson-history.md) records those distinctions and their evidence rather than assuming complete parity from successful compilation.
