#!/bin/sh
# Policy: docs/threading/encoder.md
# Compare shared read-only pixels with separate writable copies.
set -eux
echo '1..1'
set -v
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    encoder/planning/0200_playback_readonly >/dev/null || status=$?
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - read-only playback frames stay unchanged'
    exit 0
}
printf '\n%s\n' 'ok 1 - read-only playback frames stay unchanged'
exit 0
