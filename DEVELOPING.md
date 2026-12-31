# Developing Ludbox Linux

> **Developer guide: how to build, deploy and release Ludbox Linux (codename Arca) for the Steelcase RoomWizard RW20 and the Raspberry Pi 4 / 400.** If you only want to flash a card and use the unit, read [README.md](README.md) instead.

Arca is the project's codename; you will see it in paths and file names.

## Documentation map

| Doc | What it owns | Read it when |
|---|---|---|
| [README.md](README.md) | The user guide: flash a card, use the apps, configure, troubleshoot | You own a unit and want to use it |
| [CLAUDE.md](CLAUDE.md) | How to build, deploy, and not break things. The trap list. | Before writing any code |
| [SYSTEM_ANALYSIS.md](SYSTEM_ANALYSIS.md) | Cross-board device facts and rules: the shape of each subsystem, boot chain, kernel policy, building | Before touching anything hardware-related |
| [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md), [STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md) | The RW20 as we run it, and as it shipped | Working on the RW20 |
| [boards/rpi4/README.md](boards/rpi4/README.md) | The Raspberry Pi 4 / 400 deltas: display, native mode, card delivery | Working on a Pi |
| [boards/rw20/HARDWARE.md](boards/rw20/HARDWARE.md) | The RW20 board itself: parts, connectors, headers, the unpopulated XBee socket, the enclosure — with the teardown photos | Opening a unit, or probing a header |
| [IMPROVEMENT_PLAN.md](IMPROVEMENT_PLAN.md) | The single backlog — bugs and features with `file:line` | Before starting work, so you don't rediscover a known bug |

Each component directory also has a `CLAUDE.md` (authoring guidance for that component) and a
`README.md` (what it is and how to use it):
[native_apps](native_apps/CLAUDE.md) · [scummvm-arca](scummvm-arca/CLAUDE.md) ·
[vnc_client](vnc_client/CLAUDE.md) · [screen_mirror](screen_mirror/CLAUDE.md).

**The rule:** component docs describe their own code only. Device facts belong in
SYSTEM_ANALYSIS.md, open work belongs in IMPROVEMENT_PLAN.md. Link, don't copy.

### The boards in one table

| Board | Hardware | Display | Kernel |
|---|---|---|---|
| **RW20** (Steelcase RoomWizard) | TI OMAP3503, Cortex-A8 @ 600 MHz, **no GPU, no DSP**, 234 MB RAM | 800×480 LCD, legacy `omapfb`/`omapdss` (no DRM/KMS), projected-capacitive touch | our mainline 7.3.4 (vendor shipped 4.14.52), SysVinit |
| **Raspberry Pi 4 / 400** | Cortex-A72, 4 cores | vc4 KMS (fbdev emulation as `fb0`); the fallback `dtoverlay=v3d-only` gives the firmware framebuffer, 800×480 at boot, the monitor's own size on request | `raspberrypi/linux` pin, no U-Boot |

Details: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md), [boards/rpi4/README.md](boards/rpi4/README.md). All code is cross-compiled on the dev host and deployed over SSH — there is no local app to run.

**Capabilities are detected, not configured.** What a unit shows (touch tools, backlight, LEDs, rotation) follows what the unit has, never a board name or a config table: `native_apps/control_panel/cp_caps.h` is the one decision. The list and its inputs are in `native_apps/CLAUDE.md`.

---

## Quick Start

> **Cloning:** the teardown photos in [boards/rw20/photos/](boards/rw20/photos/) are stored in
> **Git LFS**. Run `git lfs install` once before cloning, or those files arrive as
> one-line pointer stubs (`git lfs pull` fixes an existing clone). Nothing in the
> build or deploy path depends on them — they are documentation only.

### Start here — `./arca.sh`

One menu over every path below. A card image written once produces a working unit at next
boot. It has **no logic of its own**: each item execs one of the scripts documented further down, and
every one of those stays non-interactive when called directly.

```bash
./arca.sh
```

```
  2) Update a booted device      ssh; backup, update, reboot
  3) Deploy apps                 ssh; source, bundle or release
  5) First boot of an imaged card  boot, wait for ssh, deploy

  6) Build a card image          offline; our root + bundle, one boot (deliver a unit)

  4) Device status               read-only
  7) Host build prerequisites    this machine; no device, no card
```

