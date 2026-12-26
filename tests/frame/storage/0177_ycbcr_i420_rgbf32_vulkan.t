#!/bin/sh
set -eux
printf '%s\n' '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" frame/0014_clone_float_canonical \
    ycbcr420 i420 rgbf32-vulkan || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan I420 conversion retains linear RGB frames'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan I420 conversion retains linear RGB frames'
exit 0
