#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/6bit.md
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
    printf '\n%s\n' 'not ok 1 - Metal probe failed'
    exit 0
}

set -- --precision-policy=float32 -Wsrgb -Xsrgb --lookup-policy=6bit \
    -d none -trgb -p64 -Qkmeans:seed=1 \
    --threading-policy=greedy:global_budget=1 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png"
reference=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff "$@") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 6bit failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,dither_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 6bit failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *"kernel=sixel_gpu_palette_rgbf32_6bit|"*"|rgb101=1|"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal FP32 6bit and RGB101 did not run'
        exit 0 ;;
esac
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - forced Metal FP32 6bit failed'
    exit 0
}
test -n "$reference" && test "$reference" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 6bit differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - CPU and Metal FP32 6bit RGB101 streams match'
exit 0
