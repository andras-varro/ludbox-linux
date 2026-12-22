#!/bin/bash
#
# profile_gate_test.sh: every profile-owned path is built with the profile resolver (arca_p*_path) and no shared path is.
# Source-text check, so it cannot see a path built some other way: the list is native_apps/common/profile_items.h
# and tests/profile_paths_test.c covers the resolver itself.  Host-only, no device.
# ARCA_PROFILE_GATE_ROOT points the check at another tree (the negative control uses a sabotaged copy).
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT="${ARCA_PROFILE_GATE_ROOT:-$(cd "$SCRIPT_DIR/.." && pwd)}"
pass=0; fail=0
ok()  { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); printf 'FAIL: %s\n' "$1"; }

ACCT='arca_(data|config|launcher)_path\('
PROF='arca_p(data|config|launcher)_path\('

# Files whose every user path is profile-owned: no account helper may appear in them.
strict="native_apps/common/customization.h native_apps/common/hidden_apps.h native_apps/jellyfin/jf_app.h
native_apps/jellyfin/jf_queue_store.h native_apps/jfvideo/jv_app.h native_apps/retro/retro_menu.c
native_apps/app_launcher/app_launcher.c native_apps/control_panel/apps_page.c native_apps/control_panel/cp_page.h
vnc_client/config.h"
for f in $strict; do
    if [ ! -f "$ROOT/$f" ]; then bad "$f missing"; continue; fi
    if grep -vE '^\s*(/?\*|//)' "$ROOT/$f" | grep -qE "$ACCT"; then bad "$f builds a profile-owned path with an account helper"; else ok; fi
    if grep -qE "$PROF" "$ROOT/$f"; then ok; else bad "$f uses no profile helper"; fi
done

# Mixed files: a pattern that must use the profile helper, and one that must stay on the account helper.
need()    { if grep -E "$2" "$ROOT/$1" | grep -qE "$3"; then ok; else bad "$1: '$2' must use $3"; fi; }
forbid()  { if grep -E "$2" "$ROOT/$1" | grep -qE "$3"; then bad "$1: '$2' must not use $3"; else ok; fi; }
need   native_apps/frame/frame.c 'SESSION_PATH +arca' "$PROF"
need   native_apps/frame/frame.c 'LIB_DIR +arca' "arca_data_path"
need   native_apps/retro/retro_main.c '"/(saves|options|retro.cfg)"' 'PDATA_SUB'
need   native_apps/retro/retro_main.c 'define PDATA_SUB' "$PROF"
need   native_apps/retro/retro_main.c 'define DATA_SUB' 'arca_data_path'
forbid native_apps/retro/retro_main.c '"/system"' 'PDATA_SUB'
need   native_apps/retro/retro_main.c '"/system"' '(^|[^P])DATA_SUB'
need   native_apps/retro_picker/retro_picker.c 'g_pdata, sizeof g_pdata, "%s", arca' "$PROF"
need   native_apps/retro_picker/retro_picker.c 'g_data, sizeof g_data, "%s", arca' "arca_data_path"
need   native_apps/retro_picker/retro_picker.c 'list_path\(char' 'g_pdata'
need   native_apps/retro_picker/retro_picker.c 'SHORTCUT_APPS_DIR +arca' "$PROF"
need   vnc_client/vnc_client.c 'arca_mkdirs' "$PROF"
need   scummvm-arca/backend-files/arca.cpp 'kSavePath, sizeof kSavePath, "%s", arca' "$PROF"
need   scummvm-arca/backend-files/arca.cpp 'snprintf\(ini, ' 'arca_config_path'
forbid scummvm-arca/backend-files/arca.cpp 'snprintf\(ini, ' "$PROF"
# Shared data stays on the account: scores (and everything that writes them) must not follow a profile.
forbid native_apps/common/highscore.h 'HS_DATA_DIR' "arca_p(data|config|launcher)_path"
need   native_apps/common/highscore.h 'define HS_DATA_DIR' "arca_data_path"
if grep -qE "$PROF" "$ROOT/native_apps/common/highscore.h"; then bad "highscore.h uses a profile helper"; else ok; fi
if grep -qE "$PROF" "$ROOT/native_apps/common/config.c"; then bad "config.c (system settings) uses a profile helper"; else ok; fi

printf 'profile_gate_test: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]
