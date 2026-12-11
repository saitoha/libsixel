#!/bin/sh
# Verify temporal delta with an automatic RGB101 palette and sRGB input.
set -eux
echo '1..1'
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" delta-refresh/0006_cpu_playback \
    mixed-clustering || {
    printf '\n%s\n' 'not ok 1 - OKLab clustering refresh on sRGB'
    exit 0
}
printf '\n%s\n' 'ok 1 - OKLab clustering refresh on sRGB'
exit 0