Which item you want depends on whether you are **delivering** a unit (item 6, then 5) or **developing**
on one (items 2 and 3); they differ in how many boots and how much toolchain they need.

### Before anything builds — `./setup-build-env.sh`

The one home for the **host** package set: the cross toolchain, `build-essential`, `cmake`, `python3`
with `PIL` for framebuffer decodes, the kernel-module deps `usb_host` needs, and `shellcheck`. It probes
what is missing, prints the exact `apt` line before running it, and installs only on `--install-deps` or
a TTY confirmation. `--scummvm` also clones the upstream ScummVM tree, which is gitignored and so is
absent from a fresh clone. ⚠️ **Run it from WSL** — every tool it looks for is absent from Git Bash, so
it refuses to run there rather than report a host that cannot build anything. The *cross-compiled*
dependencies are not its job and install themselves.

Measured in this project's WSL (2026-09-06; cross-compilers 2026-09-29): `shellcheck` 0.7.0, `gh`, `sfdisk`, `cmake`, `bc`, `bison`, `flex`, `git-lfs`, `python3` with `PIL` 10.4.0, and both cross-compilers (`arm-linux-gnueabi-*` soft-float for native apps and ScummVM, `arm-linux-gnueabihf-*` for `vnc_client`), 9.4.0 each. None of it is in Git Bash (`CLAUDE.md`, *Working from this host*).
A clean-container build (`build-env/`, see *Release prerequisites* below) found `gawk`, `openssh-client`, `kmod`, `pkg-config`, `unzip`, `rsync`, `cpio`, `perl`, `dosfstools` and `gcc-10` missing, so the script now lists them, and without root or `sudo` it fails instead of installing nothing.

```bash
./setup-build-env.sh --install-deps --scummvm
```

### Before anything deploys — `./tests/run-all.sh`

The host gate: every test that needs no device, in one command. It runs the shell suites in `tests/`, the
host-gcc regressions under `native_apps/tests/`, and `shellcheck` over every tracked script. `deploy-all.sh` and
`release.sh` **run it first and refuse to build if it fails**; `--skip-tests` on either is the override. `--list`
shows what it will run, `--self-test` runs its own negative controls, `--jobs=N` caps how many subjects run at once (default the CPU count), and exit **2** means it could not judge rather
than that a test failed. One suite needs root and reports itself SKIPPED without it, which the summary names — a skip
is never counted as a pass. Authoring rules: `tests/CLAUDE.md`.

The device half: `native_apps/smoke-first-screen.sh <ip> [binary ...]` (`--list`, `--out DIR`) stops the app loop, launches each native app, and gives its first frame one verdict (pass / did-not-start / started-died / black-screen / could-not-tell). The device CPU check: `native_apps/cpu-budget.sh <ip> [app ...]` (`--list`, `--help`) reuses the smoke runner's target list and init-script stop/restore. For each target it starts the app, lets it settle 5 s on its first screen, then reads `utime`+`stime` from `/proc/<pid>/stat` before and after a 10 s window with no other command running on the device. It grades `pass`, `over-budget`, `exited` (an app that died is never a pass) or `could-not-tell`, against the per-app table in the script's `cpu_budget()` function, which is the one home of the numbers. The init state is restored on every exit path. Host regression: `tests/cpu_budget_test.sh`.
`native_apps/files-hotplug-check.sh <ip> [--out DIR]` is the unattended Files check: it opens Files through `arca_tap`, pulls and re-plugs the stick by sysfs, and passes only if the right pane changed on the pull and gained its USB row on the plug (exit 0 / 1 / 2). `native_apps/build-openssl-deps.sh` stages the OpenSSL headers and link libraries (`build-and-deploy.sh` runs it when absent); `native_apps/refresh-ca-bundle.sh` rewrites `native_apps/data/ca-certificates.crt` from the WSL Ubuntu Mozilla bundle; why and the limits: `native_apps/CLAUDE.md`, `http.c` row.

`arca_profiles` (`/opt/games/arca_profiles`, source `native_apps/profiles_cli/`) is the command-line twin of the Control Panel **Profiles** page, for scripts and tests: `arca_profiles [--home DIR] list | add NAME [--first NAME] [--avatar N] [--restricted] | delete ID [--active ID] | rename ID NAME | show ID`. The first `add` migrates the account's own favourites and saves into the first profile (`--first` names it). `--home` points it at a copy of a home, which is how the host tests and a trial migration run without touching the real one. The registry layout is in `native_apps/common/profiles.h`; the backup item `native_apps/backup.d/profiles.item` copies `<home>/profiles`.

