#!/bin/sh
# Policy: docs/cli/gpu-policy.md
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
set -- --precision-policy=float32 -Wsrgb -Xsrgb --lookup-policy=none \
    -d bluenoise:strength=0.27:phase=-17,5:channel=rgb:gradient_factor=1.25 -trgb -p16 -Qkmeans:seed=1 \
    --threading-policy=greedy:global_budget=1
input="${TOP_SRCDIR}/tests/data/inputs/snake_16.png"
cpu=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" -Goff "$input") || {
    printf '\n%s\n' 'not ok 1 - CPU encoding failed'
    exit 0
}
gpu=$(SIXEL_TRACE_TOPIC=gpu_contract ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    "$@" -Gforce "$input" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan encoding failed'
    exit 0
}
case "$gpu" in
    *'backend=vulkan|precision=float32|kernel=map_bluenoise|pixels=256|'*'|gradient_bytes=256'*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Vulkan bluenoise kernel did not run'
        exit 0 ;;
esac

# The trace precedes the single-line SIXEL stream on the merged descriptor.
test -n "$cpu" && test "${gpu##*'
'}" = "$cpu" || {
    printf '\n%s\n' 'not ok 1 - Vulkan bluenoise differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 bluenoise agrees with CPU'
exit 0
