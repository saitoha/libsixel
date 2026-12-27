#!/bin/sh
# Compare score with the scalar stage while keeping Lloyd unchanged.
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
    -p64 -Wsrgb -Xsrgb -dnone -5hard -Qkmeans:backend=gpu:inittype=pca:seed=1:binbits=8
export SIXEL_TRACE_TOPIC=kmeans_backend
reference=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster continued |
    SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - scalar score failed'
    exit 0
}
actual=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster continued |
    SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan score failed'
    exit 0
}
test -n "$actual" && test "$actual" = "$reference" || {
    printf '\n%s\n' 'not ok 1 - Vulkan score changed SIXEL output'
    exit 0
}
trace=$(set +xv; ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster continued |
    SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan score trace failed'
    exit 0
}
case "$trace" in
    *'LSXKMASSIGN1|backend=vulkan|'*'LSXKMSCORE1|'*'|certified='[1-9]''*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Vulkan score did not dispatch'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 score matches scalar stages'
exit 0