```bash
./tests/run-all.sh                  # everything
./tests/run-all.sh --scope=deploy   # skip the documentation checks
```

### Delivering a unit — build a card image, one boot

A card is one whole-card image built by `rootfs/make-card-image.sh --board rw20|rpi4` (root, WSL; default `rw20`): the board's boot files on p1, our root filesystem, the kernel modules and — by default (`--bundle`, else `build/release`; `--no-bundle` skips it) — every component, installed by
`rootfs/commission-offline.sh`. The unit works at first boot and never needs to be reachable. The Pi recipe: [boards/rpi4/README.md](boards/rpi4/README.md#delivering-a-pi-card). The rest of this section is common to both boards except the next paragraph.

**RW20 recipe.** p1 holds `MLO`, `u-boot.img` and the kernel.

```bash
sudo ./rootfs/make-card-image.sh --mlo <MLO> --uboot <u-boot.img> --kernel <uImage> (--modules-tree <dir> | --no-modules) [--bundle <tar.gz|dir> | --no-bundle] <rootfs.tar> <out.img>
```

`MLO` and `u-boot.img` come from `uboot/build.sh`, `<uImage>` from `kernel/build-image.sh`, the kernel modules from
`kernel/build-modules.sh --out <dir>` (`--modules`; `--help` has the default; it also runs `kernel/build-xpadneo.sh --kdir <built tree> --out <dir>`, which builds the third-party `hid-xpadneo.ko` against any built tree and which `kernel/rpi4/build-image.sh` calls for the Pi), the in-tree module tree (`<out>/modules` of `kernel/build-image.sh`, `--modules-tree`; required unless `--no-modules`), `<rootfs.tar>` from `rootfs/build-rootfs.sh`. The partition table is
generated at fixed positions, so no donor card and no vendor file is an input; write the finished image to the card from Windows.

**Common to both boards.** Make a bundle with
`./release.sh --stage-only`, or publish one with `./release.sh --tag <tag> --source-offer`. A larger card needs nothing extra: `S07growroot`
grows p3 to the end of the card at the first boot.

Every image is the same and carries no unit state: the unit names itself (`arca-<4 hex>`) and generates its SSH host key at the first boot, after
which `./deploy-all.sh <ip>` works (or the menu item *First boot of an imaged card*). ⚠️ **After reflashing a card, remove the unit's old host key in
both shells** (Git Bash and WSL keep separate `known_hosts`): `ssh-keygen -R <ip>` and `wsl.exe -e bash -lc "ssh-keygen -R <ip>"`. ⚠️ **A reflash also
wipes `/home/root/data`** (settings, scores, touch calibration, ScummVM saves) — export it first (Control Panel → Backup, or the archive `provision.sh` takes: `lib/CLAUDE.md`).

A publish is refused without its source offer: `./release.sh --tag <tag> --source-offer [--image <img>]... [--source-out <dir>]` publishes the bundle, `ludbox-source-<tag>.tar`, its `.sha256` and the images under one tag. `--image` needs it too. The offer (`rootfs/make-source-offer.sh`) is
assembled after the host gate and before the component builds; `--stage-only --source-offer` makes a development offer (`--allow-dev`: dirty tree or unpushed commit accepted; the name gets `-dev` only on a dirty tree).

**Release prerequisites and update signing.** `release.sh` runs `tests/leak_gate.sh` over what it builds and refuses on a leak or when the gate cannot judge (exit 2, e.g. no deny file). The gate reads a local, uncommitted deny file, by default `~/.config/arca/leak-deny.txt` in WSL (`ARCA_LEAK_DENY` overrides it; format in the `leak_gate.sh` header): create it before the first release and never commit it. For a build with nothing of the dev host in it use the neutral Docker image, `build-env/run.sh` (its stages, `--tag <tag>` to name the build, `--key <pem>` and `--key-mldsa <pem>` for the signed update asset and `--privileged` for the image stages; the update asset and bundle tarball land in `<out>/release/` are described in the `build-env/run.sh` header; steps in the `build-env/Dockerfile` header). The signed update asset `ludbox-update-<board>.tar.gz` (+ `.sig` and `.sig2`) needs two private keys in the environment, `ARCA_UPDATE_SIGNING_KEY=<pem>` (Ed25519) and `ARCA_UPDATE_SIGNING_KEY_MLDSA=<pem>` (ML-DSA-65), and an OpenSSL >= 3.5 for the signer: `ARCA_OPENSSL_PREFIX=<dir with include/ lib/ bin/openssl>`, else the one on `PATH` (a Buildroot host tree has one; this WSL's system OpenSSL does not). With neither key nor `--unsigned-update`, or with an older OpenSSL, `release.sh` refuses before building. The neutral Docker image carries a pinned OpenSSL 3.5 (`ARCA_OPENSSL_PREFIX` is preset), so `build-env/run.sh --key ... --key-mldsa ...` produces the signed asset; run the `kernel-rpi3 kernel-rpi4` stages before `bundle` and the bundle stage adds both kernel parts to the rpi4 asset. `--update-kernel-rpi3 <dir> --update-kernel-rpi4 <dir>` (the `--out` of `kernel/rpi4/build-image.sh --board rpi3` and `--board rpi4`; both or neither) add the two kernel parts, `update/kernel-rpi3/` and `update/kernel-rpi4/`, to the rpi4 asset, which serves both Pis; see `release.sh --help`. Every update asset also carries its board's payloads (`lib/arca-payload.sh`: the Pi GPU stack and N64 core, built by `rootfs/board/rpi4/build-gpu.sh`; `--payload NAME=TAR` names one, `--no-payload NAME` opts out, and an rpi4 asset without its tar, or with a tar that lacks a core or system `build-gpu.sh` names, is refused before the build; the `build-env/run.sh` stage `gpu` builds it) and the licence documents (`LICENSE.md`, `SOURCE-OFFER.txt`) in `/usr/share/doc/arca-licenses/`; a payload file a later release drops is retired through an unlink rule in `provision-rules.conf`, as for any file. `--unsigned-update` builds an asset that devices refuse, and cannot be combined with a key or published (`--tag`). Devices require both signatures, verifying `.sig` against `device-files/update-pubkey.pem` and `.sig2` against `device-files/update-pubkey-mldsa.pem` (installed by the provision rules); the private halves never enter the repository. The Wine Cellar component is built outside the container (`windows_apps/build-component.sh`, which records its source commit in `winlab.commit` beside `winlab.id`) and copied into the `arca-out` volume as `winlab/`; the `bundle` stage runs `build-env/winlab-fresh.sh` first and **refuses** (naming both commits and the rebuild command) a component with no `winlab.commit`, one built from uncommitted `windows_apps/` changes, or one whose `windows_apps/` (README aside) differs from the commit being released; it never rebuilds (host test `tests/winlab_fresh_test.sh`).

### Installing from a published release — no cross-compiler

Every other mode builds, so every other mode needs the ARM cross-compilers. Someone handed a device
has no toolchain, so a published release is installable directly over SSH:

```bash
./deploy-all.sh --from-release latest <ip>       # over SSH, to a set-up unit
./deploy-all.sh --from-release v1.0.0 <ip>       # a specific tag
```

The tarball's sha256 is checked against the digest GitHub publishes, and it is cached under
`build/release-cache/<tag>/`, so a second unit costs no second download. Digest mismatch refuses and
deletes the partial file. `v1.0.0` is the first published release (~125 MiB, one asset); the fetch
rules are in [lib/CLAUDE.md](lib/CLAUDE.md).

`--from-bundle <tar.gz|dir>` is the same install with a local bundle instead of a download.

### Getting SSH access to a generic card

A generic card carries no key and refuses SSH until the panel opens it; the steps are the user's, in [README.md → *Reaching the unit over SSH*](README.md#5-reaching-the-unit-over-ssh-optional) (measured on `.188`, 2026-10-11, including `KEY ONLY` after `ssh-copy-id` and `OFF` across a reboot).

### Developing on a unit — update, then deploy

Build/deploy loop for writing code; the unit runs our own root and takes key-only SSH. To look at the panel: `./fbshot.sh <ip> [out.png]` in WSL (one ssh; a KMS board is read through `arca_mirror --snapshot` because its app does not draw to fb0, else fb0 at the device's own stride; prints which; keep the PNG outside the repo).

```bash
# Update the system setup: backs the unit's per-unit state up first, installs, reboots
./provision.sh <ip>

# Build + deploy everything (native_apps first — it provides the launcher)
./deploy-all.sh <ip>
./deploy-all.sh <ip> vnc_client      # or one component;  --list  to see them
```

**Only our own kernel image is supported**; installing it is a manual step today ([kernel/README.md](kernel/README.md)),
and `provision.sh` does not write p1. It deletes no software. Its other flags:

```bash
./provision.sh <ip> --dry-run        # print the plan; change nothing
./provision.sh <ip> --no-usb         # no USB host mode at all
./provision.sh <ip> --status         # report current state; changes nothing
```

## Architecture

```
arca-linux/
├── arca.sh                      # Front door: a menu over everything below
├── deploy-all.sh                # Build + deploy all components
├── release.sh                   # Build + stage a bundle; --tag also publishes it
├── rootfs/                      # Our own root filesystem: Buildroot tree, make-card-image.sh (whole-card image), commission-offline.sh (its bundle installer), the set-hostname overlay file; board/<id>/ boot packs
├── boards/                      # Per-board references: rw20/ (SYSTEM.md, STOCK_SYSTEM.md, HARDWARE.md, photos/), rpi4/ (README.md), bbb/photos/
├── kernel/                      # Our kernels: 7.3.4 for the RW20 (patches, DTS, drivers, build-image.sh) and rpi4/ (Pi kernel build)
├── retro/                       # libretro cores behind our frontend (retro/README.md)
├── provision.sh                 # Update a unit over SSH: backup, install the plan, reboot
├── lib/                         # Sourced, never executed
│   ├── arca-identify.sh         # Is this our root; which partition, by content/position (root, log)
│   ├── arca-provision.sh        # provision-rules.conf -> a plan
│   ├── arca-ssh.sh              # The one "can I reach this device" gate
│   ├── arca-release.sh          # Resolve + fetch + verify a published release
│   ├── arca-bundle.sh           # The release-bundle layout, both directions
│   └── arca-board.sh            # Which board (rw20 or rpi4), from /proc/device-tree/compatible
├── device-files/                # Installed onto the device verbatim
│   ├── arca-app                 # App respawn loop; arcamond = init for the history daemon
│   ├── xpad-modules             # modprobe the controller modules (S89); usb-storage-modules (S88): sticks
│   └── provision-rules.conf     # What the device ends up with
├── LICENSE.md                   # MIT, plus the third-party enumeration
├── SYSTEM_ANALYSIS.md           # Cross-board device facts and rules
├── native_apps/                 # C apps (games, launcher, tools)
├── browser_games/               # HTML5 games + LED control
├── scummvm-arca/                # ScummVM backend
├── usb_host/                    # USB host mode + Xbox controller modules
├── bluetooth/                   # BlueZ + btmon, BT modules (incl. rfcomm), RTL8761CU firmware, boot start and an event-driven watcher (one `dbus-monitor`: reconnects bonded devices after `hci0` is re-created or `bluetoothd` restarts, runs `arca_btlst` to give a pad link a 2 s supervision timeout); BlueALSA (a2dp-source, hfp-ag)
├── wifi/                        # wpa_supplicant staged from the Buildroot target tree, the `wifi` device-file group (S92wifi, DHCP script)
├── uboot/                       # Our own mainline U-Boot v2026.10 board port (rw20-board.patch), build.sh and BUILD.md; host build only
├── screen_mirror/               # Framebuffer mirror (RFB + noVNC in a browser), view-only unless remote control is on, the `mirror` device-file group (S93screen-mirror)
└── vnc_client/                  # VNC remote desktop viewer
```

### Separation of Concerns

| Layer | Script | Runs |
|-------|--------|------|
| **Front door** | `arca.sh` | Whenever you'd rather not remember the flags (composition only) |
| **Card image** | `rootfs/make-card-image.sh` | Once per card (offline, WSL root); runs `rootfs/commission-offline.sh` over it unless `--no-bundle` |
| **Update a unit** | `provision.sh` | Per update (SSH; backs up first, reboots) |
| **Deploy all** | `deploy-all.sh` | After setup (builds + deploys everything) |
| **Build + stage + publish** | `release.sh` | Per release |
| **App launcher** | `device-files/arca-app` | Every boot (respawn loop, reads `/opt/arca/default-app`) |
| **Project deploy** | `*/build-and-deploy.sh` | Per project (build + deploy + app manifests) |

Each project's `build-and-deploy.sh` handles building, deploying binaries, and installing
`.app` manifests to `/opt/arca/apps/` for the visual launcher.
System setup is done once by `provision.sh` — no duplication across projects.

### Plug-in file formats

**`.app` manifest.** `app_launcher` scans `/opt/arca/apps/*.app` and renders them as a touch grid. The format is INI: `name=`, `exec=`, `icon=` (PPM P6), `args=` (one of `fb,touch` / `fb` / `touch` / `none`), and optionally `requires=touch` (the launcher hides the app on a unit with no touchscreen; `native_apps/app-manifests.sh` writes it only when set) and `pinned=yes` (the tile sorts before the unpinned ones, and a launcher folder offers no HIDE on it; any other value is unpinned; `app_before()` in `app_launcher.c`, host test `native_apps/tests/launcher_folder_test.c`).  `keep=yes` shows the tile anyway when its grid (home or folder) would otherwise show none, though the hidden-apps list hides it (the rules, `pinned` as order only included, are in `common/tile_set.h`; `control_panel` and the Wine Cellar Files tile carry it). `cpu=max` makes the launcher hold the CPU at its top clock while that app runs and restore it after any exit (`common/cpu_hold.c`; no-op without cpufreq). `settings=<command> [args]` (at most three words; `AppManifest.settings`) adds GAME SETTINGS... to the tile's long-press menu: the launcher runs it in the foreground like `exec`, with `<grid apps dir> <tile stem>` appended, and returns to the grid, or, when the screen exits with 76 (the Game settings page's START button, `launcher_settings_start()` in `app_launcher/priv_argv.h`), starts that tile; the install tile opens it first and starts only on 76 (`common/tile_set.h`; without the key the menu has no such item). `shortcut=yes` marks a manifest the launcher itself wrote for ADD TO HOME: the tile menu then offers REMOVE on it (which deletes the manifest and the files it owns, `tile_set_remove`) and offers no ADD TO HOME. `target=<path>` names the file the shortcut starts (a retro game's ROM; for a Wine Cellar game the folder's own `w-*.app` for it): a manifest whose target is gone loads as no tile, so a shortcut never outlives its game (`app_manifest_load`, `common/shortcut.h`, host test `native_apps/tests/shortcut_test.c`). Shortcuts are the `sc-<kind>-<8 hex>.*` files of the home apps dir.
**Each component's deploy script writes its own manifests and icons** — that is how projects plug into the launcher with no central registry.

**Backup item.** `/opt/arca/backup.d/<id>.item` (`<id>` is `[a-z0-9_-]+`) says what part of the state one component owns: INI like the manifest, `name=` (shown in the UI), `paths=` (space separated, relative to `/`, no whitespace
inside a path, globs allowed, a directory carries everything under it), and `unit=` / `secret=` / `reboot=` each `yes|no` (measured on or tied to this unit / holds a password or key / takes effect only after a reboot), and optionally `board=yes` (valid only on the board it was made on, e.g. `touch.item`: the export records `board=<id>` in the info member and an import on another board skips the item with one `board <id> skipped` line; an archive with no board restores it), and optionally `default=no` (absent = yes): the item starts unmarked in the Control Panel export view, e.g. the pictures library, and is marked again when restored. Optionally `files=yes`: the item's paths are not archived but copied as plain files into `ludbox-files-<host>/<path>` beside the archive (named in the info member as `files=` and `fileids=`), copying only a file that is missing or differs in size or in mtime by more than 2 s (FAT's granularity), never deleting; on a vfat/msdos/exfat target a name FAT forbids or a case twin is skipped, on vfat/msdos also a file over 4 GiB-1, each reported as a `skipped <reason> <path>` line after `files copied=<n> unchanged=<n> skipped=<n>`, and the bytes to copy are checked against free space before any write. Import copies those ids back from the folder; an archive without `fileids=` restores them from the tar (the large items: `retro-roms.item`, `scummvm-games.item`, `pictures.item`). Optionally `note=` (free text, one line): shown in a dialog when the user ticks the item in the export view, e.g. that ScummVM games are backed up only from `/home/root/data/games`; `arca-backup items` prints it as a `note <id> <text>` line after the item's own. Instead of `paths=`, `line=<path>:<prefix>` backs up one line of a shared file: the first line of `<path>` (relative to `/`) that starts with `<prefix>` travels as the member `tmp/ludbox-line-<id>`, and restoring replaces only that line (added if absent) through a same-directory temp file that keeps mode and owner, so other lines are never touched; an archive without the member changes nothing (`rootpw.item`: `line=etc/shadow:root:`). Optionally `zonelink=<namefile>:<link>:<zonedir>` (`timezone.item`: `etc/timezone:etc/localtime:usr/share/zoneinfo`): the link is never archived (every link in an archive is refused); after the name file is restored the link is recreated to `/<zonedir>/<name>`, the name limited to `[A-Za-z0-9_+-]` and `/`, no `..`, and an existing file under `<zonedir>`. Items may overlap (a games directory and the option files inside it): a path in two selected items is archived and restored once.
The component's deploy script and `--bundle` copy its `backup.d/*.item`; `device-files/backup.d/` goes through `provision-rules.conf`. `/usr/sbin/arca-backup` (`device-files/arca-backup`) reads these files and nothing else, so a new app is backed up by shipping one.

## Projects

1. **Native Apps** — Direct framebuffer C apps: games, the launcher and Control Panel, Ludfin and Ludkino (Jellyfin), Pictures, Files, tools. USB input fully supported: keyboard, mouse, and Xbox 360 controller via unified evdev polling.
2. **Browser Games** — HTML5 brick breaker with LED feedback
3. **ScummVM** — Custom backend for classic point-and-click adventures (OPL/AdLib music, touch controls, virtual keyboard). Independent evdev input: keyboard, mouse, and gamepad.
4. **VNC Client** — Lightweight VNC viewer for remote desktops with keyboard/mouse forwarding (~5% CPU, bilinear scaling)
5. **Retro cores** — libretro cores behind our own frontend (`retro/README.md`)

The **App Launcher** is a visual grid shell deployed by `native_apps/build-and-deploy.sh`.
It scans manifest files from all projects and displays them as touch-friendly icon tiles.
The init script respawns it automatically when an app exits. Keyboard and Xbox pad drive the launcher and the Control Panel (arrows, Enter/Space, Esc/Backspace back); Up from a top row stays in the grid; LB/RB/Tab reach the top bar. The Input page's keyboard, pad and mouse testers exit by holding Esc / pad Select or Start / both mouse buttons for 1.5 s.

For hardware specs, see **[Subsystems](SYSTEM_ANALYSIS.md#3-subsystems)** in the device reference.


---

## Project Status

See **[IMPROVEMENT_PLAN.md](IMPROVEMENT_PLAN.md)** for the current backlog. Highlights:

- Known bugs are catalogued there with `file:line` references.
- **We build our own kernels**: mainline Linux 7.3.4 for the RW20 (`kernel/build-image.sh`; the vendor kernel is 4.14.52) and a pinned `raspberrypi/linux` for the Pi (`kernel/rpi4/`). The RW20 image keeps `omapfb`, so the runtime
  bpp switching ScummVM and the VNC client depend on is unaffected, and touch ships as a loadable `.ko` (`kernel/README.md`).
  See [Kernel policy](SYSTEM_ANALYSIS.md#7-kernel-policy).

## A note on secrets

`vnc_client/vnc_client.conf` is **gitignored** because it holds a plaintext VNC password.
Copy the template to create your own:

```bash
cp vnc_client/vnc_client.conf.example vnc_client/vnc_client.conf
# then edit host/password
```

## Licence, and one no-warranty note

This project's own code is **MIT**. Two things it distributes are not, and both carry obligations that
MIT does not — the `scummvm` binary and its data (GPL-3.0-or-later), and the three controller kernel
modules (GPL-2.0-only, written source offer). Everything is enumerated in
[LICENSE.md](LICENSE.md), which is also where MIT's *scope* is stated: it governs the source and does not
decide the licence of a binary it is linked into.

⚠️ **No warranty, meant literally.** Our kernel replaces the vendor's on the boot partition, and
recovering a unit that will not boot means reaching the card — which means opening the case. That is
feasible and it takes experience; an inexperienced attempt can break the enclosure.

Steelcase and RoomWizard are trademarks of their respective owner. This project is unaffiliated with,
and not endorsed by, Steelcase.
