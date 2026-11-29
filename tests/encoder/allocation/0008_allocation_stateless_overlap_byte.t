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

# Every output below is consumed by the decoded-pixel comparison.
test -d "${ARTIFACT_LOCAL_DIR}" || mkdir -p "${ARTIFACT_LOCAL_DIR}"

export SIXEL_ENCODER_THREADING_DITHER=
export SIXEL_DITHER_PARALLEL_BAND_WIDTH=
export SIXEL_DITHER_PARALLEL_BAND_OVERWRAP=

# Sixteen colors exercise the low-color geometry where overlap is otherwise
# useful for diffusion. Keep byte and float invocations in separate TAP
# cases so repeated process-exit waits under TSan fit the test deadline.
set -- none a_dither x_dither bluenoise
while test "$#" -gt 0; do
    kernel=$1
    shift
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff -Efast -=greedy:B1 -p16 \
        --precision-policy=8bit -d "${kernel}" \
        "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" \
        >"${ARTIFACT_LOCAL_DIR}/allocation-serial.six" || {
        printf '\n%s\n' "not ok 1 - serial ${kernel} conversion failed"
        exit 0
    }
    trace=$(SIXEL_TRACE_TOPIC=dither_contract \
        ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff -Efast -=greedy:B4 -p16 \
        --precision-policy=8bit -d "${kernel}" \
        "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" \
        2>&1 >"${ARTIFACT_LOCAL_DIR}/allocation-default.six") || {
        printf '\n%s\n' "not ok 1 - automatic ${kernel} conversion failed"
        exit 0
    }
    case "${trace}" in
        *LSXDTH1\|*band_overlap=0\|*) true ;;
        *) false ;;
    esac || {
        printf '\n%s\n' "not ok 1 - ${kernel} automatic overlap is not zero"
        exit 0
    }
    trace=$(SIXEL_TRACE_TOPIC=dither_contract \
        ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -Goff -Efast -=greedy:B4 -p16 \
        --precision-policy=8bit -d "${kernel}:band_overwrap=6" \
        "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" \
        2>&1 >"${ARTIFACT_LOCAL_DIR}/allocation-explicit.six") || {
        printf '\n%s\n' "not ok 1 - explicit ${kernel} conversion failed"
        exit 0
    }
    case "${trace}" in
        *LSXDTH1\|*band_overlap=6\|*) true ;;
        *) false ;;
    esac || {
        printf '\n%s\n' "not ok 1 - ${kernel} explicit overlap was ignored"
        exit 0
    }
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
        planner/allocation/0008_allocation_stateless_overlap \
        "${ARTIFACT_LOCAL_DIR}/allocation-serial.six" \
        "${ARTIFACT_LOCAL_DIR}/allocation-default.six" \
        "${ARTIFACT_LOCAL_DIR}/allocation-explicit.six" || {
        printf '\n%s\n' "not ok 1 - ${kernel} decoded pixels differ"
        exit 0
    }
done

printf '\n%s\n' "ok 1 - stateless policies preserve pixels across overlap choices"
exit 0
