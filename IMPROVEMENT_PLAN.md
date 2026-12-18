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

### F137. Users other than root: the launcher, apps and Wine without uid 0 — open, operator request; a measured Wine escape (2026-12-17, Pi 400) is the strongest reason

Units have only root, and SSH is key-only (`rootfs/board/arca/overlay/etc/ssh/sshd_config`: `PasswordAuthentication no`, `PermitRootLogin prohibit-password`, enforced by `rootfs/check-rootfs.sh`), so every app, and Wine, runs as uid 0. **Why it matters, measured** from a shell in the Wine chroot started the way `windows_apps/run.sh` starts Wine (`chroot` with no user change, lines 49 and 71): it is uid 0. `Z:` maps to the chroot's `/` (line 42), which alone does not reach the unit's `/etc`, but `run.sh` mounts `proc` and binds the whole `/dev` into the chroot (lines 13-15), so `/proc/1/root/etc/arca-update-pubkey.pem`, `/etc/arca-update-pubkey-mldsa.pem` and `arca-update.conf` are the unit's own files and `test -w` passes on them, and the raw root partition `/dev/mmcblk0p3` is there too. `device-files/arca-update` sources `/etc/arca-update.conf` as shell (line 89; it sets `UPDATE_REPO`, the base URL is line 91) and verifies every download against those two keys (lines 58-59), so a Windows program can redirect updates and replace the keys that check them. A Windows program reaching them as `Z:\proc\1\root\etc\…` is **inferred** (not opened through `wine`). Root in a chroot cannot be confined by mounts alone. **Wanted**, designed with the operator: a normal user for the launcher, apps and Wine; root kept for system tasks behind one narrow, sudo-like path; Wine's chroot binding only the `/dev` nodes it needs. Phase 1 (launcher and games as an unprivileged user) is untested work on branch `work/f137-nonroot`. **Done when** the launcher, apps and Wine run without uid 0 with display, touch, pad, audio and storage working, and Wine is shown unable to write those three files or the raw partitions.

### F189. Tile menu: TILES... page with RENAME and ICON... for shortcut tiles — open, operator go-ahead 2026-12-17

