#!/bin/sh
# Compare CPU and Metal FP32 refresh when the GIF palette fits in 256 slots.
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
set -- --precision-policy=float32 -Wsrgb --lookup-policy=ordered -dnone \
    -p256 --loop-control=disable -Zdelta:T48:Eskip:J2 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 ordered refresh failed'
    exit 0
}
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 ordered refresh failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,delta_refresh \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - ordered refresh trace failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *"kernel=sixel_gpu_palette_rgbf32_lookup_delta|"*"|lookup=ordered"*\
"frame=1|period=2|selected=2048|pixels=4096"*\
"kernel=sixel_gpu_palette_rgbf32_lookup_delta|"*"|lookup=ordered"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - two Metal ordered delta stages did not run'
        printf '# %s\n' "$trace"
        exit 0 ;;
esac
test -n "$cpu" && test "$cpu" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 ordered refresh differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 ordered refresh matches CPU'
exit 0
