#!/bin/sh
# Verify malformed CMYK mft2 ICC payload preserves cms=none sample values.

set -eux

test "${HAVE_JPEG-}" = 1 || {
    printf "1..0 # SKIP libjpeg loader is unavailable\n"
    exit 0
}

echo "1..1"
set -v

input_jpeg="${TOP_SRCDIR}/tests/data/colormgmt/input/custom/cmyk_mft2_truncated.jpg"

# Compare decoded samples before palette generation and dithering. Allow
# float rounding from the CMS-enabled loader's linear sRGB round trip.
trace=$(SIXEL_TRACE_TOPIC=loader ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    loader/image_values "${input_jpeg}" "${input_jpeg}" 'libjpeg:Ebuiltin!' \
    0.0001 0 'libjpeg:Enone!' 2>&1) || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' "not ok 1 - rejected ICC fallback changed the unmanaged samples"
    exit 0
}
case "${trace}" in *'LSXCMS1|engine=builtin|event=pipeline-rejected|tag=A2B0|'*) true ;; *) false ;; esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' "not ok 1 - builtin CMS did not reject the truncated A2B0"
    exit 0
}
printf '\n%s\n' "ok 1 - rejected ICC fallback preserves unmanaged samples"
exit 0
