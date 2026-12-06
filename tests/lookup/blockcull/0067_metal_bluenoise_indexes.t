#!/bin/sh
# Compare raw CPU and Metal FP32 bluenoise indexes with blockcull.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" blockcull/metal_positional_indexes bluenoise ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal FP32 blockcull is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 blockcull bluenoise indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 blockcull bluenoise indexes agree with CPU'
exit 0
