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

- **Pi 3: Bluetooth audio with the hang detection — parked (operator 2026-12-28: the Pi 3 cause was a BT/Wi-Fi chip hang, out of scope for now).** The Pi 3's onboard controller (BCM43430A1) wedged under a headset on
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

### B101. Bluetooth: a silent controller hang with only a pad connected is never detected — open, 2026-12-14

Measured on the Pi 400 (BCM4345C5 on the UART): the controller hung during play with no kernel error; links stayed "connected"
in the kernel and in BlueZ (so the Bluetooth page showed them connected), and the pad and speaker retried for minutes unanswered.
The first HCI command afterwards (a scan) timed out and the existing tx-timeout recovery in `device-files/bluetooth` rebound the
controller. `probe-watch` in that script now sends that scan when bluez returns `org.bluez.Error.Failed`, which a hang under
A2DP produces; with only a pad connected nothing fails on the bus, so nothing probes. Workaround: Settings → Bluetooth → SCAN.
Candidate trigger, not designed: an input client seeing a connected BT pad go silent while the user is touching other inputs; the
probe would be a `bt_ping` (one HCI command) called from `native_apps/common/gamepad.c`, `native_apps/retro/retro_input.c`,
ScummVM `arca-events.cpp` and `app_launcher`.
**State:** trigger built (`bt_ping_input`/`bt_ping_pad_gone` in `native_apps/common/input_scan.c`, called from `gamepad.c`, `retro_input.c`, `arca-events.cpp`; `probe_loop` scans once per gap). **Measured 2026-12-29 on a Pi 400 (the hang is not Pi 3 only):** a real controller hang with a headset and a pad connected (HCI tx timeout) was recovered by `bt-recover` through the bluez-error probe path, not the pad-silent trigger; hci0 was back in about 3 s and the pad and headset reconnected in about 10 s. **Left:** a pad-only hang caught by the pad-silent trigger, and the retro and ScummVM hooks on a unit.
**Done when** a hang with only a pad connected is recovered without the operator, by an event-driven trigger (no polling).

### B146. USB sticks are listed differently by each app: Retro ADD shows them empty, Wine Cellar Add program lists each twice — open, reported by the operator 2026-12-30 (Pi 400)

**Mounting is central, enumeration is not.** Mounting is one path (`device-files/arca-storage`, reached through the `usb-mount` verb of `arca_priv`, `native_apps/arca_priv/arca_priv_verbs.c`), but each app lists sticks its own way: `file_manager.c`, `control_panel/winadd_page.c`, `retro_picker/retro_add.c` and the backup page. **Retro ADD:** `retro_add.c:108-112` lists the `/media/usb*` directory names and never asks for a mount (no `usb-mount` call, no `usb_disk_sig` refresh in `retro_picker`), so a stick nobody has opened shows empty; **confirmed by the operator** (opening the sticks in Files first, then Retro, shows the content). **Wine Cellar Add program:** `winadd_page.c` `scan_roots` (about 153-167) reads `/proc/mounts` through `wa_usb_from_mounts_line` (`winadd_logic.c:145`) without removing duplicates; `/proc/mounts` on the Pi 400 showed each `/media/usbN` twice plus an extra `/dev/root /media` line (measured). **Inferred, not tested:** `windows_apps/run.sh:191` (`mount --rbind /media /media`, there to make `/media` shared) duplicates the submounts. **Action:** one shared function in a new `native_apps/common` file (for example `usb_roots`: the `usb-mount` verb, read `/proc/mounts`, dedupe by mount point, `/media/usbN` only, return label and path) with a host test that fails on a duplicated line; switch Files, Add program, Retro ADD and the backup page to it, and let Retro refresh `usb_disk_sig`. Separately replace the self-rbind in `run.sh` with a way that does not duplicate submounts. A new `common` file redeploys `native_apps` only; check `scummvm-arca/backend-files/configure.patch` if an existing `common` file is touched. About 100 lines of C plus the test, about 5 of shell. **Done when** all four places list the same sticks once each, and a stick never opened in Files has content in Retro ADD, on a unit.



