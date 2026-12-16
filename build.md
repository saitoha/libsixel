# Building libsixel

This document explains how to build libsixel using Autotools + Libtool or Meson with its selected backend, normally Ninja. Examples assume a POSIX-like shell unless noted otherwise.

For implementation details, see [Build System Architecture](docs/build/README.md), including the custom test harness, command-length limits, and Meson adoption and remaining differences.

## Prerequisites

Before building, ensure the following tools are available:

- A C compiler (e.g. gcc, clang, or MSVC on Windows)
- `make` (GNU Make for Autotools; Ninja is recommended for Meson)
- `pkg-config` (optional)
- Optional dependencies: libpng, libjpeg, libcurl and others if you want the
  corresponding features enabled.

### Additional notes

- On macOS, command line tools (`xcode-select --install`) or Xcode are required.
- On Windows, install MSYS2, Cygwin, or Visual Studio depending on the target
  build environment.

## Running Static Checks

The CI staticcheck jobs run repository policy checks, ShellCheck, actionlint,
codespell, Python bytecode checks, C AST checks, and several warning-clean
compile probes.  For a complete local run on Debian or Ubuntu, install the
required commands first:

```sh
sudo apt-get update
sudo apt-get install -y \
  autoconf automake build-essential ca-certificates clang codespell curl \
  gzip libtool meson ninja-build pkg-config python3 python3-pip python3-venv \
  ripgrep shellcheck
```

`actionlint` may not be packaged by every distribution.  The CI job installs
the upstream release into a local tool directory; the same approach works for
local reproduction:

```sh
TOP_SRCDIR=$PWD
mkdir -p "$TOP_SRCDIR/.local/bin"
command -v actionlint >/dev/null 2>&1 || \
  curl -sSfL \
    https://raw.githubusercontent.com/rhysd/actionlint/main/scripts/download-actionlint.bash \
    | bash -s -- latest "$TOP_SRCDIR/.local/bin"
```

The optional C AST checker needs the Python `tree_sitter` and `tree_sitter_c`
modules.  Keep them in the ignored `.local` tree rather than installing them
into the system Python:

```sh
python3 -m venv "$TOP_SRCDIR/.local/venvs/staticcheck"
"$TOP_SRCDIR/.local/venvs/staticcheck/bin/python" -m pip install \
  --upgrade pip tree_sitter tree_sitter_c
```

To run the full staticcheck suite with no tool-related skips, use an
Autotools build that has already built the command-line tools.  This lets the
suite compare generated help text against the checked-in documentation and
exercise the Autotools-specific Makefile probes:

```sh
mkdir -p build-staticcheck
cd build-staticcheck
PATH="$PWD/../.local/bin:$PATH" \
PYTHON_STATICCHECK="$PWD/../.local/venvs/staticcheck/bin/python" \
  ../configure
PATH="$PWD/../.local/bin:$PATH" make -j"$(nproc)"
PATH="$PWD/../.local/bin:$PATH" \
PYTHON_STATICCHECK="$PWD/../.local/venvs/staticcheck/bin/python" \
STATICCHECK_JOBS="${STATICCHECK_JOBS:-$(nproc)}" \
  make staticcheck
```

Meson exposes the same staticcheck target used by the Meson CI job:

```sh
PATH="$PWD/.local/venvs/staticcheck/bin:$PWD/.local/bin:$PATH" \
  meson setup builddir
meson compile -C builddir
STATICCHECK_JOBS="${STATICCHECK_JOBS:-$(nproc)}" \
  meson compile -C builddir staticcheck
```

Some checks are intentionally build-system-specific.  In particular, the
Meson target does not have Autotools `src/Makefile` outputs, so the full
skip-free run is the Autotools sequence above.

## Building with Autotools

### Unix-like systems (Linux, macOS, \*BSD)

```sh
./configure
make
make check    # optional
make install  # may require sudo
make installcheck  # optional: run tests against installed commands
```

`installcheck` follows the usual "install-style" intent (validate installed
artifacts rather than build-tree outputs).  `make installcheck` expects
`make install` to be completed first and then runs the existing TAP suite with
`PATH` and loader variables adjusted to the installed tree.  When validating a
staged package image, pass `SIXEL_INSTALLCHECK_DESTDIR=/path/to/stage`.

Customize `./configure` options to enable PNG, JPEG, curl, or Quick Look
extension support.  Run `./configure --help` to see the full list of options.

Bash and Zsh completion scripts are not installed by default.  If you need
them, specify `--with-bashcompletiondir=auto` or `--with-zshcompletiondir=auto`
or provide the desired directory path explicitly.

