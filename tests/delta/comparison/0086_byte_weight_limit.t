#!/bin/sh
# Verify threshold limit zero suspends the byte weight.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" limit >/dev/null || {
    printf '\n%s\n' "not ok 1 - threshold limit zero suspends the byte weight"
    exit 0
}

printf '\n%s\n' "ok 1 - threshold limit zero suspends the byte weight"
exit 0
