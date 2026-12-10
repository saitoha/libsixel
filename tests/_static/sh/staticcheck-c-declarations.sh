#!/bin/sh
# Emit TAP for the C declaration placement rule.
# Policy: this header.
#
# Every tracked C source and header outside docs/ declares its locals before
# the first statement of their block and never in a for-loop initializer.
# The compiler reports declarations after statements in the configured
# branches of each .c file (-Wdeclaration-after-statement); a pattern scan
# reports for-loop declarations in .c and .h files. No exception is allowed.
# A unit that does not parse with this build's configuration is measured
# only up to its first error; the error count is reported in a comment.

set -eu

echo "1..1"

src_root=$1
build_root=${2:-${TOP_BUILDDIR:-$src_root}}
cc_bin=${3:-${CC:-cc}}

top=$(git -C "$src_root" rev-parse --show-toplevel 2>/dev/null) || top=
test "$top" = "$src_root" || {
    echo 'ok 1 # SKIP declaration check needs a Git checkout'
    exit 0
}
test -f "$build_root/config.h" || {
    echo "ok 1 # SKIP missing config.h under $build_root"
    exit 0
}
command -v "$cc_bin" >/dev/null 2>&1 || {
    echo "ok 1 # SKIP compiler not found: $cc_bin"
    exit 0
}

work=$(mktemp -d "${TMPDIR:-/tmp}/staticcheck-c-declarations.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

LC_ALL=C
export LC_ALL

git -C "$src_root" ls-files --cached -- '*.c' '*.h' ':(exclude)docs/' \
        > "$work/cached" &&
    git -C "$src_root" ls-files --deleted -- '*.c' '*.h' ':(exclude)docs/' \
        > "$work/deleted" || {
    echo 'not ok 1 - cannot list C sources with Git'
    exit 0
}
awk 'FILENAME ~ /deleted$/ { gone[$0] = 1; next } !($0 in gone)' \
    "$work/deleted" "$work/cached" | sort -u > "$work/present"
grep '\.c$' "$work/present" > "$work/units" || :

jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null ||
    getconf _NPROCESSORS_ONLN 2>/dev/null) || jobs=2
case "$jobs" in ''|*[!0-9]*|0) jobs=2 ;; esac

# Each worker compiles a batch of units. The compiler keeps going after a
# unit that does not parse, so its errors are only counted.
export cc_bin build_root src_root
(
    cd "$src_root"
    tr '\n' '\0' < "$work/units" | xargs -0 -n 64 -P "$jobs" sh -c '
        "$cc_bin" -fsyntax-only -std=c99 -DHAVE_CONFIG_H \
            -D_POSIX_C_SOURCE=200809L -DSIXEL_ENABLE_THREADS=1 \
            -I"$build_root" -I"$build_root/include" -I"$build_root/src" \
            -I"$src_root" -I"$src_root/src" -I"$src_root/include" \
            -I"$src_root/converters" -I"$src_root/tests" ${CPPFLAGS:-} \
            -Wdeclaration-after-statement "$@" 2>&1 || :
    ' sh
) > "$work/compile"

pattern='-Wdeclaration-after-statement'
sed -n "s/^\([^: ]*:[0-9]*\):[0-9]*: .*$pattern.*/W \1/p" \
    "$work/compile" > "$work/found"
sed -n 's/^W //p' "$work/found" | sed 's|^\./||' | sort -u \
    > "$work/after"
(
    cd "$src_root"
    types='(int|size_t|long|short|char|u?int(8|16|32|64)_t|double|float'
    types="$types|ptrdiff_t|uintptr_t)"
    qualifiers='(const[ \t]+)?(unsigned[ \t]+|signed[ \t]+)?'
    tr '\n' '\0' < "$work/present" | xargs -0 grep -nE \
        "for[ \\t]*\\([ \\t]*$qualifiers$types[ \\t]" /dev/null || :
) | sed 's/^\([^:]*:[0-9]*\):.*/\1/' | sort -u > "$work/loops"
errors=$(grep -c ': error:' "$work/compile" || :)
test "$errors" = 0 ||
    echo "# $errors compiler errors: units that do not parse with this" \
        "configuration are measured only up to the error"
if test -s "$work/after" || test -s "$work/loops"; then
    test ! -s "$work/after" || {
        echo "# declarations after statements:"
        sed 's/^/#   /' "$work/after"
    }
    test ! -s "$work/loops" || {
        echo "# declarations in for-loop initializers:"
        sed 's/^/#   /' "$work/loops"
    }
    echo "not ok 1 - C declaration placement"
    exit 0
fi
echo "ok 1 - C declaration placement"
