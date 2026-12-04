#!/bin/sh
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    frame/storage/0158_metal_float32_srgb || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP unified-memory Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 sRGB transfer matches CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 sRGB transfer matches CPU'
exit 0
