#!/bin/sh
# Policy: docs/encoder/palette-application/working-colorspace/README.md
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    echo '1..0 # SKIP requires Metal'
    exit 0
}
echo '1..1'
set -v
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
trace=$(set +xv; SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G force -W srgb-linear -d fs -p 16 \
    -o /dev/null "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - forced Metal srgb-linear encode failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'consumer=palette-apply|kernel=sixel_gpu_palette_rgbf32_fs_delta|'*'|dither=fs|native=1|ahead=0|'*'|workspace=srgb-linear|retain_fused=0|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - srgb-linear full frame did not use Metal FP32'
    printf '# %s\n' "$trace"
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal applies srgb-linear to a full frame'
exit 0
