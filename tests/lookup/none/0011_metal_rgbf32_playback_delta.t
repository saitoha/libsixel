#!/bin/sh
# Check Metal FP32 playback across a full frame, a partial update and a keep.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - FP32 playback delta differs from CPU'
    printf '# %s\n' "$trace"
    exit 0
}
delta='kernel=sixel_gpu_palette_rgbf32_none_delta|'
retain='consumer=retain|backend=metal|shared=1'
case "$trace" in
    *"$delta"*"$retain"*"$delta"*"$retain"*"$delta"*"$retain"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal FP32 did not resolve and retain all three frames'
        exit 0 ;;
esac
printf '\n%s\n' 'ok 1 - Metal FP32 playback delta agrees with CPU'
exit 0
