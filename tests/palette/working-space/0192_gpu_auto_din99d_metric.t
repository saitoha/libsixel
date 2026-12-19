#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/README.md
set -eux

echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    palette/working-space/0192_gpu_auto_din99d_metric || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP requires Metal'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal auto differs from the CPU in din99d'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal auto keeps the CPU metric in din99d'
exit 0
