#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/README.md
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/vulkan_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan probe failed'
    exit 0
}
set -- --precision-policy=float32 -Wlab-d65 --lookup-policy=ordered \
    -dnone -p64 -Qkmeans:seed=1 --threading-policy=greedy:global_budget=1 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png"
cpu=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Goff) || {
    printf '\n%s\n' 'not ok 1 - CPU mapping failed'
    exit 0
}
gpu=$(set +xv; SIXEL_TRACE_TOPIC=gpu_contract ${SIXEL_RUNTIME-} \
    "${IMG2SIXEL_PATH}" "$@" -Gforce 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 ordered in lab-d65 failed'
    exit 0
}
case "$gpu" in
    *'backend=vulkan|precision=float32|kernel=map_none|'*'|lookup=14|method=1|format=35'*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Vulkan FP32 ordered in lab-d65 was not dispatched'
        exit 0 ;;
esac
# The trace ends before the single-line SIXEL payload.
test -n "$cpu" && test "${gpu##*'
'}" = "$cpu" || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 ordered in lab-d65 differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 ordered in lab-d65 matches CPU'
exit 0
