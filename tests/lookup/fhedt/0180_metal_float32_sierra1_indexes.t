#!/bin/sh
# Compare Metal FP32 FHEDT Sierra Lite indexes with a four-phase CPU reference.
# Policy: docs/encoder/palette-application/lookup-policy/fhedt.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" dither/fs-gpu/metal_float32_indexes \
    --fhedt-sierra1 ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 FHEDT Sierra Lite indexes differ'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal FP32 FHEDT Sierra Lite indexes match the phased reference'
exit 0
