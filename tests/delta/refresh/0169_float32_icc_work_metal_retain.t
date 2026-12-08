#!/bin/sh
# Check Metal commits both frames with a matrix/TRC working profile.
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
set -- --precision-policy=float32 --lookup-policy=fhedt -d a_dither \
    -Zdelta:T48:L4:J1:G0:Bhorizontal8 --loop-control=disable \
    "-Wicc:${TOP_SRCDIR}/tests/data/color-numeric/display-p3.icc" \
    "${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU ICC delta encode failed'
    exit 0
}
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - ICC delta encode failed under force'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - ICC delta trace failed'
    exit 0
}
case "$trace" in
    *"consumer=retain|backend=metal|"*"consumer=retain|backend=metal|"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - ICC delta did not commit on Metal'
    exit 0
}
test -n "$cpu" && test "$cpu" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal-retained ICC delta differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal-retained ICC delta matches CPU'
exit 0
