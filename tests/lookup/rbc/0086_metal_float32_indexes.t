#!/bin/sh
# Compare plain and positional Metal FP32 RBC indexes with CPU RBC.
# Policy: docs/encoder/palette-application/lookup-policy/rbc.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" rbc/metal_float32_indexes ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 RBC indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 RBC indexes match CPU'
exit 0
