#!/bin/sh
# Check the library alone, the complete C runner and individual library units.
# Each boundary exposes different unused helpers, macro leaks and collisions.
set -eux
echo '1..1'
set -v

# shellcheck source=tests/_static/sh/c-build-common.sh
. "$1/tests/_static/sh/c-build-common.sh"

# The generator embeds completion data only when the input header exists.
# Use the same input order as the converter build, even before make all.
{ mkdir "$work/converters" && awk -f tools/gen_completion_embed.awk \
    converters/shell-completion/bash/img2sixel \
    converters/shell-completion/zsh/_img2sixel \
    >"$work/converters/completion_embed.h"; } || {
    echo 'not ok 1 - amalgamated completion data'
    exit 0
}

# Use the production inventory once for all consumers. Without BUILD_*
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
# Only project symbols must resolve here. System and codec libraries are
# external at this stage and are left to the platform linker.
# shellcheck disable=SC2016
symbols='
/^compile-failed$/ { failed = 1 }
/^define .*@main\(/ { entry = 1 }
/^(define|declare) / && match($0, /@(test|sixel|lsqa)_[[:alnum:]_]+\(/) {
    name = substr($0, RSTART + 1, RLENGTH - 2)
    if ($1 == "define") defined[name] = 1
    else required[name] = 1
}
END {
    if (!entry) print target ": missing main"
    for (name in required) {
        if (name in defined) continue
        print target ": missing definition: " name
        failed = 1
    }
    exit failed || !entry
}'
{
    "$@" -S -emit-llvm -o - -include "$work/runner.h" \
        -DGDK_PIXBUF_ENABLE_BACKEND -DSIXEL_TEST_TTY_CLOCK -DSIXEL_PIXBUF_LOADER_TESTING \
        -DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS "$work/sixel.c" ||
        echo compile-failed
    for unit in $extra; do
        "$@" -S -emit-llvm -o - "$unit" || echo compile-failed
    done
} | LC_ALL=C awk -v target=test_runner "$symbols" >&2 || failed=1

# The serial pass cannot see thread-only declarations or private copies
# of codec implementations. In the configured pass these copies share the
# production namespace, unlike separate compilation of the same tests.
test ! -s "$work/selected.h" ||
    "$@" -fsyntax-only -include "$work/selected.h" -include "$work/runner.h" \
        -DGDK_PIXBUF_ENABLE_BACKEND -DSIXEL_TEST_TTY_CLOCK -DSIXEL_PIXBUF_LOADER_TESTING \
        -DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS "$work/sixel.c" || failed=1

# Test-only helpers can be unused without the optional SDKs. Keep the
# library's stricter unused-code checks independent of the test selection.
set -- "$@" -Werror=unused-function -Werror=unused-variable \
    -Werror=unused-parameter -Werror=empty-translation-unit
"$@" -fsyntax-only "$work/sixel.c" || failed=1

# Each matched token is a simple relative source name with no whitespace.
# shellcheck disable=SC2086
"$@" -fsyntax-only $units || failed=1

# Each executable selects a different subset of the embedded headers.
# Compile one main at a time so another tool cannot supply a missing API.
set -- "$@" -include "$work/selected.h" -S -emit-llvm -o -
for tool in SIXEL2PNG LSQA IMG2SIXEL; do
    test "$tool" != IMG2SIXEL || set -- "$@" -DHAVE_COMPLETION_EMBED_H
    { "$@" "-DBUILD_$tool" "$work/sixel.c" || echo compile-failed; } |
        LC_ALL=C awk -v target="$tool" "$symbols" >&2 || failed=1
done
test "$failed" = 0 || {
    echo 'not ok 1 - CPU library, amalgamated tools and test runner compile'
    exit 0
}
echo 'ok 1 - CPU library, amalgamated tools and test runner compile'
exit 0
