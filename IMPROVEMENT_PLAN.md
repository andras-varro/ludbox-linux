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
**State 2026-12-17:** trigger built. `bt_ping_input`/`bt_ping_pad_gone` in `native_apps/common/input_scan.c` (called from `gamepad.c`, `retro_input.c`, `arca-events.cpp`) write `pad-silent` to the watcher's `probe.fifo` when a BT pad that was heard goes quiet while another input is used; `probe_loop` scans once per gap. Measured on a Pi 400 with a simulated BT pad (uinput, bus Bluetooth), from a native app, the retro frontend and ScummVM alike: pad heard, then silent while a keyboard is used, one probe logged per gap, none while the pad keeps sending. **Left:** a real hang recovered this way.
**Done when** a hang with only a pad connected is recovered without the operator, by an event-driven trigger (no polling).

### B117. Lock screen: the PIN pad does not take keypad Enter as Enter — open, operator report 2026-12-22, low priority

Typing a PIN on the lock-screen PIN pad, the numeric keypad's Enter (`KEY_KPENTER`) is ignored; the main Enter works. Measured: `grep KPENTER native_apps/common/*.c` finds nothing, so it is probably unmapped everywhere in the shared library and not only in the PIN pad [inferred].
**Done when** keypad Enter confirms a PIN on the lock screen and in the profile PIN dialogs, with a host test, and keypad Enter acts as Enter wherever the main Enter does.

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

### F200. Wine Cellar: a Windows version per program, inheriting the common one — open, operator request 2026-12-21

Today every program reports the prefix-wide version (`HKCU\Software\Wine\Version`), and nothing per program sets one (inferred from source): the per-program settings page, `native_apps/control_panel/winset_page.c`, has only the screen size (`<stem>.size`, read by `windows_apps/win.sh`) and the pad-as-mouse row (`<stem>.pad`). So a session killed before `version_restore` in `windows_apps/winsession.sh` leaves every game reporting Windows ME until the next install completes. Wine already takes a version from `HKCU\Software\Wine\AppDefaults\<program>`, and `wine-ntdll-version-path.patch` makes a key named by the program's full path win over one named by its file name (`windows_apps/README.md`). **Add** a "Windows version" row to that page, defaulting to "Same as common" (operator ruling 2026-12-21: the per-program value inherits the common one). **Options (operator, 2026-12-22):** Same as common (default, shown with the common value, e.g. "Same as common (XP)"), 95, 98, ME, 2000, XP, 7, 10. When set, the launch path writes that program's full-path `AppDefaults` version key at each start, and removes it when the row is back on the default. **Done when** a host test covers the write and the removal, and on a Pi a program set to `win98` reports it while another program in the same prefix keeps the common version.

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

### F194. Wine chroot: bind only the `/dev` nodes Wine needs — open, hardening, 2026-12-20

`windows_apps/run.sh:53` binds the whole `/dev` into the Wine chroot. Wine runs as its own unprivileged account, and on a Pi 400 (measured 2026-12-20, `su` to that account, `test -w`) it can write none of `/etc/arca-update.conf`, the two update public keys, `/dev/mmcblk0*`, `/dev/sda`, `/dev/mem` or `/proc/1/root/etc/…`, so file permissions are what protect them today. **Wanted:** a `/dev` in the chroot holding only what Wine uses (null, zero, random, urandom, tty, the framebuffer, input, sound and DRI nodes it opens), so a permission mistake on any other node is not reachable. **Done when** a Windows program, a game with sound and a pad still run, and the raw disks are absent inside the chroot, and an installer on a USB stick and one in the home folder still run (operator, 2026-12-22).

### F195. ScummVM: per-profile game shortcuts on the home screen — open, operator ruling 2026-12-20

Profiles are built, but the ScummVM game list is the account's one `scummvm.ini` and only the saves are per profile (`scummvm-arca/backend-files/arca.cpp:205`, `arca_pdata_path("scummvm-saves")`), so a person cannot pin one game as a tile of their own. **Ruling (operator, 2026-12-22):** the control is a checkbox "Show in Ludbox launcher" on the Game tab of ScummVM's Edit Game dialog, not a context-menu item. Ticking it writes a pin (`arca_plauncher_path`, `apps/*.app`) whose exec runs `scummvm <target>`, so quitting the game returns to the Arca launcher; the state is per profile (the pin file, not `scummvm.ini`). **No icon is bundled:** the pin reads the icon from ScummVM's own downloaded icon cache on the device, and a game with none cached gets a generic ScummVM icon. Removing a game removes its pin, best effort. **General fallback, for any launcher tile:** a tile whose program cannot start asks "the shortcut can't start the program; remove it? yes/no". **Done when** two profiles each show their own ScummVM game tile and a tap starts that game under that profile's saves.

### F198. ScummVM: follow the system screen-blank setting instead of always staying on — open, operator ruling 2026-12-21

