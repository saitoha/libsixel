#!/bin/sh
# Consume a completed spatial activity map during Metal FP32 playback.
set -eux
echo '1..1'
set -v

status=0
trace=$(_SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1 \
    SIXEL_TRACE_TOPIC=gpu_contract,delta_refresh \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-diffusion a_dither blockcull 64 lab-d65 \
    delta:T48:J1:L4:A1:G2:Bbluenoise 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - FP32 spatial playback failed'
    exit 0
}
map='LSXGRADGPU1|backend=metal|space=4|map_bytes=512|'
selected='LSXGRAD1|frame=1|map=0|used=1|queued=0|strength=2'
apply='lookup=blockcull|dither=a_dither|native=1|ahead=0|'
keep='|workspace=lab-d65|retain_fused=1|mask=2'
case "$trace" in
    *"$map"*"$selected"*"$apply"*"$keep"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - Metal spatial mask was skipped'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - FP32 playback consumes the Metal spatial mask'
exit 0
