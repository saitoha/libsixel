#!/bin/sh
# Verify float32 byte weight serves every error diffusion.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" float32-diffusions >/dev/null || {
    printf '\n%s\n' "not ok 1 - float32 byte weight serves every error diffusion"
    exit 0
}

printf '\n%s\n' "ok 1 - float32 byte weight serves every error diffusion"
exit 0
