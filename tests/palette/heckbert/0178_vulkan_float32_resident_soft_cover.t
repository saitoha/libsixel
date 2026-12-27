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
input='P3
8 4
255
16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16
16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16 16
16 16 16 16 16 16 16 16 16 16 16 16 230 234 232 230 234 232 230 234 232 230 234 232
230 234 232 230 234 232 230 234 232 230 234 232 230 234 232 230 234 232 153 25 38 153 25 38'
set -- -.float32 -4adaptive-grid:solid=off -Esize --lookup-policy=6bit -5none -Qheckbert -p2 -Fnone -_none -acorners:Wsoft:V1 -dnone
trace=$(set +xv; printf '%s\n' "$input" |\
    SIXEL_TRACE_TOPIC=palette_resident,palette_contract \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan FP32 resident soft cover failed'
    exit 0
}
case "$trace" in
    *'LSXHBF32RES1|backend=vulkan|submissions=1|waits=1|intermediate_readbacks=0|'* ) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan FP32 resident soft cover did not dispatch'
    exit 0
}
force=$(printf '%s\n' "$input" |\
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Gforce "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover force failed'
    exit 0
}
offload=$(printf '%s\n' "$input" |\
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goffload "$@") || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover offload failed'
    exit 0
}
test -n "$force" && test "$force" = "$offload" || {
    printf '\n%s\n' 'not ok 1 - Vulkan FP32 resident soft cover differs from staged output'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan FP32 resident soft cover'
exit 0
