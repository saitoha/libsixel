#!/bin/sh
# Verify native FP32 palette application observes both refresh phases.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta refresh 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 refresh differs from CPU'
    printf '# %s\n' "$trace"
    exit 0
}
kernel='kernel=sixel_gpu_palette_rgbf32_none_delta|'
case "$trace" in
    *"$kernel"*"$kernel"*"$kernel"*)
        printf '\n%s\n' 'ok 1 - Metal FP32 refresh matches CPU' ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal FP32 refresh kernel did not run' ;;
esac
exit 0
