#!/bin/sh
# Verify horizontal spatial cadence.
# Policy: docs/encoder/output/delta-encoding.md
set -eux
echo "1..1"
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    delta/refresh/0120_horizontal_spatial_cadence || status=$?
test "$status" -eq 0 || {
    printf '\n%s\n' "not ok 1 - horizontal spatial cadence"
    exit 0
}
printf '\n%s\n' "ok 1 - horizontal spatial cadence"
exit 0
