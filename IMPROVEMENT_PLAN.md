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

Reported on a Pi 400: opening Brick Breaker shows about 2 s of black before its start screen, and going back to the launcher takes about as long; ScummVM, Snake, SameGame and Control Panel <-> launcher are similar. The operator asks for fluent switching, not a fade. **The black is gone (measured 2026-12-17, black-frame sampler on the unit):** `fb_fade_out()` in `native_apps/common/framebuffer.c` is a no-op kept for its callers, the apps no longer clear to black on exit, `fb_set_bpp()` redraws the visible frame across a 16/32 bpp change, the launcher in `--folder` mode skips its shutdown clear and ScummVM holds the last frame until something draws. Black time on exit is now 0 ms for Control Panel, Files, Pictures, Ludfin, Ludkino and Wine Cellar on both boards, and ScummVM 0 ms (RW20) and 4 ms (Pi: the bpp change zeroes the buffer before the redraw). Pi 400, launcher press to app process: Brick Breaker 1140 -> 620 ms, Control Panel 1250 -> 660, Frogger 1260 -> 720; app exit to launcher redrawn: about 800 ms. RW20, tap to app process: Brick Breaker 810 -> 130 ms, Control Panel 940 -> 150, Frogger 1010 -> 130. **Left:** found and fixed on the Pi 400 (measured 2026-12-18, timestamps inside the launcher): each close of an evdev node waited an RCU grace period of ~100 ms on the 4-core Pi, and the launcher and every app hold six input nodes, so closing them cost ~0.7 s before each launch and ~0.8 s inside each app's exit (before `waitpid` returned). `rootfs/board/arca/overlay/etc/init.d/sysctl` now writes `/sys/kernel/rcu_expedited` at boot (the launcher's key to `exec` went 640-760 ms -> about 200 ms, `fds closed` 500-755 ms -> 2 ms; app kill to `waitpid` 828 ms -> 25 ms; `waitpid` to launcher redrawn about 55 ms, of which the manifest re-scan is 45). It reaches a unit with `provision.sh` (reboot) or a new card image; the unit under test had the script copied and run by hand, so a unit that has not been provisioned still shows the old figures. A shell loop that opens and closes every `/dev/input/event*` shows the same split: on the Pi 400 15 closes take 0.86-0.90 s with the knob at 0 and under 10 ms at 1; on the RW20 20 closes take 20-30 ms either way, so the knob neither helps nor costs there. Not measured: the same figures on a re-provisioned unit after a reboot, Brick Breaker, Control Panel and Frogger (measured with the first tile only), Control Panel's own start-up. **Done when** the operator accepts these figures or the rows above are re-measured on a provisioned unit.

### F192. Ctrl+Alt+Del: a screen with Esc, Enter and a second chord to reboot, instead of an instant reboot — open, operator request 2026-12-18

Today `rootfs/board/arca/overlay/etc/inittab` line 12 (`::ctrlaltdel:/sbin/reboot`) reboots within seconds of the chord (measured by the operator on a Pi 400). The hang case that this key also stands for is in B113. **Wanted:** a full-screen blue text screen in the style of an old Windows 3.x one (own wording). Esc returns to the running app unchanged; Enter closes the foreground app and returns to the launcher; a second Ctrl+Alt+Del reboots. Under it, a few read-only lines from the ArcaMon ring (`native_apps/sysmon/mon_ring.h`, `MON_RING_N` 120 samples at 1 Hz, filled by arcamond): average and peak CPU over the two minutes, memory, temperature. **Constraints:** it must work while the app is frozen, so it cannot depend on the foreground app; `native_apps/winwatch/winwatch.c:217` takes `EVIOCGRAB` on the keyboard, so the screen must not depend on that grab being released (grep: no other app grabs), and a SIGSTOPped app must be continued or killed by the screen; killing the app and rebooting need privilege, which must fit the normal-user model in the entry titled "Users other than root"; the RW20 normally has no keyboard, so there it is a keyboard-path case only. **Done when** on a Pi 400: the chord shows the screen within about 1 s, Esc resumes the app unchanged, Enter returns to the launcher, a second chord reboots, and the screen also appears with the app SIGSTOPped first (negative control).

### F194. Wine chroot: bind only the `/dev` nodes Wine needs — open, hardening, 2026-12-20

`windows_apps/run.sh:53` binds the whole `/dev` into the Wine chroot. Wine runs as its own unprivileged account, and on a Pi 400 (measured 2026-12-20, `su` to that account, `test -w`) it can write none of `/etc/arca-update.conf`, the two update public keys, `/dev/mmcblk0*`, `/dev/sda`, `/dev/mem` or `/proc/1/root/etc/…`, so file permissions are what protect them today. **Wanted:** a `/dev` in the chroot holding only what Wine uses (null, zero, random, urandom, tty, the framebuffer, input, sound and DRI nodes it opens), so a permission mistake on any other node is not reachable. **Done when** a Windows program, a game with sound and a pad still run, and the raw disks are absent inside the chroot.

