#!/bin/sh
# Check the ordinary prepare-ahead timings with FP32 Metal delta.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta ahead-stages || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - FP32 prepare-ahead lost its stage timings'
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 prepare-ahead reports both service times'
exit 0
