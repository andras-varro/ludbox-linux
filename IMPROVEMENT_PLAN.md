# Improvement Plan

**Open work only.** Finished items are not listed here — the code and `git log` are the record.

**How to read this**

- **B**n = bug, **F**n = feature, **D**n = doc/infra, **C**n = cleanup. IDs are never reused or
  renumbered, because commit messages cite them. ⚠️ **Nothing outside this file may cite one** — an entry
  is deleted the moment it closes, so any citation elsewhere has a scheduled expiry built in
  (`tests/doc_check.sh` group B counts them, resolving or not). To find a closed one: `git log --grep=B13i`.
- **Status is one word after the heading:**

  | Status | Means |
  |---|---|
  | `open` | Nothing has shipped. Found by reading the code; not reproduced on the device. |
  | `open, confirmed <date>` | Reproduced — on the panel or by running the command. Still unfixed. |

- **A recorded cause and a prescribed fix are both hypotheses.** `open, confirmed` means the
  *symptom* reproduced and nothing more. Reproduce it, then find the cause yourself; and when an
  entry says "compare with X", read X. See `CLAUDE.md` → *Working style*.
- Kernel work is in scope; the image is `kernel/build-image.sh` on mainline 7.3.4. What stays excluded is in [Out of Scope](#out-of-scope).

**Before starting anything, read [`SYSTEM_ANALYSIS.md`](SYSTEM_ANALYSIS.md) §1 — *Read this first*.**
Device facts live there; this file holds only what we intend to *do* about them.

---

## Needs a human at the panel

- **Pi 3: Bluetooth audio with the hang detection.** The Pi 3's onboard controller (BCM43430A1) wedged under a headset on
  v3.3.0; since then `device-files/bluetooth` gained the tx-timeout recovery and `probe-watch`, neither run on a Pi 3 under load.
  Ask: a long Retro session and a long Ludfin session with a BT headset on a Pi 3 with the current build; answer is a description
  (did sound stop, did it come back without a re-pair), plus the unit's `logger -t bt-recover` lines, read over SSH.

Past an app's first screen a check is scripted with `arca_tap` (`CLAUDE.md` → *Non-obvious
constraints*); what still needs a human is what an eye or a finger judges, and panel time is the project's scarce
resource: price the check before requesting it, group requests into **one checklist**, split an item when
only part of it is gated, and record the answer with the confidence it was given — "I think it works" is a
hedge, and a verdict is a weaker answer than a description, so say which one the next item needs.

---

## Bugs

Operator reports against v3.2.2 (2026-12-03); not reproduced unless the status says so.

### B101. Bluetooth: a silent controller hang with only a pad connected is never detected — open, 2026-12-14

Measured on the Pi 400 (BCM4345C5 on the UART): the controller hung during play with no kernel error; links stayed "connected"
in the kernel and in BlueZ (so the Bluetooth page showed them connected), and the pad and speaker retried for minutes unanswered.
The first HCI command afterwards (a scan) timed out and the existing tx-timeout recovery in `device-files/bluetooth` rebound the
controller. `probe-watch` in that script now sends that scan when bluez returns `org.bluez.Error.Failed`, which a hang under
A2DP produces; with only a pad connected nothing fails on the bus, so nothing probes. Workaround: Settings → Bluetooth → SCAN.
Candidate trigger, not designed: an input client seeing a connected BT pad go silent while the user is touching other inputs; the
probe would be a `bt_ping` (one HCI command) called from `native_apps/common/gamepad.c`, `native_apps/retro/retro_input.c`,
ScummVM `arca-events.cpp` and `app_launcher`.
**State 2026-12-17:** trigger built. `bt_ping_input`/`bt_ping_pad_gone` in `native_apps/common/input_scan.c` (called from `gamepad.c`, `retro_input.c`, `arca-events.cpp`) write `pad-silent` to the watcher's `probe.fifo` when a BT pad that was heard goes quiet while another input is used; `probe_loop` scans once per gap. Measured on a Pi 400 with a simulated BT pad: one probe logged. **Left:** a real hang recovered this way; retro and ScummVM hooks not exercised on a unit.
**Done when** a hang with only a pad connected is recovered without the operator, by an event-driven trigger (no polling).

---

## Features

