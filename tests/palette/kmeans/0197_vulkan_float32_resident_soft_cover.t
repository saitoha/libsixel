#!/bin/sh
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
set -- -.float32 -4adaptive-grid:solid=off -Esize -p16 -5hard -Qkmeans:backend=gpu:inittype=pca:binbits=8:iter=6 -Fnone -_none -acorners:Wsoft:V1 -dnone --lookup-policy=6bit "${TOP_SRCDIR}/tests/data/inputs/snake_64.png"
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident,palette_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan FP32 resident soft cover failed'
    exit 0
}
case "$trace" in
    *'LSXKMF32RES1|backend=vulkan|submissions=1|waits=1|intermediate_readbacks=0|'*'|cover=8|'* ) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan FP32 resident soft cover did not dispatch'
    exit 0
}
force=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover force failed'
    exit 0
}
offload=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goffload "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover offload failed'
    exit 0
}
test -n "$force" && test "$force" = "$offload" || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover differs from staged output'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 resident soft cover'
exit 0
