#!/bin/sh
# Compare CPU and blockcull Metal FP32 blue-noise dither indexes and wire palette colors.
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

set -- --precision-policy=float32 -Wsrgb -Xsrgb --lookup-policy=blockcull \
    -d bluenoise:strength=0.27:phase=-17,5:channel=rgb:gradient_factor=1.25 \
    -trgb -p64 -Qkmeans:seed=1 \
    --threading-policy=greedy:global_budget=1 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 blue-noise dither failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,dither_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goffload -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - offloaded FP32 blue-noise dither failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *"kernel=sixel_gpu_palette_rgbf32_bluenoise|pixels=256|"*"|gradient_bytes=256"*"|lookup=blockcull"*"|rgb101=1|"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - blockcull Metal FP32 blue-noise dither or RGB101 did not run'
        printf '# %s\n' "$trace"
        exit 0 ;;
esac
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - forced FP32 blue-noise dither failed'
    exit 0
}
test -n "$cpu" && test "$cpu" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - blockcull Metal FP32 blue-noise dither SIXEL differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - blockcull Metal FP32 blue-noise dither indexes and wire colors agree'
exit 0
