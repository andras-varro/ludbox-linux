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
**Done when** a hang with only a pad connected is recovered without the operator, by an event-driven trigger (no polling).

### B104. Bluetooth watcher: one adapter re-creation sometimes starts two reconnect passes — open, measured 2026-12-15 on the Pi 400

In 8 of 29 hci0 unbind/bind cycles, `device-files/bluetooth` logged `reconnect: hci0 appeared` twice in the same second with
the same inode, and only one watcher process was running. The second pass replaces the first, so no harm was seen. The
`InterfacesAdded` handler in `watch()` starts a pass for any signal on `/org/bluez/hci0`. The cause is inferred, not measured:
bluetoothd may announce the adapter's interfaces in two signals when plugins register late. Check first with a `dbus-monitor`
capture of one cycle that shows two signals.
**Done when** each re-creation logs one line in 30 cycles. `tests/bt_watch_test.sh` covers the case that makes two.

### B105. Update: a unit on a release candidate is offered the older final release — open, measured 2026-12-16 on `.188`

On `VERSION_ID="v3.4.0-rc2"`, `arca-update check` printed `available=yes latest=v3.3.1`, so the Update page offers a downgrade.
Cause, inferred from the source: `vparts()` in `device-files/arca-update` refuses a patch field with a `-rcN` suffix, so
`tag_newer` returns 2 ("unparseable: keep av") and `cmd_check` skips its not-newer guard.
**Done when** `vparts`/`tag_newer` read an optional `-rcN` suffix (rc before the final of the same x.y.z, rc1 before rc2) and
`tests/arca_update_test.sh` has cases for rc vs older final, rc vs its own final, and rc vs rc, each seen failing first.

---

## Features

### F181. Update: ask for a backup instead of taking a hidden one, and check the space first — open, designed with the operator 2026-12-16

Measured on the Pi 400 (`.235`, 2026-12-16): `arca-update start` exports every `arca-backup items` entry into
`/home/root/data/update/backup` on the same card, including the large `files=yes` libraries (`retro-roms.item`,
`scummvm-games.item`, `pictures.item`); with ~15.6 GB of retro games it refused ("need 15826 MB, 11719 MB free") and the update
failed, "backup failed, nothing was changed". v3.3.1 makes the same call. Nothing in `arca-update` reads that export back: the
rollback works from the shadow copies and the kernel slot. The only space check is a 64 MB floor before the download.
Design (operator):
- Drop the pre-install content export. The Update page asks first, titled "Before you update": "An update replaces system
  files. Your games, saves and settings are not touched, but a backup on a USB stick keeps them safe if something goes wrong.
  Do you have a recent backup?" with **I have a backup – update**, **Back up now** (opens the Backup page and comes back to
  the Update page when it closes; Control Panel home if that cannot be done) and **Update without a backup**.
- `arca-update start` refuses without `--backup-done`, naming `arca-backup export`. Find every caller of `start` first.
- Before downloading, compute the space needed (asset, unpacked stage, shadow copies of the files it replaces, a margin); if it
  does not fit, refuse and show "Free up <N> MB storage to update" in the title line, with the real amount.
- No room for the shadow copies: an update with no kernel part asks Yes/No, and Yes installs it as final (no trial boot, no
  keep/revert question); an update with a kernel part is refused.
A unit already affected runs the old `arca-update`, so it needs space freed once, or a re-flash.
**Done when** each branch has an `arca_update_test.sh` case seen failing first, and the dialog is checked on a unit.

Userspace.

---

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

### F175. Wine Cellar: finish what was built but not exercised — open, 2026-12-09

