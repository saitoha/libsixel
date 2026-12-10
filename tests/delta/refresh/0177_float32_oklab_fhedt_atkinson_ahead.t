#!/bin/sh
# Verify the signed atkinson phase solver and retained update in playback.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-fhedt-diffusion atkinson 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - OKLab atkinson delta output failed'
    exit 0
}
phase='precision=float32|dither=atkinson|lookup=fhedt|phases=8'
apply='lookup=fhedt|dither=atkinson|native=1|ahead=1|'
retain='|workspace=oklab|retain_fused=1'
case "$trace" in
    *"$phase"*"$apply"*"$retain"*"$phase"*"$apply"*"$retain"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - OKLab atkinson Metal stages were skipped'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - OKLab atkinson Metal solve-ahead preserves temporal delta'
exit 0
