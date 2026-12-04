#!/bin/sh
# All CPU ceilings select an eligible kernel with exhaustive-exact indexes.
set -eux

echo '1..1'
set -v

native=$(set +xv; SIXEL_SIMD_LEVEL=auto SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact route native 2>&1) || {
    printf '%s\n' "${native}" >&2
    printf '\n%s\n' 'not ok 1 - native blockcull index mismatch'
    exit 0
}
dotprod=scalar
case "${native}" in *'blockcull-native=dotprod'*) dotprod=dotprod ;; esac
i8mm="${dotprod}"
case "${native}" in *'blockcull-native=i8mm'*) i8mm=i8mm ;; esac
case "${native}" in *"policy=blockcull kernel=${i8mm}"*) true ;; *) false ;; esac || {
    printf '%s\n' "${native}" >&2
    printf '\n%s\n' 'not ok 1 - native blockcull selected the wrong kernel'
    exit 0
}

# Verify the resolved cap on every build, including scalar-only builds.
set -- scalar 0 scalar '' dotprod 5 "${dotprod}" '' \
    i8mm 6 "${i8mm}" '' neon 4 "${i8mm}" '' i8mm 5 "${dotprod}" dotprod
while test "$#" -ne 0
do
    trace=$(set +xv; SIXEL_SIMD_LEVEL="$1" \
        SIXEL_TRACE_TOPIC=lookup_cpu,runtime_contract \
        ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
        lookup/0035_blockcull_exact route ${4:+"$4"} 2>&1) || {
        printf '%s\n' "${trace}" >&2
        printf '\nnot ok 1 - blockcull index mismatch under %s %s\n' "$1" "$4"
        exit 0
    }
    case "${trace}" in
        *"simd_cap=$2|"*"policy=blockcull kernel=$3"*) true ;;
        *) false ;;
    esac || {
        printf '%s\n' "${trace}" >&2
        printf '\nnot ok 1 - blockcull missed cap or kernel under %s %s\n' "$1" "$4"
        exit 0
    }
    shift 4
done

printf '\n%s\n' 'ok 1 - blockcull CPU ceilings preserve exhaustive indexes'
exit 0
