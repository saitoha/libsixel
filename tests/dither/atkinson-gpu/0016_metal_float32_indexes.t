#!/bin/sh
# Compare CPU and Metal FP32 indexes for both scan directions and all clamp modes.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/atkinson-gpu/metal_float32_indexes ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 Atkinson dither indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 Atkinson dither indexes match the CPU'
exit 0
