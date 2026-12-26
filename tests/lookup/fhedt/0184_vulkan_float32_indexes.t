#!/bin/sh
# Compare bare and positional Vulkan FP32 FHEDT with CPU indexes at R64.
# Policy: docs/encoder/palette-application/lookup-policy/fhedt.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" fhedt/vulkan_float32_indexes ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 FHEDT indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 FHEDT indexes match CPU'
exit 0
