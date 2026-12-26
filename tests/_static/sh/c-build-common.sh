# shellcheck shell=sh
# Shared by the two Clang compile probes. The caller owns the TAP plan.
# On return "$@" is the compiler command and $units is the base Meson list.
src_root=$(CDPATH='' cd "$1" && pwd -P)
build_root=$(CDPATH='' cd "$2" && pwd -P)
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
# Restrict fatal diagnostics to the portability checks. Configurations
# generated with another compiler can enable unrelated vendor attributes.
set -- clang -std=c99 -DHAVE_CONFIG_H -D_POSIX_C_SOURCE=200809L \
    -I"$work" -I"$work/include" -I"$work/src" -I"$src_root" -I"$src_root/include" -I"$src_root/src" \
    -Werror=uninitialized -Werror=conditional-uninitialized -Werror=shadow \
    -Werror=constant-conversion -Werror=array-bounds \
    -Werror=incompatible-pointer-types-discards-qualifiers \
    -Werror=macro-redefined -Werror=implicit-function-declaration
# Probe the actual checker, which can differ from the configured compiler.
# The two embedded stb implementations scope this warning to project code.
clang -Werror=unknown-warning-option -Wimplicit-int-conversion \
        -fsyntax-only -x c /dev/null 2>/dev/null &&
    set -- "$@" -Werror=implicit-int-conversion \
        -DHAVE_DIAGNOSTIC_IMPLICIT_INT_CONVERSION=1

# Restore only configured CPU features for the second pass. The generator
# embeds config.h, so the forced header supplies just the missing defines.
# Keep paths as separate arguments even when an SDK prefix contains spaces.
awk '$1 == "#define" && $2 == "SIXEL_ENABLE_THREADS"' \
    "$build_root/config.h" >"$work/selected.h"
for pair in LIBPNG:libpng LIBTIFF:libtiff-4 WEBP:libwebp JPEG:libjpeg LCMS2:lcms2; do
    feature=HAVE_${pair%:*}
    grep -Eq "^#define[[:space:]]+${feature}[[:space:]]+1$" \
        "$build_root/config.h" || continue
    directory=$(pkg-config --variable=includedir "${pair#*:}" 2>/dev/null) || continue
    test -n "$directory" || continue
    set -- "$@" -isystem "$directory"
    awk -v feature="$feature" '
        $1 == "#define" && ($2 == feature ||
            (feature == "HAVE_JPEG" && $2 ~ /^HAVE_JPEG(12|16|_)/))
    ' "$build_root/config.h" >>"$work/selected.h"
done

# Only unconditional sources must compile as separate, nonempty C units
# without the backends. Read the base list before Meson adds SDK sources.
# shellcheck disable=SC2034 # Both callers consume the unit list.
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
