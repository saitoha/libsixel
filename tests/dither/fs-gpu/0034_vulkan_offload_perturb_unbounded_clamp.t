#!/bin/sh
# Policy: docs/encoder/palette-application/dithering/fs-gpu.md
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_VULKAN-}" = 1 &&
    test "${HAVE_METAL-}" != 1 || {
    echo '1..0 # SKIP requires Vulkan img2sixel'
    exit 0
}
echo '1..1'
set -v

trace=$(set +xv; SIXEL_VULKAN_DEBUG=1 SIXEL_TRACE_TOPIC=dither_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    --threading-policy=greedy:global_budget=2 -Goffload \
    --precision-policy=8bit -Wsrgb --lookup-policy=none -bxterm16 \
    -d fs:perturb=0.5 --clamp-policy=none \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.ppm" 2>&1 >/dev/null) || {
    printf '\n%s\n' 'not ok 1 - perturbed unbounded FS encoding failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'libsixel: vulkan unavailable ('*)
        printf '\n%s\n' 'ok 1 # SKIP requires a Vulkan device'
        exit 0
        ;;
esac
# The Vulkan FS run trace is emitted after submission and output validation.
case "$trace" in
    *'libsixel: vulkan fs 64x64, 16 colors, run, '*\
'|perturb=0.5|'*'|clamp_effective=3|'*'|diffuse_on_gpu=1|'*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - perturbed unbounded FS did not run on Vulkan'
        printf '# %s\n' "$trace"
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - perturbed unbounded FS ran on Vulkan'
exit 0
