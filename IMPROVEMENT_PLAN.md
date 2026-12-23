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

### F179. RW20 kernel: ISO 9660 and UDF, so Files mounts disc images — open, on a unit 2026-12-22, Files check left

`kernel/config-7.3.4` builds `CONFIG_ISO9660_FS` (with Joliet and zisofs) and `CONFIG_UDF_FS` as modules. Measured on an RW20 running `7.3.4-arca5` (installed as a one-shot trial, kept): `isofs` and `udf` load, an ISO with Joliet and Rock Ridge mounts loop read-only and its file reads, an empty UDF image mounts. **Measured 2026-12-22 on the same RW20, driven through Files with `arca_tap`:** a `.iso` on an ext4 stick opens on a tap, mounts read-only on `/media/cd0` (iso9660), lists its folder and files, a file copies out to the data folder, and EJECT unmounts it; a UDF image with files (made with `mkudffs`, three files and a folder) does the same (udf) once it is named `.iso`. Files offers `.iso`, `.udf` and `.cue` names (`fm_name_cd_kind`, `native_apps/file_manager/fm_core.c`; `.udf` added after this run, host-tested, not yet on a unit); `.img` is not offered (DOS floppy images share it). The mount tries iso9660 then udf. EJECT leaves the empty `/media/cd0` directory behind. **Measured 2026-12-22 on a Pi 400 (`6.12.61-v7l`):** the kernel ships `isofs.ko` and `udf.ko` (`/lib/modules/<release>/kernel/fs/isofs`, `.../udf`), so no kernel change is needed. Files driven with `arca_tap` **as root** (the Pi launcher normally runs Files as the unprivileged `arca` user, see below): an ISO 9660 image (Rock Ridge) and a UDF image with files (`mkudffs`, named `.iso`) each open on Enter, mount read-only on `/media/cd0` (iso9660, udf), list their folder and files, a file copies out to the data folder (content read back), and EJECT unmounts (no loop mount left, empty `/media/cd0` left behind, as on the RW20). **Gap found on the Pi:** run as the multi-user `arca` account, Files does **not** offer images: `cd_supported()` needs `access("/dev/loop-control", R_OK|W_OK)`, which is `root:disk 0660` and `arca` is not in `disk`; a tap on the `.iso` only moved the cursor (measured). `cd_mount_image()` would then need `mount(2)` and the loop ioctls, i.e. root [inferred: not tried with the group added]. The RW20 result above was root. A disc image therefore needs the privileged helper (`priv_client`, which eject already uses) or an admin Files, the same question as the Files-and-profiles admin entry.
**Pi 400, measured 2026-12-23 as the normal `arca` user (launcher's Files, driven with `arca_tap`):** images were not offered because `cd_supported` wanted R/W on `/dev/loop-control` and `mount(2)` needs root. Files now asks the setuid helper when it is not root (verbs `cd-mount <image>` and `cd-umount`, `arca_priv_verbs.c`: an absolute `.iso`, `.udf` or `.bin` path with no `..`, opened with the caller's rights and required to be a regular file, loop-mounted read-only, nosuid and nodev on `/media/cd0` only; `.cue` is still resolved by Files and its `.bin` or cooked `.iso` handed over); root (the RW20) keeps the direct path. An ISO in the data folder opens on a tap, mounts (`iso9660 ro,nosuid,nodev`), lists, and EJECT unmounts. The helper refused `/etc/shadow`. Not measured: a `.cue` on the Pi, a UDF image as `arca`.
**Done when** Files mounts an ISO and a UDF image with files on an RW20 unit and on a Pi.

### F182. USB storage: mount ext and exFAT sticks, not only FAT — open, operator request 2026-12-16

`device-files/arca-storage` mounts vfat only (`mount -t vfat`, line 155). `probe_fstype` already recognises exfat, ntfs and ext (0xEF53 at byte 1080) and reports them UNSUPPORTED, so Files never offers such a stick. ext4 is built into both kernels (`CONFIG_EXT4_FS=y` in `kernel/config-7.3.4` and `kernel/rpi4/arca.config`), so ext needs only the mount path and eject's sync; the script's header gives no reason ext was left out. exFAT is unset in `kernel/config-7.3.4` (`CONFIG_EXFAT_FS`), so the RW20 needs that option; the Pi kernel config was not checked [unverified]. exFAT is the default format for sticks over 32 GB. NTFS is out of scope unless asked. Operator view: a Linux device that cannot read an ext stick is a faux pas.
**State 2026-12-22:** `arca-storage` mounts ext4 and exFAT (`mount_spec`), `tests/arca_storage_test.sh` covers it, `CONFIG_EXFAT_FS=m` is in `kernel/config-7.3.4`. Measured: both mount, list, copy and eject through the script on a Pi 400 with real media, and on an RW20 (`7.3.4-arca5`) with a real 8 GB stick formatted ext4 and then exFAT (written, ejected, remounted, read back). Measured 2026-12-22 with Files driven on the RW20 (`arca_tap`, a real 8 GB stick): ext4 and then exFAT each appear in the roots list as `USB usb0` (the exFAT stick mounts and is offered after a rescan with no eject first), list, copy a file out and a file in (content read back over SSH), and EJECT unmounts (`/proc/mounts` clean). The exFAT mount is owner-only (`fmask=0077`). **Measured 2026-12-22 with Files on a Pi 400** (as root, `arca_tap`): the exFAT Flash Disk (`/media/usb0`, `fmask=0002`) shows as `USB usb0`, its folders list, a file copies from it to the data folder (`cmp` identical), a 10-byte test file copies onto it and is deleted again through Files (listing as before), EJECT unmounts it and RESCAN mounts it again with no replug. The FAT stick was only browsed, never written. Files as `arca` was not run on the stick [not measured]. **Left:** nothing on the stick side; the Pi disc-image gap is under the disc-image entry.
**Done when** Files lists and copies from them on both boards (the RW20 half is measured), eject unmounts cleanly, and `arca-storage`'s header comment and its host test are updated (both already are).

