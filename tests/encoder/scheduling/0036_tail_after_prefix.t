#!/bin/sh
# Policy: docs/threading/encoder.md
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" "encoder/scheduling/0036_tail_after_prefix" || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP thread support unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Bands published after a prefix are claimed once and in order'
    exit 0
}
printf '\n%s\n' 'ok 1 - Bands published after a prefix are claimed once and in order'
exit 0
