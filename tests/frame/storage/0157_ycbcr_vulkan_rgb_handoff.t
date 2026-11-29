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
printf '%s\n' "$trace"
test "$status" = 0 || {
    printf '\n%s\n' 'not ok 1 - RGB handoff matches decoded delta canvas'
    exit 0
}
printf '%s\n' "$trace" | awk '
/^LSXRGB[|]stage=convert[|]readback=0$/ { direct++ }
/^LSXRGB[|]stage=convert[|]readback=3456$/ { readback++ }
/^LSXRGB[|]stage=palette[|]upload=0$/ { resident++ }
/^LSXRGB[|]stage=palette[|]upload=3456$/ { staged++ }
/^LSXRGB[|]stage=grid[|]upload=0$/ { grid++ }
/^LSXRGB[|]stage=sample[|]upload=0$/ { solid++ }
END {
    exit !(direct == 2 && readback == 2 && resident == 2 && staged == 2 &&
           grid == 2 && solid == 2)
}' || {
    printf '\n%s\n' 'not ok 1 - RGB handoff bypasses full-frame transfers'
    exit 0
}
printf '\n%s\n' 'ok 1 - RGB handoff bypasses transfers and preserves delta'
exit 0
