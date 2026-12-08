#!/bin/sh
# Policy: docs/threading/policy-modes.md
# Lazy still output must retain serial dither history while encoding overlaps.
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 || {
    echo "1..0 # SKIP img2sixel is disabled"
    exit 0
}
test "${SIXEL_ENABLE_THREADS-0}" = 1 || {
    echo "1..0 # SKIP threading is disabled"
    exit 0
}
echo "1..1"
set -v

test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}"

serial_output="${ARTIFACT_LOCAL_DIR}/0023-lazy-still-serial-$$.six"
lazy_output="${ARTIFACT_LOCAL_DIR}/0023-lazy-still-lazy-$$.six"
# Keep the decoder fixed so the same colors meet at the band boundaries.
${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Lbuiltin! -d fs \
    -=balanced:B1 -o "${serial_output}" \
    "${TOP_SRCDIR}/images/snake.png" || {
    printf '\n%s\n' "not ok 1 - serial reference failed"
    exit 0
}
trace=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Lbuiltin! -v -d fs \
    -=lazy:B8 -o "${lazy_output}" \
    "${TOP_SRCDIR}/images/snake.png" 2>&1 >/dev/null) || {
    printf '\n%s\n' "not ok 1 - lazy conversion failed"
    exit 0
}
case "${trace}" in *threads:\ dither=1\ encode=7*) true ;; *) false ;; esac || {
    printf '\n%s\n' "not ok 1 - lazy did not retain parallel encoding with one producer"
    exit 0
}
cmp -s "${serial_output}" "${lazy_output}" || {
    printf '\n%s\n' "not ok 1 - lazy still differs from one-thread output"
    exit 0
}
test -s "${lazy_output}" || {
    printf '\n%s\n' "not ok 1 - lazy output is empty"
    exit 0
}
printf '\n%s\n' "ok 1 - lazy still overlaps encoding with serial-equivalent output"
exit 0
