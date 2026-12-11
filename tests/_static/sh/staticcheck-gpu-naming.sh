#!/bin/sh
# Emit TAP for the GPU component naming inventory.
# Policy: the convention stated below; the inventory states its approval rule.
#
# A GPU-related file is a hand-written source directly under src/ whose stem
# has a gpu, metal, vulkan, or webgpu token, or whose extension is a shader
# extension. It conforms when its stem is
# <component>-<backend>-<precision>[-<role>]. A GPU class ID conforms when it
# is <family>/<policy>.<backend>.<precision>. Every nonconforming name must be
# listed in the inventory, and every inventory entry must still be a live
# nonconforming name, so the inventory can only shrink without review.
# gpu is not a backend tag. An approved name may use it only as its leading
# subsystem token, as in gpu-palette.c, and an approved class ID may not use
# it at all; any other use can only be listed as debt.

set -eu
source_files_helper=$(CDPATH='' cd -- "${0%/*}" && pwd -P)/list-source-files.sh

echo "1..1"

src_root=$1
inventory="$src_root/tests/_static/data/gpu-naming-legacy.tsv"
gperf="$src_root/src/classid-factory.gperf"
label="GPU file and class ID names follow the component convention"

for required in "$src_root/src" "$inventory" "$gperf"; do
    test -e "$required" || {
        echo "not ok 1 - $label"
        echo "# missing $required"
        exit 1
    }
done

tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/libsixel-gpu-naming-XXXXXX")
trap 'rm -rf "$tmpdir"' EXIT HUP INT TERM

found="$tmpdir/found"
listed="$tmpdir/listed"
unlisted="$tmpdir/unlisted"
stale="$tmpdir/stale"
malformed="$tmpdir/malformed"

# Generated embedding headers derive their names from shader stems.
sh "$source_files_helper" "$src_root/src" --max-depth 1 \
    --name '*.c' --name '*.m' --name '*.h' \
    --name '*.metal' --name '*.glsl' --name '*.wgsl' \
    --exclude-name '*-wgsl.inc.h' --exclude-name '*-shader.inc.h' \
    | sed 's|.*/||' | awk '
{
    name = $0
    stem = name
    if (!sub(/\.inc\.h$/, "", stem)) {
        sub(/\.[a-z]+$/, "", stem)
    }
    ext = name
    sub(/^.*\./, "", ext)
    gpu = ("-" stem "-") ~ /-(gpu|metal|vulkan|webgpu)-/ ||
        ext == "metal" || ext == "glsl" || ext == "wgsl"
    conforming = stem ~ \
        /^[a-z0-9]+(-[a-z0-9]+)*-(cpu|metal|vulkan|webgpu)-(8bit|float32)(-[a-z0-9]+)*$/
    if (gpu && !conforming) {
        print "file\t" name
    }
}
' > "$found"

awk -F', *' '
$1 ~ /^[a-z0-9_]+\/[a-z0-9_.]+$/ && $2 ~ /^SIXEL_FACTORY_CLASSID_CREATE_/ {
    id = $1
    if (id !~ /\.(gpu|metal|vulkan|webgpu)(\.|$)/) {
        next
    }
    if (id !~ /^[a-z0-9_]+\/[a-z0-9_]+\.(metal|vulkan|webgpu)\.(8bit|float32)$/) {
        print "classid\t" id
    }
}
' "$gperf" >> "$found"
LC_ALL=C sort -u -o "$found" "$found"

awk -F '\t' '
/^#/ || /^$/ { next }
NF != 3 || ($1 != "debt" && $1 != "approved") ||
        ($2 != "file" && $2 != "classid") {
    print FNR ": " $0 > "/dev/stderr"
    bad = 1
    next
}
$1 == "approved" {
    rest = $3
    if ($2 == "file") {
        sub(/^gpu-/, "", rest)
        sub(/\.[a-z]+$/, "", rest)
        misplaced = ("-" rest "-") ~ /-gpu-/
    } else {
        misplaced = ("." rest ".") ~ /[.\/]gpu[.]/
    }
    if (misplaced) {
        print FNR ": " $0 " (gpu outside the leading token; use debt)" \
            > "/dev/stderr"
        bad = 1
        next
    }
}
{ print $2 "\t" $3 }
END { exit bad }
' "$inventory" > "$listed" 2> "$malformed" || true
LC_ALL=C sort -o "$listed" "$listed"

comm -23 "$found" "$listed" > "$unlisted"
comm -13 "$found" "$listed" > "$stale"

if test -s "$malformed" || test -s "$unlisted" || test -s "$stale" ||
        test "$(uniq -d "$listed" | wc -l)" -ne 0; then
    echo "not ok 1 - $label"
    test ! -s "$malformed" || {
        echo "# invalid inventory lines:"
        sed 's/^/#   /' "$malformed"
    }
    uniq -d "$listed" | sed 's/^/# duplicate inventory entry: /'
    test ! -s "$unlisted" || {
        echo "# nonconforming names; rename them to"
        echo "# <component>-<backend>-<precision>[-<role>]:"
        sed 's/^/#   /' "$unlisted"
    }
    test ! -s "$stale" || {
        echo "# inventory entries that migrated or disappeared; delete them:"
        sed 's/^/#   /' "$stale"
    }
    exit 1
fi

echo "ok 1 - $label"
