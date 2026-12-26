#!/bin/sh
# Verify that native solid anchors survive Vulkan sampling.
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "palette/sampling/0116_vulkan_float32_solid" || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan device is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - native solid histogram differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan and CPU preserve the same native solid histogram'
exit 0
