#!/bin/sh
# Policy: docs/cli/runtime-policy.md
# Verify -j scalar reaches the CPU lookup kernels and preserves color indices.
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 || {
    printf '%s\n' '1..0 # SKIP img2sixel is disabled in this build'
    exit 0
}

echo "1..1"
set -v

carriage_return=$(printf '\r')
ceiling=scalar
set -- ordered 0039_ordered_exact byte \
       vptree 0039_ordered_exact vptree-byte \
       blockcull 0035_blockcull_exact byte
while test "$#" -ne 0
do
    set +x
    trace=$(SIXEL_TRACE_TOPIC=lookup_cpu \
        ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
        --env SIXEL_SIMD_LEVEL=auto -j "${ceiling}" \
        --gpu-policy=off --threading-policy=greedy:global_budget=1 \
        --precision-policy=8bit --lookup-policy="$1" \
        --diffusion=none -p 64 -o /dev/null \
        "${TOP_SRCDIR}/tests/data/inputs/formats/snake-32.ppm" 2>&1) || {
        printf '\nnot ok 1 - %s lookup failed with -j %s\n' "$1" "${ceiling}"
        exit 0
    }

    # Require an actual scalar scan and reject every other scan kernel.
    seen=0
    while IFS= read -r line
    do
        # Native Windows stderr can end each trace line with CRLF.
        case "${line%"${carriage_return}"}" in
            "libsixel[lookup_cpu]: policy=$1 kernel=scalar") seen=1 ;;
            "libsixel[lookup_cpu]:"*)
                printf '\nnot ok 1 - unexpected CPU kernel: %s\n' "${line}"
                exit 0 ;;
        esac
    done <<TRACE
${trace}
TRACE
    set -x
    test "${seen}" = 1 || {
        printf '\nnot ok 1 - %s scalar scan was not observed\n' "$1"
        exit 0
    }

    # A fresh process compares lookup indices against exhaustive distances.
    SIXEL_SIMD_LEVEL="${ceiling}" ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
        "lookup/$2" "$3" || {
        printf '\nnot ok 1 - %s lookup index mismatch\n' "$1"
        exit 0
    }
    shift 3
done

printf '\nok 1 - CPU lookup respects -j %s and preserves exact indices\n' "${ceiling}"
exit 0
