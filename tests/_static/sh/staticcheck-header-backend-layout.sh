#!/bin/sh
# Shared private records must not change layout with GPU backend macros.
#
# A record declared in src/*.h is compiled by every translation unit that
# includes the header. Not every such unit reads config.h first: test
# fixtures that copy production sources include private headers before the
# copied file pulls in config.h. When a field sits behind HAVE_METAL,
# HAVE_VULKAN or HAVE_WEBGPU, those units see a shorter record than the
# library objects that own it, and every later field is read at the wrong
# offset. Declare backend fields unconditionally and leave them NULL or zero
# on builds without the backend; keep only the code that uses them behind the
# macro. Textual fragments (*.inc.h) are compiled into one owning source file
# and are not shared between translation units, so they are exempt.
set -eux
echo '1..1'
set -v
src_root=$1
sh "$src_root/tests/_static/sh/list-source-files.sh" "$src_root/src" \
    --name '*.h' --exclude-name '*.inc.h' \
    --exec awk '
FNR == 1 { depth = 0; inside = 0 }
!inside && /^[[:space:]]*(typedef[[:space:]]+)?(struct|union)([[:space:]]|$)[^;(]*\{/ {
    inside = 1
    depth = 0
}
inside {
    if ($0 ~ /^[[:space:]]*#[[:space:]]*(if|ifdef|ifndef|elif)([[:space:]]|$)/ &&
            $0 ~ /HAVE_(METAL|VULKAN|WEBGPU)/) {
        print FILENAME ":" FNR ": backend-conditional record layout: " $0
        failed = 1
    }
    line = $0
    depth += gsub(/\{/, "", line)
    depth -= gsub(/\}/, "", line)
    if (depth <= 0) {
        inside = 0
        depth = 0
    }
}
END { exit failed }
' >&2 || {
    echo 'not ok 1 - backend-independent header record layout'
    exit 0
}
echo 'ok 1 - backend-independent header record layout'
exit 0
