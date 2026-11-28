#!/bin/sh
# Compare indexed pixels and wire colors from CPU and Metal FP32 application.
# Policy: docs/cli/gpu-policy.md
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

set -- --precision-policy=float32 -Wsrgb -Xsrgb --lookup-policy=none -dnone \
    -trgb -p16 -Qkmeans:seed=1 --threading-policy=greedy:global_budget=1
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Goff \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png") || {
    printf '\n%s\n' 'not ok 1 - CPU FP32 encoding failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,dither_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Gforce -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - forced Metal FP32 encoding failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *"kernel=sixel_gpu_palette_rgbf32_none|pixels=256|"*"|rgb101=1|"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal FP32 or RGB101 path did not run'
        printf '# %s\n' "$trace"
        exit 0 ;;
esac
metal=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Gforce \
    "${TOP_SRCDIR}/tests/data/inputs/snake_16.png") || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 encoding failed'
    exit 0
}
test -n "$cpu" && test "$cpu" = "$metal" || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 SIXEL differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 indexes and wire colors agree with CPU'
exit 0
