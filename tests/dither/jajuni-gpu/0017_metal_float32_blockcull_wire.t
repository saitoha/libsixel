#!/bin/sh
# Compare blockcull and exhaustive Metal FP32 Jarvis-Judice-Ninke dispatch and deterministic RGB101 output.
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

set -- --precision-policy=float32 -Wsrgb -Xsrgb \
    -d jajuni \
    -trgb -p64 -Qkmeans:seed=1 \
    --threading-policy=greedy:global_budget=1 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png"
reference=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -Gforce --lookup-policy=none "$@") || {
    printf '\n%s\n' 'not ok 1 - exhaustive FP32 Jarvis-Judice-Ninke failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,dither_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goffload --lookup-policy=blockcull -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - offloaded FP32 Jarvis-Judice-Ninke failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *"kernel=sixel_gpu_palette_rgbf32_jajuni|pixels=256|phases=8|scan=raster|lookup=blockcull"*"|rgb101=1|"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal FP32 Jarvis-Judice-Ninke dither or RGB101 did not run'
        printf '# %s\n' "$trace"
        exit 0 ;;
esac
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    -Gforce --lookup-policy=blockcull "$@") || {
    printf '\n%s\n' 'not ok 1 - forced FP32 Jarvis-Judice-Ninke dither failed'
    exit 0
}
test -n "$reference" && test "$reference" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 Jarvis-Judice-Ninke dither blockcull SIXEL differs from exhaustive lookup'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 Jarvis-Judice-Ninke dither blockcull indexes and RGB101 wire colors match'
exit 0
