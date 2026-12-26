#!/bin/sh
# Verify byte weight zero keeps ordinary delta output.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" off >/dev/null || {
    printf '\n%s\n' "not ok 1 - byte weight zero keeps ordinary delta output"
    exit 0
}

printf '\n%s\n' "ok 1 - byte weight zero keeps ordinary delta output"
exit 0
