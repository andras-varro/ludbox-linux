#!/bin/bash
#
# arca_payload_test.sh - lib/arca-payload.sh's arca_update_target_ok, and the proof that its rule is the one
# device-files/arca-update's trial_prepare applies. They are one rule in two languages (the device script cannot
# source the library), so a pattern changed in one and not the other makes the release builder produce an asset
# the device refuses, or accept one it should not. Host-only, no root, no device.
#
#   ./tests/arca_payload_test.sh            (from the repo root; in WSL on a Windows host)
#
# PAYLOAD_LIB=<path> and ARCA_UPDATE_SCRIPT=<path> grade other copies (the sabotage runs use them).

REPO_DIR="$(cd "$(dirname "$0")/.." && pwd)"
LIB="${PAYLOAD_LIB:-$REPO_DIR/lib/arca-payload.sh}"
UPD="${ARCA_UPDATE_SCRIPT:-$REPO_DIR/device-files/arca-update}"
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "  pass  $1"; }
bad() { FAIL=$((FAIL + 1)); echo "  FAIL  $1"; }
# shellcheck source=/dev/null
. "$LIB" || { echo "cannot source $LIB"; exit 2; }

echo "A. arca_update_target_ok on sample paths"
for p in /usr/lib/x /opt/arca/retro/ppsspp/compat.ini /opt/arca/retro/ppsspp/flash0/font/f.pgf /opt/arca/retro/cores/x /opt/arca/retro/systems/x.sys /etc/os-release /opt/games/g; do
    if arca_update_target_ok "$p"; then ok "A1 accepts $p"; else bad "A1 refused $p"; fi
done
for p in usr/lib/x /a/../b /a/.. /../a /home/root/data /home/root/data/roms/x /home/root/data/retro/roms/x /home/root/data/retro/cores/x /home/root/data/retro/systems/x.sys /opt/arca/retro/system/x /opt/arca/retro/games/x/g.rom /home/root/log /home/root/log/x; do
    if ! arca_update_target_ok "$p"; then ok "A2 refuses $p"; else bad "A2 accepted $p"; fi
done

echo ""
echo "B. the case patterns of trial_prepare and arca_update_target_ok are the same list"
pat_lib=$(awk '/^arca_update_target_ok\(\) \{/ {f=1} f && /^}/ {exit} f' "$LIB" | sed -n 's/^ *\([^ ()]*\))\( .*\)\{0,1\}$/\1/p')
pat_upd=$(awk '/trial_targets \| LC_ALL=C sort -u/ {f=1} f && /done < "\$TRIAL\/targets.list"/ {exit} f' "$UPD" | sed -n 's/^ *\([^ ()]*\))\( .*\)\{0,1\}$/\1/p')
echo "   lib: $(printf '%s\n' "$pat_lib" | tr '\n' ' ')"
if [ "$(printf '%s\n' "$pat_lib" | grep -c .)" -eq 4 ]; then ok "B0 (floor) four patterns read out of the library"; else bad "B0 library patterns: $(printf '%s\n' "$pat_lib" | grep -c .) (extraction broken?)"; fi
if [ "$(printf '%s\n' "$pat_upd" | grep -c .)" -eq 4 ]; then ok "B0b (floor) four patterns read out of arca-update"; else bad "B0b arca-update patterns: $(printf '%s\n' "$pat_upd" | grep -c .) (extraction broken?)"; fi
if [ "$pat_lib" = "$pat_upd" ]; then ok "B1 the two lists are equal, in order"; else bad "B1 the lists differ: lib=[$pat_lib] update=[$pat_upd]"; fi


