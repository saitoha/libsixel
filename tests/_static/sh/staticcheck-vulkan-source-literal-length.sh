#!/bin/sh
# Policy: docs/build/support-scripts.md
set -eu

src_root=$1
shift
echo '1..1'

if test "$#" -eq 0 || ! command -v "$1" >/dev/null 2>&1; then
    echo 'ok 1 # SKIP requires the Meson shader generator interpreter'
    exit 0
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-vulkan-literals-XXXXXX")
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM

for source in "$src_root"/src/*vulkan*.glsl; do
    name=${source##*/}
    if ! sh "$src_root/tools/embed-metal.sh" "$source" \
            "$tmpdir/autotools-$name.inc" ||
        ! "$@" "$source" "$tmpdir/meson-$name.inc"; then
        printf '# Could not generate Vulkan fragments for %s\n' "$name"
        echo 'not ok 1 - Vulkan shader generation succeeds'
        exit 1
    fi
    test -s "$tmpdir/autotools-$name.inc" &&
        test -s "$tmpdir/meson-$name.inc" || {
        printf '# Empty Vulkan fragment for %s\n' "$name"
        echo 'not ok 1 - Both generators emit Vulkan fragments'
        exit 1
    }
done

# Count decoded bytes across adjacent C literals within each array element.
# Both generators mark each element with parentheses and a trailing comma.
LC_ALL=C awk '
function reset() {
    bytes = 0
    open = 0
    chunks = 0
}
function piece(line,    first, last) {
    if (line == "" || line ~ /^\/\*.*\*\/$/) return 1
    first = sub(/^\(/, "", line)
    last = sub(/\),$/, "", line)
    if (first == open || line !~ /^"([^"\\]|\\[\\"?tnr])*"$/) return 0
    open = 1
    line = substr(line, 2, length(line) - 2)
    gsub(/\\[\\"?tnr]/, "x", line)
    bytes += length(line)
    if (bytes > 4095) return 0
    if (last) {
        open = 0
        bytes = 0
        ++chunks
    }
    return 1
}
function finish() {
    if (file != "" && !invalid && (open || !chunks)) {
        print "# " file ": missing or incomplete C array element"
        failed = 1
    }
}
BEGIN {
    first = "(\"" sprintf("%2048s", "") "\""
    last = "\"" sprintf("%2046s", "") "\\?\"),"
    excess = "\"" sprintf("%2048s", "") "\"),"
    reset()
    if (!piece(first) || !piece(last) || chunks != 1) {
        print "# Validator rejected 4095 decoded bytes"
        failed = 1
    }
    reset()
    if (!piece(first) || piece(excess)) {
        print "# Validator accepted 4096 decoded bytes"
        failed = 1
    }
    reset()
}
FNR == 1 {
    finish()
    reset()
    file = FILENAME
    invalid = 0
}
!invalid && !piece($0) {
    reason = "invalid literal"
    if (bytes > 4095) reason = "concatenated literal exceeds 4095 bytes"
    print "# " FILENAME ":" FNR ": " reason
    invalid = 1
    failed = 1
}
END {
    finish()
    exit failed
}
' "$tmpdir"/*.inc || {
    echo 'not ok 1 - Vulkan shader literals fit the C99 limit'
    exit 1
}
echo 'ok 1 - Autotools and Meson Vulkan shader literals fit the C99 limit'
