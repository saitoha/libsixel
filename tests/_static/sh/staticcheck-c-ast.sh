#!/bin/sh
# Emit TAP for optional tree-sitter-c based C AST static checks.
# Policy: docs/misc/platforms/openvms.md
# Coverage: OV-15

set -eu

src_root=${1:-}
python_bin=${2:-}
have_tree_sitter_c=${3:-auto}
mode=${4:-}
label='C AST static checks'

if test "$mode" = --declarations; then
    label='C declaration placement'
fi

if test -z "$src_root"; then
    echo "not ok 1 - $label"
    echo "# src_root argument is required"
    exit 1
fi

if test -z "$python_bin"; then
    if command -v python3 >/dev/null 2>&1; then
        python_bin=python3
    elif command -v python >/dev/null 2>&1; then
        python_bin=python
    else
        echo "1..0 # SKIP python interpreter not found"
        exit 0
    fi
fi

if ! command -v "$python_bin" >/dev/null 2>&1; then
    echo "1..0 # SKIP python executable not found: $python_bin"
    exit 0
fi

# The bindings can be installed into the selected interpreter after setup.
# A cached negative probe is only a diagnostic hint, not an opt-out.
if ! "$python_bin" "$src_root/tests/_static/python/staticcheck_c_ast.py" --probe \
        >/dev/null 2>&1; then
    if test "$have_tree_sitter_c" = 0; then
        echo "1..0 # SKIP tree-sitter-c absent at setup and at run time"
        exit 0
    fi
    echo "1..0 # SKIP tree-sitter-c python bindings not found"
    exit 0
fi

echo "1..1"

report=$(mktemp "${TMPDIR:-/tmp}/libsixel-c-ast-staticcheck-XXXXXX")
trap 'rm -f "$report"' EXIT HUP INT TERM

set -- "$src_root"
test -z "$mode" || set -- "$mode" "$@"
if "$python_bin" "$src_root/tests/_static/python/staticcheck_c_ast.py" \
        "$@" >"$report" 2>&1; then
    echo "ok 1 - $label"
    exit 0
fi

echo "not ok 1 - $label"
sed 's/^/# /' "$report"
exit 1