#### Autotools build options

| Option | Default | Description |
| --- | --- | --- |
| `--disable-img2sixel` | disabled (builds by default) | Skip building the `img2sixel` CLI tool. |
| `--disable-sixel2png` | disabled (builds by default) | Skip building the `sixel2png` CLI tool. |
| `--enable-abort-trace` | `auto` | Enable abort stack trace support for CLI tools (unsupported on Emscripten and Windows targets). |
| `--enable-quicklook-extension` | disabled | Build the macOS Quick Look bundles and development Installer package (requires macOS ≥ 10.15; distribution minimum follows the compiled code). |
| `--with-quicklook-package-version=M.m.p` | `1.0.0` | Set the numeric Installer distribution version independently of the upstream source version. |
| `--enable-quicklook-preview` | `auto` | Use macOS Quick Look to render previews for non-image inputs. |
| `--disable-appkit` | enabled | Build the macOS clipboard backend without AppKit (default uses AppKit when available). |
| `--enable-thumbnailer-command` | `auto` | Enable the FreeDesktop.org thumbnailer command bridge used by GNOME, Cinnamon, MATE, and Xfce (via Tumbler) as well as other desktops that honour `.thumbnailer` definitions. |
| `--disable-threads` | `auto` | Disable the internal threadpool support. |
| `--enable-amalgamated-lib` | `no` | Build `libsixel` from the amalgamated translation unit. |
| `--enable-amalgamated-tools` | `no` | Build CLI tools from the amalgamated translation unit. |
| `--with-coregraphics[=auto]` | `auto` | Use CoreGraphics for macOS-only rendering helpers. |
| `--with-metal[=auto]` | `auto` | Use Metal for macOS-only GPU helpers. |
| `--with-vulkan[=auto]` | `auto` | Use Vulkan compute for the direct GPU palette apply on non-Metal hosts. |
| `--with-shaderc[=auto]` | `auto` | Compile the embedded Vulkan GLSL at run time with libshaderc when no prebuilt SPIR-V is available. |
| `--with-libcurl[=auto]` | `auto` | Link against libcurl to enable network transfers. |
| `--with-libfetch[=auto]` | `auto` | Link against libfetch to enable network transfers. |
| `--with-jpeg[=auto]` | `auto` | Link against libjpeg to decode JPEG input. |
| `--with-png[=auto]` | `auto` | Link against libpng to decode PNG input. |
| `--with-tiff[=auto]` | `auto` | Link against libtiff to decode TIFF input. |
| `--with-webp[=auto]` | `auto` | Link against libwebp to decode WebP input. |
| `--with-lcms2[=auto]` | `auto` | Link against lcms2 for ICC color management. |
| `--with-librsvg[=auto]` | `auto` | Link against librsvg (+cairo) for SVG rendering. |
| `--with-gdk-pixbuf2` | `no` | Build the optional gdk-pixbuf2 loader module. |
| `--enable-gdk-pixbuf-loader` | `no` | Build the gdk-pixbuf SIXEL loader module. |
| `--with-gd` | `no` | Enable helpers that use the GD image library. |
| `--with-winpthread` | `no` | Link against `libwinpthread` (Windows targets only). |
| `--with-wic[=auto]` | `auto` | Use Windows Imaging Component (WIC) libraries when present. |
| `--with-winhttp[=auto]` | `auto` | Use WinHTTP on Windows for network operations. |
| `--with-pkgconfigdir=DIR` | `libdir/pkgconfig` | Install `libsixel.pc` under the specified pkg-config directory. |
| `--with-bashcompletiondir[=DIR]` | `no` (disabled) | Install the bash completion script (`auto` selects the system default path). |
| `--with-zshcompletiondir[=DIR]` | `no` (disabled) | Install the zsh completion script (`auto` selects the system default path). |
| `--enable-simd` / `--disable-simd` | `auto` | Control SSE2/NEON SIMD acceleration detection; `auto` enables when supported. |
| `--enable-wiccodec` / `--disable-wiccodec` | `no` | Build the Windows WIC codec DLL and MSI installer (MSI generation requires Windows). |
| `--enable-register-dll` | `no` | Deprecated compatibility option; the WIC installer always handles registration. |
| `--enable-staticcheck-image-audits` | `no` | Enable optional image-fixture and numeric-oracle static audits; requires Python 3.9 or newer. |
| `--enable-python` | `no` | Build and install the Python bindings. |
| `--enable-ruby` | `no` | Build and install the Ruby bindings. |
| `--enable-perl` | `no` | Enable the Perl binding compatibility checks used by build scripts. |
| `--enable-php` | `no` | Build the bundled PHP FFI package artifact under `php/dist/`. |
| `--enable-debug` | `no` | Enable debug macros and apply extra diagnostic compiler flags. |
| `--enable-coverage` | `no` | Compile with compiler coverage instrumentation. |
| `--enable-gcov` | `no` | Deprecated alias for `--enable-coverage`. |
| `--enable-analyzer` | `no` | Enable static analyzer mode. Compiler-specific behavior: clang requires `scan-build`, gcc adds `-O2 -fanalyzer`, MSVC/clang-cl adds `/W4 /analyze /wd28253`. |
| `--enable-sanitizer=<profile>` | `no` | Enable sanitizer instrumentation (`address`, `undefined`, `address,undefined`, `memory`, `thread`, `function`, `implicit-integer-truncation`, `implicit-integer-sign-change`, `unsigned-integer-overflow`, `local-bounds`, `pointer-overflow`, `float-cast-overflow`, `cfi-icall`, `object-size`, `integer`, or `float-divide-by-zero`). The `integer` profile keeps intentional unsigned wrap and unsigned shift-base arithmetic unreported. |
| `--enable-lto=<mode>` | `no` | Enable link-time optimization (`full` or `thin`). |
| `--enable-thinlto-cache` | `no` | Enable linker ThinLTO cache (requires `--enable-lto=thin`). |
| `--with-thinlto-cache-dir=PATH` | auto | ThinLTO cache directory (default: `${TMPDIR-/tmp}/libsixel-thinlto-cache` when cache is enabled). |
| `--enable-pgo=<mode>` | `no` | Enable profile-guided optimization (`generate` or `use`). |
| `--with-pgo-data=PATH` | empty | Profile data directory/path used by PGO generate/use mode. |
| `--with-pgo-profdata=FILE` | empty | LLVM merged profile used by `--enable-pgo=use` (GNU/LLVM toolchains). |
| `--enable-fuzz` | `no` | Build libFuzzer targets under `fuzz/`. |
| `--enable-tests` / `--disable-tests` | `yes` | Build the optional test suites for `make check`. |
| `--enable-xsave-probe` / `--disable-xsave-probe` | `auto` | Control `_xgetbv` probing during AVX capability detection. |
| `--with-shebang-file=PATH` | disabled | Prepend the contents of `PATH` to generated executables (skips files that already start with a shebang) and mark them executable. |
| `--disable-emscripten-retain_compiler_settings` | enabled | Disable `-sRETAIN_COMPILER_SETTINGS=1` in Emscripten builds. |
| `--enable-emscripten-webgpu` | disabled | Enable WebGPU for RGB888 with all 13 GPU lookup policies. Supports `none`, `a_dither`, `x_dither`, 64×64 `bluenoise` and phased error diffusion with FS, Atkinson, JaJuNi, Stucki, Burkes, all three Sierra variants and serpentine LSO2. GPU FHEDT requires equal axis weights. Select `--gpu-policy=auto` or `--gpu-policy=force` at runtime. Browser builds also use `--disable-emscripten-noderawfs`. Static consumers need the Asyncify link flags from `libsixel.pc` and must await asynchronous Wasm calls. |
| `--disable-emscripten-noderawfs` | enabled | Disable `-sNODERAWFS=1` in Emscripten builds. |
| `--with-emscripten-stack_size=SIZE` | `786432` | Set Emscripten `-sSTACK_SIZE`. |
| `--with-emscripten-initial_memory=SIZE` | `268435456` | Set Emscripten `-sINITIAL_MEMORY`. |
| `--with-emscripten-environment=LIST` | empty | Set Emscripten `-sENVIRONMENT`. |
| `--disable-emscripten-allow_memory_growth` | enabled | Disable `-sALLOW_MEMORY_GROWTH=1` in Emscripten builds. |
| `--disable-emscripten-single_file` | disabled | Enable `-sSINGLE_FILE=1` (configure semantics follow current implementation). |
| `--disable-emscripten-wasm_bigint` | disabled | Enable `-sWASM_BIGINT=1` (configure semantics follow current implementation). |
| `--disable-emscripten-assertions` | enabled | Add `-sASSERTIONS=0` in Emscripten builds. |

