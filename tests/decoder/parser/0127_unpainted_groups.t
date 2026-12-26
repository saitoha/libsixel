#!/bin/sh
# Policy: docs/decoder/pipeline/README.md
# Unpainted column groups keep their pixels, coverage and alpha.
set -eux
echo "1..1"
set -v

SIXEL_SIMD_LEVEL=none ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "decoder/0127_unpainted_groups" || {
    printf '\n%s\n' "not ok 1 - scalar pass changed unpainted groups"
    exit 0
}
SIXEL_SIMD_LEVEL=auto ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "decoder/0127_unpainted_groups" || {
    printf '\n%s\n' "not ok 1 - SIMD pass changed unpainted groups"
    exit 0
}
printf '\n%s\n' "ok 1 - unpainted groups stay as they were"
exit 0