The tile menu's last button is labelled `SHOW/HIDE...` (`native_apps/app_launcher/app_launcher.c` lines 536 and 128-132, comment at 74) and runs the Control Panel Apps page for that grid; its header already reads `TILE MANAGEMENT` (`native_apps/control_panel/apps_page.c:131`). The Wine Cellar page calls the same page `TILES...` (`native_apps/control_panel/winlab_page.c:409`), so one page has two names. A shortcut tile (manifest `shortcut=yes`, `native_apps/common/shortcut.h`; its icon is `<stem>.ppm` at `SHORTCUT_ICON_PX`) has a fixed title and icon taken from its target, with no way to change either.
**Wanted:** (1) rename the tile menu button to `TILES...` (header stays `TILE MANAGEMENT`); update the comments and `tests/launcher_folder_test.c` wording that name `SHOW/HIDE...`. (2) On the Apps page, a selected shortcut row gets `RENAME` (on-screen keyboard, `common/keyboard.c`; writes the manifest's name, keeps the stem and the order entry) and `ICON...` (pick from icons already on the unit: the retro system icons under `/opt/arca/icons/retro/`, the game icons under `/opt/arca/icons/`, and the generic window icon; copy the chosen PPM over `<stem>.ppm`). Built-in tiles show neither button. Keyboard and pad reach both buttons (`common/ui_focus.c`); no new widget if the shared keyboard and the existing picker widgets do it. (3) The buttons under the list (VIEW, HIDE HIDDEN, MOVE UP/DOWN, REMOVE) are reachable only with LEFT/RIGHT; Tab only cycles list and top bar (operator, Pi 400, 2026-12-17). Make them a stop in the standard pane cycle, Tab / pad RB next and Shift+Tab / pad LB previous (`BTN_ID_NEXT`/`BTN_ID_PREV`, `common/gamepad.h:103`), and list any other Control Panel page with arrow-only controls.
**Done when** on a touch unit and a keyboard unit a shortcut tile is renamed and re-iconed from `TILES...`, the new name and icon survive a launcher restart and a reboot, a built-in tile shows no RENAME or ICON..., `tests/shortcut_test.c` covers the rename and icon write, and the gate passes.

### F190. Top bar: a speaker mark beside Wi-Fi and Bluetooth showing mute, level and output — open, operator request 2026-12-16 (agreed design), asked again 2026-12-17

The top bar carries marks for network, Bluetooth and CPU (`native_apps/common/top_bar.h:65` `TbHit` has `TB_NET`, `TB_BT`, `TB_CPU`; drawn by `top_bar_draw_net/bt/cpu`, `common/top_bar.c:309-335`); each has a show/hide key in `common/topbar_cfg.h` (`TOPBAR_KEY_NET/BT/CPU`) set from its own Control Panel page (`control_panel/bluetooth_page.c:666`). There is no audio mark. The volume is only visible and settable on the Control Panel Audio page (`control_panel/audio_page.c`, `volume_step` 0..`AUDIO_VOLUME_MAX` = 14, `audio_system_volume_get()` in `common/audio.h:505`); the operator does not see it elsewhere and could not find it on the unit.
**Agreed design (operator and assistant, 2026-12-16/17):** a speaker glyph. Red X at volume 0. Grey when the unit has no audio hardware. Sound waves for the level: three waves, step 1-4 one wave, 5-9 two, 10-14 three (four arcs merge at top-bar size). Blue waves when the output is a connected Bluetooth speaker or headset; normal colour for jack, HDMI and onboard. No headphone glyph. Tap opens the Audio page, as the Bluetooth mark opens its page. A show/hide switch on the Audio page, default shown.
**Wanted:** `TOPBAR_KEY_AUDIO` in `common/topbar_cfg.h`; `TB_AUDIO` hit and `top_bar_draw_audio()` in `common/top_bar.c`, a field in `TopBar` for mute/level/output refreshed where the BT and net states are; the Audio page switch; the mark in every app that draws the shared top bar (Control Panel and launcher first; both `vnc_client` and `screen_mirror` link `top_bar.o`, so redeploy all components that link it). Check the single-core RW20 cost of the refresh, and that the mark does not crowd the 800x480 bar next to the clock. In the same entry (operator, 2026-12-17): the Audio page's `+`/`-` volume buttons become a horizontal slider, reusing the equalizer's slider widget with a horizontal mode rather than a new widget.
**Related, not part of this entry:** the operator's larger idea of keeping the Wi-Fi, Bluetooth and speaker marks visible inside apps (Ludfin, Retro) needs a separate design (apps are foreground-only; which app owns audio during the switch; ScummVM and the retro frontend draw their own screens).**Done when** the mark shows on both boards in the Control Panel and launcher with the five states (0, grey, 1-4, 5-9, 10-14 and blue on a Bluetooth output) checked by screenshot, a tap opens the Audio page, the switch hides and restores it across a restart, the top-bar host tests cover the state mapping, the Audio page volume is a horizontal slider usable by touch, keyboard and pad, and the gate passes.

### F191. Control Panel: CONTROL PANEL SETTINGS page with views and tile management for the applets — open, operator request 2026-12-17

The Control Panel home draws its applet tiles with the launcher's grid code (`native_apps/control_panel/control_panel.c:511-566`: `icon_grid_draw_tile`, `icon_grid_touch`, `icon_grid_focus_frame`) but from a fixed page table (`home_page_count`, `all_home_pages`), so none of the launcher's hidden list, order list or view (`common/hidden_apps.h`, `common/tile_set.h`, `common/grid_view.h`) applies to it, and the TILE MANAGEMENT page (`control_panel/apps_page.c`) works only on `.app` files in a grid directory.
**Wanted:** one tile source shape (stem, label, icon, keep) that the tile-set composition and the TILE MANAGEMENT page take from either `.app` files or the Control Panel page table, so launcher, Wine Cellar and Control Panel share one path. A CONTROL PANEL SETTINGS page holding the Control Panel's VIEW (normal, small, list) and its TILE MANAGEMENT (show/hide, order); its tile is the keep fallback shown when every applet is hidden, as the Control Panel tile is in the launcher. Control Panel tiles get the launcher's hold menu (`common/grid_menu.h`: HIDE THIS, MOVE, TILES...). A hidden page still opens from its other entry points (a top-bar mark tap); MANUAL.md says hiding is about clutter, not access. Do after F189 (same `apps_page.c`).
**Done when** on a touch unit and a keyboard unit the Control Panel home shows in all three views, applets hide, unhide and reorder from CONTROL PANEL SETTINGS and from the hold menu, hiding everything leaves the CONTROL PANEL SETTINGS tile, all of it survives a restart, host tests cover the page-table source, and the gate passes.

### B112. Wine Cellar: a 16-bit setup program stops on a missing BMP — open, operator report 2026-12-17 (Pi 400)

The operator's test: a mid-1990s CD's 16-bit `SETUP.EXE`, run through otvdm (`windows_apps/winevdm-shim.c`), stopped with an error
naming a BMP file it could not find. Add program on the game's own `.exe` worked instead. Not yet known: the exact path in the error,
and whether the file is on the disc under another case or short name, behind a CD drive letter the installer assumes, or inside a
compressed archive the setup unpacks first. **Next:** rerun with `WINEDEBUG=+file` and read which path it opened.
**Done when** that setup completes, or the cause is shown to be outside otvdm and Wine and is written down in `windows_apps/README.md`.

### B113. Wine Cellar: a game freezes while the pointer still moves — open, operator report 2026-12-17 (Pi 400)

The operator saw the same game freeze more than once: the picture stopped and the mouse pointer kept moving. A moving pointer only
shows that Xorg is alive. It says nothing about the game, so the hang is in the game, Wine, box86 or the read-back. No measurement
was taken during a freeze. **Next:** during a freeze, from SSH, take `top -b -n1` (which process spins or sleeps), the
`/proc/<pid>/wchan` and `stat` of each `wine`/`box86` thread, and a short `WINEDEBUG=+seh,+timestamp` log of the session. The
pad Select+Start hold leaves a hung session, and so does Ctrl+Alt+Del.
**Done when** the state during a freeze is measured and its cause is filed or fixed.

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
