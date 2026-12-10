#!/bin/sh
# Verify Metal OKLab temporal playback, including exact overlay damage.
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-diffusion auto auto 16 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - OKLab delta output failed'
    exit 0
}
phase='precision=float32|dither=atkinson|lookup=ordered|phases=8'
apply='lookup=ordered|dither=atkinson|native=1|ahead=1|'
retain='|workspace=oklab|retain_fused=1'
case "$trace" in
    *"$phase"*"$apply"*"$retain"*'|lookup=none|dither=none|native=1|ahead=0|'*"$retain"*"$phase"*"$apply"*"$retain"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - OKLab Metal stages were skipped'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - Metal OKLab keeps temporal delta on the device'
exit 0
