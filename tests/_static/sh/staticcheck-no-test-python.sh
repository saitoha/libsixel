#!/bin/sh
# Enforce the Python test rule in AGENTS.md.
set -eux
echo '1..1'
set -v

src_root=$1
tests_root=$src_root/tests
inventory=$tests_root/_static/data/legacy-test-python.txt
scanner=$tests_root/_static/awk/no-test-python.awk
sources=$(mktemp "${TMPDIR:-/tmp}/sixel-test-sources-XXXXXX")
trap 'rm -f "$sources"' EXIT HUP INT TERM
sh "$tests_root/_static/sh/list-source-files.sh" "$tests_root" \
    --include-links --exclude-path '*/__pycache__' >"$sources" || {
    echo 'not ok 1 - cannot enumerate test sources'
    exit 0
}
LC_ALL=C awk -v root="$tests_root" -v inventory="$inventory" \
        -f "$scanner" "$inventory" "$sources" >&2 || {
    echo 'not ok 1 - Python is reserved for Python binding tests'
    exit 0
}
echo 'ok 1 - Python is reserved for Python binding tests'
exit 0
