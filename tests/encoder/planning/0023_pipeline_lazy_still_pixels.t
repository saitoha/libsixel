#!/bin/sh
# Policy: docs/threading/policy-modes.md
# Lazy still output must retain serial dither history while encoding overlaps.
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 || {
    echo "1..0 # SKIP img2sixel is disabled"
    exit 0
}
test "${HAVE_SIXEL2PNG-}" = 1 || {
    echo "1..0 # SKIP sixel2png is disabled"
    exit 0
}
test "${SIXEL_ENABLE_THREADS-0}" = 1 || {
    echo "1..0 # SKIP threading is disabled"
    exit 0
}
echo "1..1"
set -v

test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}" || {
    printf '\n%s\n' "not ok 1 - could not create the artifact directory"
    exit 0
}

serial_output="${ARTIFACT_LOCAL_DIR}/0023-lazy-still-serial-$$"
lazy_output="${ARTIFACT_LOCAL_DIR}/0023-lazy-still-lazy-$$"
# Use the same PNG loader for both encodes.
${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Lbuiltin! -d fs \
    -=balanced:B1 -o "${serial_output}.six" \
    "${TOP_SRCDIR}/images/snake.png" || {
    printf '\n%s\n' "not ok 1 - serial reference failed"
    exit 0
}
trace=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Lbuiltin! -v -d fs \
    -=lazy:B8 -o "${lazy_output}.six" \
    "${TOP_SRCDIR}/images/snake.png" 2>&1 >/dev/null) || {
    printf '\n%s\n' "not ok 1 - lazy conversion failed"
    exit 0
}
case "${trace}" in *threads:\ dither=1\ encode=7*) true ;; *) false ;; esac || {
    printf '\n%s\n' "not ok 1 - lazy did not retain parallel encoding with one producer"
    exit 0
}
# A band worker may emit its first palette selector independently.
${SIXEL_RUNTIME-} "${SIXEL2PNG_PATH}" -i "${serial_output}.six" \
    -o "${serial_output}.png" || {
    printf '\n%s\n' "not ok 1 - serial SIXEL decode failed"
    exit 0
}
${SIXEL_RUNTIME-} "${SIXEL2PNG_PATH}" -i "${lazy_output}.six" \
    -o "${lazy_output}.png" || {
    printf '\n%s\n' "not ok 1 - lazy SIXEL decode failed"
    exit 0
}
test -s "${lazy_output}.png" || {
    printf '\n%s\n' "not ok 1 - decoded lazy image is empty"
    exit 0
}
cmp -s "${serial_output}.png" "${lazy_output}.png" || {
    printf '\n%s\n' "not ok 1 - lazy pixels differ from one-thread output"
    exit 0
}
printf '\n%s\n' "ok 1 - lazy still overlaps encoding and preserves serial pixels"
exit 0
