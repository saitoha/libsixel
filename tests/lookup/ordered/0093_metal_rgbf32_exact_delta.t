#!/bin/sh
# Check FP32 Metal ordered delta with an exact UI update.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta ordered || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - FP32 Metal ordered exact delta differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 Metal ordered exact delta matches CPU'
exit 0
