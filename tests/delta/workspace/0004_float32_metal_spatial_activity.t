#!/bin/sh
# Compare the entire compact activity mask with the scalar RGB8 operator.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    spatial-map || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal and CPU activity maps differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal activity maps match the CPU bitset'
exit 0
