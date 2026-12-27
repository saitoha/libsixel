#!/bin/sh
# Compare icc windows with the scalar stage while keeping Lloyd unchanged.
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP img2sixel is disabled'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" frame/storage/0170_vulkan_float32_colors 0 || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan shaderFloat64 is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Vulkan probe failed'
    exit 0
}
set -- -.float32 -Goffload -Fnone -4full-frame --lookup-policy=none \
    -p8 -dfs -5soft -Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=8:iter=1 -_none -Lbuiltin! --alpha-policy=keep -aedges:Wsoft:V1 "-Wicc:${TOP_SRCDIR}/tests/data/color-numeric/narrow-p3-cluster.icc" -Xauto
export SIXEL_TRACE_TOPIC=kmeans_backend
reference=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster window-masked |
    SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - scalar icc windows failed'
    exit 0
}
actual=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster window-masked |
    SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan icc windows failed'
    exit 0
}
test -n "$actual" && test "$actual" = "$reference" || {
    printf '\n%s\n' 'not ok 1 - Vulkan icc windows changed SIXEL output'
    exit 0
}
trace=$(set +xv; ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster window-masked |
    SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan icc windows trace failed'
    exit 0
}
case "$trace" in
    *'LSXKMBINS1|backend=vulkan|'*'|icc=1|'*'LSXKMBINS1|backend=vulkan|'*'|icc=1|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Vulkan icc windows did not dispatch'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 icc windows matches scalar stages'
exit 0