### F195. ScummVM: per-profile game shortcuts — implemented, device checks left

The Game tab of Edit Game has a "Show in launcher" checkbox that pins the game as a tile of the current profile (`scummvm-arca/backend-files/arca-pin.cpp`, `native_apps/common/scummvm_pin.h`). Measured on a Pi 400 with real profiles (Grown active, ScummVM built from the current tree): the pin wrote into the profile's own launcher dir (created when missing), the launcher rescanned on return and showed the tile on page 1; the earlier "no effect" report was the pre-fix build, which wrote nowhere when the profile had no launcher dir yet. Measured on an RW20 (no profile registry, a profile picked through the runtime file): the checkbox shows and the tile lands in that profile's launcher with the generic ScummVM icon (Lost Pig has none cached), it starts the game, and another profile shows no tile. **Not measured:** that a game saved from the tile writes to the profile's saves dir (the save dialog was reached, no file written), pinning in a second profile, unticking, removing the game in ScummVM, and the "remove the shortcut?" dialog on a pin whose game is gone. **Return from a tile (operator report 2026-12-23):** a game started from a tile and left through Return to Launcher (Ctrl+F5) landed in ScummVM's own launcher, not Arca's, because `gui_return_to_launcher_at_exit` is on (set by `arca.cpp`, so leaving a game from ScummVM's own launcher stays there). The wrapper now exports `ARCA_SVM_DIRECT=1`; a hunk of `arca-pin.patch` in `base/main.cpp` makes the first game's end quit ScummVM (`ArcaPin::directLaunchOnce`), so the boot loop shows the launcher. No upstream command-line switch does this (Return to Launcher always pushes the return event). Pins written before this change keep the old wrapper until re-pinned.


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

### B114. Wine Cellar: some 16-bit installers hang at "Detecting DirectX"; Age of Empires hangs at Start Game — open, measured 2026-12-18 (Pi 400)

