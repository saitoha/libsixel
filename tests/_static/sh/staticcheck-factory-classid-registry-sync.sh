#!/bin/sh
# Emit TAP for unified factory class-id annotation and gperf sync checks.

set -eu

src_root=$1
generator=$src_root/tools/gen_factory_classid_gperf.awk
gperf_file=$src_root/src/classid-factory.gperf
idl_file=$src_root/include/6cells.idl

echo "1..2"

if test ! -f "$generator"; then
    echo "not ok 1 - factory classid registry stays in sync"
    echo "# missing generator: $generator"
    echo "not ok 2 - coclass classids resolve to factory constructors"
    echo "# missing generator: $generator"
    exit 1
fi

if test ! -f "$gperf_file"; then
    echo "not ok 1 - factory classid registry stays in sync"
    echo "# missing gperf file: $gperf_file"
    echo "not ok 2 - coclass classids resolve to factory constructors"
    echo "# missing gperf file: $gperf_file"
    exit 1
fi

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-factory-classid-sync-XXXXXX")
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM

expected=$tmpdir/classid-factory.expected.gperf
failed=0

if ! awk -f "$generator" \
    "$src_root"/src/lookup-policy-5bit-cpu-8bit.h \
    "$src_root"/src/lookup-policy-5bit-cpu-float32.h \
    "$src_root"/src/lookup-policy-5bit-metal-8bit.h \
    "$src_root"/src/lookup-policy-5bit-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-5bit-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-6bit-cpu-8bit.h \
    "$src_root"/src/lookup-policy-6bit-cpu-float32.h \
    "$src_root"/src/lookup-policy-6bit-metal-8bit.h \
    "$src_root"/src/lookup-policy-6bit-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-6bit-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-certlut-cpu-8bit.h \
    "$src_root"/src/lookup-policy-certlut-cpu-float32.h \
    "$src_root"/src/lookup-policy-certlut-metal-8bit.h \
    "$src_root"/src/lookup-policy-certlut-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-certlut-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-eytzinger-cpu-8bit.h \
    "$src_root"/src/lookup-policy-eytzinger-cpu-float32.h \
    "$src_root"/src/lookup-policy-eytzinger-metal-8bit.h \
    "$src_root"/src/lookup-policy-eytzinger-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-eytzinger-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-fhedt-cpu-8bit.h \
    "$src_root"/src/lookup-policy-fhedt-cpu-float32.h \
    "$src_root"/src/lookup-policy-fhedt-metal-8bit.h \
    "$src_root"/src/lookup-policy-fhedt-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-fhedt-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-mahalanobis-cpu-8bit.h \
    "$src_root"/src/lookup-policy-mahalanobis-cpu-float32.h \
    "$src_root"/src/lookup-policy-mahalanobis-metal-8bit.h \
    "$src_root"/src/lookup-policy-mahalanobis-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-mahalanobis-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-mono-darkbg-cpu-8bit.h \
    "$src_root"/src/lookup-policy-mono-darkbg-cpu-float32.h \
    "$src_root"/src/lookup-policy-mono-lightbg-cpu-8bit.h \
    "$src_root"/src/lookup-policy-mono-lightbg-cpu-float32.h \
    "$src_root"/src/lookup-policy-none-cpu-8bit.h \
    "$src_root"/src/lookup-policy-none-cpu-float32.h \
    "$src_root"/src/lookup-policy-rbc-cpu-8bit.h \
    "$src_root"/src/lookup-policy-rbc-cpu-float32.h \
    "$src_root"/src/lookup-policy-rbc-metal-8bit.h \
    "$src_root"/src/lookup-policy-rbc-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-rbc-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-vptree-cpu-8bit.h \
    "$src_root"/src/lookup-policy-vptree-cpu-float32.h \
    "$src_root"/src/lookup-policy-vptree-metal-8bit.h \
    "$src_root"/src/lookup-policy-vptree-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-vptree-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-delaunay-cpu-8bit.h \
    "$src_root"/src/lookup-policy-delaunay-cpu-float32.h \
    "$src_root"/src/lookup-policy-delaunay-metal-8bit.h \
    "$src_root"/src/lookup-policy-delaunay-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-delaunay-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-gridlut-cpu-8bit.h \
    "$src_root"/src/lookup-policy-gridlut-cpu-float32.h \
    "$src_root"/src/lookup-policy-gridlut-metal-8bit.h \
    "$src_root"/src/lookup-policy-gridlut-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-gridlut-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-ordered-cpu-8bit.h \
    "$src_root"/src/lookup-policy-ordered-cpu-float32.h \
    "$src_root"/src/lookup-policy-ordered-metal-8bit.h \
    "$src_root"/src/lookup-policy-ordered-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-ordered-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-blockcull-cpu-8bit.h \
    "$src_root"/src/lookup-policy-blockcull-cpu-float32.h \
    "$src_root"/src/lookup-policy-blockcull-metal-8bit.h \
    "$src_root"/src/lookup-policy-blockcull-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-blockcull-webgpu-8bit.h \
    "$src_root"/src/lookup-policy-none-metal-8bit.h \
    "$src_root"/src/lookup-policy-none-vulkan-8bit.h \
    "$src_root"/src/lookup-policy-none-webgpu-8bit.h \
    "$src_root"/src/dither-policy-none-metal-8bit.h \
    "$src_root"/src/dither-policy-none-vulkan-8bit.h \
    "$src_root"/src/dither-policy-none-webgpu-8bit.h \
    "$src_root"/src/dither-policy-none-metal-float32.h \
    "$src_root"/src/lookup-policy-ordered-metal-float32.h \
    "$src_root"/src/dither-policy-a-dither-metal-float32.h \
    "$src_root"/src/dither-policy-x-dither-metal-float32.h \
    "$src_root"/src/dither-policy-bluenoise-metal-float32.h \
    "$src_root"/src/dither-policy-fs-metal-float32.h \
    "$src_root"/src/dither-policy-atkinson-metal-float32.h \
    "$src_root"/src/dither-policy-jajuni-metal-float32.h \
    "$src_root"/src/dither-policy-stucki-metal-float32.h \
    "$src_root"/src/dither-policy-burkes-metal-float32.h \
    "$src_root"/src/dither-policy-sierra1-metal-float32.h \
    "$src_root"/src/dither-policy-sierra2-metal-float32.h \
    "$src_root"/src/dither-policy-sierra3-metal-float32.h \
    "$src_root"/src/dither-policy-lso2-metal-float32.h \
    "$src_root"/src/dither-policy-a-dither-metal-8bit.h \
    "$src_root"/src/dither-policy-a-dither-vulkan-8bit.h \
    "$src_root"/src/dither-policy-a-dither-webgpu-8bit.h \
    "$src_root"/src/dither-policy-x-dither-metal-8bit.h \
    "$src_root"/src/dither-policy-x-dither-vulkan-8bit.h \
    "$src_root"/src/dither-policy-x-dither-webgpu-8bit.h \
    "$src_root"/src/dither-policy-bluenoise-metal-8bit.h \
    "$src_root"/src/dither-policy-bluenoise-vulkan-8bit.h \
    "$src_root"/src/dither-policy-bluenoise-webgpu-8bit.h \
    "$src_root"/src/dither-policy-none-cpu-8bit.h \
    "$src_root"/src/dither-policy-none-cpu-float32.h \
    "$src_root"/src/dither-policy-fs-cpu-8bit.h \
    "$src_root"/src/dither-policy-fs-cpu-float32.h \
    "$src_root"/src/dither-policy-atkinson-cpu-8bit.h \
    "$src_root"/src/dither-policy-atkinson-cpu-float32.h \
    "$src_root"/src/dither-policy-jajuni-cpu-8bit.h \
    "$src_root"/src/dither-policy-jajuni-cpu-float32.h \
    "$src_root"/src/dither-policy-stucki-cpu-8bit.h \
    "$src_root"/src/dither-policy-stucki-cpu-float32.h \
    "$src_root"/src/dither-policy-burkes-cpu-8bit.h \
    "$src_root"/src/dither-policy-burkes-cpu-float32.h \
    "$src_root"/src/dither-policy-sierra1-cpu-8bit.h \
    "$src_root"/src/dither-policy-sierra1-cpu-float32.h \
    "$src_root"/src/dither-policy-sierra2-cpu-8bit.h \
    "$src_root"/src/dither-policy-sierra2-cpu-float32.h \
    "$src_root"/src/dither-policy-sierra3-cpu-8bit.h \
    "$src_root"/src/dither-policy-sierra3-cpu-float32.h \
    "$src_root"/src/dither-policy-lso2-metal-8bit.h \
    "$src_root"/src/dither-policy-lso2-vulkan-8bit.h \
    "$src_root"/src/dither-policy-lso2-webgpu-8bit.h \
    "$src_root"/src/dither-policy-fs-metal-8bit.h \
    "$src_root"/src/dither-policy-fs-vulkan-8bit.h \
    "$src_root"/src/dither-policy-fs-webgpu-8bit.h \
    "$src_root"/src/dither-policy-atkinson-metal-8bit.h \
    "$src_root"/src/dither-policy-atkinson-vulkan-8bit.h \
    "$src_root"/src/dither-policy-atkinson-webgpu-8bit.h \
    "$src_root"/src/dither-policy-jajuni-metal-8bit.h \
    "$src_root"/src/dither-policy-jajuni-vulkan-8bit.h \
    "$src_root"/src/dither-policy-jajuni-webgpu-8bit.h \
    "$src_root"/src/dither-policy-stucki-metal-8bit.h \
    "$src_root"/src/dither-policy-stucki-vulkan-8bit.h \
    "$src_root"/src/dither-policy-stucki-webgpu-8bit.h \
    "$src_root"/src/dither-policy-burkes-metal-8bit.h \
    "$src_root"/src/dither-policy-burkes-vulkan-8bit.h \
    "$src_root"/src/dither-policy-burkes-webgpu-8bit.h \
    "$src_root"/src/dither-policy-sierra1-metal-8bit.h \
    "$src_root"/src/dither-policy-sierra1-vulkan-8bit.h \
    "$src_root"/src/dither-policy-sierra1-webgpu-8bit.h \
    "$src_root"/src/dither-policy-sierra2-metal-8bit.h \
    "$src_root"/src/dither-policy-sierra2-vulkan-8bit.h \
    "$src_root"/src/dither-policy-sierra2-webgpu-8bit.h \
    "$src_root"/src/dither-policy-sierra3-metal-8bit.h \
    "$src_root"/src/dither-policy-sierra3-vulkan-8bit.h \
    "$src_root"/src/dither-policy-sierra3-webgpu-8bit.h \
    "$src_root"/src/dither-policy-lso2-cpu-8bit.h \
    "$src_root"/src/dither-policy-lso2-cpu-float32.h \
    "$src_root"/src/dither-policy-a-dither-cpu-8bit.h \
    "$src_root"/src/dither-policy-a-dither-cpu-float32.h \
    "$src_root"/src/dither-policy-x-dither-cpu-8bit.h \
    "$src_root"/src/dither-policy-x-dither-cpu-float32.h \
    "$src_root"/src/dither-policy-bluenoise-cpu-8bit.h \
    "$src_root"/src/dither-policy-bluenoise-cpu-float32.h \
    "$src_root"/src/loader-builtin.h \
    "$src_root"/src/loader-coregraphics.h \
    "$src_root"/src/loader-gd.h \
    "$src_root"/src/loader-gdk-pixbuf2.h \
    "$src_root"/src/loader-gnome-thumbnailer.h \
    "$src_root"/src/loader-libjpeg.h \
    "$src_root"/src/loader-libpng.h \
    "$src_root"/src/loader-librsvg.h \
    "$src_root"/src/loader-libtiff.h \
    "$src_root"/src/loader-libwebp.h \
    "$src_root"/src/loader-quicklook.h \
    "$src_root"/src/loader-wic.h \
    "$src_root"/src/encode-result.h \
    "$src_root"/src/sixel-writer.h \
    "$src_root"/src/encoder-core.h \
	    "$src_root"/src/chunk.h \
	    "$src_root"/src/frame.h \
	    "$src_root"/src/palette.h \
	    "$src_root"/src/palette-heckbert-metal-8bit.h \
	    "$src_root"/src/palette-heckbert-vulkan-8bit.h \
	    "$src_root"/src/palette-kmeans-metal-float32-refine.h \
	    "$src_root"/src/palette-kmeans-vulkan-float32-refine.h \
	    "$src_root"/src/progressive-repair-metal-float32.h \
	    "$src_root"/src/progressive-repair-vulkan-float32.h \
	    "$src_root"/src/loader-manager.h \
    "$src_root"/src/timeline-logger.h \
    "$src_root"/src/lookup-policy-blockcull-metal-float32.h \
    "$src_root"/src/lookup-policy-5bit-metal-float32.h \
    "$src_root"/src/lookup-policy-6bit-metal-float32.h \
    "$src_root"/src/lookup-policy-gridlut-metal-float32.h \
    "$src_root"/src/lookup-policy-certlut-metal-float32.h \
    "$src_root"/src/lookup-policy-eytzinger-metal-float32.h \
    "$src_root"/src/lookup-policy-vptree-metal-float32.h \
    "$src_root"/src/lookup-policy-rbc-metal-float32.h \
    "$src_root"/src/lookup-policy-mahalanobis-metal-float32.h \
    "$src_root"/src/lookup-policy-delaunay-metal-float32.h \
    "$src_root"/src/lookup-policy-fhedt-metal-float32.h \
    "$src_root"/src/dither-point-vulkan-float32.h \
    >"$expected"; then
    echo "not ok 1 - factory classid registry stays in sync"
    echo "# failed to regenerate classid-factory.gperf"
    failed=1
