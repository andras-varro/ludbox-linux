#!/bin/bash
# Host test for device-files/arca-update with fakes for the fetcher, the signature tool, the
# backup engine and reboot. Negative controls: a refused signature must unpack nothing and
# install nothing; a failed md5 must install nothing; a second concurrent run is refused.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
T=$(mktemp -d /tmp/arca-update-test.XXXXXX); trap 'rm -rf "$T"' EXIT
fail=0; pass=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass+1)); else echo "FAIL $2"; fail=$((fail+1)); fi; }
mkdir -p "$T/srv" "$T/inst" "$T/bin"
# asset
A="$T/a"; mkdir -p "$A/root/opt/x" "$A/update"; echo new > "$A/root/opt/x/file"
printf 'install\tbase\t0644\t/opt/x/file\t-\twhy\n' > "$A/update/plan"
cat > "$A/update/executor.sh" <<'EX'
T=$(printf '	'); while IFS="$T" read -r k m t s; do [ -f "$ARCA_PROVISION_ROOT$t" ] && echo "installed $t"; done < "$1"; exit 0
EX
( cd "$A" && md5sum root/opt/x/file update/plan update/executor.sh > update/MANIFEST.md5 )
( cd "$A" && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root ); echo SIGOK > "$T/srv/ludbox-update-rw20.tar.gz.sig"
# fakes
cat > "$T/bin/fetch" <<EX
#!/bin/sh
[ -f "$T/srv/\${1##*/}" ] || { printf "arca_fetch: GET\narca_fetch: http status 404\n" >&2; exit 1; }
cp "$T/srv/\${1##*/}" "\$2"
EX
cat > "$T/bin/sig" <<EX
#!/bin/sh
grep -q SIGOK "\$4"
EX
# The fake prints the real `arca-backup items` shape (item/note lines, space-separated)
# and records which ids `export` was handed.
cat > "$T/bin/backup" <<EX
#!/bin/sh
case "\$1" in
  items) printf 'item wifi unit=yes secret=yes reboot=no Wi-Fi\nnote wifi a note\nitem touch unit=yes secret=no reboot=no Touch\n' ;;
  export) shift 2; echo "\$*" > "$T/exported" ;;
esac
EX
printf '#!/bin/sh\ntouch "%s/rebooted"\n' "$T" > "$T/bin/reboot"
# The units' BusyBox tar has no -z (measured on both boards); this shim refuses it the same way,
# so a `tar -xzf` in the subject fails here as it would on a device.
REAL_TAR=$(command -v tar)
cat > "$T/bin/tar" <<EX
#!/bin/sh
for a in "\$@"; do case "\$a" in --*) ;; -*z*) echo "tar: invalid option -- 'z'" >&2; exit 1 ;; esac; done
exec "$REAL_TAR" "\$@"
EX
# arca-update's `sync` is global: under WSL it blocks on the /mnt/c 9p mount, so the shim makes it a no-op here.
printf '#!/bin/sh\nexit 0\n' > "$T/bin/sync"
chmod +x "$T/bin/"*
printf 'UPDATE_REPO=o/r\nUPDATE_ASSET_STEM=ludbox-update\nUPDATE_BOARD=rw20\n' > "$T/conf"
run() { PATH="$T/bin:$PATH" ARCA_UPDATE_CONF="$T/conf" ARCA_UPDATE_STATE_DIR="$T/st" ARCA_UPDATE_WORK="$T/w" ARCA_UPDATE_ROOT="$T/inst" \
  ARCA_UPDATE_FETCH="$T/bin/fetch" ARCA_UPDATE_SIGTOOL="$T/bin/sig" ARCA_UPDATE_PUBKEY=/dev/null ARCA_UPDATE_BACKUP="$T/bin/backup" \
  ARCA_UPDATE_REBOOT="$T/bin/reboot" ARCA_UPDATE_APPLIED="$T/applied" sh "${ARCA_UPDATE_SH:-$ROOT/device-files/arca-update}" "$@"; }
run check | grep -q 'available=yes'; ok $? "check: available before applying"
run run >/dev/null 2>&1; ok $? "run succeeds"
[ "$(cat "$T/inst/opt/x/file" 2>/dev/null)" = new ]; ok $? "overlay file installed"
[ "$(cat "$T/exported" 2>/dev/null)" = "wifi touch" ]; ok $? "backup exported every item id, and only ids"
[ -f "$T/rebooted" ]; ok $? "rebooted"
run status | grep -q 'state=rebooting'; ok $? "status says rebooting"
run check | grep -q 'available=no'; ok $? "check: nothing available after applying"
# negative: bad signature
rm -rf "$T/inst" "$T/rebooted" "$T/st" "$T/applied"; mkdir -p "$T/inst"; echo BAD > "$T/srv/ludbox-update-rw20.tar.gz.sig"
if run run >/dev/null 2>&1; then ok 1 "bad signature: run fails"; else ok 0 "bad signature: run fails"; fi
[ ! -e "$T/inst/opt/x/file" ] && [ ! -e "$T/rebooted" ] && [ ! -d "$T/w/stage/update" ]; ok $? "bad signature: nothing unpacked, installed or rebooted"
run status | grep -q 'state=failed'; ok $? "bad signature: status failed"
# negative: md5 mismatch
echo SIGOK > "$T/srv/ludbox-update-rw20.tar.gz.sig"; echo tampered > "$A/root/opt/x/file"
( cd "$A" && tar -czf "$T/srv/ludbox-update-rw20.tar.gz" update root )
if run run >/dev/null 2>&1; then ok 1 "md5 mismatch: run fails"; else ok 0 "md5 mismatch: run fails"; fi
[ ! -e "$T/inst/opt/x/file" ]; ok $? "md5 mismatch: nothing installed"
# negative: the release has no asset for this board (404, two lines of fetcher stderr)
mv "$T/srv/ludbox-update-rw20.tar.gz.sig" "$T/sig.away"
run check >/dev/null 2>&1
run status | grep -qx 'message=the latest release has no ludbox-update-rw20.tar.gz.sig (not published for this board yet)'; ok $? "404: status names the missing asset, on one line"
mv "$T/sig.away" "$T/srv/ludbox-update-rw20.tar.gz.sig"
# negative: lock held
mkdir -p "$T/st/lock"; echo $$ > "$T/st/lock/pid"
run start >/dev/null 2>&1; rc=$?; [ "$rc" -eq 4 ]; ok $? "second start while running is refused"
echo "  $pass passed, $fail failed"
if [ $fail -eq 0 ]; then echo "arca_update_test: PASS"; else echo "arca_update_test: $fail FAILED"; exit 1; fi
