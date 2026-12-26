#!/bin/sh
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/vulkan_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan probe failed'
    exit 0
}
# Require the native solver and a subsequent Vulkan palette dispatch.
trace=$(set +xv; SIXEL_TRACE_TOPIC=kmeans_backend,gpu_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" --precision-policy=float32 \
    -Gforce -Woklab -Qkmeans:backend=gpu:seed=1 -p16 -dfs \
    -o /dev/null "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 K-means encoding failed'
    exit 0
}
case "$trace" in
    *'LSXKMEANS1|requested=gpu|effective=vulkan|'*'|gpu_used=1|'*'backend=vulkan|precision=float32|kernel=diffuse|'*'|lookup=8|method=3|format=34'*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - missing Vulkan Lloyd or OKLab FS dispatch'
        exit 0 ;;
esac
printf '\n%s\n' 'ok 1 - Vulkan Lloyd feeds native OKLab FP32 diffusion'
exit 0