### F106. Support BeagleBone Black boards — open, operator idea 2026-10-01, future

The operator inherited many BeagleBone Black boards (photos: `boards/bbb/photos/beaglebone-black-board-{1,2}.jpg`). **Measured from the
photos:** TI AM3358 (Cortex-A8, 1 GHz — also no hardware integer divide), TPS65217C PMIC, 512 MB DDR3,
eMMC, SMSC LAN8710A PHY, an NXP HDMI framer to micro-HDMI, USB-A host, mini-USB, microSD, P8/P9 headers.

**Inferred, not built:** our apps need only `/dev/fb0`, evdev and ALSA, so the differences are board-specific —
no touch panel, other LED/backlight/watchdog paths, no speaker GPIO or bezel, 5 V power. That points to a
**board-profile layer** under `common/hardware.c`, `common/touch_input.c` and `provision.sh` rather than
`#ifdef`s. Our binaries are soft-float against the Arca rootfs while stock BBB Debian is hard-float, so
this ties to our own root filesystem (`rootfs/`; one rootfs for both boards). A BBB wants a mainline kernel with DRM fbdev emulation; the
Steelcase RoomWizard stays on omapfb, which the 7.3.4 image keeps (`panel-dpi`, per `kernel/README.md`). **Done when** the first question is answered: which board-specific
paths a launcher plus one game actually touch, listed from a BBB boot.

**Future scope, operator-agreed, not scheduled:** mouse-only operation of the launcher, Control Panel and games, for a unit with no touch and no keyboard or pad. The operator has a RoomWizard whose touch is broken, and a BeagleBone has no touch. The mouse pointer in the launcher and the Control Panel exists and is operator-verified; the games still take no mouse pointer.

### F175. Wine Cellar: two things still unexercised — open, 2026-12-09

The page now installs from a stick that holds the signed asset, downloads with a progress dialog and CANCEL, and keeps its focus across it; the bottles export, a simulated re-flash and the import were measured on a Pi 400. Not yet run: (1) a restored bottle's game starting after the import; (2) an install from a FAT or exFAT stick (measured only from an ext4 one). A real re-flash cannot be done remotely: `provision.sh` and the updater keep the data. **Done when** both are run on a unit and the result is recorded in the commit message.

### B106. Wine Cellar: a Windows program can rewrite the update config and the signing public keys — open, measured 2026-12-17 on the Pi 400

Units have only root, and SSH is key-only (`rootfs/board/arca/overlay/etc/ssh/sshd_config`: `PasswordAuthentication no`, `PermitRootLogin prohibit-password`, enforced by `rootfs/check-rootfs.sh`). `device-files/arca-update` sources `/etc/arca-update.conf` as shell (line 89; it sets `UPDATE_REPO`, the base URL is line 91) and verifies every download against `/etc/arca-update-pubkey.pem` and `/etc/arca-update-pubkey-mldsa.pem` (lines 58-59). **Measured** from a shell in the chroot, started the way `windows_apps/run.sh` starts Wine (`chroot` with no user change, lines 49 and 71): it is uid 0. `Z:` maps to the chroot's `/` (line 42), which alone does not reach the unit's `/etc`, but `run.sh` mounts `proc` and binds the whole `/dev` into the chroot (lines 13-15), so `/proc/1/root/etc/arca-update-pubkey.pem` and `arca-update.conf` are the unit's own files and `test -w` passes on them, and the raw root partition `/dev/mmcblk0p3` is there too. A Windows program reaching them as `Z:\proc\1\root\etc\…` is **inferred** (not opened through `wine`). Root in a chroot cannot be confined by mounts alone; the candidates are running Wine as a non-root user (the users-other-than-root feature) plus binding only the `/dev` nodes it needs. Operator decision 2026-12-17: measure and document; no fix made. **Done when** Wine runs without uid 0 and is shown unable to write those files, or the operator records the risk as accepted.

### B110. `arca-backup items` takes 9.5 s on the RW20 — open, measured 2026-12-17

