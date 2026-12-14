#!/bin/sh
# Check the spelling of unsigned C integer suffixes without compiling.
# Policy: docs/testing/staticcheck.md
set -eux
echo '1..1'
set -v
src_root=$1
LC_ALL=C
export LC_ALL
# Check the inputs even when another build left generated headers here.
sh "$src_root/tests/_static/sh/list-source-files.sh" \
    "$src_root/src" "$src_root/include" "$src_root/converters" \
    "$src_root/assessment" "$src_root/tests" "$src_root/tools" \
    "$src_root/examples" "$src_root/fuzz" "$src_root/build-aux" \
    "$src_root/gdk-pixbuf-loader" "$src_root/openvms" "$src_root/php" \
    "$src_root/python" "$src_root/quicklook-extension" "$src_root/wic" \
    --name '*.c' --name '*.h' --name '*.h.in' --name '*.m' --name '*.cpp' \
    --exclude-path '*/third_party/*' --exclude-path '*/data/*' \
    --exclude-path "$src_root/include/sixel.h" \
    --exclude-path "$src_root/include/6cells.h" \
    --exclude-name 'stb_image.h' --exclude-name 'stb_image_write.h' \
    --exec awk -f "$src_root/tests/_static/awk/c-unsigned-literal-suffix.awk" >&2 || {
    echo 'not ok 1 - unsigned integer literal suffixes are consistent'
    exit 0
}
echo 'ok 1 - unsigned integer literal suffixes are consistent'
exit 0