### B147. Dreamcast (Flycast) on the Pi 400: heavy games flash badly and the audio breaks up — open, measured by the operator 2026-12-30 (Pi 400)

**Measured:** the flashing stops while the pause menu is shown; two games flash, a lighter one does not. **Ruled out by measurement:** undervoltage (`rpi_volt` alarm 0 under load), temperature (44 C), CPU clock (1.8 GHz held), memory, a second process drawing, monitor and cable. A diff of v3.6.1..v3.7.0 shows no change to the frontend video path, the Flycast defaults, Mesa (24.0.9) or the Pi kernel and boot config. **Inferred cause:** the default `reicast_auto_skip_frame=some` (`builtin_defaults[]`, `native_apps/retro/retro_main.c:71`) lets the core skip frames when it falls behind, and a skipped frame presents a stale picture; audio underruns at the same moments. **Action:** operator A/B with Game options "Auto frame skip" set to disabled (not yet run in-game); if confirmed, change the default or make a skipped frame re-present the last complete frame, and check the core's frame-dupe callback handling in `retro_main.c`. **Done when** a heavy game runs without flashing or audio break-up on a unit.

### B148. Pi 400: faint ~30 Hz flicker on every screen, the firmware splash too — undiagnosed, reported by the operator 2026-12-30 (Pi 400)

Faint flicker on the launcher, ScummVM and the retro pause menu; the same on a second monitor and cable, and the operator also saw the firmware's rainbow splash flicker. **Two candidates, neither tested:** the board's HDMI output (hardware), or two buffers presenting different pictures alternately (software, inferred). The `video=` mode `1920x1200M@60D` on the kernel command line is the firmware's EDID mode, not ours (`rootfs/board/rpi4/boot/cmdline.txt` has only `video=HDMI-A-1:e`). **Action:** the same card on another Pi 4, or a v3.6.1 card on this Pi 400; a slow-motion phone video shows whether two pictures alternate. **Done when** a measurement names the cause, and the flicker is gone or shown to be the panel.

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


Future scope, operator-agreed, not scheduled: mouse-only operation of the games, for a unit with no touch and no keyboard or pad (the operator has a RoomWizard whose touch is broken, and a BeagleBone has no touch). Open: the games take no mouse pointer.

### B113. Wine Cellar: 16-bit programs are slow (map clicks, redraw) — open, measured 2026-12-28 (Pi 400, n=1)

The freeze and the no-sound-device exception are fixed (v3.6.0). What remains is speed. A 16-bit strategy game takes about 10 to 12 s for a map click and about 15 s for a zoom with the UI blocked, and 16-bit programs redraw slowly at 1920x1200.

**Profile (perf with the box86 perf map, during a map click):** 89 % of samples are box86 dynarec code; about 95 % of that, during the roughly 11 s freeze, is otvdm's `vm86.dll` (its i386 interpreter), spread over fetch, decode and dispatch (`vm86main` 22 %, `decode_opcode` 13 %, modrm 10 %). GDI and X11 are 1 % or less; box86's own overhead is 0.4 %, so box86 flags are not worth pursuing. Redraw and idle cost scale with window area (a 600x450 window: idle CPU 55 % to 10 %); the click cost does not. The game thread scans directories about 460 times a second at idle (perf trace, whole process; a kprobe on iterate_dir counts about 113 a second from the game thread alone) (8 to 14 % kernel time). `vm86.dll` at `-O2` against `-O1`: click 10.5 and 10.7 s to 9.3, 8.9 and 8.9 s (about 15 %), no faults seen; v3.6.1 ships `-O2` (`windows_apps/build-component.sh`).

