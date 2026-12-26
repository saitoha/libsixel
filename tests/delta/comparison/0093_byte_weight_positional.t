#!/bin/sh
# Verify positional dithers ignore the byte weight.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" positional >/dev/null || {
    printf '\n%s\n' "not ok 1 - positional dithers ignore the byte weight"
    exit 0
}

printf '\n%s\n' "ok 1 - positional dithers ignore the byte weight"
exit 0
