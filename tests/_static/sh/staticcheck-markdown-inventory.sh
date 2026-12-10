#!/bin/sh
# Emit TAP for the repository Markdown inventory.
# Policy: tests/_static/data/markdown-inventory.txt
#
# Every Markdown file of the checkout must be listed in the inventory, so a
# new document cannot appear without a reviewed inventory change. Tracked
# files and untracked files that Git does not ignore both count: a document
# written but not yet added fails before it is committed. Every listed path
# must still exist, so a removed document also removes its line. Adding a
# line requires maintainer approval.

set -eu

echo "1..1"

src_root=$1
inventory="$src_root/tests/_static/data/markdown-inventory.txt"
top=$(git -C "$src_root" rev-parse --show-toplevel 2>/dev/null) || top=
test "$top" = "$src_root" || {
    echo 'ok 1 # SKIP Markdown inventory needs a Git checkout'
    exit 0
}
test -f "$inventory" || {
    echo "not ok 1 - Markdown inventory missing: $inventory"
    exit 0
}

work=$(mktemp -d "${TMPDIR:-/tmp}/staticcheck-markdown.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

LC_ALL=C
export LC_ALL

# The same pathspec selects tracked and untracked candidates. Paths staged
# for deletion but still in the index do not count as present.
set -- ':(icase)*.md' ':(icase)*.markdown'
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

grep -v '^#' "$inventory" | grep -v '^$' > "$work/raw" || :
sort "$work/raw" > "$work/listed"
sort -u "$work/raw" > "$work/unique"

comm -23 "$work/present" "$work/unique" > "$work/unlisted"
comm -13 "$work/present" "$work/unique" > "$work/stale"
uniq -d "$work/listed" > "$work/duplicates"

if test -s "$work/unlisted" || test -s "$work/stale" ||
        test -s "$work/duplicates"; then
    test ! -s "$work/unlisted" || {
        echo "# Markdown files outside the inventory; adding a document"
        echo "# requires maintainer approval:"
        sed 's/^/#   /' "$work/unlisted"
    }
    test ! -s "$work/stale" || {
        echo "# inventory entries whose file is gone; delete them:"
        sed 's/^/#   /' "$work/stale"
    }
    test ! -s "$work/duplicates" || {
        sed 's/^/# duplicate inventory entry: /' "$work/duplicates"
    }
    echo "not ok 1 - Markdown inventory"
    exit 0
fi
echo "ok 1 - Markdown inventory"
