#!/bin/sh
# Verify native refresh activity against the scalar reference.
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    frame/storage/0170_vulkan_float32_colors -2 || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan shaderFloat64 is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 refresh activity differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 refresh activity matches CPU'
exit 0