The component installs and runs on a Pi 400; these were written but **not verified** and are not done until each is. (1) The Control
Panel page cannot install from a USB stick: `arca-update component ... winlab --from DIR` takes a directory, the page passes none.
(2) The bottles backup was measured on the same unit (export 571 MB in 17 s, bottle moved away,
import, the game ran again, its drive links re-made at start), not across a re-flash. (3) IMPORT was measured through `arca-winlab bottle
import` (what the page's job runs) from a folder under `/media`, not by tapping the page with a real stick. (4) The install's download dialog (MB progress, CANCEL, page locked) is
host-tested only (`arca_update_component_test.sh`, `winlab_parse_test.c`): no `ludbox-update-winlab-rpi4.id` was published to download.
**Done when** each is run on a unit and the result is recorded in the commit message.

### F176. Wine Cellar on the RoomWizard (RW20): try Win 3.1-era programs for fun — open, low priority, idea 2026-12-09

box86 needs ARMv7 with NEON; the RW20's Cortex-A8 has NEON but is one 600 MHz core with 234 MB RAM, no GPU and no hardware integer divide.
box86's dynarec and the Debian armhf runtime would each have to be built without an `sdiv`/`udiv` instruction
(`native_apps/check-arm-safe.sh`), and whether the Wine of the day starts at all in that memory is **unmeasured**: nothing here says it
works or that it is too slow. **Done when** box86 and a Wine build pass the `idiv` check, one Win 3.1 or Win 9x program (Minesweeper,
Notepad) is started on a unit, and the memory use and start time are written down, or the attempt is closed with the measurement that
stopped it. The Pi 4/400 component is the reference: `windows_apps/README.md`.

### B103. Wine Cellar: `run.sh` hangs in a live session after `prefix.reg` changes — open, confirmed 2026-12-15 on `.235`

`run.sh` re-imports `prefix.reg` when it differs from the bottle's `.arca-prefix.reg`, by `wine reg import … && wineserver -w`.
Inside a running session `wineserver -w` never returns (the session's programs keep it up), so every `run.sh` call hangs; the import
itself had landed in `system.reg`. Reached by updating the component while a session runs. **Done when** the re-import neither
waits on a live wineserver nor is skipped, and an update during a session is tried.

### F180. Wine Cellar: a 32-bit setup's 16-bit stage and DOS programs through otvdm — open, operator decision 2026-12-15

16-bit (NE) programs run through otvdm and `windows_apps/winevdm-shim.c` (`windows_apps/README.md`, 16-bit programs). Two cases are not
taken to the end. A 32-bit setup whose Install button starts a 16-bit stage was driven to its Welcome page only: it needs its language DLL
in `C:\windows\system32` (it starts itself again from `Temp` and deletes the DLLs it unpacked there) and the global Windows 98 version.
And `winevdm-shim.c` starts `otvdm.exe` for DOS programs and `.com` files, which no test has run. Also open: the 16-bit InstallShield 3
installer with our build past its licence dialog (it ran to its end with otvdm's prebuilt release).
**Done when** the 32-bit setup's 16-bit stage runs in an install session (or the measurement that stops it is in `windows_apps/README.md`
Findings), and a DOS program started by `wine <program>.exe` through the shim either runs or has its stopping measurement there.

### F179. RW20 kernel: ISO 9660 and UDF, so Files mounts disc images — open, 2026-12-15

`kernel/config-7.3.4` leaves `CONFIG_ISO9660_FS` and `CONFIG_UDF_FS` unset, so the Files app does not offer to mount an image on the
RW20 (it checks `/proc/filesystems` and the modules). The Pi kernel's fragment says nothing (`bcm2711_defconfig`) [unverified there].
**Done when** both are modules in the RW20 image and Files mounts an image on a unit.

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

### D20. MANUAL.md: re-take the retro screenshots and re-read the Retro section — open, operator request 2026-12-14

`docs/manual/retro-pause.png` (last changed 2026-12-01) predates the pause menu's "Game options" line, so the picture and
the text beside it (`MANUAL.md`, Retro section) disagree. **Done when** every retro picture under `docs/manual/` is re-taken
from the current build (pause menu with Game options open on a core that has rows, e.g. Flycast or DOSBox Pure, plus the
Game options page itself), and the Retro section's text matches what the pictures show.

### C10. Make a deep game state reachable without playing to it — open

`brick_breaker`'s indestructible bricks only exist from **level 5 up**, so verifying them costs a full
play session of somebody's time. A `--level N` argument or a debug entry in the pause dialog turns it into
one launch, and would serve any future level-dependent bug; generalise to the other games where a state is
expensive to reach. **Operator ruling: a test-only command-line switch is acceptable** — the launcher
passes no arguments, so such a flag is reachable over SSH and deliberately not from the panel, which is
what a test entry point wants. `brick_breaker` already has both halves (`--test` and a pause toggle), so
its level-5 problem is open on the level number, not on the mechanism. A pause-dialog toggle (the shape
Office Runner's TRAINING toggle in `platformer.c` uses) is reachable by `arca_tap` taps, so a mode
with no CLI entry is still script-checkable; a CLI switch only makes the deep state cheaper to reach.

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
