#!/bin/sh
# Keep FP32 FS playback working when only the clustering uses an ICC profile.
set -eux
echo '1..1'
set -v

status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    "icc:${TOP_SRCDIR}/tests/data/color-numeric/display-p3.icc" || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - ICC clustering FS playback differs under force'
    exit 0
}
printf '\n%s\n' 'ok 1 - ICC clustering FS playback matches CPU under force'
exit 0
