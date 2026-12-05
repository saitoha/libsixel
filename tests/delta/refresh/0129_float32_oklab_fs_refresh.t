#!/bin/sh
# Check that J1 lowers the FP32 threshold throughout the second frame.
# Policy: docs/encoder/output/delta-encoding.md
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
set -- -Goff --precision-policy=float32 -Woklab --lookup-policy=ordered -dfs \
    -p16 --loop-control=disable
image="${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
exact=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Zdelta:T0:Eskip "$image") || {
    printf '\n%s\n' 'not ok 1 - FP32 exact Delta encode failed'
    exit 0
}
refresh=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Zdelta:T48:Eskip:J1 "$image") || {
    printf '\n%s\n' 'not ok 1 - FP32 refresh encode failed'
    exit 0
}
uncapped=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Zdelta:T48:Eskip "$image") || {
    printf '\n%s\n' 'not ok 1 - FP32 baseline Delta encode failed'
    exit 0
}
test -n "$exact" && test "$exact" = "$refresh" && test "$exact" != "$uncapped" || {
    printf '\n%s\n' 'not ok 1 - FP32 Oklab FS refresh did not match T0'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 Oklab FS refresh matches T0'
exit 0
