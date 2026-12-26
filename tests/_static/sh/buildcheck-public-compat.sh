#!/bin/sh
# Compile a client against the generated header independently of source checks.
set -eux
echo '1..1'
set -v

cc_bin=${CC:-cc}
{ command -v "$cc_bin" >/dev/null 2>&1 && test -f "$1/include/sixel.h"; } || {
    echo 'ok 1 # SKIP compiler or generated sixel.h unavailable'
    exit 0
}

"$cc_bin" -I"$1/include" -Werror=incompatible-pointer-types \
    -Werror=implicit-function-declaration -Wno-deprecated-declarations \
    -x c -c -o /dev/null - <<'EOF' || {
#include <sixel.h>

int
main(void)
{
    struct sixel_frame *frame = 0;

    sixel_frame_ref(frame);
    sixel_dither_set_complexion_score(0, 1);
    return 0;
}
EOF
    echo 'not ok 1 - frame client compiles against the public header'
    exit 0
}
echo 'ok 1 - frame client compiles against the public header'
exit 0
