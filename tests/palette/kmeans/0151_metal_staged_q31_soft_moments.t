#!/bin/sh
# Compare every FP64 histogram entry for normalized RGB888 samples.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/soft-q31-moments || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Q31 soft histograms differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Q31 Metal soft bin weights, moments and order match CPU'
exit 0
