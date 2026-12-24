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

The page now installs from a stick that holds the signed asset, downloads with a progress dialog and CANCEL, and keeps its focus across it; the bottles export, a simulated re-flash and the import were measured on a Pi 400. Measured: a restored bottle's game (Stunt GP, imported with `arca-winlab bottle import`, then `bottle switch`) starts with sound under the chroot's own `/dev` (only its null, tty, fb, input, snd and dri nodes; the ALSA playback stream is RUNNING). Not yet run: (1) a pad press reaching a restored bottle's game (the title went to demo play, which the attract timer could also cause); (2) an install from a FAT or exFAT stick (measured only from an ext4 one). A real re-flash cannot be done remotely: `provision.sh` and the updater keep the data. **Done when** both are run on a unit and the result is recorded in the commit message.

### F195. ScummVM: per-profile game shortcuts — implemented, device checks left

The Game tab of Edit Game has a "Show in launcher" checkbox that pins the game as a tile of the current profile (`scummvm-arca/backend-files/arca-pin.cpp`, `native_apps/common/scummvm_pin.h`). Measured on a Pi 400 with real profiles (Grown active, ScummVM built from the current tree): the pin wrote into the profile's own launcher dir (created when missing), the launcher rescanned on return and showed the tile on page 1; the earlier "no effect" report was the pre-fix build, which wrote nowhere when the profile had no launcher dir yet. Measured on an RW20 (no profile registry, a profile picked through the runtime file): the checkbox shows and the tile lands in that profile's launcher with the generic ScummVM icon (Lost Pig has none cached), it starts the game, and another profile shows no tile. **Not measured:** that a game saved from the tile writes to the profile's saves dir (the save dialog was reached, no file written), pinning in a second profile. The operator verified (2026-12-22) that unticking and removing the game in ScummVM remove the shortcut. **Return from a tile (operator-verified on an RW20, 2026-12-23, after a re-pin):** Return to Launcher (Ctrl+F5) in a game started from a tile lands in the Arca launcher. Without the wrapper flag it would land in ScummVM's own launcher, because `gui_return_to_launcher_at_exit` is on (set by `arca.cpp`, so leaving a game from ScummVM's own launcher stays there). The wrapper exports `ARCA_SVM_DIRECT=1`; a hunk of `arca-pin.patch` in `base/main.cpp` makes the first game's end quit ScummVM (`ArcaPin::directLaunchOnce`), so the boot loop shows the launcher. No upstream command-line switch does this (Return to Launcher always pushes the return event). Pins written before this change keep the old wrapper until re-pinned.


### B112. Wine Cellar: a 16-bit setup program stops on a missing BMP — open, operator report 2026-12-17 (Pi 400)

The operator's test: a mid-1990s CD's 16-bit `SETUP.EXE`, run through otvdm (`windows_apps/winevdm-shim.c`), stopped with an error
naming a BMP file it could not find. Add program on the game's own `.exe` worked instead. Not yet known: the exact path in the error,
and whether the file is on the disc under another case or short name, behind a CD drive letter the installer assumes, or inside a
compressed archive the setup unpacks first. **Next:** rerun with `WINEDEBUG=+file` and read which path it opened.
**Done when** that setup completes, or the cause is shown to be outside otvdm and Wine and is written down in `windows_apps/README.md`.

### B113. Wine Cellar: a game freezes while the pointer still moves — open, operator report 2026-12-17 (Pi 400)

The operator saw the same game, Civilization II, freeze more than once: the picture stopped and the mouse pointer kept moving. **Reproduced and measured 2026-12-22 on a Pi 400**: the Civ2 folder copied into the bottle through `winadd.sh` (its own installer does not run), started from the tile's command line, a new game on the small map, one city, then Sentry and Enter every few seconds. After about 20 turns (about 6 minutes) the window stopped: a click on a menu did nothing, only the pointer moved. A second sample 10 s later was identical, so it is a deadlock and not a spin. **Measured:** the load was 0 % and `wineserver` sat in `epoll_wait`, so no one waited on it. Every Wine process, and the Xorg process, slept. In the 16-bit host process (`otvdmw.exe`) the emulated main thread slept in `futex_wait` (`FUTEX_WAIT_PRIVATE`, value 0, no timeout, on an address in box86's own native mapping); its other threads sat in `pipe_read`, one in `poll`. Its `WINEDEBUG=+seh,+timestamp` log (32 MB, mostly `setjmp3` traces) ended with two threads of the process quiet, the worker 7 s before the main thread, with no exception in the last 14 s. **Measured 2026-12-22 (second freeze, about 10 turns, gdb installed in the chroot with `apt-get install gdb`; the unit's box86 is RelWithDebInfo and carries `box86-custommem-lock.patch`, its binary holds `custommem_lock`):** the wait is not a box86 lock. `thread apply all bt` on `otvdmw.exe`: the emulated main thread is in `my_syscall` (`x86syscall.c:817`), the guest called `syscall(240, 0x40290134, 0x80, 0, NULL)`, which is `futex(FUTEX_WAIT_PRIVATE, value 0, no timeout)`, from `NtWaitForAlertByThreadId` in Wine's `ntdll.so` (return address at file offset `0x439c0`); its callers lie in `ntdll.dll` (RVAs `0x53dbc`, `0x9a6e8`, not resolved to names). The futex word reads 0 and its neighbours are zero. All five other threads sit in `my_read` on pipes (the Wine server wait and two audio threads) or in `select`; none is in a box86 function holding a lock. So the main thread waits for an `NtAlertThreadByThreadId` (the wake of a Windows lock, condition variable or critical section) that never comes, and the wineserver, idle in `epoll_wait`, has nothing pending. **Inferred, not confirmed:** a lost wake, either the thread that should have alerted it is gone or blocked earlier in the 16-bit emulation (otvdm), or box86's x86 atomic emulation lost the store or wake. **Next:** find which thread owns the lock, with `WINEDEBUG=+sync,+timestamp` on `otvdmw.exe` for the last 60 s before a freeze, and `BOX86_LOG=1`; (`BOX86_DYNAREC_STRONGMEM=1` was tried, see below).

**Measured 2026-12-22 (STRONGMEM test, Pi 400, Civ2 loaded from its own autosave at 3500 B.C., driven by Escape, Sentry, Enter every 5 s; a freeze counts only when four equal frames are followed by a click on the Game menu that changes nothing):** with `BOX86_DYNAREC_STRONGMEM=1` set for every Wine process (set through a one-line export in the chroot's `wine` wrapper, because the session's `wine-exec` drops the caller's environment; `box86.box86rc` could carry it per process name too, `[otvdmw.exe]`) the game still froze, the main thread in `futex_wait_queue` as before, at about 3100 B.C. (one clean run); a first run froze at 3500 B.C. and a second at 3500 B.C. in a window half drawn, both judged with the weaker test, so only likely. The baseline (no STRONGMEM) froze at 3000 B.C. (one clean run). So **STRONGMEM does not remove the freeze: the atomics-ordering theory is refuted for this setting** (one run each, so it says nothing about the time to freeze). The drive loop's first version took a Civilopedia page opened by Enter for a freeze (one baseline run, a false positive): judge a freeze by a menu click. Not done: the `+sync` trace and `BOX86_LOG`, so the owner of the lock is still unnamed; the performance cost of STRONGMEM was not measured. **Measured 2026-12-22 (`WINEDEBUG=+sync,+timestamp,+tid` for every Wine process, set through the chroot's `wine` wrapper, restored; Civ2 loaded from its autosave, driven by Escape, Sentry, Enter; one freeze in four runs, the other three runs (one with `+server` added) did not freeze, so one sample):** the waiter is the game's main thread, blocked in `RtlpWaitForCriticalSection` on **`heap.c: heap.cs`** (the process heap's lock), and Wine itself names the owner: "wait timed out in thread 0150, blocked by 016c, retrying (60 sec)", repeating every 60 s. Not a keyed event, not an SRW lock or condition variable, and not a `NtAlertThreadByThreadId` that box86 loses: nothing alerts the waiter because the owner never releases. The owner `016c` is the 16-bit host's second thread; it and the main thread had handed control to each other about every millisecond through one `RtlWaitOnAddress`/`RtlWakeAddressSingle` address, and its last line is `NtAlertThreadByThreadId 0x150` (the hand-off to the main thread). After it, `016c` logs no further `RtlWaitOnAddress` (every earlier hand-off was followed at once by its own wait), so it stopped between that alert and its next wait while holding the heap lock. **Inferred, not measured:** by the gdb dump at the freeze it is one of the threads in `my_read` (a wait on the Wine server, wineserver idle in `epoll_wait`), the only thread in `futex` being the waiter; the thread-to-LWP match is a guess. **Next:** find what `016c` is blocked in while holding the heap lock: `+server` on the same freeze (a 400 MB `+server` trace of a non-freezing run showed the main thread polling normally, and the trace's cost may hide the freeze), or gdb on `016c`'s emulated stack with the box86 thread dump matched by `/proc/<pid>/task/*/comm`.

**Done when** the lock the thread waits on is named and the freeze is fixed, or the cause is shown to lie elsewhere.

### B119. Backup import: restoring "winecellar-bottles" through the Backup page, last step unverified — open, measured 2026-12-22

`arca-backup import` as the Control Panel's account hands a files= item inside another account's home to the privilege helper as a system tar (`sys-f<n>.tar`, verb `restore-system`), and `restore-system-stream` writes each file as the owning account through `su`. Measured on a Pi 400: the stream restore, run as root with a scrubbed environment (the way the helper execs it), restores a bottle owned by the `wine` account; the cause of the earlier failure was `home_owner` returning `nobody` (home `/home`, listed before `wine`), now the longest matching home wins (`tests/arca_backup_test.sh`). **Measured on the Pi 400 (2026-12-23):** the page's admin-password prompt works, but the import failed: the helper refused any stream over a fixed 64 MB (the bottle's system tar is about 900 MB), and the engine buffered the stream in /tmp. Now the engine stages beside the destination home (`stage_dest`, `device-files/arca-backup`) and the helper bounds the stream by the destination's free space (`stream_limit`, `native_apps/arca_priv/arca_priv.c`); the page shows a skipped system part in red. Host-tested only; **unverified on a unit:** the import of the real bottle and its game start. One wrong password raised the lockout counter by 3 (cause not found).
**Done when** an import from the Backup page on a unit restores a bottle owned by `wine` and its game starts.

### B120. Wine Cellar import: two bottles with the same name look identical in the list — open, measured 2026-12-22

IMPORT now also finds a bottle inside a backup export (`wl_scan_imports`, `native_apps/control_panel/winlab_parse.c`; measured on a Pi 400). A stick holding a bare `Default` folder and an export of a `Default` bottle lists two rows both reading "Default", with nothing telling them apart. **Implemented, host-tested:** an export bottle's label is now `<name> (<export folder>)`, e.g. `Default (ludbox-files-<host>)`, built in `wl_scan_imports`; the label buffer is 33 bytes, so a long name cuts the suffix. **Done when** the operator sees the two rows on a Pi 400 IMPORT list with the stick holding both, and each reads where it comes from.

### B121. Profiles: going from none to two or more is not seen by the running launcher until a reboot — open, operator report 2026-12-23 (Pi 400)

Measured on a Pi 400: after the first ADD in the Control Panel's Profiles page the power menu has no SWITCH PROFILE and the title shows no profile name until the unit reboots. Cause read from code, not yet reproduced under a debugger: `native_apps/app_launcher/app_launcher.c` loads the registry once at start (sets `g_reg_ok`, around line 1608) and `refresh_title` (around line 342) reloads only if `g_reg_ok` was already true, so a launcher started with no registry never gets one. **[inferred, not measured]** data an app saves between that ADD and the restart lands in the pre-migration paths, because the first `profiles_add` migrates the account's data into the first profile (`native_apps/common/profiles.c`, the `lr == 1` branch). **Next:** after the first ADD (the migration) restart the launcher into the picker, and add a host test for it. Workaround: reboot. **Done when** a unit with no profiles shows the picker, SWITCH PROFILE and the title name right after the first ADD, with no reboot.

### B122. Profiles editor: avatars drawn with white as the transparent colour — open, operator report 2026-12-23

The avatars in the Profiles editor show holes where the artwork is white; the launcher's picker draws the same files opaque. **Read from code:** `ppm_load` returns pixels as `0xFF000000 | rgb` (`native_apps/common/ppm.c`), so a white pixel is exactly `0xFFFFFFFF`, and `draw_icon` in `native_apps/control_panel/profiles_page.c` (around line 159) passes that value as `color_key` to `fb_blit_sprite_scaled`, which skips matching pixels. The picker goes through `icon_grid_draw_tile`, whose `draw_ppm_icon` (`native_apps/common/icon_grid.c`, around line 143) uses `fb_draw_pixel` and no key. **Next:** draw the editor's avatars as the picker does (or reuse `draw_ppm_icon`). **Done when** the editor and the picker show the same pixels.

### B123. Raspberry Pi 3: a freshly flashed v3.5.0 card shows a black screen instead of the first-start password screen — open, operator report 2026-12-23

On a Pi 3, freshly flashed, left idle a while after boot: black screen with HDMI and backlight still on (looks blanked) instead of the first-start password screen; mouse and keyboard do not wake it. No SSH was open on the fresh card, so no device state was captured and the cause is unknown. The Pi 4 and 400 have not been seen to do this. **Next:** reproduce with SSH open and capture, while dark, the framebuffer blank state, the running processes and the app log; read the first-start screen and the blank and wake path at code level for the firmware framebuffer (the Pi 3 has no KMS). **Done when** the cause is named and a Pi 3 idle at first start keeps or regains its screen.

### B124. Files: leaving nano with the terminal's EXIT button opens nano again on the same file — open, operator report 2026-12-24 (Pi 400)

Files, OPEN on a text file, then the terminal's EXIT (bottom left): nano comes back on the same file instead of returning to Files. Not reproduced and no log read. Read from code: Files starts `terminal --exec nano` through `fm_open_cmd` (`native_apps/file_manager/fm_core.c`, around line 683) and waits for it once (`waitpid`, `native_apps/file_manager/file_manager.c`, around line 1696); neither side loops, and the terminal's EXIT sets `running = false` (`native_apps/terminal/terminal.c`, around line 891). **[inferred]** the EXIT tap's release (or a mouse click that follows it) reaches Files after it takes the screen back, lands on the list row under the pointer, whose cursor stays on the file (`pane_activate`, same file, around line 456), and so OPENs it again. **Next:** reproduce with the log open and tell a respawn (a new `terminal` process) from a second OPEN; if the click is the cause, discard input until release after the child returns. **Done when** EXIT in the editor returns to the Files list and stays there.

### B125. Raspberry Pi 4/400: the Ctrl+Alt+Del screen is invisible in every app — open, operator report 2026-12-23 (Pi 400), a known issue of v3.5.0

The screen does not show; Esc and Enter act blind. **[inferred from code, not measured]** `arca_cad` draws through `fb_attach` on `/dev/fb0` (`native_apps/arca_cad/arca_cad.c`, around line 261), while on the Pi the running app scans out its own DRM dumb buffer and holds DRM master (`SET_MASTER` at `native_apps/common/fb_drm.c` around line 750, `DROP_MASTER` at close around line 818), so `fb0` is never shown. **Direction:** on the signal the app drops DRM master (or `arca_cad` presents through KMS), and takes it back afterwards; roughly 60 to 100 lines across `framebuffer.c`, `fb_drm.c` and `arca_cad.c`. Those files are linked by `native_apps`, `vnc_client` and ScummVM, so all three are redeployed. The RW20 (omapfb) and the Pi 3 (firmware framebuffer) draw on `fb0` as before and are untested. **Done when** the screen is visible over a native app, Retro and ScummVM on a Pi 400, and Esc and Enter act on what is seen.

### B126. Wine Cellar: on a high-resolution screen the Wine desktop is a small centred box — open, operator report 2026-12-24 (Pi 400, 1920x1200)

With no resolution chosen the X screen stays 1920x1200 and the Wine desktop (File Manager, for example) is a small box in the middle; outside it the pointer is the bare X root cross. Wanted: the desktop fills the screen (or the X screen matches the desktop) and a normal pointer outside it. **Likely cause [inferred]:** the prefix template sets Explorer Desktops Default to 800x480, the RW20 panel size (`windows_apps/prefix.reg`, line 35). **Next:** size the desktop from the X screen at start, and set the root cursor. **Done when** on a 1920x1200 screen the desktop fills it with the normal pointer everywhere.

### F204. Files: what may it reach in an unrestricted profile, and should it ask for the admin password? — open, operator request 2026-12-22, low priority

The operator believes the Files app needs admin rights, or at least a design pass now that profiles exist. **Measured:** a restricted profile already cannot start it (`profile_access_denied_names`, `native_apps/common/profile_access.h`, with the Control Panel and the terminal). Open: in an unrestricted, non-admin profile, may Files browse other accounts' homes, system files and every stick, and does it ask for the admin password first (or only for writes)? **Done when** the operator has ruled on the design and it is implemented.

### F205. Users page: check the admin password right after the ADMIN step — open, operator request 2026-12-23

The password change in `native_apps/control_panel/users_page.c` (`set_password`) asks ADMIN, NEW, REPEAT and sends all three to the helper at the end, so a mistyped admin password (easy on the touch keyboard) is reported only after the new password was typed twice. **Next:** right after the ADMIN step, check it with the helper's existing check-only verb (`auth-check`, `PRIV_AUTH_CHECK`, class `PRIV_ADMIN`, `native_apps/arca_priv/arca_priv_verbs.c` around line 309); on a wrong password say so at once and return to ADMIN. It counts toward the same lockout as any wrong try. **Done when** a wrong admin password is refused before NEW is asked, and the lockout counts it.

### F206. Change the default user's password with the admin password or its own current one — open, operator request 2026-12-23

Changing the arca (default user) password should accept the admin password or the user's own current password; ask the current one first, then the new one twice. While the user still has the image default password only the admin password works. The lockout is shared with the admin password. Not covered by another entry (checked by grep of this file). **Done when** both current passwords change the password, a wrong one counts toward the shared lockout, and the image default is refused as "current".

### F207. Retro: add games from within Retro — open, idea 2026-12-23, design open

Add ROMs to the library directly from Retro, for example by picking them on a USB stick and copying them in. Source, system assignment and destination are not decided. **Needs a design agreed with the operator before any work starts.** The design must include unpacking archives, shared with the Files unpack entry (F211).

### F208. Files: the copy progress reads "0 FILES" while one big file copies — open, operator report 2026-12-24 (Pi 400)

The line reads `TOTAL 234 MB  0 FILES` while a single large file copies, because the number is files finished, not files in the job (`native_apps/file_manager/file_manager.c`, line 685, `job.files_done`; measured by reading the line, no pre-count exists). **Options:** relabel it ("0 FILES DONE"), or count the selection first and show "0 OF 1 FILES". **Done when** the line cannot be read as "nothing to copy" during a one-file copy.

### F209. One mouse pointer position shared by all apps — open, operator request 2026-12-24 (Pi 400)

Each app keeps its own pointer: a newly started app puts it in the centre and a returning one finds it where that app left it, so switching apps makes it jump. **Agreed direction (operator):** one shared position, written on exit and read, scaled to the app's screen, on start, in `native_apps/common/pointer.c`. Keyboard and pad focus restore stays per app. **Next:** read the start and exit paths of `pointer.c` and decide where the position is stored (the profile's runtime directory is the first candidate). **Done when** starting and leaving apps keeps the pointer where the operator last put it, on screens of different sizes.

### F210. Files: the back arrow walks up folder by folder before it exits — open, operator request 2026-12-24 (Pi 400)

From a deep folder, back goes up one level at a time to the root and only then leaves; the operator finds it bothersome. **Decision open:** Esc and back exit Files directly (up stays on the ".." row and the toolbar), or a separate EXIT button is added. **Done when** the operator has ruled and leaving Files from a deep folder takes one action.

### F211. Files: unpack an archive — open, operator request 2026-12-24 (Pi 400), needed

An action on a zip (at least), and on tar and gz files, that unpacks into a folder beside the archive. **Measured:** `rootfs/board/arca/busybox.fragment` sets only `stat` options and the rest comes from the Buildroot BusyBox default configuration; **[unverified]** which of `unzip`, `tar` and `gunzip` the built image carries (check with `busybox --list` on a unit, or the built `.config`). **Next:** that check, then the action with progress and cancel like COPY. Shares its design with the Retro add-games entry, which must also unpack archives. **Done when** a zip, a tar and a gz on a stick unpack from Files on a unit.

### F177. Pi 4/400: GLES cores present on the KMS plane without a read-back — open, operator decision 2026-12-14, future

The Pi 4 shows every app through vc4 KMS: the shared framebuffer library puts the app's buffer on the CRTC's primary plane
(`native_apps/common/fb_drm.c`). A GLES core still renders on the V3D render node, reads the frame back with `glReadPixels` and
copies it into that buffer (`native_apps/retro/retro_hw.c`). Measured on the Pi 400 with Flycast on the firmware framebuffer, the
read-back took more than half of a 60 Hz frame (GPU wait plus Mesa de-tile; the stats line's `rd`/`swz`); async 2-PBO and
`GL_BGRA` reads were each slower. Frame skipping (the Game options page) is the current answer. **Next:** EGL on GBM in the retro
frontend, the core's buffer added as a DRM framebuffer and committed on the plane `fb_drm.c` drives, under that file's DRM-master
handover. Pi only: the RW20 has no GPU and no KMS. **Done when** a GLES core presents with no read-back, measured in the stats
line.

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
