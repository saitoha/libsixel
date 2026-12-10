#!/bin/sh
# Emit TAP for unwrapped Markdown prose outside docs/.
# Policy: tests/_static/data/markdown-wrap-baseline.tsv
#
# Markdown prose is not hard-wrapped: each paragraph or list item stays on
# one source line. A wrapped line is a prose line that directly follows a
# paragraph or list line, outside fenced code, indented code, tables,
# headings, block quotes, and HTML. docs/ is governed separately.
# The baseline records the wrapped lines of each file that predate this
# check. A count may only fall: an exceeded count fails, and a count above
# the measured value must be lowered. Adding or raising an entry requires
# maintainer approval.

set -eu

echo "1..1"

src_root=$1
baseline="$src_root/tests/_static/data/markdown-wrap-baseline.tsv"
top=$(git -C "$src_root" rev-parse --show-toplevel 2>/dev/null) || top=
test "$top" = "$src_root" || {
    echo 'ok 1 # SKIP Markdown wrap check needs a Git checkout'
    exit 0
}
test -f "$baseline" || {
    echo "not ok 1 - Markdown wrap baseline missing: $baseline"
    exit 0
}

work=$(mktemp -d "${TMPDIR:-/tmp}/staticcheck-markdown-wrap.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

LC_ALL=C
export LC_ALL

set -- ':(icase)*.md' ':(icase)*.markdown' ':(exclude)docs/'
{
    git -C "$src_root" ls-files --cached -- "$@" &&
    git -C "$src_root" ls-files --others --exclude-standard -- "$@"
} > "$work/candidates" &&
    git -C "$src_root" ls-files --deleted -- "$@" > "$work/deleted" || {
    echo 'not ok 1 - cannot list Markdown files with Git'
    exit 0
}
awk 'FILENAME ~ /deleted$/ { gone[$0] = 1; next } !($0 in gone)' \
    "$work/deleted" "$work/candidates" | sort -u > "$work/present"

: > "$work/measured"
if test -s "$work/present"; then
    (
        cd "$src_root"
        tr '\n' '\0' < "$work/present" | xargs -0 awk '
            FNR == 1 { fence = 0; prose = 0 }
            /^[ \t]*(```|~~~)/ { fence = !fence; prose = 0; next }
            fence { next }
            /^[ \t]*$/ { prose = 0; next }
            /^(    |\t)/ && !prose { next }
            /^[ \t]*([#>|<]|!\[|=+[ \t]*$|-+[ \t]*$)/ { prose = 0; next }
            /^[ \t]*([-*+]|[0-9]+[.)])[ \t]/ { prose = 1; next }
            {
                if (prose) wrapped[FILENAME]++
                prose = 1
            }
            END { for (f in wrapped) printf "%s\t%d\n", f, wrapped[f] }
        ' > "$work/measured"
    ) || {
        echo 'not ok 1 - cannot measure Markdown files'
        exit 0
    }
fi

grep -v '^#' "$baseline" | grep -v '^$' > "$work/entries" || :
awk -F '\t' 'NF != 2 || $2 !~ /^[1-9][0-9]*$/' "$work/entries" \
    > "$work/malformed"
cut -f 1 "$work/entries" | sort | uniq -d > "$work/duplicates"

awk -F '\t' '
    FILENAME ~ /entries$/ { allowed[$1] = $2; next }
    { measured[$1] = $2 }
    END {
        for (f in measured) {
            if (!(f in allowed))
                printf "%s: %d wrapped lines\n", f, measured[f]
            else if (measured[f] > allowed[f])
                printf "%s: %d wrapped lines, baseline %d\n",
                    f, measured[f], allowed[f]
        }
        for (f in allowed) {
            if (!(f in measured))
                printf "%s: baseline %d, now 0; delete the entry\n",
                    f, allowed[f]
            else if (measured[f] < allowed[f])
                printf "%s: baseline %d, now %d; lower the entry\n",
                    f, allowed[f], measured[f]
        }
    }
' "$work/entries" "$work/measured" | sort > "$work/wrapped"

failed=0
for report in malformed duplicates wrapped; do
    test -s "$work/$report" || continue
    failed=1
    case "$report" in
        malformed) echo "# malformed baseline lines:" ;;
        duplicates) echo "# duplicate baseline entries:" ;;
        wrapped) echo "# hard-wrapped Markdown prose:" ;;
    esac
    sed 's/^/#   /' "$work/$report"
done
if test "$failed" = 1; then
    echo "not ok 1 - Markdown prose wrapping"
    exit 0
fi
echo "ok 1 - Markdown prose wrapping"
