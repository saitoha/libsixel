#!/bin/sh
# Check three FP32 playback frames including din99d g3.
set -eux
echo '1..1'
set -v
status=0
trace=$(_SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1 \
    SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/vulkan_rgbf32_playback_delta oklab-diffusion lso2 fhedt 64 din99d delta:T48:J1:L4:A1:G3:Bbluenoise 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan FP32 playback unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan din99d g3 playback failed'
    exit 0
}
delta='consumer=delta|backend=vulkan|precision=float32'
case "$trace" in
    *"$delta"*"tiled=2"*"$delta"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' "$trace" 'not ok 1 - missing Vulkan din99d g3 resolution'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 din99d g3 playback'
exit 0
