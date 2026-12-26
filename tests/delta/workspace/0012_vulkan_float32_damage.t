#!/bin/sh
# Check three FP32 playback frames including damage.
set -eux
echo '1..1'
set -v
status=0
trace=$(_SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1 \
    SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/vulkan_rgbf32_playback_delta ordered 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan FP32 playback unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan damage playback failed'
    exit 0
}
delta='consumer=delta|backend=vulkan|precision=float32'
case "$trace" in
    *"$delta"*"origin=8,0"*"$delta"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' "$trace" 'not ok 1 - missing Vulkan damage resolution'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 damage playback'
exit 0
