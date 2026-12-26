#!/bin/sh
# Verify byte weight serves every native working space.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" float32-spaces >/dev/null || {
    printf '\n%s\n' "not ok 1 - byte weight serves every native working space"
    exit 0
}

printf '\n%s\n' "ok 1 - byte weight serves every native working space"
exit 0
