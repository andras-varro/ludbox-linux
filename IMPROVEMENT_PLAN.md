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
**State:** trigger built (`bt_ping_input`/`bt_ping_pad_gone` in `native_apps/common/input_scan.c`, called from `gamepad.c`, `retro_input.c`, `arca-events.cpp`; `probe_loop` scans once per gap). **Left:** a real hang recovered this way, and the retro and ScummVM hooks on a unit.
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


Future scope, operator-agreed, not scheduled: mouse-only operation of the games, for a unit with no touch and no keyboard or pad (the operator has a RoomWizard whose touch is broken, and a BeagleBone has no touch). Open: the games take no mouse pointer.

### B113. Wine Cellar: 16-bit programs are slow (map clicks, redraw) — open, measured 2026-12-28 (Pi 400, n=1)

The freeze and the no-sound-device exception are fixed (v3.6.0). What remains is speed. A 16-bit strategy game takes about 10 to 12 s for a map click and about 15 s for a zoom with the UI blocked, and 16-bit programs redraw slowly at 1920x1200.

**Profile (perf with the box86 perf map, during a map click):** 89 % of samples are box86 dynarec code; about 95 % of that, during the roughly 11 s freeze, is otvdm's `vm86.dll` (its i386 interpreter), spread over fetch, decode and dispatch (`vm86main` 22 %, `decode_opcode` 13 %, modrm 10 %). GDI and X11 are 1 % or less; box86's own overhead is 0.4 %, so box86 flags are not worth pursuing. Redraw and idle cost scale with window area (a 600x450 window: idle CPU 55 % to 10 %); the click cost does not. The game thread scans directories about 460 times a second at idle (perf trace, whole process; a kprobe on iterate_dir counts about 113 a second from the game thread alone) (8 to 14 % kernel time). `vm86.dll` at `-O2` against `-O1`: click 10.5 and 10.7 s to 9.3, 8.9 and 8.9 s (about 15 %), no faults seen; v3.6.1 ships `-O2` (`windows_apps/build-component.sh`).

**Next candidates:** a smaller default window; later, not now (operator): a native ARM CPU core behind `vm86.dll`. Open question, not measured: can the Wine audio path be made cheaper. **The idle directory scans are removed on main, not yet in a release:** `windows_apps/otvdm-coremessaging-probe.patch` drops otvdm's per-message `GetModuleHandleW(L"CoreMessaging")` lookup, which Wine can never satisfy (the patch header carries the reason). Measured on a Pi 400 with the game idle at its main menu: getdents64 about 410 a second before, 0 after (strace -c, two runs); the game starts, and clicks work. Only `vm86.dll` is built at `-O2`: a `user.exe16` at `-O2` hangs a 16-bit program at startup. Not measured: idle CPU after the removal.

**Done when** a map click and a full-screen redraw have a measured cost and the cheapest fixes are tried or ruled out.

### B145. Wine Cellar: files cannot be dragged or pasted in either Wine explorer — open, reported by the operator 2026-12-28 (Pi 400)

Copying a file from a USB stick into a folder under Program Files fails in the explorer opened by the Wine Cellar Files tile and in `explorer` started from Run: drag-and-drop shows the not-allowed cursor, and copy and paste fail, in the same window and between the two. `copy` at the command line in the same bottle works. Cause not looked at (drop target, clipboard, or permissions on the destination). **Done when** the cause is named and a file copies by drag-and-drop and by copy and paste in the Files explorer.

### F207. Retro: add games from within Retro — implemented, some paths await a device test (2026-12-25)

An ADD button in Retro (`native_apps/retro_picker/retro_add.c`, `add_logic.c`; unpacking shared with Files in `native_apps/file_manager/fm_unpack.c`) copies games into `<data>/roms/<system id>`; HIDE and UNHIDE are per profile.

**Still needs a device test:** an `.m3u` ADD and the `arca`-password path (the operator tested every other device path). **Done when** these two are run on a unit.

**Limitations:** `.7z`, `.rar`, `.tar.xz` and `.tar.bz2` unpack through `bsdtar -x -k -o` (`fm_archive_kind`), which the card image and the update asset both carry (with libarchive, liblzma, libbz2; BusyBox `xz`/`bzip2` stay on older units and are deliberately not replaced); the identical-content check covers entries with the same name or title only, not the whole library, and is skipped for archives that are unpacked; the browser does not refresh when a stick is plugged in while it is open; no similarity search beyond the title key; a `.opt` copy overwrites `<final>.opt` without asking.

### F215. Gamepad gyro moves the mouse pointer while ZL is held — in work on branch `gyro-pointer`, not merged, operator test 2026-12-27

