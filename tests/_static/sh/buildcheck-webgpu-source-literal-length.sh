#!/bin/sh
# Policy: docs/build/support-scripts.md
set -eu

src_root=$1
cc_bin=${2:-${CC:-cc}}
echo '1..1'

if ! command -v "$cc_bin" >/dev/null 2>&1; then
    echo 'ok 1 # SKIP requires a C compiler'
    exit 0
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-webgpu-literals-XXXXXX")
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM

# Use the C preprocessor to apply the SDK's stringization and whitespace rules
# to the parameter list and JS body. sizeof counts decoded bytes and the NUL.
cat >"$tmpdir/macros.h" <<'C'
#define HAVE_WEBGPU 1
#define EM_JS(ret, name, params, ...) \
    typedef char sixel_webgpu_literal_##name[ \
        sizeof(#params "<::>" #__VA_ARGS__) <= 4096 ? 1 : -1];
#define EM_ASYNC_JS(ret, name, params, ...) \
    typedef char sixel_webgpu_literal_##name[ \
        sizeof(#params "<::>" "{ return Asyncify.handleAsync(async () => " \
               #__VA_ARGS__ "); }") <= 4096 ? 1 : -1];
C

# Exclude SDK and generated headers. Only compile the expanded size checks,
# leaving backend declarations and types for the actual Emscripten build.
sh "$src_root/tests/_static/sh/list-source-files.sh" "$src_root/src" \
    --name '*.c' --exec awk '
        /^[[:space:]]*EM_(ASYNC_)?JS[[:space:]]*\(/ && !seen[FILENAME]++ {
            print FILENAME
        }
    ' >"$tmpdir/sources"
test -s "$tmpdir/sources" || {
    echo 'not ok 1 - no WebGPU macro sources were found'
    exit 1
}

while IFS= read -r source; do
    sed '/^[[:space:]]*#[[:space:]]*include[[:space:]<"]/d' "$source" \
        >"$tmpdir/source.c"
    if ! "$cc_bin" -std=c99 -E -P -include "$tmpdir/macros.h" \
            "$tmpdir/source.c" >"$tmpdir/expanded" ||
        ! awk '/^[[:space:]]*typedef char sixel_webgpu_literal_/ {
                   print; found=1
               }
               END {exit !found}' "$tmpdir/expanded" >"$tmpdir/literals.c" ||
        ! "$cc_bin" -std=c99 -c "$tmpdir/literals.c" -o "$tmpdir/literals.o"; then
        printf '# WebGPU macro literal check failed in %s\n' "$source"
        echo 'not ok 1 - WebGPU macro literals fit the C99 limit'
        exit 1
    fi
done <"$tmpdir/sources"

echo 'ok 1 - WebGPU macro literals fit the C99 limit'
