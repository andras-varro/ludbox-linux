#!/usr/bin/env bash
# tests/arca_backup_test.sh - host regression for device-files/arca-backup, the selectable backup engine.
#
# Runs the real script under dash (the nearest thing here to BusyBox ash) against a fake root
# (ARCA_ROOT) in a temp dir. Needs GNU tar and gzip; no device, no root. Run it in WSL.
#
# ARCA_BACKUP=<path> points the test at another engine; a missing one must FAIL every check, which is
# how the test was first seen to fail. Cannot see: BusyBox tar's own output format (the link check
# reads `tar tv`, whose name column BusyBox shares with GNU by measurement of the format only).

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENGINE="${ARCA_BACKUP:-$HERE/device-files/arca-backup}"
export ARCA_BACKUP_DIRECT=1   # the test runs as an ordinary user: system writes go straight into the fake root unless a case says 0
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); echo "  ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "  FAIL $1"; }
check() { # check <label> <expected> <actual>
  if [ "$2" = "$3" ]; then ok "$1"; else bad "$1"; printf '       want: %s\n       got:  %s\n' "$2" "$3"; fi
}

suite() {
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
R="$W/root"
mkdir -p "$R/tmp" mkdir -p "$R/opt/arca/backup.d" "$R/etc" "$R/home/root/data/ssh" "$R/home/root/.ssh" "$R/opt/games" "$W/tmp"
item() { printf 'name=%s\npaths=%s\nunit=%s\nsecret=%s\nreboot=%s\n' "$2" "$3" "$4" "$5" "$6" > "$R/opt/arca/backup.d/$1.item"; }
item scores "High scores" "home/root/data/*.hig" no no no
item hostname "Host name" "etc/hostname etc/hosts" yes no yes
item ssh "SSH keys" "home/root/.ssh home/root/data/ssh" yes yes yes
item pics "Pictures" "home/root/data/pictures" no no no
printf 'default=no\n' >> "$R/opt/arca/backup.d/pics.item"
item docs "Docs" "home/root/data/docs" no no no
printf 'default=yes\n' >> "$R/opt/arca/backup.d/docs.item"
echo myhost > "$R/etc/hostname"
printf 'VERSION_ID=1.2\n' > "$R/etc/os-release"
echo hosts > "$R/etc/hosts"
echo 100 > "$R/home/root/data/snake.hig"
echo 200 > "$R/home/root/data/tetris.hig"
echo nested > "$R/home/root/data/ssh/key"
echo auth > "$R/home/root/.ssh/authorized_keys"
echo unrelated > "$R/etc/unrelated"
mkdir -p "$R/home/root/data/pictures"; echo jpg > "$R/home/root/data/pictures/a.jpg"

run() { PATH="${SHIM:+$SHIM:}$PATH" ARCA_BACKUP_DIRECT=1 ARCA_ROOT="$R" TMPDIR="$W/tmp" dash "$ENGINE" "$@" 2>&1; }

echo "== items"
check "items sorted, flags and names" "item docs unit=no secret=no reboot=no Docs
item hostname unit=yes secret=no reboot=yes Host name
item pics unit=no secret=no reboot=no default=no Pictures
item scores unit=no secret=no reboot=no High scores
item ssh unit=yes secret=yes reboot=yes SSH keys" "$(run items)"
item noted "Noted games" "home/root/data/games" no no no
printf 'note=Only games in this folder are backed up.\n' >> "$R/opt/arca/backup.d/noted.item"
check "note= prints a note line right after that item's line" "item noted unit=no secret=no reboot=no Noted games
note noted Only games in this folder are backed up." "$(run items | grep -A1 '^item noted')"
check "an item without note= gets no note line" "1" "$(run items | grep -c '^note ')"
rm -f "$R/opt/arca/backup.d/noted.item"
OUTP=$(run export "$W/stick/ludbox-backup" pics)
ARCP=${OUTP#exported }
check "default=no item exports like any other" "home/root/data/pictures/a.jpg " "$(tar -tzf "$ARCP" 2> /dev/null | grep jpg | tr '\n' ' ')"
check "contents keeps default=no on the item line" "item pics unit=no secret=no reboot=no default=no Pictures" "$(run contents "$ARCP" | grep '^item')"
echo "== overlapping items"
mkdir -p "$R/home/root/data/roms/nes"; echo rom > "$R/home/root/data/roms/nes/g.nes"; echo opt > "$R/home/root/data/roms/nes/g.nes.opt"
item roms "Games" "home/root/data/roms" no no no
item romopts "Game options" "home/root/data/roms/*/*.opt" no no no
OUTO=$(run export "$W/stick/ludbox-backup" roms romopts)
ARCO=${OUTO#exported }
check "a path in two selected items is archived once" "1" "$(tar -tzf "$ARCO" 2> /dev/null | grep -c 'g\.nes\.opt$')"
rm -f "$R/home/root/data/roms/nes/g.nes" "$R/home/root/data/roms/nes/g.nes.opt"
check "importing both overlapping items restores the files" "imported roms
imported romopts
done reboot=no" "$(run import "$ARCO" roms romopts)"
check "overlap import: rom and option both back" "rom opt" "$(cat "$R/home/root/data/roms/nes/g.nes") $(cat "$R/home/root/data/roms/nes/g.nes.opt")"
rm -rf "$R/home/root/data/roms"
echo "== export and contents"
SNAP=$(cd "$R" && find . | sort)
OUT=$(run export "$W/stick/ludbox-backup" scores hostname)
case "$OUT" in "exported $W/stick/ludbox-backup/ludbox-backup-myhost-"*.tar.gz) ok "export prints the path" ;; *) bad "export prints the path: $OUT" ;; esac
ARC=${OUT#exported }
members=$(tar -tzf "$ARC" 2> /dev/null | sort | tr '\n' ' ')
check "archive members" "etc/hostname etc/hosts home/root/data/snake.hig home/root/data/tetris.hig tmp/ludbox-backup.info " "$members"
check "export leaves the fake root unchanged (no stray file anywhere)" "$SNAP" "$(cd "$R" && find . | sort)"
check "export of an unknown id is refused" "error unknown item nope" "$(run export "$W/x" nope)"
D=$(tar -xzOf "$ARC" tmp/ludbox-backup.info | sed -n 's/^date=//p')
check "contents" "info host=myhost version=1.2 date=$D
item scores unit=no secret=no reboot=no High scores
item hostname unit=yes secret=no reboot=yes Host name" "$(run contents "$ARC")"
check "archives lists it" "archive $(basename "$ARC")" "$(run archives "$W/stick/ludbox-backup" | grep -Fx "archive $(basename "$ARC")")"
check "archives of a missing dir is empty, exit 0" "" "$(run archives "$W/none"; echo -n)"

echo "== archive open reads only the front"
check "export writes the info member first" "tmp/ludbox-backup.info" "$(tar -tzf "$ARC" 2> /dev/null | head -n 1)"
# A new archive with a big incompressible tail, cut to 60%: gzip fails at the cut, so only an open that
# stops after the front member can still list it. The pre-change engine puts info last and loses it.
item bulk "Bulk" "home/root/data/bulk" no no no
mkdir -p "$R/home/root/data/bulk"
head -c 3000000 /dev/urandom > "$R/home/root/data/bulk/blob"
OUTT=$(run export "$W/stickcut/ludbox-backup" bulk)
ARCT=${OUTT#exported }
SZ=$(wc -c < "$ARCT")
head -c $((SZ * 6 / 10)) "$ARCT" > "$W/cut.tar.gz"
check "info is still member 1 with a bulk tail" "tmp/ludbox-backup.info" "$(tar -tzf "$ARCT" 2> /dev/null | head -n 1)"
check "contents of a truncated new archive still lists its items" "item bulk unit=no secret=no reboot=no Bulk" "$(run contents "$W/cut.tar.gz" | grep '^item')"
# Old layout: info last (as archives already in the field are). Opens through the full-read fallback.
mkdir -p "$W/oldl/tmp"
printf 'host=oldhost\nversion=0.9\ndate=20200101-0000\nids=scores\n' > "$W/oldl/tmp/ludbox-backup.info"
(cd "$R" && tar -cf "$W/old.tar" home/root/data/snake.hig && cd "$W/oldl" && tar -rf "$W/old.tar" tmp/ludbox-backup.info)
gzip -c "$W/old.tar" > "$W/ludbox-backup-old.tar.gz"
check "old layout has info last" "tmp/ludbox-backup.info" "$(tar -tzf "$W/ludbox-backup-old.tar.gz" | tail -n 1)"
check "an old-layout archive still opens (fallback)" "info host=oldhost version=0.9 date=20200101-0000
item scores unit=no secret=no reboot=no High scores" "$(run contents "$W/ludbox-backup-old.tar.gz")"
rm -f "$R/home/root/data/snake.hig"
check "an old-layout archive still imports" "imported scores
done reboot=no" "$(run import "$W/ludbox-backup-old.tar.gz" scores)"
check "old-layout import restored the file" "100" "$(cat "$R/home/root/data/snake.hig")"
check "a non-archive is still refused" "error not a backup archive $W/cut.tar.gz.no" "$(echo junk > "$W/cut.tar.gz.no"; run contents "$W/cut.tar.gz.no")"
rm -rf "$R/home/root/data/bulk" "$R/opt/arca/backup.d/bulk.item" "$W/stickcut"

echo "== round trip into a different unit"
R_SAVE="$R"
R="$W/root2"
mkdir -p "$R/opt/arca/backup.d" "$R/etc" "$R/home/root/data"
item scores "High scores" "home/root/data/*.hig" no no no
item hostname "Host name" "etc/hostname etc/hosts" yes no yes
item ssh "SSH keys" "home/root/.ssh" yes yes yes
echo other > "$R/etc/hostname"
echo keepme > "$R/etc/unrelated"
echo old > "$R/home/root/data/old.hig"
check "import reports items and reboot" "imported scores
imported hostname
done reboot=yes" "$(run import "$ARC" scores hostname)"
check "hostname restored" "myhost" "$(cat "$R/etc/hostname")"
check "score restored" "100" "$(cat "$R/home/root/data/snake.hig")"
check "unrelated file kept" "keepme" "$(cat "$R/etc/unrelated")"
check "existing score not deleted" "old" "$(cat "$R/home/root/data/old.hig")"
rm -f "$R/home/root/data/snake.hig"
check "scores alone: reboot=no" "imported scores
done reboot=no" "$(run import "$ARC" scores)"
check "scores alone did not write hostname" "myhost" "$(cat "$R/etc/hostname")"
check "id the archive lacks is refused" "error item not in archive ssh" "$(run import "$ARC" ssh)"
check "id the unit does not declare is refused" "error unknown item bogus" "$(run import "$ARC" bogus)"
rm -f "$R/etc/hosts"
# An item declared by the importing unit narrower than the archive: only declared paths are written.
item hostname "Host name" "etc/hostname" yes no yes
run import "$ARC" hostname > /dev/null
check "undeclared member of a selected id is not written" "no" "$([ -e "$R/etc/hosts" ] && echo yes || echo no)"
R="$R_SAVE"

echo "== hostile archives (python tarfile: GNU tar strips / and .. on create)"
H="$W/hostile"
mkdir -p "$H"
cat > "$H/mk.py" <<'PY'
import io, sys, tarfile
out, kind, ids = sys.argv[1:4]
t = tarfile.open(out, "w:gz")
def f(n, d=b"x"):
    i = tarfile.TarInfo(n); i.size = len(d); t.addfile(i, io.BytesIO(d))
f("tmp/ludbox-backup.info", ("host=h\nversion=1\ndate=d\nids=%s\n" % ids).encode())
S = "home/root/data/scummvm-saves/"
if kind == "abs": f("/tmp/arca-backup-abs-probe")
if kind == "dotdot": f("../../arca-backup-dd-probe")
if kind == "inner": f(S + "../../../../tmp/arca-backup-inner-probe")
if kind == "hard":
    i = tarfile.TarInfo(S + "h"); i.type = tarfile.LNKTYPE; i.linkname = "etc/hostname"; t.addfile(i)
if kind == "sym":
    i = tarfile.TarInfo("home/root/.ssh/lnk"); i.type = tarfile.SYMTYPE; i.linkname = "/tmp"; t.addfile(i)
    f("home/root/.ssh/lnk/arca-backup-sym-probe")
if kind == "clean": f(S + "ok.000", b"saved")
t.close()
PY
item saves "Saves" "home/root/data/scummvm-saves" no no no
item ssh "SSH keys" "home/root/.ssh" yes yes yes
rm -f /tmp/arca-backup-abs-probe /tmp/arca-backup-inner-probe /tmp/arca-backup-sym-probe /tmp/arca-backup-dd-probe
before=$(cd "$R" && find . -type f | sort | xargs md5sum | md5sum)
for k in abs dotdot inner hard sym; do
  ids=saves; [ "$k" = sym ] && ids=ssh
  python3 -I "$H/mk.py" "$H/$k.tar.gz" "$k" "$ids"
  case "$(run import "$H/$k.tar.gz" "$ids" | head -n 1)" in
    "error unsafe member"*) ok "$k: archive refused" ;;
    *) bad "$k: archive refused" ;;
  esac
done
check "refused archives wrote nothing in the root" "$before" "$(cd "$R" && find . -type f | sort | xargs md5sum | md5sum)"
check "no probe file outside the root" "no" "$(find /tmp -maxdepth 1 -name "arca-backup-*-probe" | grep -q . && echo yes || echo no)"
python3 -I "$H/mk.py" "$H/clean.tar.gz" clean saves
check "clean archive without directory entries is accepted" "imported saves
done reboot=no" "$(run import "$H/clean.tar.gz" saves)"
check "its file landed" "saved" "$(cat "$R/home/root/data/scummvm-saves/ok.000" 2> /dev/null)"
check "negative control: a clean archive is accepted" "imported scores
done reboot=no" "$(run import "$ARC" scores)"
echo "== nothing large is staged in TMPDIR (it is a small tmpfs on the unit)"
# tar and gzip wrappers log any file over 512 KB found in TMPDIR before or after each call. The pre-fix
# engine stages out.tar / a.tar there, so it is seen; a streaming engine never is.
mkdir -p "$R/home/root/data/big"
head -c 2097152 /dev/urandom > "$R/home/root/data/big/blob"
item big "Big" "home/root/data/big" no no no
CAP="$W/cap"; CAPLOG="$W/cap.log"; mkdir -p "$CAP"; : > "$CAPLOG"
for t in tar gzip; do
  REAL=$(PATH="${SHIM:+$SHIM:}$PATH" command -v $t)
  # shellcheck disable=SC2016
  printf '#!/bin/sh\nchk() { find "%s" -type f -size +1024 2>/dev/null | head -n 1 >> "%s"; }\nchk\n"%s" "$@"\nrc=$?\nchk\nexit $rc\n' "$W/tmp" "$CAPLOG" "$REAL" > "$CAP/$t"
  chmod +x "$CAP/$t"
done
SHIM_SAVE="$SHIM"; SHIM="$CAP"
OUTB=$(run export "$W/stickbig/ludbox-backup" big)
ARCB=${OUTB#exported }
check "big export succeeds" "exported" "${OUTB%% *}"
check "big export staged nothing large in TMPDIR" "0" "$(grep -c . "$CAPLOG")"
cp "$R/home/root/data/big/blob" "$W/blob.orig"; rm -f "$R/home/root/data/big/blob"
check "big contents lists the item" "item big unit=no secret=no reboot=no Big" "$(run contents "$ARCB" | grep '^item')"
check "big import succeeds" "imported big
done reboot=no" "$(run import "$ARCB" big)"
check "big import restores the file byte for byte" "same" "$(cmp -s "$W/blob.orig" "$R/home/root/data/big/blob" && echo same)"
check "big contents and import staged nothing large in TMPDIR" "0" "$(grep -c . "$CAPLOG")"
check "no partial file left beside the archive" "$(basename "$ARCB")" "$(ls "$W/stickbig/ludbox-backup")"
echo "== a failing stage of the export pipe is an error and leaves no file"
rm -rf "$CAP"; mkdir -p "$CAP"
printf '#!/bin/sh\necho partial\nexit 1\n' > "$CAP/tar"; chmod +x "$CAP/tar"
check "tar failing: error" "error tar failed" "$(run export "$W/fail1/b" big)"
check "tar failing: no archive and no .part" "" "$(ls "$W/fail1/b")"
rm -f "$CAP/tar"
printf '#!/bin/sh\ncat > /dev/null\nexit 1\n' > "$CAP/gzip"; chmod +x "$CAP/gzip"
check "gzip failing: error" "error tar failed" "$(run export "$W/fail2/b" big)"
check "gzip failing: no archive and no .part" "" "$(ls "$W/fail2/b")"
SHIM="$SHIM_SAVE"
echo "== line= item: root's line of etc/shadow"
printf 'name=Root password\nline=etc/shadow:root:\nunit=yes\nsecret=yes\nreboot=no\ndefault=no\n' > "$R/opt/arca/backup.d/rootpw.item"
# shellcheck disable=SC2016
printf 'root:$6$OLD$aaaa:1:0:99999:7:::\ndaemon:*:1:0:99999:7:::\nsvc:$6$X$bbbb:1:0:99999:7:::\n' > "$R/etc/shadow"
chmod 600 "$R/etc/shadow"
check "line item prints with secret=yes default=no" "item rootpw unit=yes secret=yes reboot=no default=no Root password" "$(run items | grep '^item rootpw')"
OUTS=$(run export "$W/stickpw/b" rootpw scores)
ARCS=${OUTS#exported }
check "export carries only the staged root line, not the shadow file" "tmp/ludbox-line-rootpw" "$(tar -tzf "$ARCS" 2> /dev/null | grep -v 'ludbox-backup.info\|\.hig$')"
check "the staged line is root's, one line" "root:\$6\$OLD\$aaaa:1:0:99999:7:::" "$(tar -xzOf "$ARCS" tmp/ludbox-line-rootpw 2> /dev/null)"
check "no staged line left in the root's tmp" "" "$(find "$R/tmp" -name "ludbox-line*")"
# A link planted at the fixed staging name (another account can write the shared /tmp) must not be written through
# or archived: the line goes into a fresh file and the link's target is untouched.
echo "decoy" > "$W/decoy"
ln -s "$W/decoy" "$R/tmp/ludbox-line-rootpw"
OUTS2=$(run export "$W/stickpw/c" rootpw scores)
ARCS2=${OUTS2#exported }
check "a planted link at the staging name is not written through" "decoy" "$(cat "$W/decoy")"
check "the planted link does not change the staged line" "root:\$6\$OLD\$aaaa:1:0:99999:7:::" "$(tar -xzOf "$ARCS2" tmp/ludbox-line-rootpw 2> /dev/null)"
# shellcheck disable=SC2016
printf 'root:$6$NEW$zzzz:9:0:99999:7:::\ndaemon:*:5:0:99999:7:::\nother:$6$Y$cccc:2:0:99999:7:::\n' > "$R/etc/shadow"
chmod 640 "$R/etc/shadow"
cp "$R/etc/shadow" "$W/shadow.before"
check "import without the item selected leaves shadow untouched" "same" "$(run import "$ARCS" scores > /dev/null; cmp -s "$W/shadow.before" "$R/etc/shadow" && echo same)"
check "import of rootpw reports done" "imported rootpw
done reboot=no" "$(run import "$ARCS" rootpw)"
check "only root's line changed" "root:\$6\$OLD\$aaaa:1:0:99999:7:::
daemon:*:5:0:99999:7:::
other:\$6\$Y\$cccc:2:0:99999:7:::" "$(cat "$R/etc/shadow")"
check "shadow mode kept" "640" "$(stat -c %a "$R/etc/shadow" 2> /dev/null || stat -f %Lp "$R/etc/shadow")"
check "no temp file left beside shadow" "shadow" "$(find "$R/etc" -name "shadow*" | sed "s,.*/,,")"
printf 'daemon:*:5:0:99999:7:::\n' > "$R/etc/shadow"
run import "$ARCS" rootpw > /dev/null
check "a target without a root line gets it added, the rest kept" "daemon:*:5:0:99999:7:::
root:\$6\$OLD\$aaaa:1:0:99999:7:::" "$(cat "$R/etc/shadow")"
OUTN=$(run export "$W/stickpw/n" scores)
cp "$R/etc/shadow" "$W/shadow.before"
check "an archive without the member: import of rootpw refused (item not in it)" "error item not in archive rootpw" "$(run import "${OUTN#exported }" rootpw)"
echo "== line= item: a locked or empty root password is neither saved nor restored"
printf 'name=Root password\nline=etc/shadow:root:\nunit=yes\nsecret=yes\nreboot=no\ndefault=no\n' > "$R/opt/arca/backup.d/rootpw.item"
# shellcheck disable=SC2016
for lk in '*' '!' '!$6$OLD$aaaa' ''; do
  printf 'root:%s:1:0:99999:7:::\ndaemon:*:1:0:99999:7:::\n' "$lk" > "$R/etc/shadow"
  OUTL=$(run export "$W/stickpw/l" rootpw scores)
  ARCL=${OUTL##*exported }
  check "export skips a root line with password field '$lk' and says so" "line skipped etc/shadow locked" "$(printf '%s\n' "$OUTL" | grep '^line skipped')"
  check "export of locked '$lk' carries no root line" "" "$(tar -tzf "$ARCL" 2> /dev/null | grep ludbox-line)"
done
mkdir -p "$W/lk/tmp"; printf 'root:*:1:0:99999:7:::\n' > "$W/lk/tmp/ludbox-line-rootpw"
printf "host=h\nversion=v\ndate=d\nhome=home/root\nids=rootpw\n" > "$W/lk/tmp/ludbox-backup.info"
tar -czf "$W/lk.tar.gz" -C "$W/lk" tmp/ludbox-backup.info tmp/ludbox-line-rootpw
# shellcheck disable=SC2016
printf 'root:$6$KEEP$kkkk:1:0:99999:7:::\ndaemon:*:1:0:99999:7:::\n' > "$R/etc/shadow"
cp "$R/etc/shadow" "$W/shadow.before"
OUTR=$(run import "$W/lk.tar.gz" rootpw)
check "import of an archive carrying a locked root line leaves shadow untouched" "same" "$(cmp -s "$W/shadow.before" "$R/etc/shadow" && echo same)"
check "import of a locked root line says it skipped" "line skipped etc/shadow locked" "$(printf '%s\n' "$OUTR" | grep '^line skipped')"
rm -f "$R/opt/arca/backup.d/rootpw.item"
rm -f "$R/opt/arca/backup.d/rootpw.item"
echo "== files=yes items: copied beside the archive, never into it"
# The games item (files=yes) goes to <dir>/ludbox-files-<host>/ as plain files; the tar holds only the rest.
mkdir -p "$R/opt/games/snes"; echo rom1 > "$R/opt/games/snes/a.sfc"; echo rom2 > "$R/opt/games/b.sfc"
item games "Games" "opt/games" no no no
printf 'files=yes\n' >> "$R/opt/arca/backup.d/games.item"
FX="$W/fx/ludbox-backup"; FXF="$FX/ludbox-files-myhost"
OUTF=$(run export "$FX" games scores)
ARCF=$(printf '%s\n' "$OUTF" | sed -n 's/^exported //p')
check "files export: copy count line first" "files copied=2 unchanged=0 skipped=0" "$(printf '%s\n' "$OUTF" | grep '^files ')"
check "games files are not archive members" "0" "$(tar -tzf "$ARCF" 2> /dev/null | grep -c '^opt/games/')"
check "normal item is still an archive member" "1" "$(tar -tzf "$ARCF" 2> /dev/null | grep -c '^home/root/data/snake.hig$')"
check "games files copied beside the archive, same content" "rom1 rom2" "$(cat "$FXF/opt/games/snes/a.sfc") $(cat "$FXF/opt/games/b.sfc")"
check "info names the files folder and the file ids" "files=ludbox-files-myhost
fileids=games" "$(tar -xzOf "$ARCF" tmp/ludbox-backup.info 2> /dev/null | grep '^file')"
OUTF2=$(run export "$FX" games scores)
check "second export: nothing copied, all unchanged" "files copied=0 unchanged=2 skipped=0" "$(printf '%s\n' "$OUTF2" | grep '^files ')"
printf 'rom1 changed\n' > "$R/opt/games/snes/a.sfc"
OUTF3=$(run export "$FX" games scores)
check "one changed file: exactly one copy" "files copied=1 unchanged=1 skipped=0" "$(printf '%s\n' "$OUTF3" | grep '^files ')"
check "the changed file landed in the folder" "rom1 changed" "$(cat "$FXF/opt/games/snes/a.sfc")"
ln -s ../../etc/hostname "$R/opt/games/lnk"
OUTF4=$(run export "$FX" games scores)
check "a symlink is skipped with reason link" "skipped link opt/games/lnk" "$(printf '%s\n' "$OUTF4" | grep '^skipped ')"
check "the symlink is not in the folder" "no" "$({ [ -e "$FXF/opt/games/lnk" ] || [ -L "$FXF/opt/games/lnk" ]; } && echo yes || echo no)"
rm -f "$R/opt/games/lnk"
# FAT (test override): a name FAT refuses, and a case twin of another name.
echo x > "$R/opt/games/a:b.bin"; echo x > "$R/opt/games/X.ROM"; echo y > "$R/opt/games/x.rom"
OUTV=$(ARCA_BACKUP_FS=vfat; export ARCA_BACKUP_FS; run export "$FX" games scores)
check "vfat: a name FAT refuses is skipped" "skipped name opt/games/a:b.bin" "$(printf '%s\n' "$OUTV" | grep '^skipped name')"
check "vfat: one case twin copied, the other skipped" "1" "$(find "$FXF/opt/games" -maxdepth 1 -iname x.rom | wc -l | tr -d ' ')"
check "vfat: the case twin skipped with reason case" "1" "$(printf '%s\n' "$OUTV" | grep -c '^skipped case opt/games/[Xx]\.[Rr][Oo][Mm]$')"
check "vfat: counts" "files copied=1 unchanged=2 skipped=2" "$(printf '%s\n' "$OUTV" | grep '^files ')"
rm -f "$R/opt/games/a:b.bin" "$R/opt/games/X.ROM" "$R/opt/games/x.rom"
# Free space (test override): 1 byte free, a non-empty games file must be refused before any write.
OUTFULL=$(ARCA_BACKUP_FREE=1; export ARCA_BACKUP_FREE; run export "$W/full/ludbox-backup" games)
RCFULL=$?
check "full stick: refused with the reason" "1" "$(printf '%s\n' "$OUTFULL" | grep -c '^error the stick is full: need ')"
check "full stick: exit status nonzero" "yes" "$([ "$RCFULL" -ne 0 ] && echo yes || echo no)"
check "full stick: no archive written" "0" "$(find "$W/full/ludbox-backup" -maxdepth 1 -name '*.tar.gz' 2> /dev/null | wc -l | tr -d ' ')"
check "full stick: no game file copied" "0" "$(find "$W/full/ludbox-backup" -type f | wc -l | tr -d ' ')"
# Import restores the folder's files; a missing folder is refused before anything is written.
GSNAP=$(cd "$R" && find opt/games -type f | sort | xargs md5sum)
RT="$W/rt/ludbox-backup"
OUTRT=$(run export "$RT" games)
ARCRT=$(printf '%s\n' "$OUTRT" | sed -n 's/^exported //p')
rm -rf "$R/opt/games"
check "import of a files= item prints imported" "imported games" "$(run import "$ARCRT" games | grep '^imported')"
check "import restores the games files byte for byte" "$GSNAP" "$(cd "$R" && find opt/games -type f | sort | xargs md5sum)"
rm -rf "$R/opt/games"
mv "$RT/ludbox-files-myhost" "$RT/away"
OUTM=$(run import "$ARCRT" games); RCM=$?
check "missing folder: refused with its name" "error missing folder ludbox-files-myhost" "$OUTM"
check "missing folder: exit status nonzero" "yes" "$([ "$RCM" -ne 0 ] && echo yes || echo no)"
check "missing folder: nothing written" "no" "$([ -e "$R/opt/games" ] && echo yes || echo no)"
mv "$RT/away" "$RT/ludbox-files-myhost"
# Backward compatibility: an archive built the old way (games as tar members, no fileids line).
mkdir -p "$W/oldnew/tmp"
printf 'host=myhost\nversion=1.2\ndate=20200101-0000\nids=games\n' > "$W/oldnew/tmp/ludbox-backup.info"
tar -cf - -C "$W/oldnew" tmp/ludbox-backup.info -C "$RT/ludbox-files-myhost" opt/games | gzip -c > "$W/oldnew.tar.gz"
check "old-way archive has no fileids line" "0" "$(tar -xzOf "$W/oldnew.tar.gz" tmp/ludbox-backup.info | grep -c '^fileids=')"
check "old-way archive imports its games from the tar" "imported games
done reboot=no" "$(run import "$W/oldnew.tar.gz" games)"
check "old-way games restored byte for byte" "$GSNAP" "$(cd "$R" && find opt/games -type f | sort | xargs md5sum)"
# Unwritable stick (not as root): the cause, not "tar failed".
if [ "$(id -u)" != 0 ]; then
  mkdir -p "$W/ro"; chmod 555 "$W/ro"
  check "unwritable stick: reported with its cause" "error cannot write to the stick: Permission denied" "$(run export "$W/ro" games)"
  chmod 755 "$W/ro"
else
  echo "  skip unwritable stick: running as root"
fi
# board=yes: an item valid only on the board it was made on (the touch calibration).
echo "== board= items"
printf 'ti,omap3-rw20\0ti,omap3\0' > "$W/compat-rw20"
printf 'raspberrypi,400\0raspberrypi,4-model-b\0brcm,bcm2711\0' > "$W/compat-rpi4"
printf 'name=Cal\npaths=etc/cal.conf\nunit=yes\nsecret=no\nreboot=no\nboard=yes\n' > "$R/opt/arca/backup.d/cal.item"
echo rw20cal > "$R/etc/cal.conf"
runb() { # runb <compat file> <args...>
  c=$1; shift
  PATH="${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$R" TMPDIR="$W/tmp" ARCA_BOARD_LIB="$HERE/lib/arca-board.sh" ARCA_BOARD_COMPAT="$c" dash "$ENGINE" "$@" 2>&1
}
BOUT=$(runb "$W/compat-rw20" export "$W/bstick" cal scores)
BARC=${BOUT#exported }
check "export records the board in the info member" "board=rw20" "$(tar -xzOf "$BARC" tmp/ludbox-backup.info 2> /dev/null | grep '^board=')"
echo pi-cal > "$R/etc/cal.conf"; echo 1 > "$R/home/root/data/snake.hig"
check "other board: the board=yes item is skipped with one line, the rest restored" "board cal skipped: made on rw20, this is rpi4
imported scores
done reboot=no" "$(runb "$W/compat-rpi4" import "$BARC" cal scores)"
check "other board: the skipped item's file is untouched" "pi-cal" "$(cat "$R/etc/cal.conf")"
check "other board: the other item was restored" "100" "$(cat "$R/home/root/data/snake.hig")"
check "same board: the board=yes item is restored" "imported cal
done reboot=no" "$(runb "$W/compat-rw20" import "$BARC" cal)"
check "same board: the file came back" "rw20cal" "$(cat "$R/etc/cal.conf")"
# An archive made before the board was recorded restores as before: nothing says it is wrong.
mkdir -p "$W/oldb/tmp" "$W/oldb/etc"
printf 'host=h\nversion=1\ndate=x\nids=cal\n' > "$W/oldb/tmp/ludbox-backup.info"
echo oldcal > "$W/oldb/etc/cal.conf"
tar -cf - -C "$W/oldb" tmp/ludbox-backup.info etc/cal.conf | gzip -c > "$W/oldb.tar.gz"
check "old archive without a board restores the item" "imported cal
done reboot=no" "$(runb "$W/compat-rpi4" import "$W/oldb.tar.gz" cal)"
check "old archive: the file came back" "oldcal" "$(cat "$R/etc/cal.conf")"
rm -f "$R/opt/arca/backup.d/cal.item" "$R/etc/cal.conf"

echo "== archive names are never reused"
mkdir -p "$W/fakedate"
printf '#!/bin/sh\necho 20260101-1200%s\n' '30' > "$W/fakedate/date"
chmod +x "$W/fakedate/date"
N1=$(PATH="$W/fakedate:${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$R" TMPDIR="$W/tmp" dash "$ENGINE" export "$W/same" scores 2>&1)
N2=$(PATH="$W/fakedate:${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$R" TMPDIR="$W/tmp" dash "$ENGINE" export "$W/same" hostname 2>&1)
N3=$(PATH="$W/fakedate:${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$R" TMPDIR="$W/tmp" dash "$ENGINE" export "$W/same" scores 2>&1)
check "three exports in one second: three distinct names" "3" "$(printf '%s\n%s\n%s\n' "$N1" "$N2" "$N3" | sort -u | wc -l | tr -d ' ')"
check "three archives on the stick, all matching the list glob" "3" "$(run archives "$W/same" | grep -c '^archive ludbox-backup-')"
check "the second export is still its own content" "etc/hostname etc/hosts " "$(tar -tzf "${N2#exported }" 2> /dev/null | grep -v '^tmp/' | tr '\n' ' ')"
check "the first export kept its own content" "1" "$(tar -tzf "${N1#exported }" 2> /dev/null | grep -c 'snake.hig')"
echo "== getkey edge cases, read through the item line and the note line"
B="$R/opt/arca/backup.d"
printf 'name=Sum = a=b\n' > "$B/edgeeq.item"
printf 'name=A\rB\r\nunit=yes\r\nsecret=yes\r\n' > "$B/edgecr.item"
printf ' name=Lead\nnames=Other\nunit=yes\n' > "$B/edgelead.item"
printf 'name=First\nname=Second\n' > "$B/edgedup.item"
printf 'unit=yes\n' > "$B/edgemiss.item"
printf 'name=\n' > "$B/edgeempty.item"
printf 'name=Trail   \n' > "$B/edgetrail.item"
printf 'name=NoNL\nunit=yes' > "$B/edgenonl.item"
printf 'name=Nn\nnote=a=b c\n' > "$B/edgenote.item"
check "value keeps '=' after the first" "item edgeeq unit=no secret=no reboot=no Sum = a=b" "$(run items | grep '^item edgeeq ')"
check "CRs removed from value and flags" "item edgecr unit=yes secret=yes reboot=no AB" "$(run items | grep '^item edgecr ')"
check "leading blank before key: not a match, id used" "item edgelead unit=yes secret=no reboot=no edgelead" "$(run items | grep '^item edgelead ')"
check "duplicate key: the first line wins" "item edgedup unit=no secret=no reboot=no First" "$(run items | grep '^item edgedup ')"
check "missing key: id used" "item edgemiss unit=yes secret=no reboot=no edgemiss" "$(run items | grep '^item edgemiss ')"
check "empty value: id used" "item edgeempty unit=no secret=no reboot=no edgeempty" "$(run items | grep '^item edgeempty ')"
check "trailing blanks kept" "item edgetrail unit=no secret=no reboot=no Trail   " "$(run items | grep '^item edgetrail ')"
check "last line without newline is read" "item edgenonl unit=yes secret=no reboot=no NoNL" "$(run items | grep '^item edgenonl ')"
check "note value keeps '='" "note edgenote a=b c" "$(run items | grep '^note edgenote ')"
rm -f "$B"/edge*.item
echo "== user model: home mapping, legacy archives, system part"
REPO_ITEMS="$HERE/native_apps/backup.d"
# mkunit <root> [<home>]: a fake unit with the repo's real items; with <home>, a default user whose home it is
mkunit() {
  mkdir -p "$1/opt/arca/backup.d" "$1/etc/arca" "$1/tmp" "$1/usr/lib/arca" "$1/opt/arca"
  cp "$REPO_ITEMS"/*.item "$HERE"/device-files/backup.d/*.item "$1/opt/arca/backup.d/"
  cp "$HERE/device-files/arca-user.sh" "$1/usr/lib/arca/user.sh"
  echo newhost > "$1/etc/hostname"
  : > "$1/etc/passwd"
  [ -n "${2:-}" ] && echo "arca:x:1000:1000::$2:/bin/sh" > "$1/etc/passwd"
  return 0
}
urun() { # urun <root> <direct 0|1> args...
  ur_r=$1; ur_d=$2; shift 2
  PATH="${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$ur_r" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT="$ur_d" dash "$ENGINE" "$@" 2>&1
}
# A legacy archive, as a unit before the user model wrote it: data under /home/root, one shared config
LG="$W/legacy"
mkdir -p "$LG/home/root/data/ludfin" "$LG/opt/games" "$LG/opt/arca" "$LG/etc" "$LG/tmp"
echo 77 > "$LG/home/root/data/snake.hig"
echo q > "$LG/home/root/data/ludfin/queue.txt"
printf '# old\nrotation=1\nwifi=on\nvolume_step=5\nssh_mode=on\nsomething_new=7\nfx_path=/x\n' > "$LG/opt/games/arca_config.conf"
echo ludfin > "$LG/opt/arca/default-app"
echo oldhost > "$LG/etc/hostname"
printf 'host=oldhost\nversion=3.4.0\ndate=20261201-1200\nids=scores ludfin-queue settings hostname\n' > "$LG/tmp/ludbox-backup.info"
(cd "$LG" && tar -cf - tmp/ludbox-backup.info home etc opt | gzip -c > "$W/legacy.tar.gz")
check "a legacy archive lists its items" "item scores unit=no secret=no reboot=no High scores
item ludfin-queue unit=no secret=no reboot=no Ludfin queue (saved play queue)
item settings unit=no secret=no reboot=no Settings and boot app
item hostname unit=yes secret=no reboot=yes Host name" "$(mkunit "$W/u1" /home/arca; urun "$W/u1" 1 contents "$W/legacy.tar.gz" | grep '^item')"
mkunit "$W/u1" /home/arca
mkdir -p "$W/u1/home/arca/.config/arca"; echo 'audio_enabled=1' > "$W/u1/home/arca/.config/arca/arca_config.conf"
echo 'ssh_mode=off' > "$W/u1/etc/arca/system.conf"; echo 'remote_tap=on' >> "$W/u1/etc/arca/system.conf"
check "legacy import (as root) reports the items" "imported scores
imported ludfin-queue
imported settings
imported hostname
done reboot=yes" "$(urun "$W/u1" 1 import "$W/legacy.tar.gz" scores ludfin-queue settings hostname)"
check "legacy data lands in the user's home" "77 q" "$(cat "$W/u1/home/arca/data/snake.hig") $(cat "$W/u1/home/arca/data/ludfin/queue.txt")"
check "legacy import leaves /home/root alone" "no" "$([ -e "$W/u1/home/root" ] && echo yes || echo no)"
check "no restore stage is left in the home" "" "$(find "$W/u1/home/arca" -name '.arca-restore*')"
# Settings an archive made before the user model carries at system paths (a login under /opt, the ScummVM ini
# beside the binary, the VNC client file) are restored into the user's .config/arca, one case per mapping.
L2="$W/legacy2"
mkdir -p "$L2/opt/ludfin" "$L2/opt/ludkino" "$L2/opt/vnc_client" "$L2/opt/games" "$L2/tmp"
echo fin > "$L2/opt/ludfin/ludfin.conf"; echo kino > "$L2/opt/ludkino/ludkino.conf"
echo vnc > "$L2/opt/vnc_client/vnc_client.conf"; echo ini > "$L2/opt/games/scummvm.ini"
printf 'host=oldhost\nversion=3.4.0\ndate=20261201-1200\nids=ludfin ludkino vnc scummvm-config\n' > "$L2/tmp/ludbox-backup.info"
(cd "$L2" && tar -cf - tmp/ludbox-backup.info opt | gzip -c > "$W/legacy2.tar.gz")
mkunit "$W/u9" /home/arca
cp "$HERE"/vnc_client/backup.d/*.item "$HERE"/scummvm-arca/backup.d/*.item "$W/u9/opt/arca/backup.d/"
urun "$W/u9" 1 import "$W/legacy2.tar.gz" ludfin ludkino vnc scummvm-config > "$W/legacy2.out"
check "legacy Ludfin login lands under the user's config" "fin" "$(cat "$W/u9/home/arca/.config/arca/ludfin/ludfin.conf" 2> /dev/null)"
check "legacy Ludkino login lands under the user's config" "kino" "$(cat "$W/u9/home/arca/.config/arca/ludkino/ludkino.conf" 2> /dev/null)"
check "legacy VNC client file lands under the user's config" "vnc" "$(cat "$W/u9/home/arca/.config/arca/vnc_client.conf" 2> /dev/null)"
# profiles/ is user data under the home: both profiles' saves travel, and a unit with none exports cleanly.
mkunit "$W/pf" /home/arca
mkdir -p "$W/pf/home/arca/profiles/p1/data/retro/saves" "$W/pf/home/arca/profiles/p2/data/scummvm-saves"
printf 'next_id=3\np1\tGrown\t1\tnormal\np2\tKid\t2\tnormal\n' > "$W/pf/home/arca/profiles/profiles.conf"
echo s1 > "$W/pf/home/arca/profiles/p1/data/retro/saves/a.srm"; echo s2 > "$W/pf/home/arca/profiles/p2/data/scummvm-saves/b.sav"
mkdir -p "$W/pfout"
urun "$W/pf" 1 export "$W/pfout" profiles > "$W/pf.exp"
check "profiles export reports the archive" "exported" "$(grep -c '^exported ' "$W/pf.exp" | sed 's/^1$/exported/')"
rm -rf "$W/pf/home/arca/profiles"
PFA=$(sed -n 's/^exported //p' "$W/pf.exp")
check "profiles import restores both profiles" "imported profiles
done reboot=no" "$(urun "$W/pf" 1 import "$PFA" profiles)"
check "profiles import brings back each profile's saves and the registry" "s1 s2 3" "$(cat "$W/pf/home/arca/profiles/p1/data/retro/saves/a.srm") $(cat "$W/pf/home/arca/profiles/p2/data/scummvm-saves/b.sav") $(wc -l < "$W/pf/home/arca/profiles/profiles.conf" | tr -d ' ')"
mkunit "$W/pn" /home/arca
mkdir -p "$W/pnout"
check "a unit with no profiles exports the item without an error" "ok" "$(urun "$W/pn" 1 export "$W/pnout" profiles | grep -v '^exported ' | grep -c . | sed 's/^0$/ok/')"
check "the profiles item is declared secret (it holds PINs and sign-ins)" "item profiles unit=no secret=yes reboot=no Profiles (saves, settings and sign-ins of each person)" "$(urun "$W/pn" 1 items | grep '^item profiles ')"
check "legacy ScummVM ini lands under the user's config" "ini" "$(cat "$W/u9/home/arca/.config/arca/scummvm.ini" 2> /dev/null)"
check "user keys go to the user config, merged" "audio_enabled=1
rotation=1
volume_step=5
fx_path=/x" "$(cat "$W/u1/home/arca/.config/arca/arca_config.conf")"
check "system keys go to the system config, merged" "ssh_mode=on
remote_tap=on
wifi=on
something_new=7" "$(cat "$W/u1/etc/arca/system.conf")"
check "the legacy config file itself is not written back" "no" "$([ -e "$W/u1/opt/games/arca_config.conf" ] && echo yes || echo no)"
check "boot app and host name restored as system members" "ludfin oldhost" "$(cat "$W/u1/opt/arca/default-app") $(cat "$W/u1/etc/hostname")"
# the same archive as the user: the engine never runs the helper, it hands the system part back as tar files
# (one per nine ids) in a directory the caller names, and the page runs the helper verb on each
mkunit "$W/u2" /home/arca
echo 'ssh_mode=off' > "$W/u2/etc/arca/system.conf"
rm -rf "$W/so1"
check "legacy import as the user: items, reboot flag, and the system tar handed back" "systemtar $W/so1/sys-1.tar settings hostname
imported scores
imported ludfin-queue
imported settings
imported hostname
done reboot=yes" "$(urun "$W/u2" 0 import --system-out "$W/so1" "$W/legacy.tar.gz" scores ludfin-queue settings hostname)"
cat > "$W/applyst" <<'APPLY'
#!/bin/sh
# applyst <root> <tarfile> <id>...: what the helper does with one tar (restore-system-stream, as root)
r=$1; t=$2; shift 2
ARCA_ROOT="$r" TMPDIR="$W_TMP" dash "$W_ENGINE" restore-system-stream "$@" < "$t"
APPLY
chmod +x "$W/applyst"
W_TMP="$W/tmp" W_ENGINE="$ENGINE" PATH="${SHIM:+$SHIM:}$PATH" "$W/applyst" "$W/u2" "$W/so1/sys-1.tar" settings hostname > /dev/null
check "user part written directly, system part from the tar" "77 oldhost ludfin" "$(cat "$W/u2/home/arca/data/snake.hig") $(cat "$W/u2/etc/hostname") $(cat "$W/u2/opt/arca/default-app")"
check "system keys reached the system config through the tar" "ssh_mode=on
wifi=on
something_new=7" "$(cat "$W/u2/etc/arca/system.conf")"
check "no system key in the user config, no user key in the system config" "0
0" "$(grep -c 'wifi\|ssh_mode' "$W/u2/home/arca/.config/arca/arca_config.conf"; grep -c 'rotation\|volume_step' "$W/u2/etc/arca/system.conf" | tr -d '\n')"
check "the tar holds no member under the home" "0" "$(tar -tf "$W/so1/sys-1.tar" | grep -c 'home/')"
rm -rf "$W/u3"; mkunit "$W/u3" /home/arca
check "no --system-out as the user: the system items are reported skipped, the user part is written" "system skipped hostname
imported scores
imported hostname
done reboot=yes
77" "$(urun "$W/u3" 0 import "$W/legacy.tar.gz" scores hostname; cat "$W/u3/home/arca/data/snake.hig")"
# export as the user: ask which items have a system part, add the helper's tar as one nested member
check "export-system-ids names the items with a system part" "system hostname" "$(mkunit "$W/u1" /home/arca; urun "$W/u1" 1 export-system-ids hostname scores)"
mkunit "$W/u7" /home/arca
mkdir -p "$W/u7/home/arca/data" "$W/st7" "$W/sx7/etc"
echo 55 > "$W/u7/home/arca/data/snake.hig"; echo sysval > "$W/sx7/etc/hostname"
tar -cf "$W/st7/sys-1.tar" -C "$W/sx7" etc
chmod 000 "$W/u7/etc/hostname" 2> /dev/null
check "export with --system-tars adds the nested member and reports nothing unreadable" "0" "$(urun "$W/u7" 0 export --system-tars "$W/st7" "$W/stick7" hostname scores | grep -c 'unreadable')"
chmod 644 "$W/u7/etc/hostname"
check "the archive carries the system part as one member" "1" "$(tar -tzf "$W/stick7"/ludbox-backup-*.tar.gz | grep -c '^tmp/ludbox-system.tar$')"
check "the nested member is the helper's tar" "etc/hostname" "$(tar -xzOf "$W/stick7"/ludbox-backup-*.tar.gz tmp/ludbox-system.tar | tar -tf - | sed 's,^\./,,' | grep -v '/$\|^$')"
check "no stage is left in the unit's tmp" "0" "$(find "$W/u7/tmp" -name 'ludbox-*' | grep -c .)"
# restore of that archive: as the user the nested part comes back as a tar for the helper; as root it is written
mkunit "$W/u8" /home/arca
rm -rf "$W/so8"
check "restore as the user hands the nested system part back" "systemtar $W/so8/sys-1.tar hostname
imported scores
imported hostname
done reboot=yes" "$(urun "$W/u8" 0 import --system-out "$W/so8" "$W/stick7"/ludbox-backup-*.tar.gz scores hostname)"
check "that tar holds the nested member and the user part is written" "etc/hostname 55" "$(tar -tf "$W/so8/sys-1.tar" | sed 's,^\./,,' | grep -v '/$\|^$') $(cat "$W/u8/home/arca/data/snake.hig")"
mkunit "$W/u10" /home/arca
urun "$W/u10" 1 import "$W/stick7"/ludbox-backup-*.tar.gz hostname > /dev/null
check "restore as root writes the nested system part" "sysval" "$(cat "$W/u10/etc/hostname")"
# a link in the system part is refused when it is added, and again when an archive that carries one is restored
mkdir -p "$W/sx11/etc" "$W/st11"
ln -s /etc/passwd "$W/sx11/etc/hostname"
tar -cf "$W/st11/sys-1.tar" -C "$W/sx11" etc
mkunit "$W/u11" /home/arca
check "export refuses a link in a system tar" "error unsafe member etc/hostname" "$(urun "$W/u11" 0 export --system-tars "$W/st11" "$W/stick11" hostname)"
mkdir -p "$W/ev/tmp"
tar -xzOf "$W/stick7"/ludbox-backup-*.tar.gz tmp/ludbox-backup.info > "$W/ev/tmp/ludbox-backup.info"
cp "$W/st11/sys-1.tar" "$W/ev/tmp/ludbox-system.tar"
mkdir -p "$W/stick12"
(cd "$W/ev" && tar -cf - tmp/ludbox-backup.info tmp/ludbox-system.tar | gzip -c > "$W/stick12/ludbox-backup-evil-1.tar.gz")
mkunit "$W/u12" /home/arca
check "restore refuses a link in the nested tar and writes nothing" "error unsafe member etc/hostname
newhost" "$(urun "$W/u12" 1 import "$W/stick12"/ludbox-backup-evil-1.tar.gz hostname; cat "$W/u12/etc/hostname")"
# more than nine system items go back as several tars
mkunit "$W/u13" /home/arca
for n in 1 2 3 4 5 6 7 8 9 10 11; do printf "name=X\npaths=etc/x%s\nunit=yes\n" "$n" > "$W/u13/opt/arca/backup.d/x$n.item"; done
check "export-system-ids lists every item with a system part" "11" "$(urun "$W/u13" 1 export-system-ids x1 x2 x3 x4 x5 x6 x7 x8 x9 x10 x11 | grep -c '^system ')"
for n in 1 2 3 4 5 6 7 8 9 10 11; do echo "v$n" > "$W/u13/etc/x$n"; done
urun "$W/u13" 1 export "$W/stick13" x1 x2 x3 x4 x5 x6 x7 x8 x9 x10 x11 > /dev/null
mkunit "$W/u14" /home/arca
cp "$W/u13"/opt/arca/backup.d/x*.item "$W/u14/opt/arca/backup.d/"
check "eleven system items come back as a tar of nine ids and a tar of two" "systemtar $W/so14/sys-1.tar x1 x2 x3 x4 x5 x6 x7 x8 x9
systemtar $W/so14/sys-2.tar x10 x11" "$(urun "$W/u14" 0 import --system-out "$W/so14" "$W/stick13"/ludbox-backup-*.tar.gz x1 x2 x3 x4 x5 x6 x7 x8 x9 x10 x11 | grep '^systemtar')"
# a unit without the default user behaves as before: root's home, same names
mkunit "$W/u4"
check "no default user: legacy data stays under /home/root" "77" "$(urun "$W/u4" 1 import "$W/legacy.tar.gz" scores > /dev/null; cat "$W/u4/home/root/data/snake.hig")"
check "no default user: the config is still split" "rotation=1
volume_step=5
fx_path=/x" "$(urun "$W/u4" 1 import "$W/legacy.tar.gz" settings > /dev/null; cat "$W/u4/home/root/.config/arca/arca_config.conf")"
# a new archive records its home and maps onto another user's home
check "export records the home" "home=home/arca" "$(urun "$W/u1" 1 export "$W/stickh" scores > /dev/null; tar -xzOf "$W/stickh"/ludbox-backup-*.tar.gz tmp/ludbox-backup.info | grep '^home=')"
mkunit "$W/u5" /home/bob
check "a new archive from another home is mapped onto this one" "77" "$(urun "$W/u5" 1 import "$W/stickh"/ludbox-backup-*.tar.gz scores > /dev/null; cat "$W/u5/home/bob/data/snake.hig")"
# the system part of an export, and the stream's own gatekeeping (the helper runs this as root)
check "export-system-stream: system paths only, none under a home" "etc/hostname etc/hosts" "$(echo hosts > "$W/u1/etc/hosts"; urun "$W/u1" 1 export-system-stream hostname | tar -tf - | tr '\n' ' ' | sed 's/ $//')"
mkunit "$W/u6" /home/arca
sysstream() { # sysstream <dir> <member>... -> stream path
  sd=$1; shift; (cd "$sd" && tar -cf "$W/s.tar" "$@"); echo "$W/s.tar"
}
rm -rf "$W/st"; mkdir -p "$W/st/etc" "$W/st/home/arca"; echo evil > "$W/st/etc/shadow"
check "stream: a member outside the named items is refused" "error member not allowed etc/shadow" "$(urun "$W/u6" 1 restore-system-stream hostname < "$(sysstream "$W/st" etc/shadow)" 2>&1 | head -n 1)"
check "stream: nothing written on refusal" "no" "$([ -e "$W/u6/etc/shadow" ] && echo yes || echo no)"
rm -rf "$W/st"; mkdir -p "$W/st/etc" "$W/st/home/arca/data"; echo evil > "$W/st/home/arca/data/x.hig"
check "stream: a member under the home is refused (root never writes the home)" "error member not allowed home/arca/data/x.hig" "$(urun "$W/u6" 1 restore-system-stream scores < "$(sysstream "$W/st" home/arca/data/x.hig)" 2>&1 | head -n 1)"
rm -rf "$W/st"; mkdir -p "$W/st/etc"; ln -s /etc/passwd "$W/st/etc/hostname"
check "stream: a link member is refused" "error unsafe member" "$(urun "$W/u6" 1 restore-system-stream hostname < "$(sysstream "$W/st" etc/hostname)" 2>&1 | head -n 1 | cut -c1-19)"
rm -rf "$W/st"; mkdir -p "$W/st/etc"; echo ok > "$W/st/etc/hostname"
rm -rf "$W/u6/etc/hostname" "$W/linkdst"; mkdir "$W/linkdst"; rm -rf "$W/u6/etc"; ln -s "$W/linkdst" "$W/u6/etc"
check "stream: a link in the target path is refused" "error refusing a link at etc" "$(urun "$W/u6" 1 restore-system-stream hostname < "$(sysstream "$W/st" etc/hostname)" 2>&1 | head -n 1 | cut -c1-28)"
check "stream: nothing landed through the link" "0" "$(find "$W/linkdst" -type f | grep -c .)"
rm -f "$W/u6/etc"; mkdir -p "$W/u6/etc"; echo old > "$W/u6/etc/hostname"; chmod 600 "$W/u6/etc/hostname"
check "stream: a good member replaces the file and keeps its mode" "ok 600" "$(urun "$W/u6" 1 restore-system-stream hostname < "$(sysstream "$W/st" etc/hostname)" > /dev/null; echo "$(cat "$W/u6/etc/hostname") $(stat -c %a "$W/u6/etc/hostname")")"
# The stream is staged on the destination filesystem (under <root>/home, root-only), never under TMPDIR (a tmpfs in RAM on the Pi):
# a TMPDIR that cannot be used must not matter, and no staging folder is left, on success, on refusal, or from a killed run.
echo old > "$W/u6/etc/hostname"
echo notadir > "$W/tmp-is-a-file"; mkdir -p "$W/u6/home/.arca-restore.999999/x"; echo junk > "$W/u6/home/.arca-restore.999999/x/f"
sg1=$(PATH="${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$W/u6" TMPDIR="$W/tmp-is-a-file" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream hostname < "$(sysstream "$W/st" etc/hostname)" 2>&1 | head -n 1)
check "stream: staged beside the destination, not under TMPDIR" "system-done ok" "$sg1 $(cat "$W/u6/etc/hostname")"
check "stream: no staging folder left after a restore, a dead run's folder swept" "0" "$(find "$W/u6/home" -maxdepth 1 -name '.arca-restore.*' 2> /dev/null | grep -c .)"
rm -rf "$W/st2"; mkdir -p "$W/st2/etc"; echo evil > "$W/st2/etc/shadow"
PATH="${SHIM:+$SHIM:}$PATH" ARCA_ROOT="$W/u6" TMPDIR="$W/tmp-is-a-file" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream hostname < "$(sysstream "$W/st2" etc/shadow)" > /dev/null 2>&1
check "stream: no staging folder left after a refusal" "0" "$(find "$W/u6/home" -maxdepth 1 -name '.arca-restore.*' 2> /dev/null | grep -c .)"
# the time zone: the zone NAME travels (etc/timezone); the localtime link is never archived and is recreated on restore
tzunit() { # tzunit <dir> <zone> [<link zone>]: a unit whose zone is <zone>, its link pointing at <link zone> (default the same)
  mkunit "$1" /home/arca
  mkdir -p "$1/usr/share/zoneinfo/Europe" "$1/usr/share/zoneinfo/Etc"
  echo z > "$1/usr/share/zoneinfo/Europe/Berlin"; echo z > "$1/usr/share/zoneinfo/Etc/UTC"
  echo "$2" > "$1/etc/timezone"
  ln -sf "/usr/share/zoneinfo/${3:-$2}" "$1/etc/localtime"
}
tzunit "$W/tz1" Europe/Berlin
check "time zone export succeeds with a link at etc/localtime" "exported" "$(urun "$W/tz1" 1 export "$W/tzs" timezone | sed -n 's/^\(exported\) .*/\1/p')"
check "the archive holds the name and no link" "etc/timezone" "$(tar -tzf "$W/tzs"/ludbox-backup-*.tar.gz | grep 'etc/')"
tzunit "$W/tz2" Etc/UTC
urun "$W/tz2" 1 import "$W/tzs"/ludbox-backup-*.tar.gz timezone > /dev/null
check "direct restore recreates the link for the restored zone" "/usr/share/zoneinfo/Europe/Berlin Europe/Berlin" "$(readlink "$W/tz2/etc/localtime") $(cat "$W/tz2/etc/timezone")"
tzunit "$W/tz3" Etc/UTC
urun "$W/tz3" 0 import --system-out "$W/tzso" "$W/tzs"/ludbox-backup-*.tar.gz timezone > /dev/null
urun "$W/tz3" 1 restore-system-stream timezone < "$W/tzso/sys-1.tar" > /dev/null
check "restore through the helper stream recreates the link" "/usr/share/zoneinfo/Europe/Berlin" "$(readlink "$W/tz3/etc/localtime")"
# a hostile archive: a link member, a traversing zone name, a link planted as the name file
mkdir -p "$W/tzev/tmp" "$W/tzev/etc"
tar -xzOf "$W/tzs"/ludbox-backup-*.tar.gz tmp/ludbox-backup.info > "$W/tzev/tmp/ludbox-backup.info"
tzevil() { # tzevil <name> : archive <name> from $W/tzev
  (cd "$W/tzev" && tar -cf - tmp/ludbox-backup.info etc | gzip -c > "$W/tzev-$1.tar.gz")
}
rm -rf "$W/tzev/etc"; mkdir "$W/tzev/etc"; ln -s /etc/shadow "$W/tzev/etc/localtime"; echo Europe/Berlin > "$W/tzev/etc/timezone"; tzevil link
tzunit "$W/tz4" Etc/UTC
urun "$W/tz4" 1 import "$W/tzev-link.tar.gz" timezone > /dev/null
check "a link member at etc/localtime in an archive is never extracted" "/usr/share/zoneinfo/Europe/Berlin" "$(readlink "$W/tz4/etc/localtime")"
rm -rf "$W/tzev/etc"; mkdir "$W/tzev/etc"; echo ../../../etc/shadow > "$W/tzev/etc/timezone"; tzevil trav
tzunit "$W/tz5" Etc/UTC
urun "$W/tz5" 1 import "$W/tzev-trav.tar.gz" timezone > /dev/null
check "a traversing zone name leaves the link alone" "/usr/share/zoneinfo/Etc/UTC" "$(readlink "$W/tz5/etc/localtime")"
rm -rf "$W/tzev/etc"; mkdir "$W/tzev/etc"; ln -s /etc/shadow "$W/tzev/etc/timezone"; tzevil nlink
tzunit "$W/tz6" Etc/UTC
urun "$W/tz6" 1 import "$W/tzev-nlink.tar.gz" timezone > /dev/null
check "a link planted as the name file does not repoint the zone" "/usr/share/zoneinfo/Etc/UTC" "$(readlink "$W/tz6/etc/localtime")"
rm -rf "$W/st"; mkdir -p "$W/st/etc"; ln -s /etc/shadow "$W/st/etc/localtime"
tzunit "$W/tz7" Etc/UTC
check "stream: a link member at etc/localtime is refused" "error unsafe member" "$(urun "$W/tz7" 1 restore-system-stream timezone < "$(sysstream "$W/st" etc/localtime)" 2>&1 | head -n 1 | cut -c1-19)"
rm -rf "$W/st"; mkdir -p "$W/st/etc"; ln -s /etc/shadow "$W/st/etc/elsewhere"
check "stream: a link member at another path is refused" "error unsafe member" "$(urun "$W/tz7" 1 restore-system-stream timezone < "$(sysstream "$W/st" etc/elsewhere)" 2>&1 | head -n 1 | cut -c1-19)"
# the key table here must match native_apps/common/config.c
CFGC="$HERE/native_apps/common/config.c"
CKEYS=$(sed -n '/user_keys\[\] = {/,/};/p' "$CFGC" | grep -o '"[a-z0-9_]*"' | tr -d '"')
CPFX=$(sed -n '/user_prefixes\[\] = {/,/};/p' "$CFGC" | grep -o '"[a-z0-9_]*"' | tr -d '"')
wrong=0; n=0
for k in $CKEYS; do n=$((n + 1)); [ "$(urun "$W/u1" 1 keyclass "$k")" = user ] || wrong=$((wrong + 1)); done
for k in $CPFX; do n=$((n + 1)); [ "$(urun "$W/u1" 1 keyclass "${k}zz")" = user ] || wrong=$((wrong + 1)); done
for k in wifi screen_mirror screen_mirror_control remote_tap ssh_mode ssh_root_login usb_modules update_source update_channel never_heard_of_it; do
  n=$((n + 1)); [ "$(urun "$W/u1" 1 keyclass "$k")" = system ] || wrong=$((wrong + 1))
done
check "the key table matches config.c (keys checked: more than 40)" "0 yes" "$wrong $([ "$n" -gt 40 ] && echo yes || echo "no ($n)")"
# the system part inside another account's home (the wine account's bottles) is written as that account, never as root
mkunit "$W/u7" /home/arca
echo 'wine:x:1001:1001::/home/wine:/bin/sh' >> "$W/u7/etc/passwd"
cp "$HERE/windows_apps/backup.d/winecellar-bottles.item" "$W/u7/opt/arca/backup.d/"
mkdir -p "$W/u7/home/wine/bottles/b1"
cat > "$W/su" <<'SUSTUB'
#!/bin/sh
# stand-in for "su -s /bin/sh <user> -c <cmd> <args>": logs the user, runs the command with the current rights
echo "$3" >> "$SU_LOG"
shift 4
cmd=$1; shift
exec sh -c "$cmd" "$@"
SUSTUB
chmod +x "$W/su"
rm -rf "$W/st7"; mkdir -p "$W/st7/home/wine/bottles/b1"; echo reg > "$W/st7/home/wine/bottles/b1/system.reg"
(cd "$W/st7" && tar -cf "$W/s7.tar" home)
: > "$W/su.log"
st7=$(SU_LOG="$W/su.log" ARCA_BACKUP_SU="$W/su" ARCA_ROOT="$W/u7" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream winecellar-bottles < "$W/s7.tar" 2>&1 | head -n 1)
check "stream: a bottle member lands, written through the account's own su" "wine reg" "$(cat "$W/su.log") $(cat "$W/u7/home/wine/bottles/b1/system.reg" 2>/dev/null)"
check "stream: the restore of a bottle did not fail" "system-done" "$st7"
mkdir -p "$W/u7/home/wine/bottles/b2"; ln -s "$W/u7/etc" "$W/u7/home/wine/bottles/b2/system.reg"
rm -rf "$W/st7"; mkdir -p "$W/st7/home/wine/bottles/b2"; echo evil > "$W/st7/home/wine/bottles/b2/system.reg"
(cd "$W/st7" && tar -cf "$W/s7.tar" home)
check "stream: a link at the target of a bottle member is refused" "error cannot write home/wine/bottles/b2/system.reg" "$(SU_LOG="$W/su.log" ARCA_BACKUP_SU="$W/su" ARCA_ROOT="$W/u7" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream winecellar-bottles < "$W/s7.tar" 2>&1 | head -n 1)"
: > "$W/su.log"
SU_LOG="$W/su.log" ARCA_BACKUP_SU="$W/su" ARCA_ROOT="$W/u7" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream hostname < "$(sysstream "$W/u1" etc/hostname)" > /dev/null 2>&1
check "stream: control, a member outside every home does not use su" "0" "$(wc -l < "$W/su.log" | tr -d ' ')"
# a files= item inside another account's home (the wine account's bottles), imported as the user, goes to the helper as a tar and is never written by the caller
mkunit "$W/b1" /home/arca
echo 'wine:x:1001:1001::/home/wine:/bin/sh' >> "$W/b1/etc/passwd"
cp "$HERE/windows_apps/backup.d/winecellar-bottles.item" "$W/b1/opt/arca/backup.d/"
mkdir -p "$W/b1/home/wine/bottles/g1/prefix/drive_c" "$W/b1/home/arca"
rm -rf "$W/bstick"
echo reg > "$W/b1/home/wine/bottles/g1/prefix/system.reg"; echo exe > "$W/b1/home/wine/bottles/g1/prefix/drive_c/g.exe"
ln -s ../drive_c "$W/b1/home/wine/bottles/g1/prefix/dosdevices"
urun "$W/b1" 1 export "$W/bstick" winecellar-bottles > /dev/null
mkunit "$W/b2" /home/arca
echo 'nobody:x:65534:65534::/home:/bin/false' >> "$W/b2/etc/passwd"
echo 'wine:x:1001:1001::/home/wine:/bin/sh' >> "$W/b2/etc/passwd"
cp "$HERE/windows_apps/backup.d/winecellar-bottles.item" "$W/b2/opt/arca/backup.d/"
mkdir -p "$W/b2/home/wine"
rm -rf "$W/bso"
OUTB=$(urun "$W/b2" 0 import --system-out "$W/bso" "$W/bstick"/ludbox-backup-*.tar.gz winecellar-bottles)
check "bottle import as the user: handed back as a system tar" "1" "$(printf '%s\n' "$OUTB" | grep -c "^systemtar $W/bso/sys-f1.tar winecellar-bottles$")"
check "bottle import as the user: nothing written to the wine home by the caller" "0" "$(find "$W/b2/home/wine" -type f | grep -c .)"
check "bottle import as the user: the files are in the tar, the export holds no link" "home/wine/bottles/g1/prefix/drive_c/g.exe home/wine/bottles/g1/prefix/system.reg 0" "$(tar -tf "$W/bso/sys-f1.tar" 2> /dev/null | sed 's,^\./,,' | sort | tr '\n' ' ' | sed 's/ $//') $(printf '%s\n' "$OUTB" | grep -c '^skipped link .*dosdevices')"
: > "$W/su.log"
SU_LOG="$W/su.log" ARCA_BACKUP_SU="$W/su" ARCA_ROOT="$W/b2" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream winecellar-bottles < "$W/bso/sys-f1.tar" > /dev/null 2>&1
check "bottle import: the helper stream writes the bottle through the wine account" "wine reg" "$(sort -u "$W/su.log") $(cat "$W/b2/home/wine/bottles/g1/prefix/system.reg" 2> /dev/null)"
# a bottle's prefix holds the drive links (c:, z: -> /, the stick letters): the helper's system stream carries
# regular files only, so the export is not refused, and the bottle restores from it
mkunit "$W/b3" /home/arca
echo 'wine:x:1001:1001::/home/wine:/bin/sh' >> "$W/b3/etc/passwd"
cp "$HERE/windows_apps/backup.d/winecellar-bottles.item" "$W/b3/opt/arca/backup.d/"
mkdir -p "$W/b3/home/wine/bottles/Default/prefix/drive_c" "$W/b3/home/wine/bottles/Default/prefix/dosdevices" "$W/b3/home/arca" "$W/b3st"
echo reg > "$W/b3/home/wine/bottles/Default/prefix/system.reg"; echo exe > "$W/b3/home/wine/bottles/Default/prefix/drive_c/g.exe"
ln -s ../drive_c "$W/b3/home/wine/bottles/Default/prefix/dosdevices/c:"
ln -s / "$W/b3/home/wine/bottles/Default/prefix/dosdevices/z:"
ln -s /dev/ttyS0 "$W/b3/home/wine/bottles/Default/prefix/dosdevices/com1"
urun "$W/b3" 1 export-system-stream winecellar-bottles > "$W/b3st/sys-f1.tar"
check "export-system-stream: a bottle's drive links are not in the stream" "0" "$(tar -tvf "$W/b3st/sys-f1.tar" | grep -c '^l\|dosdevices/')"
check "export-system-stream: the bottle's files are" "home/wine/bottles/Default/prefix/drive_c/g.exe home/wine/bottles/Default/prefix/system.reg" "$(tar -tf "$W/b3st/sys-f1.tar" | sed 's,^\./,,' | grep -v '/$' | sort | tr '\n' ' ' | sed 's/ $//')"
rm -rf "$W/b3stick"
check "export with a bottle's system tar is not refused" "1" "$(urun "$W/b3" 0 export --system-tars "$W/b3st" "$W/b3stick" winecellar-bottles | grep -c '^exported ')"
check "export: a bottle's system tar is copied into the files folder, not nested in the archive" "g.exe-copied nested=0" "$(f=$(ls -d "$W"/b3stick/ludbox-files-*/home/wine/bottles/Default/prefix/drive_c/g.exe 2> /dev/null); [ -f "$f" ] && printf "g.exe-copied "; printf "nested=%s" "$(tar -tzf "$W"/b3stick/ludbox-backup-*.tar.gz | grep -c ludbox-system)")"
check "export-system-ids marks a files=yes item" "system winecellar-bottles files" "$(urun "$W/b3" 1 export-system-ids winecellar-bottles)"
mkunit "$W/b4" /home/arca
echo 'wine:x:1001:1001::/home/wine:/bin/sh' >> "$W/b4/etc/passwd"
cp "$HERE/windows_apps/backup.d/winecellar-bottles.item" "$W/b4/opt/arca/backup.d/"
mkdir -p "$W/b4/home/wine" "$W/b4/home/arca"
rm -rf "$W/b4so"
urun "$W/b4" 0 import --system-out "$W/b4so" "$W/b3stick"/ludbox-backup-*.tar.gz winecellar-bottles > /dev/null
: > "$W/su.log"
SU_LOG="$W/su.log" ARCA_BACKUP_SU="$W/su" ARCA_ROOT="$W/b4" TMPDIR="$W/tmp" ARCA_BACKUP_DIRECT=1 dash "$ENGINE" restore-system-stream winecellar-bottles < "$W/b4so/sys-f1.tar" > /dev/null 2>&1
check "bottle round trip: the files come back through the wine account" "reg exe" "$(cat "$W/b4/home/wine/bottles/Default/prefix/system.reg" 2> /dev/null) $(cat "$W/b4/home/wine/bottles/Default/prefix/drive_c/g.exe" 2> /dev/null)"
# an item with a system part whose paths are all absent hands the helper an empty stream: an empty tar is not an error
mkunit "$W/e1" /home/arca
mkdir -p "$W/e1st" "$W/e1stick"
urun "$W/e1" 1 export-system-stream touch > "$W/e1st/sys-1.tar"
check "export-system-stream: nothing to carry is an empty stream" "0" "$(wc -c < "$W/e1st/sys-1.tar" | tr -d ' ')"
check "export with an empty system tar is not refused" "1" "$(urun "$W/e1" 0 export --system-tars "$W/e1st" "$W/e1stick" touch | grep -c '^exported ')"
# ownership of imported files never follows a link (own_tree), and no chown -R is left
awk '/^own_tree\(\) \{/,/^}/' "$ENGINE" > "$W/own_fn.sh"
mkdir -p "$W/chs" "$W/own/t" "$W/outside"; : > "$W/own/t/f"; : > "$W/outside/victim"; ln -s "$W/outside" "$W/own/t/lnk"
printf '#!/bin/sh\necho "$*" >> "%s/chs.log"\n' "$W" > "$W/chs/chown"; chmod +x "$W/chs/chown"; : > "$W/chs.log"
# shellcheck disable=SC1090  # the function is cut out of the engine into a scratch file
(PATH="$W/chs:$PATH"; . "$W/own_fn.sh"; own_tree 1000:1000 "$W/own/t")
check "own_tree: chown -h on the files, the link and its target are not touched" "-h 1000:1000 $W/own/t $W/own/t/f" "$(tr '\n' ' ' < "$W/chs.log" | sed 's/ $//')"
check "no chown -R is left in the engine" "0" "$(grep -c 'chown -R' "$ENGINE")"
rm -f "$R/opt/arca/backup.d/games.item"
rm -rf "$W"
}

for MODE in gnu busybox; do
  echo "######## tar/gzip: $MODE"
  SHIM=""
  if [ "$MODE" = busybox ]; then
    BB="${ARCA_BUSYBOX:-busybox}"
    if ! "$BB" tar --help 2>&1 | grep -q -- "-T"; then echo "skip the busybox pass: $BB tar has no -T (set ARCA_BUSYBOX to a 1.35+ busybox)"; continue; fi
    SHIM="$(mktemp -d)"
    for a in tar gzip; do printf '#!/bin/sh\nexec %s %s "$@"\n' "$BB" "$a" > "$SHIM/$a"; chmod +x "$SHIM/$a"; done
  fi
  suite
  [ -n "$SHIM" ] && rm -rf "$SHIM"
done

echo
echo "$PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
