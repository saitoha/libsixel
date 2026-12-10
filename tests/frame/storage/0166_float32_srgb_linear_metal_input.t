#!/bin/sh
# Compare native Metal input conversion with the FP64 geometry.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    workspace-input srgb-linear || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal working conversion exceeded the error budget'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal working conversion stays within the error budget'
exit 0
