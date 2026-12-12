#!/bin/sh
# Verify automatic output color policy: timeout-cli-over-env.
# CLI-color: auto:timeout_ms precedence
# Policy: docs/encoder/output/output-colorspace.md
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 -a "${HAVE_LIBPNG-}" = 1 || {
    echo "1..0 # SKIP img2sixel or libpng unavailable"
    set -v
    exit 0
}

result=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" cli/0039_cli_color_auto \
    timeout-cli-over-env "${IMG2SIXEL_PATH}" \
    "${TOP_SRCDIR}/tests/data/color-numeric/png-p3-16-rgb.png" || result=$?
test "$result" -ne 77 || {
    echo "1..0 # SKIP scripted POSIX terminal I/O is unavailable"
    set -v
    exit 0
}
echo "1..1"
set -v
test "$result" -eq 0 || {
    printf '\n%s\n' "not ok 1 - automatic output color timeout-cli-over-env"
    exit 0
}
# Check the exact timeout without relying on the PTY peer's scheduling.
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" cli/0040_cli_color_job timeout-cli-over-env || {
    printf '\n%s\n' "not ok 1 - controller timeout argument for timeout-cli-over-env"
    exit 0
}
printf '\n%s\n' "ok 1 - automatic output color timeout-cli-over-env"
exit 0
