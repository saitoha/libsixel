#!/bin/sh
# Policy: docs/threading/decoder.md
# A small image uses a small crew and keeps the serial pixels.

set -eux

test "${SIXEL_ENABLE_THREADS-0}" = 1 || {
    echo "1..0 # SKIP thread backend is unavailable"
    exit 0
}

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "decoder/0128_useful_workers" || {
    printf '\n%s\n' "not ok 1 - a small image uses a small decode crew"
    exit 0
}

printf '\n%s\n' "ok 1 - a small image uses a small decode crew"
exit 0