Measured on the RW20 (30 items, mostly sys time): the cost is the `sed`/`head`/`tr` forks per item in `getkey()` in `device-files/arca-backup`. The Control Panel Backup page now reads the list in a child process with BACK live and "READING..." shown, so it no longer freezes, but the list still takes about 14 s to appear there. The stick probe with no stick takes 0.06 s; a mount with a stick in is not measured. A shell-builtin `getkey()` (one read loop per item file) is the candidate. Reaches a unit only by `provision.sh`. **Done when** `arca-backup items` takes under 1 s on the RW20 with the same items and its output is byte-identical.

### B111. `arca_tap tap` does not register in the Control Panel; `arca_tap key BTN_DPAD_LEFT` moves no focus there — open, reported by a worker 2026-12-17

Seen on the RW20 while screenshotting the Update page dialogs: taps through `arca_tap` (with `remote_tap` on) did nothing in `control_panel`, reproduced; keyboard arrows and pad A/B through `arca_tap` did work. Not known whether this is the tool, the Control Panel's touch node choice, or the D-pad mapping. **Done when** the cause is found and a scripted tap and a scripted D-pad press move the Control Panel, or the limit is written into `native_apps/CLAUDE.md` → *Scripting touch*.

### F180. Wine Cellar: a 32-bit setup's 16-bit stage and the InstallShield 3 installer through otvdm — open, operator decision 2026-12-15

16-bit (NE) programs run through otvdm and `windows_apps/winevdm-shim.c` (`windows_apps/README.md`, 16-bit programs). Two installers are not
taken to the end. A 32-bit setup whose Install button starts a 16-bit stage was driven to its Welcome page only: it needs its language DLL
in `C:\windows\system32` (it starts itself again from `Temp` and deletes the DLLs it unpacked there) and the global Windows 98 version.
And the 16-bit InstallShield 3 installer with our build stops past its licence dialog (it ran to its end with otvdm's prebuilt release).
DOS programs through the shim stop in otvdm's first-megabyte setup (README Findings). **Blocked 2026-12-17:** neither installer is on the
Pi 400 any more (its data folder is empty); the operator has to put both back.
**Done when** the 32-bit setup's 16-bit stage runs in an install session and the InstallShield 3 installer runs to its end with our build
(or the measurement that stops each is in `windows_apps/README.md` Findings).

### F179. RW20 kernel: ISO 9660 and UDF, so Files mounts disc images — open, config done 2026-12-17

`kernel/config-7.3.4` builds `CONFIG_ISO9660_FS` (with Joliet and zisofs) and `CONFIG_UDF_FS` as modules (`udf` needs `crc-itu-t`). Measured
on the RW20: the three modules, built for its running `7.3.4-arca4` and copied in by hand, load, `/proc/filesystems` lists both, and a
small ISO mounts loop read-only; a UDF mount and the Files app's own offer (`native_apps/file_manager/file_manager.c`, the
`/proc/filesystems` check) were not run. `kernel/ARCA_KERNEL_N` reads 1 while that unit runs `arca4`, so a plain rebuild's modules
would not load there. The Pi kernel config (`kernel/rpi4/arca.config`) names neither option; `bcm2711_defconfig` was not checked [unverified].
**Done when** the next RW20 image carries both modules and Files mounts an ISO and a UDF image on a unit.

### F182. USB storage: mount ext and exFAT sticks, not only FAT — open, operator request 2026-12-16

`device-files/arca-storage` mounts vfat only (`mount -t vfat`, line 155). `probe_fstype` already recognises exfat, ntfs and ext (0xEF53 at byte 1080) and reports them UNSUPPORTED, so Files never offers such a stick. ext4 is built into both kernels (`CONFIG_EXT4_FS=y` in `kernel/config-7.3.4` and `kernel/rpi4/arca.config`), so ext needs only the mount path and eject's sync; the script's header gives no reason ext was left out. exFAT is unset in `kernel/config-7.3.4` (`CONFIG_EXFAT_FS`), so the RW20 needs that option; the Pi kernel config was not checked [unverified]. exFAT is the default format for sticks over 32 GB. NTFS is out of scope unless asked. Operator view: a Linux device that cannot read an ext stick is a faux pas.
**State 2026-12-17:** `arca-storage` mounts ext4 and exFAT (`mount_spec`), `tests/arca_storage_test.sh` covers it, `CONFIG_EXFAT_FS=m` is in `kernel/config-7.3.4`. Measured: both mount, list, copy and eject through the script on a Pi 400 with real media; on an RW20 only loop images (exfat.ko copied by hand). **Left:** a real stick on an RW20 after the next image, and Files driven on both.
**Done when** an ext4 stick and an exFAT stick each mount on an RW20 and a Pi, Files lists and copies from them, eject unmounts cleanly, and `arca-storage`'s header comment and its host test are updated.