**Next candidates:** a smaller default window; later, not now (operator): a native ARM CPU core behind `vm86.dll`. Open question, not measured: can the Wine audio path be made cheaper. **The idle directory scans are removed on main, not yet in a release:** `windows_apps/otvdm-coremessaging-probe.patch` drops otvdm's per-message `GetModuleHandleW(L"CoreMessaging")` lookup, which Wine can never satisfy (the patch header carries the reason). Measured on a Pi 400 with the game idle at its main menu: getdents64 about 410 a second before, 0 after (strace -c, two runs); the game starts, and clicks work. Only `vm86.dll` is built at `-O2`: a `user.exe16` at `-O2` hangs a 16-bit program at startup. Not measured: idle CPU after the removal.

**Done when** a map click and a full-screen redraw have a measured cost and the cheapest fixes are tried or ruled out.

### B145. Wine Cellar: drag-and-drop copies nothing in either Wine explorer — fix drafted, not shipped, reported by the operator 2026-12-28 (Pi 400)

Drag-and-drop of a file from a USB stick into a folder under Program Files shows the not-allowed cursor, in the explorer opened by the Wine Cellar Files tile and in `explorer` started from Run. Copy and Paste from the menus works (`windows_apps/wine-shell32-paste-cida.patch`, in v3.7.0; measured on a Pi 400 with one text file, F: to `C:\Program Files`; a folder, several files, Cut and Ctrl+V are untested). **Cause, measured by reading Wine 9.0's source (`dlls/shell32/shfldr_fs.c`):** `ISFDropTarget_Drop` is a FIXME stub (still a stub in upstream master, checked 2026-12-29); a folder item's `GetUIObjectOf(IID_IDropTarget)` returns the parent folder's drop target; and OLE passes `Drop` every allowed effect (0x7), so the effect must be chosen from the key state.

**Fix drafted:** `windows_apps/wine-shell32-dnd.patch`, applied on top of the paste patch. Measured 2026-12-29 on a Pi 400 with scripted drags in the Default bottle: a file and a folder copy between two explorer windows and onto a folder item; Shift moves. **Not yet tested:** a drop on the left tree pane, a drop onto an existing file (overwrite prompt), a build in the release container. **Action:** the patch is listed in `WINE_PATCHES` (`windows_apps/pins.sh`); the Wine Cellar component is not yet rebuilt with it, and it ships in the next release (operator picks 3.7.1 or later). **Done when** a release ships the patch and a file copies by drag-and-drop in the Files explorer on a unit running that release.

### F215. Gamepad gyro moves the mouse pointer while ZL is held — in work on branch `gyro-pointer`, not merged, operator test 2026-12-27

Low priority (operator 2026-12-28): needs a design discussion first (enable, calibrate, per game). On a pad in Switch mode (hid-nintendo, "Pro Controller" 057e:2009) the gyro moves the shared pointer in `common/pointer.c` while ZL is held; tried on a unit with an 8BitDo Pro 2 and it works (the operator found it fun). The branch also carries a Bluetooth page fix (`bt_ctl.c` evicts the oldest unpaired entry when the table is full). The IMU is a second evdev node with `INPUT_PROP_ACCELEROMETER`, gyro 14247 counts per deg/s, about 300 samples/s, bias up to 0.85 deg/s (measured). **Before merge, in order:** (1) flip `POINTER_GYRO_SIGN_ROLL` so rolling the pad left moves the pointer left (the steering-wheel direction felt unnatural), and change the `pointer_test` assertion `SIGN_ROLL == SIGN_YAW` with it; (2) hid-nintendo's probe on a pad-initiated reconnect intermittently fails ("Failed to get joycon info; ret=-110", no input nodes; 3 failures, then success; a fresh pair probes fine), cause unknown; (3) write the docs (`SYSTEM_ANALYSIS.md`, `native_apps/CLAUDE.md`, `README.md` pad section); (4) verify the `bt_ctl.c` eviction on a unit (a full table is probable, not measured); (5) `CONFIG_HID_NINTENDO=m` is in the branch's `kernel/config-7.3.4` and units have no depmod, so the module must ship in an image. **Later scope (operator: all of it):** the ScummVM pointer, tilt in our own games, a libretro sensor interface for the retro cores. **Done when** a Switch-mode pad moves the pointer by rolling and tilting on a unit after a pad-initiated reconnect, and the docs describe it.

