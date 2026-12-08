#!/bin/sh
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    frame/storage/0165_metal_float32_oklab || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal OKLab FP32 frame differs from CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - Resident Metal OKLab FP32 frame matches CPU'
exit 0