`scummvm-arca/backend-files/arca-graphics.cpp:110` calls `hw_blank_set_enabled(false)`, so ScummVM never blanks and so never locks. **Ruling:** no separate ScummVM setting; ScummVM follows the profile's blank delay, and the lock only comes after that profile's lock delay, so a short blank during an intro is undone by a nudge of the stick or the mouse. **Two conditions before the opt-out is removed:** (1) ScummVM's own input reader (`arca-events.cpp`, on `common/input_scan.c`) must report activity to `hw_blank` for keyboard, pad and mouse, or a pad-only game goes dark mid-play; (2) the input that wakes the screen must be swallowed, so it does not click into the game. **Done when** on a unit with a one-minute blank delay an idle intro blanks, a stick nudge wakes it without a game input, and a pad-only game never blanks while played.

### F199. vnc_client: a "keep screen on" setting — open, 2026-12-21

`vnc_client/vnc_client.c:857` calls `hw_blank_set_enabled(false)`, so a remote session never blanks. A remote desktop is often watched without input (a dashboard, a camera), which is the reason to keep that, but it should be a choice. **Wanted (operator, 2026-12-22):** a "keep screen on" setting in the VNC app's own settings screen (where the connection is set, so no exit is needed; no Control Panel VNC page exists), one setting for the app, **default = follow the system setting** (blank and lock as everywhere else); on, it keeps today's behaviour. **Done when** with the setting at its default an idle session blanks after the profile's delay and a touch wakes it, and with it on the screen stays lit.

### F201. Pad Ctrl+Alt+Del: Select+Start held 2 s opens the Ctrl+Alt+Del screen — open, operator decision 2026-12-22, medium priority

A pad has no way to reach the Ctrl+Alt+Del screen (`native_apps/arca_cad/`): init sees only the keyboard chord. The operator's 8BitDo has no Guide button, so the gesture is the one Wine already uses, Select+Start held 2 s (`native_apps/winwatch/winwatch.c` `exit_cond`, `WW_HOLD_MS`). **Wanted:** a small root listener that watches every pad without grabbing it, event-driven (it sleeps until a button changes, inotify for hot plug), and runs the Ctrl+Alt+Del script on a 2 s hold. On that screen B = Esc, A = Enter, and the gesture held again reboots. In Wine the screen replaces winwatch's pad exit (one gesture, one meaning); winwatch's mouse and touch-corner holds stay. **Conflict to check:** retro opens its emulator menu on the *press* of Select+Start (`native_apps/retro/retro_input.c`), so a hold opens the menu first and the screen 2 s later; Esc must return to the menu unharmed. **Done when** the hold opens the screen from a native game, retro, ScummVM and a Wine session on the Pi 400, a short press still reaches the app, and the listener has a host test of the hold timing.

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

### B116. Wine Cellar: starting a session ends a bottle copy or folder refresh that is still running — open, 2026-12-19

Before it starts Xorg, `wine_kill` in `windows_apps/run.sh` ends every process of the wine account and refuses to go on if one
survives, because a leftover Wine process could reach the new session. A bottle being made or copied from the Control Panel, or a
folder refresh, runs as that account too, and nothing marks it, so a game started meanwhile kills it part-way [inferred from the
code; not reproduced]. **Ruling (operator, 2026-12-22): refuse with a message, never kill the job** (suckless). **Check first** whether a bottle copy or folder refresh can outlive the Control Panel page at all (apps are foreground-only); if not, the entry closes without code. Otherwise have those jobs hold a marker (a lock under the lab's `/run`) and make the session start refuse
with a message while it is held. **Done when** a session start during a bottle copy says the copy is running and leaves it intact, or the check shows no copy can outlive its page.

### B114. Wine Cellar: some 16-bit installers hang at "Detecting DirectX"; Age of Empires hangs at Start Game — open, measured 2026-12-18 (Pi 400)

Age of Empires 1 Gold's 16-bit `AOESETUP.EXE` stopped at "Detecting DirectX" and went no further. Whether otvdm
(`windows_apps/winevdm-shim.c`) ran it was not recorded. Workaround that works: unpack the CD's `GAME` folder with `7z` into
`C:\Games\AoE` and set `HKLM` and `HKCU` `Software\Microsoft\Games\Age of Empires\1.00` (`CDPath`, `InstallationDirectory`) by
hand. The game then reaches its main and Single Player menus, but Start Game hangs for over 4 minutes (cause not found), and the
Rise of Rome `EMPIRESX.EXE` shows an error box with no text. **Next:** run the setup through otvdm with `WINEDEBUG=+file,+seh` and
note the last DirectX probe it makes; take the same log during the Start Game hang.
**Done when** the setup completes and a game starts, or each cause is written down in `windows_apps/README.md`.

### B115. Release: the Docker bundle signs whatever Wine Cellar sits in its output volume, however old — open, measured 2026-12-19

`build-env/build-release.sh` adds `--winlab "$OUT/winlab"` when `winlab-rpi4.tar` and `winlab.id` are present in the `arca-out`
volume; nothing rebuilds them or compares them with the commit being released, because the component is built outside Docker by
`windows_apps/build-component.sh` and copied in by hand. Measured: a bundle built from a branch whose Wine Cellar ran Wine as a
normal user carried an older, root-Wine Cellar, and its install failed on the Pi 400. **Next:** record the source commit in the
component's output next to `winlab.id`, and make the release refuse when it differs from the commit it builds (operator ruling 2026-12-22: refuse, no auto-rebuild).
**Done when** a stale `arca-out/winlab` stops the release with a message naming both commits.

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
