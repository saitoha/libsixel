#!/bin/sh
# Policy: docs/threading/encoder.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" "encoder/indexed/0199_late_failure_closes_dcs" || status=$?
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - late failure closes DCS'
    exit 0
}
printf '\n%s\n' 'ok 1 - late failure closes DCS'
exit 0
