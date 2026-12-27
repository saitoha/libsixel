#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/none.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/vulkan_rgbf32_indexes || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 exhaustive indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 resolves sub-byte colors, ties and overflow'
exit 0