### F183. Fluent app switching: no black screen between launcher, Control Panel and apps on the Pi 4/400 — open, operator request 2026-12-16

Reported on a Pi 400: opening Brick Breaker shows about 2 s of black before its start screen, and going back to the launcher takes about as long; ScummVM, Snake, SameGame and Control Panel <-> launcher are similar. The operator asks for fluent switching, not a fade. **The black is gone (measured 2026-12-17, black-frame sampler on the unit):** `fb_fade_out()` in `native_apps/common/framebuffer.c` is a no-op kept for its callers, the apps no longer clear to black on exit, `fb_set_bpp()` redraws the visible frame across a 16/32 bpp change, the launcher in `--folder` mode skips its shutdown clear and ScummVM holds the last frame until something draws. Black time on exit is now 0 ms for Control Panel, Files, Pictures, Ludfin, Ludkino and Wine Cellar on both boards, and ScummVM 0 ms (RW20) and 4 ms (Pi: the bpp change zeroes the buffer before the redraw). Pi 400, launcher press to app process: Brick Breaker 1140 -> 620 ms, Control Panel 1250 -> 660, Frogger 1260 -> 720; app exit to launcher redrawn: about 800 ms. RW20, tap to app process: Brick Breaker 810 -> 130 ms, Control Panel 940 -> 150, Frogger 1010 -> 130. **Left:** the Pi spends ~600 ms between the key press and the app process existing, and ~700-800 ms from app exit to the launcher drawn again (bpp reset, `fb_init`, layout, manifest re-scan, redraw), neither profiled, during which the old frame stays up; Control Panel's own start-up (about 600 ms to its first frame on the RW20, not re-measured); the Pi press-to-process figure includes `arca_tap`'s uncertain press time (about +-150 ms). **Done when** the launcher's start and return cost is profiled and either under a target the operator agrees (e.g. 0.5 s) or explained, or the operator accepts the current figures.

### F184. One tile menu for the launcher and Wine Cellar: start, hide, show all, on the same hidden list the Apps page edits — open, operator request 2026-12-17

Today the two sides already share the hidden-list format and loader (`native_apps/common/hidden_apps.h`; the home list is `/opt/games/hidden_apps.list`, a folder keeps `<folder>/hidden_apps.list`), but only Wine Cellar (`app_launcher --folder`) has the long-press menu: it is gated on folder mode in `native_apps/app_launcher/app_launcher.c` (`folder_title &&` in the hold and dialog paths) and its code is static in that file. The Control Panel Apps page (`control_panel/apps_page.c`) knows only `/opt/arca/apps` and carries its own manifest scan. **Wanted:** the menu becomes a feature of the shared grid widget (`common/icon_grid.c`), enabled on the home launcher too and writing the same list the Apps page edits; touch/mouse hold 600 ms, pad/keyboard hold on the launch key plus one direct menu key; the Apps page takes a grid directory, and Wine Cellar gets a "Show/Hide apps" entry that opens it for its own list (storage unchanged). Not measured: which pad button is free for the direct key, how a Control Panel page takes an argument. **Done when** a hold on a home tile hides it, the Apps page shows it hidden, Wine Cellar's Show/Hide opens the same page for its list, and both grids run the one implementation, on touch, pad and keyboard.

### F185. Wine Cellar: add a program that has no installer — open, operator request 2026-12-17

A single-exe game, or a folder whose game starts from one exe, can be added today only over SSH: copy the folder into the bottle's `drive_c`, then `run.sh "winentries add <path to .exe in the chroot> [name]"` (`windows_apps/README.md`); the exe starts with its own folder as the working directory (`windows_apps/winsession.sh`) and the tile takes the exe's icon. There is no UI step and no copy from a stick. **Wanted:** an "Add program" action in Wine Cellar that picks a folder (stick or the bottle) and an exe in it, copies the folder into `drive_c` when it is not there, and runs `winentries add`. **Done when** a single-exe game and a folder game copied from a stick each get a working tile from the panel alone, on both boards.