#### macOS Quick Look preview

When the Quick Look preview feature is enabled (the default on macOS builds),
`img2sixel` falls back to macOS Quick Look APIs to rasterize non-image inputs
such as PDF or SVG files before encoding them to SIXEL. Use the
`--disable-quicklook-preview` configure flag or `-Dquicklook_preview=disabled`
in Meson to turn this behavior off.

#### macOS Quick Look extension

The optional extension defaults to disabled. See the [Quick Look companion reference](docs/programs/quicklook-extension.md) for `--enable-quicklook-extension`, bundle assembly, development Installer package generation, and the separate legacy per-user installation hooks. Normal enabled builds generate the package without installing or registering it. The extension is independent of the Quick Look input loader.

#### Windows WIC codec (Autotools)

Enable with `./configure --enable-wiccodec`, then build with `make`. See the [WIC companion reference](docs/programs/wic-codec.md#build-dependencies-and-deployment) for Windows MSI prerequisites, installation/elevation, static payload dependencies, DESTDIR staging, Unix cross-build kits and Windows Installer maintenance. `--enable-register-dll` is obsolete; MSI owns registration. The [CI lifecycle](docs/ci/design.md#wic-installer-validation) defines package checks, installation and installed-codec checks in order. General build requirements remain in this guide.

### Static analyzer builds (Autotools)

Enable analyzer mode at configure time:

```sh
./configure --enable-analyzer
```

Build command behavior depends on the compiler:

- clang: run build through `scan-build` explicitly.
- gcc / MSVC / clang-cl: run normal `make`.

Example (clang):

```sh
SCAN_BUILD="$(command -v scan-build || command -v scan-build-18 || command -v scan-build-17 || command -v scan-build-16)"
"$SCAN_BUILD" --status-bugs --keep-going make -j"$(nproc)" V=1
```

### WASI SDK (Linux, macOS, and Windows)

Install Python 3, curl, and tar. The default build also needs Meson and Ninja. On x86-64 and ARM64 the examples download [WASI SDK 34](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-34) with curl and reuse the extracted SDK in the build directory. To use an existing WASI SDK 34 or newer, set `WASI_SDK_PATH` to its extracted directory.

```sh
build-examples/example-build-wasi.sh
```

```bat
call build-examples\example-build-wasi.cmd
```

The examples build static `wasm32-wasip1` modules with the built-in image codecs and install them in `build-examples/build-wasi/install/bin`. Set `SIXEL_WASI_BUILD_DIR` to select another build directory. Add the installed `bin` directory and Wasmtime to `PATH` to run `img2sixel`, `sixel2png`, and `lsqa` through their launchers. The launchers grant guest programs access to the working directory with `--dir .`. Set `TMPDIR` inside the guest to a writable, preopened directory if temporary files should be stored elsewhere.

Pass `--check` to test a PNG → SIXEL → PNG pipe through the installed Wasmtime launchers. Pass `--check-wasmer` to run the same check with Wasmtime and Wasmer 7.5 or newer on `PATH`. To smoke-test the existing installation without rebuilding, pass `--smoke wasmer` or `--smoke node` and put the corresponding runtime on `PATH`. The Node smoke test uses Node.js 24 and its WASI Preview 1 API. On Windows, use binary-safe redirection such as `cmd.exe` when sending image bytes through a shell pipe.

On Linux and macOS, run `build-examples/example-build-wasi.sh --build-system autotools --check` from an unconfigured source tree to build with the shipped `configure` script and GNU Make. This example defaults to `build-examples/build-wasi-autotools` and stages the same modules and launchers with `make install`. The check runs the full Autotools TAP suite with Wasmtime executing the WASI binaries. Tests that require unavailable features report their reasons as TAP skips. Set `SIXEL_TEST_SHARD` to an index and count such as `1/5` to run one shard of the suite.

### Emscripten (Autotools)

Run [`build-examples/example-build-emcc.sh`](build-examples/example-build-emcc.sh) on Linux or macOS from an unconfigured source tree to build static converters with the SDK's PNG and JPEG ports and verify a PNG → SIXEL → PNG round trip. Set `SIXEL_EMCC_CHECK=1` to run the full Autotools test suite as well. The script uses an active `emcc` if available and otherwise installs SDK 7.0.0 by default. It clones the emsdk manager when needed, and the manager downloads the SDK with curl when available. Set `SIXEL_EMSDK_DIR` to select an SDK checkout or `SIXEL_EMCC_BUILD_DIR` to select the output directory.

The equivalent manual Autotools procedure is:

1. **Install and activate Emscripten SDK** (skip if you already have `emcc`):

   ```sh
   git clone --depth 1 https://github.com/emscripten-core/emsdk.git emscripten/emsdk
   emscripten/emsdk/emsdk install latest
   emscripten/emsdk/emsdk activate latest
   . emscripten/emsdk/emsdk_env.sh
   ```

2. **Prepare a build directory** for the generated JS:

   ```sh
   mkdir -p emscripten/build
   ```

3. **Configure** (from `emscripten/build`) using `--with-shebang-file` to embed
   a Node-friendly shebang into the generated wrapper:

   ```sh
   cd emscripten/build
   SHEBANG_FILE="$(pwd)"/emscripten-node-shebang
   printf '#!/usr/bin/env node\n' > "${SHEBANG_FILE}"
   emconfigure ../../configure \
     --host=wasm32-unknown-emscripten \
     --disable-shared \
     --with-shebang-file="${SHEBANG_FILE}" \
     CFLAGS="-O3" \
     LDFLAGS="-sWASM_BIGINT=1 \
              -sSINGLE_FILE=1 \
              -sENVIRONMENT=node \
              -sABORTING_MALLOC=0 \
              -sNODERAWFS=1 \
              -sFORCE_FILESYSTEM=1 \
              -sALLOW_MEMORY_GROWTH=1 \
              -sINITIAL_MEMORY=67108864 \
              -sSTACK_SIZE=2097152 \
              -flto"
   ```

   The `--with-shebang-file=PATH` flag inserts the contents of `PATH` (for
   example, `#!/usr/bin/env node`) at the top of the generated JavaScript
   wrapper so the resulting program is directly executable without an
   additional shim.

   When `-sSINGLE_FILE=1` is not enabled (the current Autotools default unless
   `--disable-emscripten-single_file` is passed), `make install` uses a split
   runtime layout:

   - `$(libexecdir)/libsixel`: JS wrappers and `.wasm` sidecars
   - `$(bindir)`: launcher scripts that call `node` explicitly

4. **Build and (optionally) test**:

   ```sh
   emmake make -j
   emmake make check  # optional, requires Node.js
   ```

Re-run the configure and build steps after updating Emscripten or changing
configuration flags.

For a browser build, disable Node raw filesystem access and enable WebGPU with the options in the tables above. For the five WebGPU tests, enable tests and `img2sixel` and disable threads. In a thread-disabled Emscripten WebGPU build, `make check` (or `meson test`) links the CLI as `converters/webgpu-test.js` with an embedded Wasm module. Install Dawn for Node.js in the build directory with `npm install --no-save --package-lock=false webgpu`. The tests skip when Node.js, Dawn or a WebGPU adapter is unavailable. A native test build can also run the cases by setting `SIXEL_WEBGPU_TEST_CLI` to the absolute path of that module and running its normal test suite. Node resolves Dawn from the module’s directory or `NODE_PATH`.

To run the same assertions in a browser, serve `webgpu-test.js`, `webgpu-tests.mjs` and the five HTML pages from [tests/platform/webgpu](tests/platform/webgpu/) together over localhost or HTTPS. The [palette test](tests/platform/webgpu/0001_palette_byte_equivalence.html) checks GPU submissions and compares complete SIXEL streams with CPU exhaustive lookup and native Vulkan references. The GPU cell-center tables for `5bit` and `6bit` deliberately differ from CPU first-query memoization. WebGPU follows Vulkan’s stable palette order for equal Eytzinger projection keys. The [exit-status test](tests/platform/webgpu/0002_force_exit_status.html) checks that a forced unsupported lookup reports failure after asynchronous GPU initialization. The [diffusion test](tests/platform/webgpu/0003_diffusion_equivalence.html) checks dispatch dimensions, readback size and byte equivalence with native Vulkan. When calling a WebGPU-enabled library directly from JavaScript, use an async-aware entry such as `await Module.ccall(..., {async: true})`.

## Building with Meson

Meson with Ninja provides a practical build path on Windows, where the shell and process overhead of Autotools + Libtool can be substantial. libsixel maintains both systems because Autotools + Libtool also serves distribution and platform requirements that Meson does not fully replace; see [why both build systems are maintained](docs/build/README.md#why-maintain-two-build-systems). Install Meson and Ninja via pip or your package manager:

```sh
pip install meson ninja  # or use your package manager
```

Create a build directory and configure:

```sh
meson setup builddir
```

#### Meson build options

| Option | Type / Default | Description |
| --- | --- | --- |
| `-Dpng=` | feature, `auto` | Link against libpng for PNG decoding. |
| `-Dtiff=` | feature, `auto` | Link against libtiff for TIFF decoding. |
| `-Djpeg=` | feature, `auto` | Link against libjpeg for JPEG decoding. |
| `-Dwebp=` | feature, `auto` | Link against libwebp for WebP decoding. |
| `-Dlcms2=` | feature, `auto` | Link against lcms2 for ICC color management. |
| `-Dlibrsvg=` | feature, `auto` | Link against librsvg (+cairo) for SVG rendering. |
| `-Dcurl=` | feature, `auto` | Link against libcurl for network transfers. |
| `-Dfetch=` | feature, `auto` | Link against libfetch for network transfers. |
| `-Dgdk_pixbuf2=` | feature, `disabled` | Build the gdk-pixbuf2 loader module. |
| `-Dgdk_pixbuf_loader=` | feature, `disabled` | Build the gdk-pixbuf SIXEL loader module. |
| `-Dgd=` | feature, `disabled` | Enable helpers based on the GD image library. |
| `-Dcoregraphics=` | feature, `auto` | Use the CoreGraphics framework on macOS. |
| `-Dmetal=` | feature, `auto` | Use the Metal framework for macOS GPU helpers. |
| `-Dvulkan=` | feature, `auto` | Use Vulkan compute for the direct GPU palette apply on non-Metal hosts. |
| `-Dshaderc=` | feature, `auto` | Compile the embedded Vulkan GLSL at run time with libshaderc when no prebuilt SPIR-V is available. |
| `-Dappkit=` | feature, `enabled` | Control AppKit clipboard backend support on macOS. |
| `-Dquicklook_extension=` | feature, `disabled` | Build the macOS Quick Look bundles and development Installer package. |
| `-Dquicklook_package_version=` | string, `1.0.0` | Set the numeric Installer distribution version independently of the upstream source version. |
| `-Dquicklook_preview=` | feature, `auto` | Use macOS Quick Look to render previews for non-image inputs. |
| `-Dwic=` | feature, `auto` | Use Windows Imaging Component (WIC) libraries. |
| `-Dwiccodec=` | feature, `disabled` | Build the Windows WIC codec DLL and MSI installer (MSI generation requires Windows). |
| `-Dregister_dll=` | boolean, `false` | Deprecated compatibility option; the WIC installer always handles registration. |
| `-Dwinhttp=` | feature, `auto` | Use WinHTTP on Windows for network operations. |
| `-Dwinpthread=` | feature, `disabled` | Link against `libwinpthread`. |
| `-Dthreads=` | feature, `auto` | Control internal threadpool support. |
| `-Dtest_shard=` | string, `1/1` | Register one `index/count` partition of the shared runtime test inventory during setup. |
| `-Dtest_timeout_retry=` | boolean, `false` | Retry a timed-out TAP test once. Requires a native macOS build and `python3`. |
| `-Dbashcompletiondir=` | string, `disabled` | Install the bash completion script (`auto` selects the system default path). |
| `-Dzshcompletiondir=` | string, `disabled` | Install the zsh completion script (`auto` selects the system default path). |
| `-Dsimd=` | feature, `enabled` | Control SIMD acceleration; `auto` defers to detection, `disabled` forces off. |
| `-Dstaticcheck_image_audits=` | boolean, `false` | Enable optional image-fixture and numeric-oracle static audits; requires Python 3.9 or newer. |
| `-Dpython=` | feature, `disabled` | Build and install the Python bindings. |
| `-Druby=` | feature, `disabled` | Build and install the Ruby bindings. |
| `-Dphp=` | feature, `disabled` | Build the bundled PHP FFI package artifact under `build/php/dist/`. |
| `-Dperl=` | feature, `disabled` | Enable Perl binding tests. |
| `-Dfuzz=` | boolean, `false` | Build libFuzzer targets under `fuzz/`. |
| `-Dfuzz_sanitizers=` | combo, `auto` | Select sanitizer profile for fuzz targets (`auto`, `full`, or `fuzzer`). |
| `-Dtests=` | boolean, `true` | Build the test suites. |
| `-Damalgamated_lib=` | boolean, `false` | Build `libsixel` from the amalgamated translation unit. |
| `-Damalgamated_tools=` | boolean, `false` | Build CLI tools from the amalgamated translation unit. |
| `-Dshebang_file=` | string, empty | Prepend the file contents to generated executables (skips files that already start with a shebang) and mark them executable. |
| `-Dgcov=` | boolean, `false` | Enable gcov coverage instrumentation. |
| `-Danalyzer=` | boolean, `false` | Enable static analyzer mode. Compiler-specific behavior: clang requires `scan-build` at setup time, gcc adds `-O2 -fanalyzer`, MSVC/clang-cl adds `/W4 /analyze /wd28253`. |
| `-Dexperimental_sanitizer=` | combo, `none` | Enable a Clang-only experimental sanitizer profile (`function`, `implicit-integer-truncation`, `implicit-integer-sign-change`, `unsigned-integer-overflow`, `local-bounds`, `pointer-overflow`, `float-cast-overflow`, `cfi-icall`, `object-size`, `integer`, or `float-divide-by-zero`). The `integer` profile keeps intentional unsigned wrap and unsigned shift-base arithmetic unreported. |
| `-Dmsvc_pgo=` | combo, `off` | MSVC/clang-cl specific PGO mode (`off`, `generate`, `use`). |
| `-Dmsvc_pgo_data=` | string, empty | Optional `/PGD:` path used when `-Dmsvc_pgo=generate/use`. |
| `-Dimg2sixel=` | feature, `enabled` | Build the `img2sixel` CLI tool. |
| `-Dsixel2png=` | feature, `enabled` | Build the `sixel2png` CLI tool. |
| `-Dabort_trace=` | feature, `auto` | Enable abort stack traces for CLI tools. |
| `-Dthumbnailer_command=` | feature, `auto` | Install the SIXEL thumbnailer command integration. |
| `-Dxsave_probe=` | feature, `auto` | Control `_xgetbv` probing during AVX capability detection. |
| `-Demscripten_retain_compiler_settings=` | boolean, `true` | Add `-sRETAIN_COMPILER_SETTINGS=1` for Emscripten builds. |
| `-Demscripten_webgpu=` | boolean, `false` | Enable the WebGPU palette backend described under `--enable-emscripten-webgpu`. Pair with `-Demscripten_noderawfs=false` for browser file I/O. |
| `-Demscripten_noderawfs=` | boolean, `true` | Add `-sNODERAWFS=1` for Emscripten builds. |
| `-Demscripten_stack_size=` | integer, `786432` | Set Emscripten `-sSTACK_SIZE`. |
| `-Demscripten_initial_memory=` | integer, `268435456` | Set Emscripten `-sINITIAL_MEMORY`. |
| `-Demscripten_environment=` | string, empty | Set Emscripten `-sENVIRONMENT`. |
| `-Demscripten_allow_memory_growth=` | boolean, `true` | Add `-sALLOW_MEMORY_GROWTH=1` for Emscripten builds. |
| `-Demscripten_single_file=` | boolean, `false` | Add `-sSINGLE_FILE=1` for Emscripten builds. |
| `-Demscripten_wasm_bigint=` | boolean, `false` | Add `-sWASM_BIGINT=1` for Emscripten builds. |
| `-Demscripten_assertions=` | boolean, `true` | Keep Emscripten assertions enabled (`false` adds `-sASSERTIONS=0`). |
| `-Db_lto=` | base option, `false` | Meson base option for link-time optimization. |
| `-Db_lto_mode=` | base option, `default` | LTO mode (`default`/`thin`; `thin` requires compatible toolchain). |
| `-Db_pgo=` | base option, `off` | Meson base option for profile-guided optimization (`generate`/`use`). |
| `-Db_sanitize=` | base option, `none` | Meson base sanitizer option (`address`, `undefined`, etc.). |

To install shell completion scripts, add `-Dbashcompletiondir=auto` or
`-Dzshcompletiondir=auto` to the command above, or supply the target directory
path explicitly.

Then build and run tests:

```sh
meson compile -C builddir
meson test -C builddir
meson install -C builddir  # may require sudo on Unix-like systems
meson compile -C builddir installcheck  # optional: tests installed commands
```

### Windows Emscripten SDK (Meson)

On x64 Windows, use `cmd.exe` with the official Windows SDK, Python, Meson and Ninja. The following example uses the Emscripten 7.0.0 SDK.

Run `build-examples\example-build-emcc.cmd` from `cmd.exe` to build, stage and test the converters. From Git Bash, `build-examples/example-build-emcc.sh` launches the same Windows example. The Windows example uses the built-in image loaders and runs the installed converter smoke test.

For a manual build:

```bat
git clone --depth 1 --branch 7.0.0 https://github.com/emscripten-core/emsdk.git
call emsdk\emsdk.bat install 7.0.0
call emsdk\emsdk.bat activate 7.0.0
call emsdk\emsdk_env.bat
set "PATH=%CD%\emsdk\upstream\bin;%PATH%"
meson setup wasm-build --cross-file build-aux/meson-cross/emscripten-windows ^
  --prefix / -Ddefault_library=static -Dauto_features=disabled -Dthreads=enabled -Dtests=false
meson compile -C wasm-build
meson install -C wasm-build --no-rebuild --destdir "%CD%\wasm-install"
node wasm-install\bin\img2sixel.js --version
```

The SDK's batch files configure the environment, and Meson and Ninja invoke `emcc.exe` directly. This build uses the builtin image loaders and disables the POSIX TAP suite. Meson installs the `.js` programs and their `.wasm` sidecars into `bindir` on Windows. On POSIX hosts with split output, it installs the runtime files into `libexecdir/libsixel` and adds Node launchers to `bindir`.

### Static analyzer builds (Meson)

Enable analyzer mode at setup time:

```sh
meson setup builddir -Danalyzer=true
```

Build command behavior depends on the compiler:

- clang: run compile through `scan-build` explicitly.
- gcc / MSVC / clang-cl: run normal `meson compile`.

Example (clang):

```sh
SCAN_BUILD="$(command -v scan-build || command -v scan-build-18 || command -v scan-build-17 || command -v scan-build-16)"
"$SCAN_BUILD" --status-bugs --keep-going meson compile -C builddir
```

## Git hooks

Developers can opt into the repository-provided Git hooks to catch common mistakes before they land in a commit.  The pre-commit hook currently rejects any staged file that tries to include private headers located under `src/` because public tools such as the CLI converters must restrict themselves to the installed headers in `include/`.  It also inspects any staged `Makefile.am`/`Makefile.in` to ensure recipe lines remain tab-indented, which prevents accidental replacement of tabs with spaces.  Finally, staging a `Makefile.am` requires its generated `Makefile.in` to be staged without unstaged hunks in either half of the pair.

The source/generated check uses the Git index rather than file timestamps. `config.status`, Git checkout, and filesystem timestamp resolution can leave a stale `Makefile.in` with the same mtime as its `Makefile.am`, so an mtime comparison cannot prove that the commit contains a synchronized pair.

Enable the hooks once per clone by pointing Git at the bundled hook directory:

```sh
git config core.hooksPath .githooks
```

The check is also available as a standalone script, so continuous-integration
jobs can run `tools/check_private_includes.py` directly without installing the
hook.  Likewise, `tools/check_makefile_recipes.sh` can be executed manually or
from CI to enforce tab-indented recipes:

```sh
tools/check_makefile_recipes.sh path/to/Makefile.am
```

`tools/check_makefile_generated_pairs.sh` checks the staged snapshot and is therefore intended to run without path arguments.

### macOS Quick Look (Meson)

The opt-in is `meson setup builddir -Dquicklook_extension=enabled`. Normal `meson compile` builds the bundles and `quicklook-extension/package/SixelQuickLook.pkg`. Read the [Meson build boundary](docs/programs/quicklook-extension.md#meson-build-boundary) for the distinction between package generation and installation. `quicklook_preview` controls the independent input loader.

### Windows WIC codec (Meson)

Use `meson setup builddir -Dwiccodec=enabled` and `meson compile -C builddir`. The [WIC companion reference](docs/programs/wic-codec.md#build-dependencies-and-deployment) owns deployment instructions shared with Autotools. With tests enabled, `meson compile -C builddir installcheck-wic` verifies an existing installation; `check-wic-installation` explicitly performs the ordered package-check/install/installcheck lifecycle described in [CI design](docs/ci/design.md#wic-installer-validation).

## Platform-specific notes

- **MSVC (Visual Studio):** Configure with Meson using `meson setup builddir
  --buildtype=release --default-library=static`.  Run from a Developer Command
  Prompt to ensure environment variables are set, then use `meson compile`.

- **MSYS2 MinGW:** Install dependencies via `pacman -S --needed base-devel mingw-w64-x86_64-toolchain`.
  Use either Autotools or Meson as described above.

## Cleaning

- Autotools: `make clean` or `make distclean`
- Meson: `meson compile -C builddir --clean` or remove the build directory.

## Troubleshooting

- Verify all required dependencies are installed and available via `pkg-config`.
- On Windows, ensure `regsvr32` is accessible and run shell/PowerShell sessions
  with the necessary privileges when registering DLLs.
- For Meson, inspect `builddir/meson-logs/meson-log.txt` if configuration or
  compilation fails.
- Use `meson configure builddir` to review active options.
- In POSIX `sh`, environment assignments written before a shell function
  call (for example `VAR=value run_test_runner ...`) are not reliably exported
  to child processes across all shells. Prefer `env VAR=value command ...` or
  an explicit `export VAR` before invoking helper functions in TAP scripts.

For additional details, see the project README and the `.github/workflows`
directory for platform-specific build recipes.
