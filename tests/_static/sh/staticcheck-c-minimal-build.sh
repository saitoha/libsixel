#!/bin/sh
# Check both file boundaries that change which private helpers are visible.
# The standalone build also catches empty translation units. In an
# amalgamation Clang diagnoses unused inline helpers from embedded headers.
set -eux
echo '1..1'
set -v

src_root=$1
build_root=$2
command -v clang >/dev/null 2>&1 || {
    echo 'ok 1 # SKIP minimal C build needs Clang'
    exit 0
}
{ test -f "$build_root/config.h" && test -f "$build_root/include/sixel.h" &&
    test -f "$build_root/include/6cells.h"; } || {
    echo 'ok 1 # SKIP minimal C build needs configured headers'
    exit 0
}

# The real generator writes shader fragments under its build root. Isolate
# those files and the reduced configuration from the developer's build.
work=$(mktemp -d "${TMPDIR:-/tmp}/sixel-minimal-XXXXXX") || {
    echo 'not ok 1 - minimal C build workspace'
    exit 0
}
trap 'rm -rf "$work"' EXIT
mkdir "$work/include" || {
    echo 'not ok 1 - minimal C include directory'
    exit 0
}
{ cat "$build_root/include/sixel.h" >"$work/include/sixel.h" &&
    cat "$build_root/include/6cells.h" >"$work/include/6cells.h"; } || {
    echo 'not ok 1 - minimal C public headers'
    exit 0
}

# Keep the host ABI and libc probes. Drop optional SDKs and instruction
# sets so the same fallback paths run on ARM and x86 development hosts.
awk '
$1 == "#define" && $2 == "SIXEL_ENABLE_THREADS" { next }
$1 == "#define" && $2 ~ /^HAVE_(METAL|VULKAN|WEBGPU|SHADERC|NEON|SSE2|AVX2)/ { next }
$1 == "#define" && $2 ~ /^HAVE_(LCMS2|LIBPNG|GD|JPEG|LIBTIFF|WEBP|LIBRSVG)/ { next }
$1 == "#define" && $2 ~ /^HAVE_(LIBCURL|LIBFETCH|WIC|COREGRAPHICS|CLIPBOARD_MACOS|QUICKLOOK)/ { next }
{ print }
' "$build_root/config.h" >"$work/config.h" || {
    echo 'not ok 1 - minimal C configuration'
    exit 0
}

cd "$src_root" || {
    echo 'not ok 1 - minimal C source directory'
    exit 0
}
sh tools/gen-amalgamation.sh "$work/sixel.c" . "$work" src/*.c >&2 || {
    echo 'not ok 1 - minimal library amalgamation generation'
    exit 0
}

# Restrict fatal diagnostics to the portability checks. Configurations
# generated with another compiler can enable unrelated vendor attributes.
set -- clang -std=c99 -fsyntax-only -DHAVE_CONFIG_H -D_POSIX_C_SOURCE=200809L \
    -I"$work" -I"$work/include" -I"$work/src" -I. -Iinclude -Isrc \
    -Werror=unused-function -Werror=unused-variable -Werror=unused-parameter \
    -Werror=empty-translation-unit -Werror=uninitialized
failed=0
"$@" "$work/sixel.c" || failed=1

# Only unconditional sources must compile as separate, nonempty C units
# without the backends. Read the base list before Meson adds SDK sources.
units=$(awk '
/^srcs[[:space:]]*=[[:space:]]*\[/ { base = 1 }
base && /^[[:space:]]*\]/ { complete = 1; exit }
base {
    sub(/#.*/, "")
    while (match($0, /\047[[:alnum:]_.-]+\.c\047/)) {
        print "src/" substr($0, RSTART + 1, RLENGTH - 2)
        $0 = substr($0, RSTART + RLENGTH)
        count++
    }
}
END { exit !complete || !count }
' src/meson.build) || {
    echo 'not ok 1 - minimal library source list'
    exit 0
}
# Each matched token is a simple relative source name with no whitespace.
# shellcheck disable=SC2086
"$@" -Werror=shadow $units || failed=1
test "$failed" = 0 || {
    echo 'not ok 1 - serial CPU library compiles separately and amalgamated'
    exit 0
}
echo 'ok 1 - serial CPU library compiles separately and amalgamated'
exit 0
