#!/bin/sh
# Compare soft bins with the scalar stage while keeping Lloyd unchanged.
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
    -p64 -Wsrgb -Xsrgb -dnone -5soft -Qkmeans:backend=gpu:inittype=pca:seed=1:binbits=7 "${TOP_SRCDIR}/tests/data/inputs/snake_192.png"
export SIXEL_TRACE_TOPIC=kmeans_backend
reference=$(SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - scalar soft bins failed'
    exit 0
}
actual=$(SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan soft bins failed'
    exit 0
}
test -n "$actual" && test "$actual" = "$reference" || {
    printf '\n%s\n' 'not ok 1 - Vulkan soft bins changed SIXEL output'
    exit 0
}
trace=$(set +xv; SIXEL_KMEANS_GPU_PROFILE=vulkan \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Vulkan soft bins trace failed'
    exit 0
}
case "$trace" in
    *'LSXKMBINS1|backend=vulkan|'*'|soft=1'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Vulkan soft bins did not dispatch'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 soft bins matches scalar stages'
exit 0
