#!/bin/sh
# Check Metal blockcull FP32 indexes and palette reuse against CPU blockcull.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" blockcull/metal_rgbf32_indexes || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal FP32 blockcull is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 indexes agree with CPU blockcull'
exit 0
