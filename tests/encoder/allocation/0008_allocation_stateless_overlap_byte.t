#!/bin/sh
# Policy: docs/threading/encoder.md
# Stateless byte dithering retains exact pixels with either overlap.
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 || {
    echo "1..0 # SKIP img2sixel is disabled"
    set -v
    exit 0
}
test "${SIXEL_ENABLE_THREADS-0}" = 1 || {
    echo "1..0 # SKIP threading is disabled"
    set -v
    exit 0
}
echo "1..1"
set -v

precision=--precision-policy=8bit
# shellcheck source=tests/encoder/allocation/stateless-overlap.sh
. "${TOP_SRCDIR}/tests/encoder/allocation/stateless-overlap.sh"