Low priority (operator 2026-12-28): needs a design discussion first (enable, calibrate, per game). On a pad in Switch mode (hid-nintendo, "Pro Controller" 057e:2009) the gyro moves the shared pointer in `common/pointer.c` while ZL is held; tried on a unit with an 8BitDo Pro 2 and it works (the operator found it fun). The branch also carries a Bluetooth page fix (`bt_ctl.c` evicts the oldest unpaired entry when the table is full). The IMU is a second evdev node with `INPUT_PROP_ACCELEROMETER`, gyro 14247 counts per deg/s, about 300 samples/s, bias up to 0.85 deg/s (measured). **Before merge, in order:** (1) flip `POINTER_GYRO_SIGN_ROLL` so rolling the pad left moves the pointer left (the steering-wheel direction felt unnatural), and change the `pointer_test` assertion `SIGN_ROLL == SIGN_YAW` with it; (2) hid-nintendo's probe on a pad-initiated reconnect intermittently fails ("Failed to get joycon info; ret=-110", no input nodes; 3 failures, then success; a fresh pair probes fine), cause unknown; (3) write the docs (`SYSTEM_ANALYSIS.md`, `native_apps/CLAUDE.md`, `README.md` pad section); (4) verify the `bt_ctl.c` eviction on a unit (a full table is probable, not measured); (5) `CONFIG_HID_NINTENDO=m` is in the branch's `kernel/config-7.3.4` and units have no depmod, so the module must ship in an image. **Later scope (operator: all of it):** the ScummVM pointer, tilt in our own games, a libretro sensor interface for the retro cores. **Done when** a Switch-mode pad moves the pointer by rolling and tilting on a unit after a pad-initiated reconnect, and the docs describe it.

### F218. PSP emulation (PPSSPP libretro core), Raspberry Pi 4/400 only — open, for the next release (requested by a friend of the operator; operator agreed 2026-12-28)

Follow the Dreamcast (flycast) pattern in `retro/`: build in `retro/build-cores.sh` as a GPU core with the rootfs GCC 13 toolchain (CMake), travel in the Pi GPU payload, a `psp.sys` with `requires=gles3` like `dreamcast.sys`, `GPU_CORES`/`GPU_SYSTEMS` in `rootfs/board/rpi4/build-gpu.sh`, a `retro/README.md` emulator row (licence GPL-2.0-or-later, read at the pinned commit), relax the "Out of reach for these CPUs: ... PSP" sentence to RW20 only, and add the source offer. No BIOS needed. Retro ADD formats: iso, cso, chd, pbp (check whether the core reads zip/7z before listing them). Measure on the Pi 400: speed at native resolution, option defaults (per-game options page rows in `native_apps/retro/retro_opts.h`, CPU hold), pad required (analog stick). **Unknowns:** build size and an FFmpeg dependency; speed is unmeasured. **Done when** a PSP title boots on a Pi 400 unit from Retro at a measured speed.

### F219. Wine Cellar: ship a DirectShow video decoder (LAV Filters) in new bottles — open, operator-tested 2026-12-28 (Pi 400)

The Wine Cellar's Wine has `winegstreamer.dll` but no GStreamer libraries, so DirectShow cannot decode MPEG-1: a game's intro videos fail with "Could not render output pin hr=0x80040218". LAV Filters 0.83 x86 (GPL-2.0-or-later) installed by hand into the Default bottle (`regsvr32` of its filters) fixed it, and the operator confirmed the game plays its videos. **To do:** pin and fetch it in `windows_apps/build-component.sh`, register it when a bottle is created, add the `LICENSE.md` row and the Wine Cellar source offer entry, and read the licence at the pinned version. **Done when** a new bottle plays an MPEG-1 DirectShow video with no manual step.

### B143. A Pi update leaves the unit's `hid-xpadneo.ko` different from the one in the asset — open, observed 2026-12-27, cause unproven

The v3.6.0 Pi update asset carries `root/lib/modules/6.12.61-v7/extra/hid-xpadneo.ko` (md5 prefix 03dbb6d8, the same as the v3.6.0 card image's); a Pi 400 updated from v3.5.0 held a file with prefix 91ef3603 there, while the `6.12.61-v7l` copy matched. **Measured:** the asset's contents and the two prefixes. **Not measured:** why the unit's copy was not replaced (the kernel part installs as a trial kernel "at keep", `release.sh` update-kernel notes; the unit may have been read before keep or the extra module may be skipped when its release directory exists). **Next:** repeat an update from v3.5.0, read the module before and after keep, and read the executor's module copy. **Done when** the cause is named and a post-update check compares the unit's modules to the asset's.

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
