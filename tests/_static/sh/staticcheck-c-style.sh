#!/bin/sh
# Emit TAP for the C source layout rules.
# Policy: tests/_static/data/c-style-baseline.tsv
#
# Every tracked C, C header, and Objective-C file outside docs/ follows two
# layout rules:
#   1. Lines are at most 80 columns wide.
#   2. Braces follow K&R style: a function body opens on its own line at
#      column 0, and a control statement opens its block on the same line.
#      An indented brace alone on a line therefore may not follow a line
#      that ends a control header (with ")", "else", or "do").
# The baseline exempts generated and vendored files and records the
# remaining overlong lines of each file. A count may only fall: an exceeded
# count fails, and a count above the measured value must be lowered.
# Adding or raising a baseline entry requires maintainer approval.

set -eu

echo "1..1"

src_root=$1
baseline="$src_root/tests/_static/data/c-style-baseline.tsv"
top=$(git -C "$src_root" rev-parse --show-toplevel 2>/dev/null) || top=
test "$top" = "$src_root" || {
    echo 'ok 1 # SKIP C layout check needs a Git checkout'
    exit 0
}
test -f "$baseline" || {
    echo "not ok 1 - C layout baseline missing: $baseline"
    exit 0
}

work=$(mktemp -d "${TMPDIR:-/tmp}/staticcheck-c-style.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

LC_ALL=C
export LC_ALL

set -- '*.c' '*.h' '*.m' ':(exclude)docs/'
git -C "$src_root" ls-files --cached -- "$@" > "$work/cached" &&
    git -C "$src_root" ls-files --deleted -- "$@" > "$work/deleted" || {
    echo 'not ok 1 - cannot list C sources with Git'
    exit 0
}
awk 'FILENAME ~ /deleted$/ { gone[$0] = 1; next } !($0 in gone)' \
    "$work/deleted" "$work/cached" | sort -u > "$work/present"

grep -v '^#' "$baseline" | grep -v '^$' > "$work/entries" || :
awk -F '\t' '
    NF != 3 || ($1 != "exempt" && $1 != "width") ||
        ($1 == "width" && $3 !~ /^[1-9][0-9]*$/) { print }
' "$work/entries" > "$work/malformed"
awk -F '\t' '$1 == "exempt" { print $2 }' "$work/entries" |
    sort > "$work/exempt"
awk -F '\t' '{ print $2 }' "$work/entries" | sort | uniq -d \
    > "$work/duplicates"
awk -F '\t' '{ print $2 }' "$work/entries" | sort -u > "$work/listed"
comm -23 "$work/listed" "$work/present" > "$work/missing"
comm -23 "$work/present" "$work/exempt" > "$work/checked"

: > "$work/measured"
: > "$work/braces"
if test -s "$work/checked"; then
    (
        cd "$src_root"
        tr '\n' '\0' < "$work/checked" | xargs -0 awk '
            FNR == 1 { prev = "" }
            length($0) > 80 { wide[FILENAME]++ }
            /^[ \t]+\{[ \t]*$/ && prev !~ /^[ \t]*#/ &&
                    prev ~ /(\)|[ \t]else|^[ \t]*do)[ \t]*$/ &&
                    prev !~ /=[ \t]*$/ {
                print FILENAME ":" FNR ": brace below a control header" \
                    > "/dev/stderr"
            }
            /^[A-Za-z_].*\)[ \t]*\{[ \t]*$/ && $0 !~ /=/ &&
                    $0 !~ /^(struct|union|enum|typedef|extern)[^A-Za-z0-9_]/ &&
                    $0 !~ /^(if|for|while|switch|do|else)[^A-Za-z0-9_]/ {
                print FILENAME ":" FNR ": function body brace on the " \
                    "declarator line" > "/dev/stderr"
            }
            NF { prev = $0 }
            END { for (f in wide) printf "%s\t%d\n", f, wide[f] }
        ' > "$work/measured" 2> "$work/braces"
    ) || {
        echo 'not ok 1 - cannot measure C sources'
        exit 0
    }
fi
sort "$work/measured" -o "$work/measured"
awk -F '\t' '$1 == "width" { printf "%s\t%s\n", $2, $3 }' \
    "$work/entries" | sort > "$work/allowed"

# Join measured and allowed counts per file; report both directions.
awk -F '\t' '
    FILENAME ~ /allowed$/ { allowed[$1] = $2; next }
    { measured[$1] = $2 }
    END {
        for (f in measured) {
            if (!(f in allowed))
                printf "%s: %d lines over 80 columns\n", f, measured[f]
            else if (measured[f] > allowed[f])
                printf "%s: %d lines over 80 columns, baseline %d\n",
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
' "$work/allowed" "$work/measured" | sort > "$work/width"

failed=0
for report in malformed duplicates missing width braces; do
    test -s "$work/$report" || continue
    failed=1
    case "$report" in
        malformed) echo "# malformed baseline lines:" ;;
        duplicates) echo "# duplicate baseline entries:" ;;
        missing) echo "# baseline entries for files that are gone:" ;;
        width) echo "# line width (80 columns):" ;;
        braces) echo "# K&R brace placement:" ;;
    esac
    sed 's/^/#   /' "$work/$report"
done
if test "$failed" = 1; then
    echo "not ok 1 - C layout"
    exit 0
fi
echo "ok 1 - C layout"
