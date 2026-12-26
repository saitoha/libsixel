#!/bin/sh
# Check the library alone, the complete C runner and individual library units.
# Each boundary exposes different unused helpers, macro leaks and collisions.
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
# Use the production inventory once for both consumers. Without BUILD_*
# the generated file still exposes only the library implementation.
sh tools/gen-amalgamation.sh "$work/sixel.c" . "$work" >&2 || {
    echo 'not ok 1 - minimal amalgamation generation'
    exit 0
}
awk -f build-aux/test-runner-amalgamation-defines.awk tests/Makefile.am \
    >"$work/runner.h" || {
    echo 'not ok 1 - test runner selection header'
    exit 0
}

# Restrict fatal diagnostics to the portability checks. Configurations
# generated with another compiler can enable unrelated vendor attributes.
set -- clang -std=c99 -DHAVE_CONFIG_H -D_POSIX_C_SOURCE=200809L \
    -I"$work" -I"$work/include" -I"$work/src" -I. -Iinclude -Isrc \
    -Werror=uninitialized -Werror=conditional-uninitialized -Werror=shadow \
    -Werror=constant-conversion -Werror=array-bounds \
    -Werror=incompatible-pointer-types-discards-qualifiers
# Probe the actual checker, which can differ from the configured compiler.
# The two embedded stb implementations scope this warning to project code.
clang -Werror=unknown-warning-option -Wimplicit-int-conversion \
        -fsyntax-only -x c /dev/null 2>/dev/null &&
    set -- "$@" -Werror=implicit-int-conversion \
        -DHAVE_DIAGNOSTIC_IMPLICIT_INT_CONVERSION=1

# A private, allocator-instrumented stb copy lives outside the amalgamation.
# Read the extra units from Automake so their definitions also count.
extra=$(awk '
/^dist_test_runner_SOURCES[[:space:]]*=/ { active = 1 }
active {
    for (i = 1; i <= NF; i++)
        if ($i ~ /^[[:alnum:]_.\/-]+\.c$/) print "tests/" $i
    if ($0 !~ /\\[[:space:]]*$/) active = 0
}' tests/Makefile.am) || {
    echo 'not ok 1 - separate test runner sources'
    exit 0
}
failed=0
# A declaration alone satisfies syntax checking. Inspect the emitted calls
# and definitions before linking, so missing runner cases fail even on hosts
# without the target linker or SDK. Propagate compiler failures through awk
# explicitly: POSIX pipelines otherwise return only the last exit status.
{
    "$@" -S -emit-llvm -o - -include "$work/runner.h" \
        -DGDK_PIXBUF_ENABLE_BACKEND -DSIXEL_PIXBUF_LOADER_TESTING \
        -DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS "$work/sixel.c" ||
        echo compile-failed
    for unit in $extra; do
        "$@" -S -emit-llvm -o - "$unit" || echo compile-failed
    done
} | LC_ALL=C awk '
/^compile-failed$/ { failed = 1 }
/^define .*@main\(/ { runner = 1 }
/^(define|declare) / && match($0, /@test_[[:alnum:]_]+\(/) {
    name = substr($0, RSTART + 1, RLENGTH - 2)
    if ($1 == "define") defined[name] = 1
    else required[name] = 1
}
END {
    if (!runner) print "missing main in the amalgamated test runner"
    for (name in required) {
        if (name in defined) continue
        print "missing test runner definition: " name
        failed = 1
    }
    exit failed || !runner
}' >&2 || failed=1

# Test-only helpers can be unused without the optional SDKs. Keep the
# library's stricter unused-code checks independent of the test selection.
set -- "$@" -fsyntax-only -Werror=unused-function -Werror=unused-variable \
    -Werror=unused-parameter -Werror=empty-translation-unit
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
"$@" $units || failed=1
test "$failed" = 0 || {
    echo 'not ok 1 - serial CPU library and amalgamated C test runner compile'
    exit 0
}
echo 'ok 1 - serial CPU library and amalgamated C test runner compile'
exit 0