### F186. Reorder tiles in the launcher and Wine Cellar — open, operator request 2026-12-17

There is no order storage today: both grids sort by their own default rule. **Wanted:** a "Move" entry in the shared tile menu (F184) that moves the focused tile by arrows, pad or drag and saves an order file next to each grid's hidden list (listed tiles first in list order, the rest in default order after them), one implementation in the shared grid code with a host test like `native_apps/tests/hidden_apps_test.c`. The Apps page (`native_apps/control_panel/apps_page.c`, opened per grid with `--grid`) is the second place to set the order: move a row up or down there, with a page setting "hide hidden apps" that drops hidden rows from the list so sorting works on what is actually shown. Open: whether the Apps page's reset also clears the order. **Done when** a moved tile keeps its place across a restart in both grids, the Apps page reorders the same file with hidden rows optionally left out, and a new app appears after the ordered ones.

### F187. Launcher shortcuts to a retro game or a Wine Cellar game — open, operator request 2026-12-17

A shortcut is an ordinary `.app` manifest, so it needs no registry and the Apps page, hiding and order (F184, F186) apply to it unchanged. **Wanted:** "Add to home" in the retro picker (it already has favourites and a 600 ms hold, `native_apps/retro_picker/retro_picker.c`) writing a manifest that starts that ROM with its system's configured core (no per-ROM core override exists), and the same entry in Wine Cellar's tile menu writing one that runs the game's existing start script. A shortcut whose target is gone must not show a dead tile. A tile that is not built in (a shortcut, a Wine Cellar program entry) can be removed, not only hidden, from the same Apps page row (and the tile menu): removing deletes its manifest or entry; built-in apps offer hide only. Not checked: whether a component deploy or `provision.sh` deletes manifests it did not write. **Done when** a retro shortcut and a Wine shortcut each start their game from the home grid on both boards, and removing the game removes or hides the tile.

### F188. Launcher list view and small icons — open, operator request 2026-12-17

