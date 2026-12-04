#!/bin/sh
# Verify independent playback publishes native FP32 delta output.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=playback_pipeline,gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta independent 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - independent Metal FP32 delta differs from CPU'
    printf '# %s\n' "$trace"
    exit 0
}
delta='kernel=sixel_gpu_palette_rgbf32_none_delta|'
retain='consumer=retain|backend=metal|shared=1'
case "$trace" in
    *"$delta"*"$retain"*"$delta"*"$retain"*"$delta"*"$retain"*LSXPIPE1*)
        printf '\n%s\n' 'ok 1 - independent Metal FP32 delta matches CPU' ;;
    *)
        printf '\n%s\n' 'not ok 1 - independent Metal FP32 stages did not run' ;;
esac
exit 0
