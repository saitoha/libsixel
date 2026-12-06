#!/bin/sh
# Verify the vptree Metal sierra2 initial frame and retained refresh path.
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
export _SIXEL_TEST_REFRESH_SPATIAL_DETERMINISTIC=1
set -- --precision-policy=float32 -Wsrgb --lookup-policy=vptree -dsierra:V2 \
    -p16 --loop-control=disable \
    "${TOP_SRCDIR}/tests/data/inputs/snake_motion_64_2frame.gif"
full=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -Zfull "$@") || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 sierra2 full encode failed'
    exit 0
}
delta=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -Zdelta:T48:Eskip:Cquery:J2:L4:A1:Bhorizontal8 "$@") || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 sierra2 delta encode failed'
    exit 0
}
trace=$(SIXEL_TRACE_TOPIC=gpu_contract,delta_refresh,palette_resident \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null \
    -Zdelta:T48:Eskip:Cquery:J2:L4:A1:Bhorizontal8 "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Metal FP32 sierra2 delta trace failed'
    exit 0
}
case "$trace" in
    *"LSXREF1|frame=1|period=2|selected=2048|pixels=4096"*\
"|precision=float32|dither=sierra2|lookup=vptree|phases=8"*\
"kernel=sixel_gpu_palette_rgbf32_sierra2_delta|"*"|lookup=vptree|dither=sierra2"*\
"|consumer=retain|backend=metal|shared=1"*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - Metal sierra2 did not apply the refresh mask'
        exit 0
        ;;
esac
terminator=$(printf '\033\134')
test -n "$delta" && test "${full%%"$terminator"*}" = "${delta%%"$terminator"*}" || {
    printf '\n%s\n' 'not ok 1 - first delta frame differs from the Metal sierra2 redraw'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal sierra2 preserves the initial output and refreshes retained pixels'
exit 0
