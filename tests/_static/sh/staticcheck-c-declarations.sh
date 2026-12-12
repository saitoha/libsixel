#!/bin/sh
# Emit TAP for C declaration placement in the tracked sources.
# Policy: this header.
#
# Inspect C syntax in each preprocessor alternative, without expanding
# macros or reading a build configuration. Locals must precede statements
# in their block and cannot be declared in a for-loop initializer.

set -eu

src_root=$1
python_bin=${2:-}

top=$(git -C "$src_root" rev-parse --show-toplevel 2>/dev/null) || top=
test "$top" = "$src_root" || {
    echo '1..0 # SKIP declaration check needs a Git checkout'
    exit 0
}

"$src_root/tests/_static/sh/staticcheck-c-ast.sh" \
    "$src_root" "$python_bin" auto --declarations || exit 0
