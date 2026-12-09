#!/bin/sh
# Compare exact CPU ordering when the Metal box score bounds overlap.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-heckbert-rank 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Repaired OKLab palette differs'
    exit 0
}
case "$trace" in
    *'|rank_repairs='[1-9]*)
        printf '\n%s\n' 'ok 1 - Repaired OKLab ranks match the CPU palette'
        exit 0
        ;;
esac
printf '\n%s\n' "$trace" 'not ok 1 - Metal rank repair was not exercised'
exit 0
