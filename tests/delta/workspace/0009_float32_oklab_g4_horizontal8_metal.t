#!/bin/sh
# Consume the grouped G4 deadline tile during Metal FP32 playback.
set -eux
echo '1..1'
set -v

status=0
trace=$(_SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1 \
    SIXEL_TRACE_TOPIC=gpu_contract,delta_refresh \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_playback_delta \
    oklab-diffusion fs fhedt 64 oklab \
    delta:T48:J1:L4:A1:G4:Bhorizontal8 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - FP32 spatial playback failed'
    exit 0
}
map='LSXGRADGPU1|backend=metal|space=2|map_bytes=512|'
selected='LSXGRAD1|frame=1|map=0|used=1|queued=0|strength=4'
apply='lookup=fhedt|dither=fs|native=1|ahead=1|'
keep='|workspace=oklab|retain_fused=1|mask=3'
case "$trace" in
    *"$map"*"$selected"*"$apply"*"$keep"*) ;;
    *)
        printf '\n%s\n' "$trace" 'not ok 1 - Metal spatial mask was skipped'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - FP32 playback consumes the Metal horizontal8 spatial mask'
exit 0
