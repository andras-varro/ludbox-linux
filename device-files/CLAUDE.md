# device-files/CLAUDE.md

What is installed onto a device **verbatim**, plus the data file that decides what a bring-up
installs. Loaded when you work in `device-files/`.

Anything installed by more than one path lives here, never in a heredoc: `arca-app` (the boot
init script — it carries the name it is *deployed* as rather than a `.sh` one), `audio-enable`,
`time-sync`, `touch-module`, `arcamond`, `sysctl.conf`, the three USB module loaders
`xpad-modules` / `usb-audio-modules` / `usb-storage-modules`, the Bluetooth files `bluetooth` / `bluetooth.conf` /
`bluetooth-main.conf` / `bluetooth-input.conf` / `60-xpadneo.rules` (udev: binds the Xbox pads to xpadneo) / `bluealsa.conf` / `20-bluealsa.conf`, `avahi-daemon.conf`, `arca-trial` (rcS.d boot hook of the update trial), `arca-selftest` (not installed: `release.sh` ships it inside the update asset),
plus `provision-rules.conf`. Both `provision.sh` (over SSH) and
`rootfs/commission-offline.sh` (onto a mounted card) install those same bytes, and **neither
decides what to install — both read the rules.**
⚠️ **`.gitattributes` pins `device-files/**` to `eol=lf`.** The init scripts have no `.sh` extension —
`/etc/init.d/audio-enable` is the name the `rc5.d` link points at — and a CRLF shebang is rejected by
BusyBox as a misleading "no such file or directory". Never bulk-edit a file here with a python script;
it rewrites the whole file's line endings. Use `Edit`, or `sed -i`.

## `provision-rules.conf` — `<type> <group> <mode> <target> <source> <reason>`

The one data file: it says what the device ends up *with*. The reason is mandatory and last, a line
with fewer fields than declared is an error, and `lib/arca-provision.sh` compiles it to a plan (see
`lib/CLAUDE.md`) that is executed twice — once with `/` over SSH, once under `$BASE/root` offline.

Types `install` / `link` / `link-opt` / `unlink`. Every column means one thing for every type; `-` is
the explicit not-applicable and an *empty* field is an error.

- **Every `install` record has a `device-files/` source** — that is the check that a new file is in the
  right place. Deliberate deviations: the `base` record of `/usr/lib/arca/arca-board.sh` has its source in `lib/arca-board.sh` (the image carries the same file through `rootfs/board/arca/post-build.sh`, and the record keeps a running unit's copy in step with the scripts that source it), the `base` record of `/etc/init.d/watchdog` has its source in `rootfs/board/arca/overlay/` (the image's copy, kept in step the same way), and the `rpi4` group's sources are in `rootfs/board/rpi4/overlay/` (the Pi inittab). Any other overlay file is listed card-only (`rootfs/CLAUDE.md`).
- **`audio-enable`, `touch-module` and the image's `hwclock.sh` source `arca-board.sh`** and exit 0 on another known board, 1 on an unknown one; `rpi4` is a board group that only a Pi unit or card gets (`lib/CLAUDE.md`). The Bluetooth group is board-neutral: `btusb` loads on any board and idles without a dongle.
- ⚠️ **A `link` source must be RELATIVE** — `../init.d/time-sync`, never `/etc/init.d/time-sync`. An
  absolute symlink target is correct on a running device and *dangling on a mounted card*, and a
  dangling `rc5.d` link is skipped in silence at boot. It is the one defect this file could introduce
  that nothing downstream would catch, so validation rejects it.
- **`unlink` is how a file an older image carried is retired** — a unit imaged earlier keeps whatever
  that image installed, and nothing else sweeps `/etc/init.d`.
- **`mirror` is an optional group too** (default, like `wifi`): `/etc/init.d/screen-mirror` and its S93 link, installed by `screen_mirror/build-and-deploy.sh`. The script is off unless `screen_mirror=on` is in `/opt/games/arca_config.conf`; what it does with the keys, and its test `tests/arca_screen_mirror_test.sh`: `screen_mirror/CLAUDE.md`.
- **`usb`, `bluetooth` and `backup` are optional groups**, compiled by `usb_host/build-and-deploy.sh`,
  `bluetooth/build-and-deploy.sh` and `native_apps/build-and-deploy.sh` (`backup`) through `arca_provision_plan_component`. The four USB device scripts and
  the three `rc5.d` links are ordinary `usb`-group records, and nothing in the group touches p1.

