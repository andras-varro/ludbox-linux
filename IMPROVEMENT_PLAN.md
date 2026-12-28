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

### B113. Wine Cellar: a game freezes while the pointer still moves — open, operator report 2026-12-17 (Pi 400)
The operator saw a 16-bit Wine game freeze more than once: the picture stopped and the mouse pointer kept moving. **Reproduced 2026-12-22 on a Pi 400** (the game folder copied into the bottle, a new game, one city, Sentry and Enter every few seconds): after 10 to 20 turns the window stopped, load 0 %, `wineserver` idle in `epoll_wait`, every process asleep, so a deadlock and not a spin. **Measured at the freeze:** the game's main thread waits in `RtlpWaitForCriticalSection` on `heap.c: heap.cs` (the process heap lock), and Wine names the owner: the 16-bit host's (`otvdmw.exe`) second thread, which logged its last `NtAlertThreadByThreadId` hand-off to the main thread and then stopped while holding the lock; where it is blocked is not known (one sample). `BOX86_DYNAREC_STRONGMEM=1` did not remove the freeze (atomics ordering refuted for that setting).

**2026-12-25:** two reruns on the Pi 400 did not freeze. One was a 25-minute run with a Bluetooth speaker as the audio output; its second thread was polling (`usleep`/`writev`), not blocked. **Lead:** the operator's Bluetooth speaker switches itself off. When it dropped DURING game start, the game showed "No Capable Sound Device" and then an otvdm #GP; with the speaker already disconnected, the audio resolver falls back to HDMI and the game starts. **Next:** disconnect the speaker on purpose mid-game (`bluetoothctl disconnect`) and watch. **Candidate fixes:** `win.sh` also checks a bluealsa sink before choosing it, or Wine survives losing the device.

**2026-12-26:** all drawing in the game is very slow (throne room), the same compute cost as below.

**Slow map clicks (same game, measured on the Pi 400):** a map click takes about 10 to 12 s and a zoom about 15 s, with the UI blocked. The cost is CPU-bound in the 16-bit game thread (about 98 % of a core during a click, about 60 % at idle), not in Xorg. The 16-bit code is emulated twice: otvdm's own CPU interpreter, itself an x86 binary running under box86 (measured: `/proc/<pid>/exe` is box86). A `+gdi,+dib,+bitblt` trace around one click shows about 1000 GDI calls in the first second, then about 11 s with almost none while the thread stays at 98 %, so the block is compute, not drawing (measured); that it sits in otvdm's interpreter loop is inferred (no perf on the device). Box86 dynarec tuning (`SAFEFLAGS=0`, `BIGBLOCK=2`, `FORWARD=512`, `CALLRET=1`) changed nothing material (n=1). **Next:** profile with `BOX86_PERFMAP=1` and a `perf` binary, then try an otvdm build with an optimised CPU core.

**Done when** the operator's freeze is reproduced and fixed, or the drop test shows the game survives.

### F207. Retro: add games from within Retro — implemented, some paths await a device test (2026-12-25)

An ADD button in Retro (`native_apps/retro_picker/retro_add.c`, `add_logic.c`; unpacking shared with Files in `native_apps/file_manager/fm_unpack.c`) copies games into `<data>/roms/<system id>`; HIDE and UNHIDE are per profile.

**Still needs a device test:** Files in Simple mode (MY FILES, sticks, CD) and Expert (adds SHARED, GAMES, AUDIO, SYSTEM), and the multi-select keys (Space and Insert, Shift+arrows, Ctrl+click, Shift+click) in Files and in Retro ADD (`common/list_view.c`); an `.m3u` ADD; REPLACE OLD; the wrong-password and `arca`-password paths; Esc during the copy progress; and a silent replace of an existing game with no dialog, seen once in a scripted run and not reproduced (a code reading found no path that overwrites a different file without asking). **Done when** these are run on a unit.

