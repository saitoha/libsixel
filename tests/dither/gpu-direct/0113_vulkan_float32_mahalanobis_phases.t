#!/bin/sh
# Compare Vulkan FP32 indexes with the CPU reference for the phased schedule.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/gpu-direct/vulkan_float32_diffusion_phases --mahalanobis ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 mahalanobis diffusion dither indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 mahalanobis diffusion dither indexes match the phased reference'
exit 0
