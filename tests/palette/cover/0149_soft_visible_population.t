#!/bin/sh
# Soft cover must count and observe only visible samples.
# Policy: docs/encoder/palette-construction/cover-policy/README.md
set -eux
echo '1..1'
set -v
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    quant/palette/cover_mask/0001_cover_mask visible-population || {
    printf '\n%s\n' 'not ok 1 - soft cover differs from compact visible input'
    exit 0
}
printf '\n%s\n' 'ok 1 - masked soft cover matches compact visible input'
exit 0
