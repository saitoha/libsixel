#!/bin/sh
# Verify Metal byte weight serves every lookup policy.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" lookups metal >/dev/null || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' "ok 1 # SKIP Metal device unavailable"
    exit 0
}
test "${status}" -eq 0 || {
    printf '\n%s\n' "not ok 1 - Metal byte weight serves every lookup policy"
    exit 0
}

printf '\n%s\n' "ok 1 - Metal byte weight serves every lookup policy"
exit 0
