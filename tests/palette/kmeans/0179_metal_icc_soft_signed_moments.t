#!/bin/sh
# Compare signed ICC moments and virtual CPU slots across Metal windows.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/icc-soft-moments || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - ICC moments or CPU slots differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - signed ICC moments and CPU slots match Metal'
exit 0