### F220. Release assets of 2 GiB or more are refused by GitHub — open, found 2026-12-29 (v3.7.0)

GitHub refuses a release asset of 2 GiB or more (HTTP 422). The v3.7.0 Pi source offer was 2.22 GB and was split by hand into two parts, with the joined file's sha256 kept and the join command in the release notes; the RW20 offer is 2.0 GB, near the cap. **Action:** release assembly (`release.sh`, or `rootfs/make-source-offer.sh`) splits any asset over the cap automatically and adds the part hashes (and the joined hash) to `SHA256SUMS`, with a release test that feeds it an oversize fixture. **Done when** an asset over the cap is split, hashed and joinable by the documented command without a hand step, and the test fails against the unsplit behaviour.

### F221. Extraction shows no percentage or bar — open, operator request 2026-12-30

Unpacking an archive (a Dreamcast game over 500 MB takes long) shows only a running count of files, with no total share and no bar. In Retro ADD the line is built at `retro_picker/retro_add.c:283` (`%d OF %d FILES` from `fm_progress_index`, `files_done`/`files_total`; the unpack itself is `file_manager/fm_unpack.c`), so the count is by entries, not bytes. Not checked: whether Wine Cellar Add program draws its own copy of this status text (`control_panel/winadd_page.c`). **Action:** show a percentage and a bar, by bytes (sum of the uncompressed sizes from the archive listing) or, failing that, by entries; one shared drawing in the progress dialog so every caller gets it. **Done when** unpacking a large archive on a unit shows a rising percentage that reaches 100 at the end.

### F222. Wine Cellar: start a program from its settings screen and at the end of install — open, operator request 2026-12-30

After setting a program's parameters (`control_panel/winset_page.c`: screen, pad, Windows version, sound) the operator must step back and tap the tile again to start it; the end of install is the same. **Action:** a Start button on the settings page, and a Start choice when an install finishes. **Done when** one tap starts the program from both places on a unit.

### F223. Bluetooth speaker keep-alive, and Wine picks up a re-connected sink — open, operator request 2026-12-30 (Pi 400)

The operator's speaker powers itself off after about 5 minutes without sound; a Wine game started afterwards has no audio, and restarting Wine does not rebind the audio device. **Action:** (1) an Audio setting (a switch, default off, on `control_panel/audio_page.c`) that keeps the BT sink alive with a periodic near-inaudible signal; pure digital zeros may not count for the speaker's silence detector **[inferred, not tried]**; (2) find why Wine does not rebind to a re-connected BT sink and make it do so (the operator accepts a rebind under Wine). Mechanism unverified for both. **Done when** the speaker stays on during 15 minutes of silence with the switch on, and a Wine game started after a reconnect has sound.

### Potential ideas (not planned)

Recorded so they are not lost; none has an owner or a design.

- Meeting or home dashboard: clock, weather and a calendar (ICS) feed, with the red and green LEDs as busy and free, the device's original role.
- Home Assistant or MQTT control panel: buttons on the touch screen, state shown on the LEDs. Operator decision: Alexa integration is not a goal (no public local API).
- Notification display: an HTTP push (for example ntfy) shown on screen with an LED flash.
- Touch drawing board or whiteboard.
- Ambient sound or white-noise generator on `common/audio_gen.c`.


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
| Serial console | Located and pinned out (`P4`), then declined: the recovery loop is *pull the card, reimage, DHCP, SSH*, and since NAND and U-Boot stay untouched the card **is** the entire failure surface. Serial would add boot visibility, not recovery capability. Revisit only if NAND or U-Boot ever get written — or once we are iterating on our own images, where serial is the only channel that shows *why* one failed to boot, though fitting `P4` is itself a board change. | [`#312-serial-ports`](SYSTEM_ANALYSIS.md#312-serial-ports) |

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