Age of Empires 1 Gold's 16-bit `AOESETUP.EXE` stopped at "Detecting DirectX" and went no further. Whether otvdm
(`windows_apps/winevdm-shim.c`) ran it was not recorded. Workaround that works: unpack the CD's `GAME` folder with `7z` into
`C:\Games\AoE` and set `HKLM` and `HKCU` `Software\Microsoft\Games\Age of Empires\1.00` (`CDPath`, `InstallationDirectory`) by
hand. The game then reaches its main and Single Player menus, but Start Game hangs for over 4 minutes (cause not found), and the
Rise of Rome `EMPIRESX.EXE` shows an error box with no text. **Measured 2026-12-22 (Pi 400, `WINEDEBUG=+file,+seh,+timestamp` through a wrapper edit, since restored):** the disc's `AOESETUP.EXE` (319,553 bytes) was **not** run through otvdm in the log: no `otvdm`/`winevdm` start appears, so on this disc it is not the 16-bit program the entry assumed [the NE/PE header was not read; `e_lfanew` is `0xe8`]. Started from a copy of the disc in a folder of C:, it first refused with "can only run on Windows 95 or later or NT 4 SP3" (the bottle reports Windows 10; an `AppDefaults\AOESETUP.EXE` `Version=win98` got past it), then showed "Setup was unable to find (or could not read) the language specific setup resource dll" and exited, with no "Detecting DirectX" page reached and no hang, no futex wait and no spin. The log shows it copying itself to `C:\EBU????.EXE`, listing and deleting its own folder's files (`SETUPENU.DLL` included) and probing `C:\SetupENU.dll`, so it expects to run from a drive root that is writable only as a CD is not; a copy on a C: folder or a plain `J:` link did not reproduce the disc. **So the "Detecting DirectX" hang was not reproduced and the B113 lost-wake pattern was not seen; Start Game was not reached.** **Measured 2026-12-22, second run (Pi 400, the disc as a real `I:` drive through `run.sh --cd drives` on a copy of AOE.bin/.cue, `WINEDEBUG=+file,+seh,+timestamp`, `AppDefaults\AOESETUP.EXE` `Version=win98`):** the EXE is **PE** (`aoesetup.exe`, 319,553 bytes, `e_lfanew` 0xe8), no otvdm start in three runs. It is not a hang: it shows the modal box "Setup was unable to find (or could not read) the language specific setup resource dll" and waits for OK (screen read; one thread in `pipe_read` on the Wine server, wineserver in `epoll_wait`, load 0 %, so no futex wait and not B113's pattern). The disc does hold `setupenu.dll` (2.7 MB, root). Stage 1 (`I:\aoesetup.exe`) deletes stale `SETUP???.DLL` in the temp dir (with no `C:\users\wine\Temp` it did so in the cwd `I:\`, which failed on the read-only disc), copies itself to `<Temp>\EBU<hex>.EXE` and starts it with `/RUNTEMP:I:\aoesetup.exe`; stage 2 searches only its own temp folder, `windows\system32`, `windows\system`, `windows` and PATH for `SETUPENU.DLL`, never `I:\`, and nothing in the log copies the DLL there. The bottle's `C:\users\wine\Temp` does not exist (the box came the same with it created, so that is not the cause). Same result with the cwd `C:\windows` and with the cwd `I:\`. **Measured 2026-12-22, third run (Pi 400, a copy of the Default bottle, the disc as `I:` from the cached ISO):** with `SETUPENU.DLL` copied by hand from the disc root into `C:\windows\system32` (a copy in `C:\windows` was also present, so which one is read is not separated) the language-DLL box is gone and setup runs to the end. Two more things were needed, neither an error of the DLL: the stage-2 copy is `C:\EBU<hex>.EXE`, so an `AppDefaults` key for `AOESETUP.EXE` does not cover it (a wildcard key does not either) and the "Windows 95 or later" box comes back; setting the bottle's default `HKCU\Software\Wine` `Version` to `win98` passed it. Then the Install page, EULA, typical install into `C:\Program Files\Microsoft Games\Age of Empires`, a "directory did not exist" box for `C:\windows\FONTS\ARIAL.TTF` (the bottle has `Fonts`, not `FONTS`; creating `FONTS` and Retry passed it), and "installed successfully". **`EMPIRES.EXE` from that install, with the disc on `I:` and `Version=win98`, played the intro, reached the main menu and Single Player, and Start Game loaded a Random Map game that stayed responsive for several minutes (the screen changed, a villager could be selected, load at 5 on 4 cores).** So the Start Game hang is **not reproduced** with a real install; not tested: sound, play for longer than about 4 minutes, and whether the earlier hang came from the unpacked copy or from the Windows 10 version. Where stage 1 should have put the DLL is **inferred** (system folder), not traced; no `+relay` run was needed.
**Next (proposal only, nothing implemented):** have the Wine Cellar installer session put the disc's language DLL (`SETUPENU.DLL`, found beside the setup EXE) into the bottle's `system32` before the run, default such a disc's installer to `Version=win98` (global for the run, since stage 2's name is random) and create `windows\FONTS` (or link it to `Fonts`).
**Done when** the setup completes and a game starts, or each cause is written down in `windows_apps/README.md`.

### B119. Backup import: restoring "winecellar-bottles" through the Backup page, last step unverified — open, measured 2026-12-22

`arca-backup import` as the Control Panel's account hands a files= item inside another account's home to the privilege helper as a system tar (`sys-f<n>.tar`, verb `restore-system`), and `restore-system-stream` writes each file as the owning account through `su`. Measured on a Pi 400: the stream restore, run as root with a scrubbed environment (the way the helper execs it), restores a bottle owned by the `wine` account; the cause of the earlier failure was `home_owner` returning `nobody` (home `/home`, listed before `wine`), now the longest matching home wins (`tests/arca_backup_test.sh`). **Unverified:** the Backup page's admin-password prompt followed through on a unit, and the restored bottle's game start.
**Done when** an import from the Backup page on a unit restores a bottle owned by `wine` and its game starts.

### B120. Wine Cellar import: two bottles with the same name look identical in the list — open, measured 2026-12-22

IMPORT now also finds a bottle inside a backup export (`wl_scan_imports`, `native_apps/control_panel/winlab_parse.c`; measured on a Pi 400). A stick holding a bare `Default` folder and an export of a `Default` bottle lists two rows both reading "Default", with nothing telling them apart. **Implemented, host-tested:** an export bottle's label is now `<name> (<export folder>)`, e.g. `Default (ludbox-files-<host>)`, built in `wl_scan_imports`; the label buffer is 33 bytes, so a long name cuts the suffix. **Done when** the operator sees the two rows on a Pi 400 IMPORT list with the stick holding both, and each reads where it comes from.

### F204. Files: what may it reach in an unrestricted profile, and should it ask for the admin password? — open, operator request 2026-12-22, low priority

The operator believes the Files app needs admin rights, or at least a design pass now that profiles exist. **Measured:** a restricted profile already cannot start it (`profile_access_denied_names`, `native_apps/common/profile_access.h`, with the Control Panel and the terminal). Open: in an unrestricted, non-admin profile, may Files browse other accounts' homes, system files and every stick, and does it ask for the admin password first (or only for writes)? **Done when** the operator has ruled on the design and it is implemented.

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
