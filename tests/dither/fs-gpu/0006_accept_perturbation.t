#!/bin/sh
# Verify accept perturbation.
# Policy: docs/encoder/palette-application/dithering/fs-gpu.md
set -eux
echo "1..1"
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "dither/fs-gpu/0006_accept_perturbation" || status=$?
test "$status" -eq 0 || {
    printf '\n%s\n' "not ok 1 - accept perturbation"
    exit 0
}
printf '\n%s\n' "ok 1 - accept perturbation"
exit 0
