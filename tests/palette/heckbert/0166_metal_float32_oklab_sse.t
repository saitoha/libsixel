#!/bin/sh
# Check palette quality and RGB101 for 8,192 signed OKLab tuples.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-heckbert 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Signed OKLab Metal FP32 palette failed quality or RGB101'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal SSE stays within the quality bound for 8,192 OKLab colors'
exit 0