**Limitations:** `.7z`, `.rar`, `.tar.xz` and `.tar.bz2` unpack through `bsdtar -x -k -o` (`fm_archive_kind`), which only a card image installs (a provisioned unit lacks it); the identical-content check covers entries with the same name or title only, not the whole library, and is skipped for archives that are unpacked; the browser does not refresh when a stick is plugged in while it is open; no similarity search beyond the title key; a `.opt` copy overwrites `<final>.opt` without asking.

### F213. Retro: Amiga multi-disc games need a generated `.uae` — open

PUAE's `.m3u` stops at "Waiting for bootable media" (`retro/README.md`), so ADD cannot offer a multi-disc Amiga bundle as a playlist. **Next:** generate a `.uae` with `floppy0` to `floppy3` entries (and `nr_floppies`) for the bundle's discs, as `retro/README.md` describes. **Done when** a multi-disc Amiga game added through ADD boots on a unit.

### F214. Wine Cellar: a DirectX 7 racing game drops to 0.5 fps with several cars on screen — open, operator report 2026-12-26

With several cars on screen the frame rate falls to 0.5 fps or less, which is unplayable; the demo ran at about 35 fps. The dxwrapper path was slower, or crashed on the Nine backend. **Next:** reproduce in a race with the operator and look for a readback or software-fallback path. **Done when** a race with several cars holds a playable frame rate.

### F215. Gamepad gyro moves the mouse pointer while ZL is held — in work on branch `gyro-pointer`, not merged, operator test 2026-12-27

On a pad in Switch mode (hid-nintendo, "Pro Controller" 057e:2009) the gyro moves the shared pointer in `common/pointer.c` while ZL is held; tried on a unit with an 8BitDo Pro 2 and it works (the operator found it fun). The branch also carries a Bluetooth page fix (`bt_ctl.c` evicts the oldest unpaired entry when the table is full). The IMU is a second evdev node with `INPUT_PROP_ACCELEROMETER`, gyro 14247 counts per deg/s, about 300 samples/s, bias up to 0.85 deg/s (measured). **Before merge, in order:** (1) flip `POINTER_GYRO_SIGN_ROLL` so rolling the pad left moves the pointer left (the steering-wheel direction felt unnatural), and change the `pointer_test` assertion `SIGN_ROLL == SIGN_YAW` with it; (2) hid-nintendo's probe on a pad-initiated reconnect intermittently fails ("Failed to get joycon info; ret=-110", no input nodes; 3 failures, then success; a fresh pair probes fine), cause unknown; (3) write the docs (`SYSTEM_ANALYSIS.md`, `native_apps/CLAUDE.md`, `README.md` pad section); (4) verify the `bt_ctl.c` eviction on a unit (a full table is probable, not measured); (5) `CONFIG_HID_NINTENDO=m` is in the branch's `kernel/config-7.3.4` and units have no depmod, so the module must ship in an image. **Later scope (operator: all of it):** the ScummVM pointer, tilt in our own games, a libretro sensor interface for the retro cores. **Done when** a Switch-mode pad moves the pointer by rolling and tilting on a unit after a pad-initiated reconnect, and the docs describe it.

### F217. Wine Cellar: a tile cannot be removed, only hidden — open, operator report 2026-12-27

