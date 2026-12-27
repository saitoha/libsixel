#!/bin/sh
set -eux
echo '1..1'
set -v

status=0
trace=$(SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/vulkan_rgbf32_playback_delta \
    oklab-heckbert-close-ranks 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Vulkan playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' "$trace" 'not ok 1 - Vulkan oklab-heckbert-close-ranks failed the SSE bound'
    exit 0
}
printf '\n%s\n' 'ok 1 - Vulkan oklab-heckbert-close-ranks matches the CPU SSE bound'
exit 0