### F193. Profiles: per-person favourites, pins, hidden tiles and looks over shared programs, with an optional PIN — open, operator request 2026-12-19

**Wanted:** a "who's playing?" screen at launcher start; each profile has its own retro favourites, pinned shortcuts, hidden tiles and personalisation, while emulators, Wine and its bottles stay installed once and shared (operator: no duplication). **Proposed route [inferred, not built]:** one device account with a folder per profile under its home, selected by pointing the one home resolver (`arca_home_join`, used by `native_apps/common/config.c:138`) at the chosen profile and restarting the launcher, so apps need no per-profile code; real accounts per person stay possible later because the users model resolves names through `rootfs/board/arca/users.table`. **Optional PIN per profile**, off by default: 4 digits, stored hashed in the profile, entry by touch, pad and keyboard, 5 wrong tries lock for a minute, a forgotten PIN is reset with the admin password. It is a lock against tapping, not privacy: every app and Wine run as the same account and can read every profile, so the UI says "lock", never "private"; admin protection stays with the admin password. **Known limit:** Windows game saves live in the shared bottle, so they stay shared unless each profile's Windows user folder is redirected (out of scope at first). High scores stay one shared table with the player's name. **Done when** on a Pi 400 two profiles show different favourites, pins and hidden tiles after switching, a PIN-locked profile refuses a wrong PIN and opens with the right one, and the admin password resets it.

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
code; not reproduced]. **Next:** have those jobs hold a marker (a lock under the lab's `/run`) and make the session start refuse
with a message while it is held. **Done when** a session start during a bottle copy says the copy is running and leaves it intact.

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
component's output next to `winlab.id`, and make the release refuse (or rebuild) when it differs from the commit it builds.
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

**Wine Cellar on a KMS test kernel, measured 2026-12-22 (Pi 4, `kernel/rpi4/kms-trial.sh`, `build-image.sh --kms --test-tag`).**
Xorg runs on `modesetting` with glamor and DRI3 (`windows_apps/xstart.sh` picks it when a DRM card has a connector), and GL and
Direct3D programs ran up to about 1.9× faster than on fbdev at 1024x768, less at 640x480; a program bound by CPU work in Mesa gained
nothing. A Direct3D 9 program on Nine with the deferred present copy gained about 1.03× at 1024x768 on the
default SHM path and about 1.07× over DRI3. A program may pace itself to the mode's refresh, as it would on any real display; fbdev reports no refresh, so the same
program ran unpaced there, and the pacing stays the program's own choice. Measured side effects still to handle before KMS ships:
Gallium Nine over DRI3 needs `DRI_PRIME=1`, because the display-only vc4 card opens first and Nine crashes on it (the default SHM
path opens the render node and works); without an EDID the connector offers only 1024x768, 800x600, 848x480 and 640x480, so a
tile or probe size that is not one of them keeps the current mode (`win.sh` says so); HDMI audio plays only when the connected
display's EDID marks it as HDMI (`vc4_hdmi_audio_can_stream` in the 6.12 kernel; the connector re-reads the EDID on hotplug), so
the trial, with no display reporting one, played on the headphone jack; `/dev/fb0` is the KMS fbdev emulation at the display
mode.

**What choosing KMS by hardware needs (code survey 2026-12-22, 6.12 kernel source).** The KMS fbdev emulation keeps the mode's
size and pixel format: `drm_fb_helper_check_var` rejects a larger size or depth and passes a smaller one without applying it, so
`fb_set_bpp` and the 800x480 sizing in `native_apps/common/framebuffer.c` and `fb_native.c` report success and the apps draw
unscaled in a corner of the screen (the firmware framebuffer scales today; only `frame`, `jfvideo` and `jellyfin` scale their own
output). Apps that need a fixed depth (`clock` exits without 32 bpp; `vnc_client` and ScummVM draw 16 bpp) depend on the same fix.
Proposal: a DRM output in the shared framebuffer library that puts each app's buffer, at its own size and format, on a plane the
HVS scales, with DRM-master handoff between the launcher and the programs it starts. `board_profile()`
(`native_apps/common/board.c`) and `lib/arca-board.sh` tell the boards apart but not a KMS display from the firmware one; a KMS
probe (a connected connector under `/sys/class/drm`, as `win.sh` and `xstart.sh` scan) is to be defined once for C and shell.
The Pi 3 and Pi 4 share the card's `config.txt` and kernel command line (`tests/arca_board_test.sh`), so the overlay needs a
per-board section; with `DRM_VC4` as a module, a boot script that opens `/dev/fb0` (the screen mirror at S93) can run before it
exists. The RW20's omapfb paths are gated by `board_profile`, `/sys/module/omapdss` or the rotate type and are not affected.
**Open:** the scaler design (operator decision), then the depth fixes, the probe, the boot order, and the launcher's framebuffer
restore after an X session on KMS.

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