The Tiles menu greys out remove for every Wine Cellar tile, including one made with Add program (the operator added a game's program that way, later installed it properly, and the added tile cannot go). Read from the code: `tile_set_can_remove()` (`common/tile_set.h`) needs `shortcut=yes`, which `windows_apps/winentries.sh` never writes; and `make_folder` rebuilds the folder after every Install or Uninstall session from the bottle's Start Menu and Desktop `.lnk` files and from `$HOME/added/*.run` (one per added program, also written by `winentries new`), so a deleted `w-*.app` would come back. Leftover tiles of an earlier game install appear the same way (not checked on a unit which source they came from). **Next:** make a tile from `added/` removable: removing it deletes its `.run` and rebuilds the folder, through `arca_priv`, because the files belong to the wine account; decide with the operator whether a tile from an installer `.lnk` deletes that shortcut or stays hide-only. Install, Uninstall, Files and Add program stay hide-only. **Done when** an added tile is removed from the Tiles menu on a unit and stays gone after the next Install session.

### B140. Wine Cellar: a 16-bit game GPFs at start on an HDMI output with no audio sink — open, measured 2026-12-27 (Pi 400)

On a Pi whose HDMI output opens as an ALSA device but has no audio sink (a monitor without speakers), a 16-bit game says "No Capable Sound Device Found! Sound is disabled." and then GPFs (`#GP 141F:7CE4`, 5 GPs). **Measured on the Pi 400:** with the bluealsa PCM the game starts fine; with `FORCE_PCM=null` it reaches the main menu with 0 GPs. **Next (not built):** `windows_apps` `win.sh` detects an HDMI output with no audio sink (the ELD, the monitor's audio capabilities) and selects the null PCM. **Done when** the game starts and reaches its menu on that monitor with no `FORCE_PCM`.

### B141. Wine Cellar: slow window redraw of 16-bit programs at 1920x1200 — open, symptom reported by the operator, not profiled

16-bit programs redraw their windows slowly at 1920x1200. Not measured: no profile exists. **Next:** profile a redraw (the box86 perf map and `perf`, as in the slow map clicks above) and separate the 16-bit interpreter cost from the blit of the larger area. **Done when** the cost is attributed and a fix or a documented limit exists.

### B142. The update asset's SOURCE-OFFER.txt is the "made without a release tag" text — open, measured 2026-12-27 (v3.6.0 `ludbox-update-rpi4.tar.gz`)

`root/usr/share/doc/arca-licenses/SOURCE-OFFER.txt` inside the v3.6.0 Pi update asset says "This image was made without a release tag, so no source file is named"; the offer on the v3.6.0 card image differs (hash prefixes differ, the image's text was not diffed). The text is the untagged branch of `lib/arca-payload.sh` (the `else` after the tag test, near the `SOURCE-OFFER.txt` writer), so the update was staged without the tag and source-asset name the image got. **Next:** find which `release.sh` call writes the update's offer and why it gets no tag; a gate that greps the staged update for the tagged wording. **Done when** the update's offer names the release's source file like the image's. Not measured: whether provisioned units show this text on the device after update.

### B143. A Pi update leaves the unit's `hid-xpadneo.ko` different from the one in the asset — open, observed 2026-12-27, cause unproven

The v3.6.0 Pi update asset carries `root/lib/modules/6.12.61-v7/extra/hid-xpadneo.ko` (md5 prefix 03dbb6d8, the same as the v3.6.0 card image's); a Pi 400 updated from v3.5.0 held a file with prefix 91ef3603 there, while the `6.12.61-v7l` copy matched. **Measured:** the asset's contents and the two prefixes. **Not measured:** why the unit's copy was not replaced (the kernel part installs as a trial kernel "at keep", `release.sh` update-kernel notes; the unit may have been read before keep or the extra module may be skipped when its release directory exists). **Next:** repeat an update from v3.5.0, read the module before and after keep, and read the executor's module copy. **Done when** the cause is named and a post-update check compares the unit's modules to the asset's.

### B144. A Pi update carries only the payload files, not root-filesystem package changes — open, measured 2026-12-27

A Pi 400 updated v3.5.0 to v3.6.0 kept BusyBox's xz applets, while the v3.6.0 card image has xz 5.6.4, bzip2, lzma, bsdtar with libarchive, liblzma and libbz2. **Measured:** the update asset's file list holds none of `bin/xz`, `bsdtar`, `bzip2`, `liblzma` or `libarchive`, but does hold `libnl-3` and `libnl-genl-3` (so the asset carries some libraries by payload, not by package); the device compare was by the operator. The effect already seen: Files and Retro ADD unpack `.7z`, `.rar`, `.tar.xz`, `.tar.bz2` through `bsdtar`, which a provisioned or updated unit lacks. **Next:** decide whether the update stages the image's added root-filesystem packages (per-package list from the build's `manifest.csv`) or the limitation stays and is shown to the operator; `libnl` suggests the payload route exists. **Done when** an updated unit has the same archive tools as the image, or the Files/Retro ADD limitation is the documented, tested answer.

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
