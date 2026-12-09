#!/bin/sh
# Keep small boxes with close priorities on Metal.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-heckbert-close-ranks 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Close OKLab ranks failed quality or RGB101'
    exit 0
}
printf '\n%s\n' 'ok 1 - Close OKLab ranks produce a valid Metal palette'
exit 0
