#!/bin/sh
set -eux
printf '%s\n' '1..1'
set -v

status=0
trace=$(SIXEL_FRAME_YCBCR_CHROMA=linear SIXEL_TRACE_TOPIC=gpu_contract \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" frame/0014_clone_float_canonical \
    vulkan-rgb-handoff 2>&1) || status=$?
test "$status" != 77 || {
    printf '\n%s\n' 'ok 1 - RGB handoff # SKIP mapped Vulkan VRAM unavailable'
    exit 0
}
printf '%s\n' "$trace" >&2
test "$status" = 0 || {
    printf '\n%s\n' 'not ok 1 - RGB handoff matches decoded delta canvas'
    exit 0
}
direct=0 readback=0 resident=0 staged=0 grid=0 solid=0
while IFS= read -r line; do
    case "$line" in
        'LSXRGB|stage=convert|readback=0') direct=$((direct + 1)) ;;
        'LSXRGB|stage=convert|readback=3456') readback=$((readback + 1)) ;;
        'LSXRGB|stage=palette|upload=0') resident=$((resident + 1)) ;;
        'LSXRGB|stage=palette|upload=3456') staged=$((staged + 1)) ;;
        'LSXRGB|stage=grid|upload=0') grid=$((grid + 1)) ;;
        'LSXRGB|stage=sample|upload=0') solid=$((solid + 1)) ;;
    esac
done <<EOF
$trace
EOF
test "$direct:$readback:$resident:$staged:$grid:$solid" = 2:2:2:2:2:2 || {
    printf '\n%s\n' 'not ok 1 - RGB handoff bypasses full-frame transfers'
    exit 0
}
printf '\n%s\n' 'ok 1 - RGB handoff bypasses transfers and preserves delta'
exit 0