elif cmp -s "$gperf_file" "$expected"; then
    echo "ok 1 - factory classid registry stays in sync"
else
    echo "not ok 1 - factory classid registry stays in sync"
    if command -v diff >/dev/null 2>&1; then
        diff -u "$gperf_file" "$expected" | sed 's/^/# /'
    else
        echo "# diff not found"
    fi
    failed=1
fi

if test ! -f "$idl_file"; then
    echo "not ok 2 - coclass classids resolve to factory constructors"
    echo "# missing IDL file: $idl_file"
    exit 1
fi

if awk -v idl_file="$idl_file" -v gperf_file="$gperf_file" '
function trim(text) {
    gsub(/^[ \t]+/, "", text)
    gsub(/[ \t]+$/, "", text)
    return text
}
FILENAME == idl_file {
    line = trim($0)
    if (line ~ /^\[classid\("[A-Za-z0-9_.\/-]+"\)\]$/) {
        pending_classid = line
        sub(/^\[classid\("/, "", pending_classid)
        sub(/"\)\]$/, "", pending_classid)
        next
    }
    if (line ~ /^\[serviceid\("[A-Za-z0-9_.\/-]+"\)\]$/) {
        pending_serviceid = line
        sub(/^\[serviceid\("/, "", pending_serviceid)
        sub(/"\)\]$/, "", pending_serviceid)
        next
    }
    if (line ~ /^coclass[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*\{$/) {
        coclass = line
        sub(/^coclass[ \t]+/, "", coclass)
        sub(/[ \t]*\{$/, "", coclass)
        if (pending_serviceid != "") {
            pending_serviceid = ""
        } else if (pending_classid == "") {
            print "missing classid before coclass: " coclass
        } else {
            if (pending_classid in coclass_by_classid) {
                print "duplicate coclass classid: " pending_classid
            } else {
                coclass_by_classid[pending_classid] = coclass
                classids[++classid_count] = pending_classid
            }
        }
        pending_classid = ""
        pending_serviceid = ""
        next
    }
    if (line != "" &&
        line !~ /^\/\// &&
        line !~ /^\/\*/ &&
        line !~ /^\*/ &&
        line !~ /^\[[^]]+\]$/) {
        pending_classid = ""
        pending_serviceid = ""
    }
    next
}
FILENAME == gperf_file {
    line = trim($0)
    if (line ~ /^# define[ \t]+[A-Za-z0-9_]+[ \t]+[A-Za-z_][A-Za-z0-9_]*$/) {
        macro = line
        sub(/^# define[ \t]+/, "", macro)
        sub(/[ \t]+[A-Za-z_][A-Za-z0-9_]*$/, "", macro)
        constructor = line
        sub(/^# define[ \t]+[A-Za-z0-9_]+[ \t]+/, "", constructor)
        constructors[macro] = constructor
        next
    }
    if (line ~ /^[A-Za-z0-9_.\/-]+,[ \t]*[A-Za-z0-9_]+$/) {
        classid = line
        sub(/,[ \t]*[A-Za-z0-9_]+$/, "", classid)
        macro = line
        sub(/^[A-Za-z0-9_.\/-]+,[ \t]*/, "", macro)
        registry_macro[classid] = macro
    }
}
END {
    if (classid_count == 0) {
        print "missing coclass classid definitions"
    }
    for (i = 1; i <= classid_count; ++i) {
        classid = classids[i]
        if (!(classid in registry_macro)) {
            print "missing factory registry entry: " classid \
                " (" coclass_by_classid[classid] ")"
            continue
        }
        macro = registry_macro[classid]
        if (!(macro in constructors)) {
            print "missing nonzero factory constructor: " classid \
                " -> " macro
        }
    }
}
' "$idl_file" "$gperf_file" >"$tmpdir/coclass-factory.txt"; then
    if test -s "$tmpdir/coclass-factory.txt"; then
        echo "not ok 2 - coclass classids resolve to factory constructors"
        sed 's/^/# /' "$tmpdir/coclass-factory.txt"
        failed=1
    else
        echo "ok 2 - coclass classids resolve to factory constructors"
    fi
else
    echo "not ok 2 - coclass classids resolve to factory constructors"
    sed 's/^/# /' "$tmpdir/coclass-factory.txt"
    failed=1
fi

exit "$failed"