The home grid now holds enough tiles that a denser view would help. There are three grid/list widgets in `native_apps/common/`: `icon_grid` (the launcher, Wine Cellar, the Control Panel home; paged, one size, no list mode), `tile_grid` (scrolling art tiles with captions: Ludkino's poster grid, Pictures) and `list_view` (rows: Files, the retro picker, Ludfin, the Control Panel pages). **Wanted:** a view switch per grid (normal icons, small icons, list), stored next to the grid's hidden list, reusing `tile_grid`/`list_view` rather than adding a fourth widget, with touch rectangles and pad focus following the layout. Open: smaller icon sizes from the existing PPM icons (scaled or a second size). **Done when** the launcher and Wine Cellar can each switch between the three views, the choice survives a restart, and every view works on touch, pad and keyboard on both boards.

### F177. Pi 4/400: KMS display (`vc4-kms-v3d`) so GPU cores render to the screen without a read-back — open, operator decision 2026-12-14, future

On the Pi the display is the legacy firmware framebuffer (`/dev/fb0`) and V3D is only a render node, so a GLES core's frame is
rendered on the GPU, read back with `glReadPixels` and copied into `/dev/fb0` (`native_apps/retro/retro_hw.c`). Measured on the
Pi 400 in Crazy Taxi (Flycast): the read-back costs ~9.4 ms of a 16.7 ms frame (5.2 ms GPU wait + 4.2 ms Mesa de-tile; the
stats line's `rd`/`swz`); async 2-PBO and `GL_BGRA` reads were each slower. Frame skipping (the Game options page) is the
current answer and is enough for the games tried. With KMS, EGL on GBM could scan out the core's buffer directly. **Cost, why it is
future:** every component assumes `/dev/fb0` (native apps, ScummVM, `vnc_client`, `screen_mirror`); the KMS fbdev emulation would
need the native-mode sizing (`common/fb_native.c`, mailbox EDID), the bpp switch and the crash heal in `device-files/arca-app`
re-done or re-tested, and the retro frontend needs a DRM/GBM output path. Pi only: the RW20 has no GPU and no KMS. **Done when**
the Pi image boots on KMS with every component drawing correctly, and a GLES core presents with no read-back, measured in the
stats line.

### Potential ideas (not planned)

Recorded so they are not lost; none has an owner or a design.

- Meeting or home dashboard: clock, weather and a calendar (ICS) feed, with the red and green LEDs as busy and free, the device's original role.
- Home Assistant or MQTT control panel: buttons on the touch screen, state shown on the LEDs. Operator decision: Alexa integration is not a goal (no public local API).
- Notification display: an HTTP push (for example ntfy) shown on screen with an LED flash.
- Touch drawing board or whiteboard.
- Ambient sound or white-noise generator on `common/audio_gen.c`.

## Structural and cleanup

---

## Out of Scope

Recorded so the decision is not re-litigated. Anything needing a connector, a populated device or a wire
is out under [`#8-hardware-policy`](SYSTEM_ANALYSIS.md#8-hardware-policy); a kernel config symbol on its own
blocks nothing, since we build the image. Requesting GPL source from Steelcase stays ruled out and
is needed for nothing ([`#7-kernel-policy`](SYSTEM_ANALYSIS.md#7-kernel-policy)).

| Item | Blocked by | Detail |
|------|---|---|
| Enable the two EHCI USB host ports | **Nowhere to plug in** — no second USB connector and no unpopulated footprint on the board, so `CONFIG_USB_EHCI_HCD` is not what blocks this and an image we build gains nothing here | [`#36-usb`](SYSTEM_ANALYSIS.md#36-usb) |
| SPI | Four controllers `okay` in the DT and `CONFIG_SPI` unset, but **nothing is on the bus** — no children are declared, and putting a device there needs a wire | [`#314-what-is-not-present`](SYSTEM_ANALYSIS.md#314-what-is-not-present) |
| Piezo buzzer on TWL4030 PWM | **Needs a wire**, and all 3 dmtimer PWMs are taken; `CONFIG_PWM_TWL` is the cheap half | [`#39-i2c`](SYSTEM_ANALYSIS.md#39-i2c) |
| `omapdrm` instead of `omapfb` | **Operator decision: the 7.3.4 image keeps `omapfb`** (`panel-dpi`, [`kernel/README.md`](kernel/README.md#driver-state-on-734)); `omapdrm` would break the runtime bpp switching and the DSS overlay sysfs | [`#7-kernel-policy`](SYSTEM_ANALYSIS.md#7-kernel-policy) |
| Ambient-light sensor / auto-backlight | **No such hardware.** The teardown found no sensor and, decisively, no aperture, window or light pipe anywhere in the enclosure — a sensor would have nothing to sense even if fitted. ⚠️ Do **not** probe for it: `pv02_app 5` can hang I2C bus 1, which carries the PMIC. *Time-of-day* dimming needs no sensor and is still available. | [`#39-i2c`](SYSTEM_ANALYSIS.md#39-i2c) |
| Serial console | Located and pinned out (`P4`), then declined: the recovery loop is *pull the card, reimage, DHCP, SSH*, and since NAND and U-Boot stay untouched the card **is** the entire failure surface. Serial would add boot visibility, not recovery capability. Revisit only if NAND or U-Boot ever get written — or once we are iterating on our own images (F101), where serial is the only channel that shows *why* one failed to boot, though fitting `P4` is itself a board change. | [`#312-serial-ports`](SYSTEM_ANALYSIS.md#312-serial-ports) |

**Note:** enabling **UART3** as a `ttyO2` is *not* in this table — it may be reachable by patching the
appended DTB, which needs no kernel source ([`#312-serial-ports`](SYSTEM_ANALYSIS.md#312-serial-ports)).

⚠️ **Operator ruling, 2026-09-06: no further USB work beyond USB audio.** Enumeration-at-probe is closed
and that is a result rather than a gap — three mechanisms read out of the MUSB driver were each applied
and **refuted on hardware**, and the answer that ships is the one-tap RESCAN, verified on a panel. Before
anyone proposes a fourth theory, read the refuted table in `usb_host/README.md`, which names the one
never-attempted candidate and the question any candidate must answer first. **The operator ruling of 2026-10-15 lifts this
for USB storage** (the file manager and the Backup page); the enumeration-at-probe closure above stands.

**Bundles hold built artifacts only — settled**, because the one consumer that installs device scripts runs
from a clone and has `device-files/` beside it either way.
