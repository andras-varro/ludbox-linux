#!/bin/bash
#
# license_patches_test.sh - every Wine Cellar patch and every DLL rebuilt from Wine source has a row in LICENSE.md.
# A patch is a name in one of the four *_PATCHES arrays of windows_apps/pins.sh, or a windows_apps/*.patch on disk.
# A patch is covered when it matches a backticked pattern in the first column of a LICENSE.md table row that names
# windows_apps/ (the leading windows_apps/ stripped; a shell glob). A DLL in PE_DLLS is covered when the literal
# <name>.dll appears somewhere in LICENSE.md.
# Host-only, no device. Run from the repo root in WSL: ./tests/license_patches_test.sh
# LICENSE_TEST_ROOT=<dir> audits another tree laid out the same way (the negative control uses a copy).
# shellcheck disable=SC2016,SC2034
set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "${LICENSE_TEST_ROOT:-$SCRIPT_DIR/..}" && pwd)"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()  { pass=$((pass+1)); echo "  PASS  $*"; }
bad() { fail=$((fail+1)); echo "  FAIL  $*"; }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# audit ROOT: one line per item, "OK patch|dll <name>" or "MISSING patch|dll <name>". A subshell, so the
# arrays pins.sh defines do not leak into this script.
audit() (
    shopt -s nullglob
    root=$1
    lic="$root/LICENSE.md"
    SRC="$root/windows_apps"
    # Sourcing pins.sh only assigns variables (it has no command substitutions or functions).
    # shellcheck source=/dev/null
    . "$root/windows_apps/pins.sh"

    pats=()
    while IFS= read -r col; do
        while IFS= read -r p; do
            p=${p#\`}; p=${p%\`}; p=${p#windows_apps/}
            pats+=("$p")
        done < <(printf '%s\n' "$col" | grep -o '`[^`]*`')
    done < <(awk -F'|' '/^\|/ && index($2, "windows_apps/") > 0 {print $2}' "$lic")

    names=()
    for a in BOX86_PATCHES WINE_PATCHES WIN32U_PATCHES NINE_PATCHES; do
        declare -n arr=$a
        for p in "${arr[@]}"; do names+=("${p##*/}"); done
    done
    for f in "$root"/windows_apps/*.patch; do names+=("${f##*/}"); done

    for n in "${names[@]}"; do
        hit=0
        # shellcheck disable=SC2053
        for p in "${pats[@]}"; do
            if [[ $n == $p ]]; then hit=1; break; fi
        done
        if [ "$hit" = 1 ]; then echo "OK patch $n"; else echo "MISSING patch $n"; fi
    done
    for d in "${PE_DLLS[@]}"; do
        if grep -qF "$d.dll" "$lic"; then echo "OK dll $d"; else echo "MISSING dll $d"; fi
    done
)

# The tree itself.
out=$(audit "$ROOT")
echo "audited $ROOT"
check "pins.sh patch arrays and PE_DLLS were read" 'grep -q "^OK patch\|^MISSING patch" <<<"$out" && grep -q "^OK dll\|^MISSING dll" <<<"$out"'
check "every patch and rebuilt DLL has a LICENSE.md row ($(grep -c ' patch ' <<<"$out") patches, $(grep -c ' dll ' <<<"$out") DLLs)" '! grep -q "^MISSING" <<<"$out"'
grep '^MISSING' <<<"$out" | sed 's/^/        /'

# Negative control: a copy with two fakes appended to the lists must report both as missing.
CTL=$T/control
mkdir -p "$CTL/windows_apps"
cp "$ROOT/windows_apps/pins.sh" "$CTL/windows_apps/pins.sh"
cp "$ROOT/LICENSE.md" "$CTL/LICENSE.md"
printf '%s\n' 'WINE_PATCHES+=("$SRC/wine-zz-fake.patch")' 'PE_DLLS+=(zzfake)' >> "$CTL/windows_apps/pins.sh"
ctl=$(audit "$CTL")
check "negative control: fake patch wine-zz-fake.patch is reported missing" 'grep -qxF "MISSING patch wine-zz-fake.patch" <<<"$ctl"'
check "negative control: fake DLL zzfake is reported missing" 'grep -qxF "MISSING dll zzfake" <<<"$ctl"'

echo "license_patches_test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
