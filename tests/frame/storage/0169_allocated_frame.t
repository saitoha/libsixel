#!/bin/sh
# Policy: docs/threading/encoder.md
# Pixels lent by an allocated frame give the results of plain memory.
set -eux
echo '1..1'
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    frame/storage/0169_allocated_frame || {
    printf '\n%s\n' 'not ok 1 - Allocated frames change the results'
    exit 0
}
printf '\n%s\n' 'ok 1 - Allocated frames match plain memory'
exit 0
