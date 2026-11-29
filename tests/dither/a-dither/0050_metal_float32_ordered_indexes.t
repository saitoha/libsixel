#!/bin/sh
# Verify close distances, ties, and extended values in ordered Metal FP32 A-dither.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/a-dither/metal_float32_indexes --ordered ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - ordered Metal FP32 A-dither indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - ordered Metal FP32 A-dither indexes match the oracle'
exit 0
