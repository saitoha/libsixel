#!/bin/sh
# Preserve native OKLab application and refresh under the GPU force policy.
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
set -- -Woklab --precision-policy=float32 --lookup-policy=fhedt -d a_dither \
    --threading-policy=balanced:prepare=ahead --loop-control=disable \
    -Zdelta:T48:L4:J1:G0:Bhorizontal8 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 OKLab delta encode failed'
    exit 0
}
forced=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - FP32 OKLab delta encode failed under force'
    exit 0
}
test -n "$cpu" && test "$cpu" = "$forced" || {
    printf '\n%s\n' 'not ok 1 - FP32 OKLab delta differs from CPU under force'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 OKLab delta matches CPU under force'
exit 0