echo ""
echo "C. arca_payload_check judges the content against the build script's GPU_CORES / GPU_SYSTEMS"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf '%s\n' 'GPU_CORES="mupen64plus-next flycast"' 'GPU_SYSTEMS="n64.sys dreamcast.sys"' > "$T/build.sh"
printf 'gpu\trpi4\tg.tar\t%s\tusr/lib,usr/share/doc/arca-licenses/gpu,opt/arca/retro/cores,opt/arca/retro/systems\tusr/lib/libx\\.so,opt/arca/retro/systems/[^/]*\\.sys\tx\n' "$T/build.sh" > "$T/table"
# mkpay TAR MEMBER...: a payload tar holding the base files plus the named cores/systems
mkpay() {
    local tar="$1" m; shift
    rm -rf "$T/r"; mkdir -p "$T/r/usr/lib" "$T/r/usr/share/doc/arca-licenses/gpu" "$T/r/opt/arca/retro/cores" "$T/r/opt/arca/retro/systems"
    : > "$T/r/usr/lib/libx.so"; : > "$T/r/usr/share/doc/arca-licenses/gpu/l"
    for m in "$@"; do case "$m" in n64.sys) echo core=mupen64plus_next_libretro.so > "$T/r/opt/arca/retro/systems/$m" ;; *.sys) echo core=flycast_libretro.so > "$T/r/opt/arca/retro/systems/$m" ;; *) : > "$T/r/opt/arca/retro/cores/$m" ;; esac; done
    (cd "$T/r" && tar -cf "$tar" -- *)
}
export ARCA_PAYLOAD_TABLE="$T/table"
mkpay "$T/full.tar" n64.sys dreamcast.sys mupen64plus_next_libretro.so flycast_libretro.so
if why=$(arca_payload_check gpu "$T/full.tar" 2>&1); then ok "C1 (control) a payload with every named core and system passes"; else bad "C1 refused: $why"; fi
mkpay "$T/nofly.tar" n64.sys dreamcast.sys mupen64plus_next_libretro.so
why=$(arca_payload_check gpu "$T/nofly.tar" 2>&1); rc=$?
if [ "$rc" -ne 0 ] && grep -q 'flycast_libretro.so' <<<"$why"; then ok "C2 a payload without the flycast core is refused, naming it"; else bad "C2 rc=$rc: $why"; fi
mkpay "$T/nodc.tar" n64.sys mupen64plus_next_libretro.so flycast_libretro.so
why=$(arca_payload_check gpu "$T/nodc.tar" 2>&1); rc=$?
if [ "$rc" -ne 0 ] && grep -q 'dreamcast.sys' <<<"$why"; then ok "C3 a payload without dreamcast.sys is refused, naming it"; else bad "C3 rc=$rc: $why"; fi
mkpay "$T/nomup.tar" n64.sys dreamcast.sys flycast_libretro.so
why=$(arca_payload_check gpu "$T/nomup.tar" 2>&1); rc=$?
if [ "$rc" -ne 0 ] && grep -q 'mupen64plus_next_libretro.so' <<<"$why"; then ok "C4 the first-listed core is checked as well"; else bad "C4 rc=$rc: $why"; fi
printf 'gpu\trpi4\tg.tar\t%s\tusr/lib,usr/share/doc/arca-licenses/gpu,opt/arca/retro/cores,opt/arca/retro/systems\tusr/lib/libx\\.so,opt/arca/retro/systems/[^/]*\\.sys\tx\n' "$T/absent.sh" > "$T/table2"
if ARCA_PAYLOAD_TABLE="$T/table2" arca_payload_check gpu "$T/nofly.tar" >/dev/null 2>&1; then ok "C5 a build script that is not in this tree adds no content rule (the fixture trees of the other tests)"; else bad "C5 refused without a script"; fi
unset ARCA_PAYLOAD_TABLE
# the shipped table, against the shipped build script, on a tar shaped like the one of 2026-12-06 (N64 only)
printf '%s\n' "$(sed -n 's/^GPU_SYSTEMS="\(.*\)"$/\1/p' "$REPO_DIR/rootfs/board/rpi4/build-gpu.sh")" > "$T/sys.txt"
if grep -qw dreamcast.sys "$T/sys.txt" && grep -qw n64.sys "$T/sys.txt"; then ok "C6 (floor) the shipped build script names n64.sys and dreamcast.sys"; else bad "C6 GPU_SYSTEMS read as: $(cat "$T/sys.txt")"; fi

echo ""
echo "D. arca_payload_push streams an installed payload to a unit (ssh stubbed: it extracts into a directory)"
mkdir -p "$T/bin" "$T/unit"
printf '#!/bin/sh\nshift\nexec tar -x -C "%s" -f -\n' "$T/unit" > "$T/bin/ssh"; chmod +x "$T/bin/ssh"
export ARCA_PAYLOAD_TABLE="$T/table"
mkpay "$T/p.tar" n64.sys dreamcast.sys mupen64plus_next_libretro.so flycast_libretro.so
n=$(PATH="$T/bin:$PATH" arca_payload_push "$T/p.tar" root@unit 2>&1); rc=$?
if [ "$rc" -eq 0 ] && [ "$n" = 6 ] && [ -f "$T/unit/opt/arca/retro/cores/flycast_libretro.so" ] && [ -f "$T/unit/opt/arca/retro/systems/dreamcast.sys" ]; then ok "D1 the core and system land under /opt/arca/retro of the unit, six files counted"; else bad "D1 rc=$rc n=$n: $(find "$T/unit" -type f | tr '\n' ' ')"; fi
n=$(PATH="$T/bin:$PATH" arca_payload_push "$T/p.tar" root@unit 2>&1); rc=$?
if [ "$rc" -eq 0 ]; then ok "D2 a second push over the files it left updates them (a re-deploy)"; else bad "D2 rc=$rc: $n"; fi
printf '#!/bin/sh\ncat >/dev/null\nexit 1\n' > "$T/bin/ssh"
n=$(PATH="$T/bin:$PATH" arca_payload_push "$T/p.tar" root@unit 2>&1); rc=$?
if [ "$rc" -ne 0 ]; then ok "D3 (control) a failing ssh fails the push"; else bad "D3 push reported success"; fi
unset ARCA_PAYLOAD_TABLE

echo ""
echo "E. a caller with nullglob set (retro/build-and-deploy.sh) gets the same verdict: the directory words hold \\. and must not glob"
printf 'gpu\trpi4\tg.tar\t%s\tusr/share/drirc.d,usr/share/doc/arca-licenses/gpu\tusr/share/drirc\\.d/c\n' "$T/absent.sh" > "$T/table3"
rm -rf "$T/e"; mkdir -p "$T/e/usr/share/drirc.d" "$T/e/usr/share/doc/arca-licenses/gpu"; : > "$T/e/usr/share/drirc.d/c"; : > "$T/e/usr/share/doc/arca-licenses/gpu/l"
(cd "$T/e" && tar -cf "$T/e.tar" -- usr)   # carries the bare directory entries usr/share/drirc.d/ and the rest
if why=$(shopt -s nullglob; ARCA_PAYLOAD_TABLE="$T/table3" arca_payload_check gpu "$T/e.tar" 2>&1); then ok "E1 a payload with a bare drirc.d directory entry passes under nullglob"; else bad "E1 refused under nullglob: $why"; fi
if why=$(ARCA_PAYLOAD_TABLE="$T/table3" arca_payload_check gpu "$T/e.tar" 2>&1); then ok "E2 (control) and without it"; else bad "E2 refused: $why"; fi
echo ""
echo "  $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
