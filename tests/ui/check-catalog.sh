#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Fails when a text of the sources has no German translation, when one is marked as uncertain (fuzzy), or when texts
# are written where Messages.sh does not look or without the translation domain.
#   check-catalog.sh <source directory>
set -e
src=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export LC_ALL=C.UTF-8
bad=0
cd "$src/qml"

XGETTEXT="xgettext -C --from-code=UTF-8 --kde -ci18n -ki18n:1 -ki18nc:1c,2 -ki18np:1,2 -ki18ncp:1c,2,3" podir=$tmp sh Messages.sh 2>"$tmp/log" || { cat "$tmp/log"; exit 1; }
grep '^#: ' "$tmp/teleling.pot" | tr ' ' '\n' | sed -n 's/:[0-9]*$//p' | sort -u >"$tmp/read"
grep -rlE 'i18n(n?c?p?)\(' . ../src --include='*.qml' --include='*.js' --include='*.cpp' --include='*.h' | sed 's|^\./||' | sort -u >"$tmp/used"
if ! test -s "$tmp/read" || comm -13 "$tmp/read" "$tmp/used" | grep .; then
    echo "^ texts in these files are not extracted (qml/Messages.sh)"
    bad=1
fi
for dir in $(sed -n 's|^\(\.\./src/[^/]*\)/.*|\1|p' "$tmp/used" | sort -u); do
    if ! grep -q 'TRANSLATION_DOMAIN="teleling"' "$dir/CMakeLists.txt"; then
        echo "$dir: no TRANSLATION_DOMAIN"
        bad=1
    fi
done

for po in po/*/teleling.po; do
    msgfmt -c -o /dev/null "$po" || bad=1
    msgmerge -q --no-fuzzy-matching "$po" "$tmp/teleling.pot" -o "$tmp/new.po"
    msgattrib --untranslated --no-obsolete "$tmp/new.po" >"$tmp/missing"
    msgattrib --only-fuzzy --no-obsolete "$po" >"$tmp/fuzzy"
    for what in missing fuzzy; do
        # Without the first block, the header
        if sed '1,/^$/d' "$tmp/$what" | grep '^#: \|^msg\|^"'; then
            echo "^ $what in $po"
            bad=1
        fi
    done
done
exit $bad
