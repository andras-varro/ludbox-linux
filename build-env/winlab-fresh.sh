#!/bin/bash
# winlab-fresh.sh — refuse a Wine Cellar component that was not built from this release's Wine Cellar sources.
#   winlab-fresh.sh <winlab-dir> [<commit>]     run in (or with GIT_DIR pointing at) the checkout being released
# build-release.sh calls it before it passes --winlab to release.sh. The component is built outside the container by
# windows_apps/build-component.sh, which writes the source commit it was built from to winlab.commit beside winlab.id
# ("<sha>", or "<sha>-dirty" when windows_apps/ had uncommitted changes). This passes when the files that build
# consumes (windows_apps/ except its README) are identical at that commit and at <commit> (default HEAD).
# Exit 0 fresh, 1 stale or unjudgeable (the message names both commits and the rebuild command), 2 usage.
set -u
dir="${1:-}"; cur="${2:-HEAD}"
[ -n "$dir" ] || { echo "usage: winlab-fresh.sh <winlab-dir> [<commit>]" >&2; exit 2; }
rebuild="rebuild it with windows_apps/build-component.sh --out <dir> (about 43 minutes) and copy it into the arca-out volume as winlab/"
cursha="$(git rev-parse --verify -q "$cur^{commit}")" || { echo "winlab-fresh: no such commit: $cur" >&2; exit 2; }
if [ ! -s "$dir/winlab.commit" ]; then
    echo "REFUSED: the Wine Cellar component in $dir has no winlab.commit (built before the source commit was recorded), so it cannot be matched with release commit $cursha; $rebuild" >&2
    exit 1
fi
rec="$(head -n 1 "$dir/winlab.commit" | tr -d '\r\n')"
case "$rec" in
    *-dirty) echo "REFUSED: the Wine Cellar component in $dir was built from $rec, uncommitted windows_apps/ changes, so it matches no commit (release commit $cursha); $rebuild" >&2; exit 1 ;;
esac
if ! git rev-parse --verify -q "$rec^{commit}" >/dev/null 2>&1; then
    echo "REFUSED: the Wine Cellar component was built from commit $rec, which is not in the checkout being released ($cursha); $rebuild" >&2
    exit 1
fi
if git diff --quiet "$rec" "$cursha" -- windows_apps ':(exclude)windows_apps/README.md'; then
    exit 0
fi
echo "REFUSED: the Wine Cellar component was built from commit $rec, but windows_apps/ differs at the commit being released ($cursha); $rebuild" >&2
exit 1
