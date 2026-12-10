#!/bin/sh
# Check the native input and temporal keep stages of Metal FP32 playback.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-diffusion fs fhedt 64 lab-d65 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Metal workspace playback failed'
    exit 0
}
convert='|target=lab-d65-float32|'
apply='lookup=fhedt|dither=fs|native=1|ahead=1|'
retain='|workspace=lab-d65|retain_fused=1'
case "$trace" in
    *"$convert"*"$apply"*"$retain"*"$apply"*"$retain"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - Metal workspace was not retained'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - Metal workspace retains temporal delta'
exit 0
