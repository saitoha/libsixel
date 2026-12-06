#!/bin/sh
# Compare FP32 Metal blockcull X-dither spatial refresh with CPU after the activity map publishes.
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" blockcull/metal_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal FP32 blockcull is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 blockcull probe failed'
    exit 0
}
export _SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1
set -- --precision-policy=float32 -Wsrgb --lookup-policy=blockcull -dx_dither \
    -p64 --loop-control=disable -Zdelta:T48:Eskip:Cquery:J1:L4:A1:G4:Bbluenoise \
    "${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 spatial refresh failed'
    exit 0
}
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 spatial refresh failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,delta_refresh \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 spatial refresh trace failed'
    exit 0
}
case "$trace" in
    *"LSXGRAD1|frame=1|map=0|used=1|queued=0|strength=4"*\
"kernel=sixel_gpu_palette_rgbf32_lookup_delta|"*"|lookup=blockcull|dither=x_dither"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal did not use the activity map'
        exit 0
        ;;
esac
test -n "$cpu" && test "$cpu" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 spatial refresh differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 spatial refresh matches CPU'
exit 0
