# AGENTS.md

## Scope

These instructions apply to the entire libsixel repository. User instructions take precedence. Before making a non-trivial change anywhere in the repository, read the project-wide engineering guide in [docs/AGENTS.md](docs/AGENTS.md).

## Project overview

libsixel is a C implementation of the DEC SIXEL terminal graphics format. It provides an encoder and decoder library, command-line converters, optional image loaders, image-quality assessment tools, language bindings, and integration examples. The principal command-line programs are `img2sixel` and `sixel2png`.

The repository supports both Autotools and Meson. Keep source lists, generated build inputs that are intentionally tracked, tests, and public interfaces in sync across both build systems.

Important directories include:

- `src/`: core encoder, decoder, loader, quantization, and palette code.
- `include/`: installed public C headers.
- `converters/`: command-line programs, manuals, and shell completion.
- `assessment/`: `lsqa` and image-quality measurement code.
- `tests/`: functional, regression, quality, security, and static tests.
- `fuzz/`: fuzz targets, dictionaries, and related support.
- `amalgamation/`: single-file distribution support.
- `docs/`: durable project-wide engineering documentation.
- `.github/workflows/`: the GitHub Actions build, test, fuzz, and triage matrix.

## Working rules

- Python is reserved for tests of the Python bindings in `tests/bindings/python/`. Use shell TAP or native helpers elsewhere, including for subprocesses, fixtures created during tests, and test drivers. Legacy Python dependencies recorded by `staticcheck-no-test-python` are migration debt. Do not add entries to that inventory.

- Keep C source lines within 80 columns and follow the style already used by the surrounding code.
- The C line-width limit does not apply to Markdown. Do not hard-wrap prose in any `*.md` file; follow the Markdown formatting policy in `docs/AGENTS.md`.
- Use C99 with K&R brace style. Declare every local variable at function scope at the beginning of the function; do not mix declarations with statements.
- Read nearby comments before editing code. Correct stale comments and add explanatory comments when they materially reduce regression risk.
- Put `$TOP_SRCDIR/.local/bin` at the front of `PATH` when invoking Autotools, Meson, or related project-local build tools.
- Verify changes in proportion to their risk. For normal source changes, the local completion bar is `make staticcheck` followed by `make check`.

- When an FP32 implementation improves a structural cost, such as dispatch, table construction or reuse, or data movement, review the corresponding 8-bit path in the same change. Apply the improvement to 8-bit wherever it preserves the existing output and component boundaries. Verify output and benchmark both precisions with matching inputs, options, and cache states. If FP32 is faster on first application, investigate and improve the corresponding 8-bit path before moving to the next FP32 slice. Keep the slice open while the measured inversion remains. Record any deferred or inapplicable 8-bit adaptation and its reason in the acceleration ledger.

## Component file naming

Apply this convention to each new precision-specific component. When adding or extending FP32 support, migrate the files of the affected components and any affected precision-specific shared fragments in the same change. Keep each migration scoped to that work.

- Use `<component>-<backend>-<precision>[-<role>]` as the file stem. Use lowercase hyphenated component names, the backend tags `cpu`, `metal`, `vulkan`, and `webgpu`, and the precision tags `8bit` and `float32`. Match the file set to the implementation boundary. Give each CPU precision its own implementation and private header, as in [the 8-bit header](src/lookup-policy-none-cpu-8bit.h) and [the FP32 header](src/lookup-policy-none-cpu-float32.h).
- Give the host implementation, private header, and shader the same component stem. Use `.c` or `.m` for the host and `.metal`, `.glsl`, or `.wgsl` for the shader. Add a role for separate fragments such as `prefix`, `body`, `query`, `gemm`, or `host`. A hand-written include uses `[-<role>].inc.h` after the component stem, as in [the Metal 8-bit lookup host fragment](src/lookup-policy-none-metal-8bit-host.inc.h).
- Choose the precision tag from the component's data contract. In palette application, a separate shader that queries an RGB8 palette with fractional RGB8 code values uses the `8bit` precision and the `fractional` role. Use `float32` for RGBFLOAT32 frames with an FP32 palette. See the [fractional shader](src/lookup-policy-none-metal-8bit-fractional.metal), the [FP32 host](src/dither-policy-none-metal-float32.m), and the [FP32 shader](src/dither-policy-none-metal-float32.metal).
- Name a shared backend runtime `<subsystem>-<backend>[-<role>]` when its responsibilities span component implementations and include general device or buffer handling. Add the precision tag to shared shader fragments that have a precision-specific data contract. Examples include [the Metal program include](src/gpu-palette-metal-program.inc.h) and [the WebGPU 8-bit point shader](src/gpu-palette-webgpu-8bit-point.wgsl).
- Derive embedded headers from the shader stem. Relative to the build tree's `src/`, use `generated-metal/<stem>-shader.inc.h` for Metal, `generated-vulkan/<stem>-shader.inc.h` for Vulkan, and `<stem>-wgsl.inc.h` for WebGPU. See the [shader embedding build rules](src/Makefile.am).
- Register each implemented GPU lookup or dither class as `<family>/<policy>.<backend>.<precision>` in the component factory and select it by that ID. CPU lookup and dither class IDs use `<family>/<policy>.<precision>`. See [the component IDL](include/6cells.idl).
- Update source includes, Autotools and Meson lists and dependencies, amalgamation inputs, tracked generated files, tests, and documentation links affected by the migration.

## Documentation

Use the [documentation index](docs/README.md) to find durable project references and the document that owns each subject. [docs/AGENTS.md](docs/AGENTS.md) defines the maintenance policy for that documentation. Every change under `docs/` follows the [documentation workflow](docs/documentation/workflow.md): new documents, new normative sections, and restructuring need an approved placement proposal before the prose is written.

Keep `docs/` focused on durable project-wide guidance. Issue investigations, one-off implementation notes, and task-specific reports belong outside the tracked repository unless the user explicitly requests their publication.
