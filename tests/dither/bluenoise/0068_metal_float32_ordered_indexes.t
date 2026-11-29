#!/bin/sh
# Compare CPU and ordered Metal FP32 indexes with a partial gradient map.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/bluenoise/metal_float32_indexes --ordered ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - ordered Metal FP32 blue-noise dither indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - ordered Metal FP32 blue-noise dither indexes match the CPU'
exit 0
