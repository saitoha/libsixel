#!/bin/sh
# Unity includes the original source files. Header guards and private
# aliases can affect later cases even when the generated amalgamation works.
set -eux
echo '1..1'
set -v

# shellcheck source=tests/_static/sh/c-build-common.sh
. "$1/tests/_static/sh/c-build-common.sh"

# Several CPU-side plan objects embed shader text unconditionally. Generate
# their inputs even in a clean tree with no Metal compiler or SDK.
for source in src/*.metal; do
    name=${source##*/}
    sh tools/embed-metal.sh "$source" \
        "$work/src/generated-metal/${name%.metal}-shader.inc.h" || {
        echo 'not ok 1 - unity shader headers'
        exit 0
    }
done

# Use Meson's default four-source groups. The float implementation library
# has its own compilation flags and starts a fresh group.
printf '%s\n' "$units" | awk -v work="$work" '
function add(path) {
    if (count % 4 == 0) {
        if (file) close(file)
        file = work "/lib" (++group) ".c"
    }
    print "#include <" path ">" >file
    count++
}
FNR == NR { add($0); next }
/float_lookup = static_library/ { floating = 1; count = 0 }
floating {
    while (match($0, /\047[[:alnum:]_.-]+\.c\047/)) {
        add("src/" substr($0, RSTART + 1, RLENGTH - 2))
        $0 = substr($0, RSTART + RLENGTH)
    }
    if (/sixcells_h/) exit
}
END { exit !floating || !count }
' - src/meson.build || {
    echo 'not ok 1 - Meson library unity inventory'
    exit 0
}

# Meson discovers cases in filesystem order. Use a reproducible second
# ordering, opposite to the amalgamation. Keep siblings together even when
# a subdirectory sorts between them. In particular a fault-injection copy
# can rename a declaration and set its header guard before a normal caller.
sh tests/_static/sh/list-source-files.sh tests --name '*.c' \
    --exclude-name '*.inc.c' --exclude-name test-runner-amalgamation.c \
    --exclude-path '*/extension/wic-installed/*.c' \
    >"$work/cases" || {
    echo 'not ok 1 - C test source inventory'
    exit 0
}
LC_ALL=C sort -r "$work/cases" >"$work/ordered" || {
    echo 'not ok 1 - C test source order'
    exit 0
}
awk -v work="$work" '
FNR == NR {
    # Meson deliberately isolates these implementation copies (unity=off).
    if (/^float_lookup_tests = static_library/) isolated = 1
    if (isolated) {
        while (match($0, /\047[^\047]+\.c\047/)) {
            skip["tests/" substr($0, RSTART + 1, RLENGTH - 2)] = 1
            $0 = substr($0, RSTART + RLENGTH)
        }
        if (/sixcells_h/) isolated = 0
    }
    next
}
$0 in skip { separate++; next }
{
    dir = $0
    sub("/[^/]*$", "", dir)
    if (used[dir]++ % 4 == 0) batch[dir] = ++group
    output = work "/test" batch[dir] ".c"
    if (file && file != output) close(file)
    file = output
    print "#include <" $0 ">" >>file
}
END { exit !separate || !group }
' tests/meson.build "$work/ordered" || {
    echo 'not ok 1 - Meson test unity inventory'
    exit 0
}

# Relative wrapper names keep the argument vector small on long build
# paths. One driver per target shares the suite job budget.
cd "$work" || {
    echo 'not ok 1 - unity workspace'
    exit 0
}
set -- "$@" -fsyntax-only -include "$work/selected.h"
failed=0
"$@" -Werror=unused-function -Werror=unused-variable -Werror=unused-parameter \
    lib*.c || failed=1
test "$(uname -s)" = DragonFly || set -- "$@" -D_XOPEN_SOURCE=700
"$@" -DGDK_PIXBUF_ENABLE_BACKEND -DSIXEL_TEST_TTY_CLOCK -DSIXEL_PIXBUF_LOADER_TESTING \
    -DSIXEL_ENABLE_GDK_PIXBUF_LOADER_TESTS test*.c || failed=1
test "$failed" = 0 || {
    echo 'not ok 1 - unity library and C tests compile in groups'
    exit 0
}
echo 'ok 1 - unity library and C tests compile in groups'
exit 0