Modes are **declared** in this file, never read off disk — `/mnt/c` reports every file 0777 and
discards `chmod`, so `stat -c %a` here is a constant, not a measurement.

## `arca-app` — stopping what is running

`/etc/init.d/arca-app` is the app respawn loop, and **its `stop` is the only implementation of
"stop what is running".** The three component scripts call it and **must not carry a `killall` of their
own.** The reason is not tidiness: a name-based rule cannot see the app that `app_launcher` *started*,
and that grandchild is normally the process holding `/dev/fb0` — its basename appears in no config
file. `app_pids()` walks `/proc/*/exe` against the three deploy directories instead, because the exe
link is the only identity neither chosen by the process nor limited to the configured app.

Two consequences: **`provision.sh <ip>` is what pushes that script**, so a `do_stop()`
change does not reach a device until it is re-run; and to see what is running use
`/etc/init.d/arca-app status`, because `ps w` on this busybox lists only processes with a TTY.
See `SYSTEM_ANALYSIS.md#53-app-launcher-and-manifests`.

**The respawn loop also heals the framebuffer on a Pi.** After a child exits, `arca-app` runs `fbset -g 800 480 800 480 32` when `/proc/device-tree/compatible` names a `raspberrypi` and no vc4 KMS connector exists (`/sys/class/drm/card*-HDMI-*`; the fbdev emulation of a KMS display keeps its mode, so there is nothing to put back), and never on the RW20: an app at the monitor's native or a video size that dies by crash or `kill -9` skips `fb_close`, and the next app (ScummVM and the VNC client included) would otherwise start from that mode. It is the third of three layers (`fb_init`/`fb_set_bpp` put the boot size unless native is requested; `fb_close` restores). Measured on a Pi 400 on the firmware framebuffer: `kill -9` at 1920x1200 respawned at 800x480, stride 3200. `tests/arca_app_test.sh` F asserts the `fbset`, F2 asserts no `fbset` off a Pi, F3 none with a KMS connector.

## Accounts and the sysctl file

**This directory holds no user name, uid or home.** `arca-user.sh` is the one shell home of the default user's and the Wine account's names (it derives homes and the media group from `/etc/passwd`); the accounts themselves come from `rootfs/board/arca/users.table`. A script here sources `arca-user.sh` and never types `arca`, `1000` or `/home/arca`. `sysctl.conf` sets `fs.protected_hardlinks`, `protected_symlinks`, `protected_fifos` and `protected_regular=2`, because root helpers work beside homes that the `wine` account can write (a planted link must not redirect root). The model: `native_apps/CLAUDE.md` → *Who runs what, and `arca_priv`*. Not measured on a unit `[unverified]`.

## `arca-backup import` — a whole system stream

**An import run as the Control Panel's account hands a `files=` item inside another account's home to the privilege helper as a system tar (verb `restore-system`), and the helper writes each file as the owning account through `su`; nothing is buffered in /tmp or in memory.** The engine stages the stream in a root-only (0700) directory on the **destination's** filesystem (`stage_dest`, `device-files/arca-backup`), and the helper cuts the stream at the destination's free space (`stream_limit`, `native_apps/arca_priv/arca_priv.c`), failing the verb (exit 3) past it; a fixed cap refused a bottle's tar of about 900 MB. `home_owner` picks the longest matching home, so a file under a `wine` home is owned by `wine`, not `nobody` (`tests/arca_backup_test.sh`). The page shows a skipped system part in red. Measured on a Pi 400, 2026-12-25 (operator): a bottle restored under a new name starts and runs a program.

## Redeploying anything here

Changing a file in this directory does **not** go out with a component deploy. Only
`./provision.sh <ip>` (which ends in a reboot) or, for a new card image,
`rootfs/commission-offline.sh` (run by `rootfs/make-card-image.sh --bundle`) installs it.
The exceptions are the four **`usb`-group** scripts and the **`bluetooth`-group** files and the **`backup`-group** files, which
`cd usb_host` / `cd bluetooth` / `cd native_apps` `&& ./build-and-deploy.sh <ip>` also installs, and which need no reboot.

## Regressions

`tests/arca_provision_test.sh` and `tests/provision_online_test.sh` (both host-only, no card, no root), plus
their `tests/measure_*_sabotage.sh` harnesses. What those suites structurally cannot see is in
`tests/CLAUDE.md` — read it before trusting a green run over a change here.
