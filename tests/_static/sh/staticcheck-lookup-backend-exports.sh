#!/bin/sh
# Emit TAP for lookup backend visibility and program-view contracts.

set -eu
source_files_helper=$(CDPATH='' cd -- "${0%/*}" && pwd -P)/list-source-files.sh

echo "1..1"

src_root=$1

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-lookup-exports-XXXXXX")
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM

forbidden=$tmpdir/forbidden.txt

if test ! -d "$src_root/src"; then
    echo "not ok 1 - lookup backends preserve their source contracts"
    echo "# missing source directory: $src_root/src"
    exit 1
fi

sh "$source_files_helper" "$src_root/src" --name '*.[ch]' --exec awk '
FNR == 1 {
    previous = ""
}
/^sixel_lookup_(8bit|float32)_(configure|map_pixel)[[:space:]]*\(/ ||
        /^sixel_certlut_free[[:space:]]*\(/ {
    if (previous !~ /^static([[:space:]]|$)/) {
        print FILENAME ":" FNR ":" $0
    }
}
/^sixel_lookup_none_gpu_metal[[:space:]]*\(/ &&
        previous ~ /^static([[:space:]]|$)/ {
    print FILENAME ":" FNR ": unused fallback for the Metal-only NONE hook"
}
{
    previous = $0
}
'| LC_ALL=C sort -u > "$forbidden"

if test -s "$forbidden"; then
    echo "not ok 1 - lookup backends preserve their source contracts"
    sed 's/^/# /' "$forbidden"
    exit 1
fi

# The WebGPU validator needs the palette metadata and the plan's query kind.
# Report the provider and missing fields before the runtime GPU tests.
awk '
/^[[:alnum:]_]+_describe\(sixel_gpu_lookup_plan_interface_t/ {
    describe = 1
    views[FILENAME]++
}
describe && /^[[:space:]]*view->palette[[:space:]]*=[^=]/ { palette = 1 }
describe && /^[[:space:]]*view->palette_size[[:space:]]*=[^=]/ { size = 1 }
describe && /^[[:space:]]*view->ncolors[[:space:]]*=[^=]/ { count = 1 }
describe && /^[[:space:]]*view->query_kind[[:space:]]*=[[:space:]]*[[:alnum:]_]+->query_kind[[:space:]]*;/ {
    kind = 1
}
/^}/ && describe {
    missing = (palette ? "" : " palette") (size ? "" : " palette_size") \
        (count ? "" : " ncolors") (kind ? "" : " plan query_kind")
    if (missing != "") {
        print "# " FILENAME ": missing WebGPU lookup metadata:" missing
        bad = 1
    }
    describe = palette = size = count = kind = 0
}
END {
    for (i = 1; i < ARGC; i++) {
        if (views[ARGV[i]] != 1) {
            print "# " ARGV[i] ": expected one WebGPU lookup descriptor"
            bad = 1
        }
    }
    exit bad || describe
}
' "$src_root"/src/lookup-policy-*-webgpu-8bit.c || {
    echo "not ok 1 - WebGPU lookup providers describe complete program views"
    exit 1
}

echo "ok 1 - lookup backends preserve their source contracts"
