#!/bin/sh
set -eux
echo '1..1'
set -v

test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
    exit 0
}
status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" none/metal_rgbf32_indexes --probe ||
    status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}

trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.float32 -Gforce -Fnone -p2 \
    --lookup-policy=none -dfs -4adaptive-grid:solid=off \
    -Qheckbert:sample_target=4096 -_none -aoff -o /dev/null - 2>&1 <<'PPM'
P3
64 1
255
8 8 8  8 8 8  8 8 8  8 8 8
31 31 31  31 31 31  31 31 31  49 49 49
49 49 49  49 49 49  49 49 49  49 49 49
58 58 58  77 77 77  77 77 77  77 77 77
77 77 77  77 77 77  77 77 77  100 100 100
100 100 100  100 100 100  100 100 100  100 100 100
100 100 100  100 100 100  124 124 124  124 124 124
124 124 124  124 124 124  124 124 124  124 124 124
124 124 124  124 124 124  124 124 124  124 124 124
124 124 124  141 141 141  141 141 141  141 141 141
141 141 141  141 141 141  141 141 141  187 187 187
187 187 187  187 187 187  187 187 187  187 187 187
187 187 187  187 187 187  187 187 187  187 187 187
244 244 244  244 244 244  244 244 244  244 244 244
244 244 244  244 244 244  244 244 244  244 244 244
244 244 244  244 244 244  244 244 244  244 244 244
PPM
) || {
    printf '\n%s\n' 'not ok 1 - FP32 Heckbert and FS encoding failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'LSXMETALRECORD1|precision=float32|dither=fs|lookup=none|phases=8'*\
'LSXHBFP32RESIDENT1|bins=10|colors=2|'*\
'|submissions=1|completion_waits=1|intermediate_readbacks=0'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - FP32 FS did not consume the resident palette'
    printf '# %s\n' "$trace"
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 FS consumes the GPU palette in one Metal command'
exit 0
