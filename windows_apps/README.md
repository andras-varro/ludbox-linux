# Windows programs on the Pi 4 (lab)

A research setup that runs 32-bit Windows programs of the Windows 9x era on a Pi 4 unit without a Windows installation: x86 Wine under [box86](https://github.com/ptitSeb/box86) in a Debian 12 armhf chroot, a bare Xorg on the firmware framebuffer, one Wine virtual desktop the size of the panel, and [VirtualGL](https://github.com/VirtualGL/virtualgl) for OpenGL on the V3D render node. It is not part of the card image or of `provision.sh`; everything lives under one lab directory on the unit (default `/home/root/winlab`), except the home tile's manifest `/opt/arca/apps/windows_games.app` and the installer folder `/home/root/data/windows`.

Pi 4 only. The RW20 is out of scope (one Cortex-A8 core, 234 MB RAM) [inferred, not tried].

| File | What it is |
|---|---|
| `make-stage1.sh` | First stage of the chroot on the build host: `debootstrap --foreign` of Debian 12 armhf, packed as a tarball. |
| `setup.sh` | On the unit: unpacks the tarball, runs the second stage, installs `run.sh`, `play.sh`, `win.sh` and `folder.sh`, copies this folder to `/root/winlab-src` in the chroot and runs `chroot-setup.sh`, then makes the Windows Games folder, its home tile `/opt/arca/apps/windows_games.app` and the installer folder `/home/root/data/windows`. |
| `chroot-setup.sh` | In the chroot: Debian packages, box86 (with the three `box86-*.patch` files) and VirtualGL (`/opt/VirtualGL`) from pinned commits, the stack preload, Wine 9.0 i386 from WineHQ checked against pinned hashes, the wrappers, `winsession` and `winentries`, the X config, a Wine prefix with `prefix.reg`. |
| `run.sh` | `<lab>/run.sh "<command>"`: runs a command in the chroot; mounts proc, sys, dev, pts, shm and tmp, and binds `/home/root/data/windows` to `/mnt/d` (drive D:), once. |
| `winsession.sh` | `winsession` in the chroot, the one session runner: starts Xorg, maps D: and each bound USB stick (E: onwards), runs the program on V3D, waits until every Windows process has exited or Xorg has stopped, then stops Wine and Xorg. `play <tile>` (then records the tile's screen size), `install` (reporting Windows 98, Windows 10 to Inno Setup 5.5 and later installers and the programs they carry), `run <directory under C:\> <program>.exe [<argument>...]`, `stop`. |
| `winentries.sh` | `winentries` in the chroot: makes the Windows Games folder `/ludbox/apps` (an Install tile, one tile per program shortcut in a Start Menu or on a Desktop, one per added program), with the icons as 96x96 PPM, and drops the icons and screen sizes of tiles that are gone. `add <program> [<name>]` adds a program by hand. |
| `win.sh`, `folder.sh` | The unit's side, `<lab>/win.sh` and `<lab>/folder.sh`: `folder.sh` makes the folder and opens it in the launcher's folder mode; `win.sh play <tile>` and `win.sh install` mount and bind the USB sticks and run `winsession`, and `play` first sets the framebuffer to the tile's screen size. |
| `play.sh` | `<lab>/play.sh <directory under C:\> <program>.exe [<argument>...]`: from a shell, stops the unit's app, runs one session (`winsession run`) and starts the unit's app again. |
| `wine.sh`, `wineserver.sh` | `/usr/local/bin/wine` and `wineserver` in the chroot: the x86 binaries under box86, prefix `/root/.wine`, `win32`. `wine` preloads `growstack.so`; `WINE_DIR` selects another unpacked build. |
| `growstack.c` | The native preload `/usr/local/lib/growstack.so` (see Findings). |
| `box86-epoll-pwait2.patch` | Wraps glibc's `__epoll_pwait2_time64`, which the Wine 11 wineserver calls (see Findings). |
| `box86-signal-emu-state.patch` | Keeps a dynarec block's emulated registers and flags intact across a guest signal handler (see Findings). |
| `box86-custommem-lock.patch` | Replaces box86's two memory-tracking mutexes with lock words that hold the owner's thread id, so the signal entry can release them (see Findings). |
| `get-wine.sh` | `get-wine <version> <dest> [<sha256>...]`: any other WineHQ stable i386 build for Debian 12, checked against the WineHQ index. |
| `xorg-fbdev.conf`, `xstart.sh` | `/etc/X11/xorg-fbdev.conf` (fbdev on `/dev/fb0`, no hotplug) and `xstart`, which adds an evdev device for each keyboard and mouse present, starts Xorg as `:0`, waits for it, keeps a Wine desktop that fits the screen centred on it, and records the largest desktop size that held (see Findings). |
| `prefix.reg` | Prefix defaults: the virtual desktop at 800x480, a fixed Direct3D video memory size. |

## Setting it up

```bash
# On the build host (WSL), as root:
windows_apps/make-stage1.sh stage1.tgz
# Copy stage1.tgz and windows_apps/ to the unit, then on the unit, as root (needs network access):
sh windows_apps/setup.sh stage1.tgz            # lab in /home/root/winlab; a second argument picks another directory
```

`setup.sh` builds box86 on the unit and downloads the Debian packages and Wine; the finished chroot holds build tools, X, Mesa and Wine. The Windows Games folder needs the unit's `app_launcher` built with its folder mode (`app_launcher <fb> <touch> --folder <directory> <title>`, `native_apps/app_launcher`).

## The Windows Games folder

The home screen's **Windows Games** tile opens a folder of tiles in the launcher's own look: **Install** and one tile per installed program. A tile starts Xorg, Wine and the program, and the folder comes back when the program and every other Windows process have exited (Ctrl+Alt+Backspace stops a program that does not quit). Back, Esc, pad Start or the X return to the home screen.

- **Installing:** put the installer in `/home/root/data/windows` (Files can copy it there from a USB stick), or leave it on a vfat USB stick. **Install** opens Wine's file browser on D: (that folder); each mounted stick is E:, F: and so on. Run the installer from there and close the browser when it is done; the folder is then made again. The session reports Windows 98 to the installer, and Windows 10 to an Inno Setup installer from 5.5 on and to the programs it carries (see Findings); the prefix's own version comes back when it ends.
- **Tiles:** one for each shortcut that an installer put in a Start Menu or on a Desktop and that names a program, minus uninstallers, documents, web links, set-up and configuration tools; one per name. The icon is the shortcut's, as Wine saved it. An install that put no shortcut adds the new programs on C: instead (at most six).
- **Screen size:** Wine offers a program only the display modes that fit the screen (see Findings), so a tile's first session runs on a larger framebuffer (`PROBE_SCREEN` in `win.sh`). That session records the largest desktop the program set, widened to the panel's 5:3, as `<id>.screen` in the folder, and later sessions run on that size, so a program's mode fills the height. The firmware scales the framebuffer to the HDMI output, and the launcher puts the panel's size back when the folder returns. `rm /home/root/winlab/root/ludbox/apps/<id>.screen` makes the next session probe again.
- **By hand:** `/home/root/winlab/run.sh "winentries add /root/.wine/drive_c/<directory>/<program>.exe [<name>]"` adds a program with its own icon; `rm /home/root/winlab/root/ludbox/added/<file>.run` and `run.sh winentries` remove it again. The folder is made again every time it is opened.

## Running a program

One program on the panel from a shell, with the unit's app back afterwards:

```sh
/home/root/winlab/play.sh Games/<folder> <program>.exe
```

Ctrl+Alt+Backspace on the keyboard stops Xorg, and with it a program that does not quit by itself. By hand, step by step:

```sh
/etc/init.d/arca-app stop                      # Xorg and the unit's app both draw to /dev/fb0
/home/root/winlab/run.sh xstart
/home/root/winlab/run.sh "DISPLAY=:0 wine notepad"
/home/root/winlab/run.sh "DISPLAY=:0 /opt/VirtualGL/bin/vglrun -d egl wine <program>.exe"   # OpenGL and Direct3D on V3D
/home/root/winlab/run.sh "wineserver -k; pkill -x Xorg"
/etc/init.d/arca-app start
```

Programs go under `/home/root/winlab/root/root/.wine/drive_c`. 16-bit installers do not run (Findings), so unpack the installer's archives in the chroot (`unshield` for InstallShield cabinets, `cabextract`, `7z`) and copy the program's files in. Keyboard and mouse reach the virtual desktop through Xorg; `xdotool` scripts them (screen coordinates; a program that sets a smaller display mode is centred, so its origin is offset by half the difference).

Per-program settings live in `HKCU\Software\Wine\AppDefaults\<program>.exe`:

```sh
/home/root/winlab/run.sh "wine reg add 'HKCU\Software\Wine\AppDefaults\<program>.exe' /v Version /d win98 /f"
```

Another Wine build runs with its own prefix, so the main one is never converted back and forth. A prefix written by another version is updated on its first start, and without the overrides below that update stops at the Wine Mono installer prompt:

```sh
/home/root/winlab/run.sh "get-wine 8.0.2 /root/wine-8.0.2 && cp -a /root/.wine /root/.wine-8.0.2"
/home/root/winlab/run.sh "export WINE_DIR=/root/wine-8.0.2 WINEPREFIX=/root/.wine-8.0.2; WINEDLLOVERRIDES='mscoree,mshtml=' wine wineboot -u; wineserver -w"
```

Wine 11 on V3D needs the GL version cap in its prefix and the `d3d` messages off (Findings):

```sh
/home/root/winlab/run.sh "export WINE_DIR=/root/wine-11.0 WINEPREFIX=/root/.wine-11.0; wine reg add 'HKCU\Software\Wine\Direct3D' /v MaxVersionGL /t REG_DWORD /d 0x20001 /f"
/home/root/winlab/run.sh "export DISPLAY=:0 WINE_DIR=/root/wine-11.0 WINEPREFIX=/root/.wine-11.0 WINEDEBUG=-d3d; /opt/VirtualGL/bin/vglrun -d egl wine <program>.exe"
```

A program that sets a smaller display mode under Wine 11.0 gets a desktop of that size, so `xstart` can centre it (Findings):

```sh
/home/root/winlab/run.sh "export WINE_DIR=/root/wine-11.0 WINEPREFIX=/root/.wine-11.0; wine reg add 'HKCU\Software\Wine\AppDefaults\<program>.exe\Explorer' /v Desktop /d Small /f; wine reg add 'HKCU\Software\Wine\Explorer\Desktops' /v Small /d 640x480 /f"
```

An OpenGL program that stops right after it reads the GL version (Findings):

```sh
/home/root/winlab/run.sh "DISPLAY=:0 MESA_EXTENSION_MAX_YEAR=1997 VGL_READBACK=sync /opt/VirtualGL/bin/vglrun -d egl wine <program>.exe"
```

## Findings

Measured on a Pi 4 with the 32-bit `-v7l` kernel and Wine 9.0 unless a finding names another build, 2026-12-06. Most findings were measured on box86 v0.3.8. The programs tested on it were run again on the commit `chroot-setup.sh` pins, with its patches, under Wine 9.0 and 11.0; findings on later programs come from that commit.

- **Wine 9.0 i386 runs under box86 on the Pi 4 kernel.** Status: confirmed. Evidence: `wineboot` completes and Notepad draws in the virtual desktop. The kernel's 3G/1G split leaves the address space Wine's 32-bit layout expects.
- **A Direct3D game of that era runs in a level, with keyboard and mouse input.** Status: confirmed with one program's free demo (Direct3D on wined3d and llvmpipe; its own software renderer, which Wine still presents through wined3d, is faster). The PCM device is open and running while it plays; whether the sound is audible was not checked.
- **16-bit (NE) installers do not run.** Status: confirmed. Evidence: box86 logs `modify_ldt: Invalid argument` and the setup program crashes.
- **unshield 1.4 can misread the file groups of an InstallShield 5 cabinet.** Status: confirmed for one cabinet. Evidence: `unshield x` writes every file of the cabinet into every group directory, so the group directories do not tell where a file belongs. The cabinet's file group descriptors hold each group's first and last file index and the file table each file's directory; copying the files by those indices gives the install tree.
- **Native code called from Wine faults on PROT_NONE pages just below the main stack.** Status: confirmed, fixed by `growstack.so`. Evidence: `SIGSEGV` in `memset` (libc) on an address just below `[stack]` with `prot=0`, right after wined3d probes llvmpipe; Wine reports `handle_syscall_fault c0000005` and the GL calls fail. Cause: Wine's 32-bit `mmap_init` reserves the address space up to the next 256 MB boundary above its own stack pointer; under box86 that pointer is on the emulated stack, so the native main stack can no longer grow, and LLVM needs a deep one. With the preload (48 MB, `ulimit -s 65536`) the log has no `SIGSEGV` line.
- **llvmpipe reports system RAM as video memory, which older programs can misread.** Status: value confirmed, effect on a program not shown. `prefix.reg` sets `HKCU\Software\Wine\Direct3D` `VideoMemorySize` to `64`.
- **Programs that open registry keys with access mask 0 cannot save their settings unless Wine reports a 9x version.** Status: confirmed. Evidence: a relay trace shows `RegOpenKeyExA(..., access 0)` and every `NtSetValueKey` returning `c0000022`, so the program never stores its settings and keeps its defaults. Fix: `AppDefaults\<program>.exe` `Version`=`win98`; Wine then opens the keys with `MAXIMUM_ALLOWED`, and the program wrote its settings on the next run.
- **Wine 9.0 offers a program the display modes up to the X screen's size, and a program that insists on a larger mode quits.** Status: confirmed for two programs that quit on the 800x480 screen (one logged that the mode "is not available"); on a 1280x768 screen, with the virtual desktop still configured at 800x480, one of them set 800x600 and the desktop followed. Fix: each tile's session runs on a screen that holds the largest mode its program has set (The Windows Games folder); a program's own resolution setting is the alternative.
- **Wine 9.0 creates its virtual desktop window at the screen's size and resizes it to the configured size a moment later.** Status: confirmed by sampling the `Wine desktop` window several times a second: one sample at the full screen, then the configured size. `xstart` therefore counts a desktop size only once two samples in a row agree.
- **An installer of that era can stop silently after its first dialog while Wine reports an NT version.** Status: confirmed for one installer: after its licence dialog no further window came up; with Wine reporting Windows 98 it went on to its folder dialog, started from the Install tile's file browser with no per-program setting. Fix: `winsession install` reports Windows 98 for the whole session, because an installer's own program names are not known in advance, and puts the prefix's own version back afterwards.
- **Inno Setup installers from 5.5 on stop at once while Wine reports Windows 98.** Status: confirmed, the installer shows "This program does not support the version of Windows your computer is running", also one built without the setup loader, which went on once `Version`=`win10` was set for its file name; the [Inno Setup 5.5.0 release notes](https://jrsoftware.org/files/is5.5-whatsnew.htm) say "Windows 95, 98, Me, and NT 4.0 are no longer supported". Evidence: the installer carries `Inno Setup Setup Data (5.5.0)` within its first MiB, or, when it is built without the setup loader, in the `<name>-0.bin` next to it. Fix: before the file browser opens, `winsession install` reads the first MiB of each `.exe` on D: and the sticks (three levels deep) and of its `<name>-0.bin`, and for such a header from 5.5 on sets `AppDefaults` `Version`=`win10` for that file name, for the `<name>.tmp` the installer starts, and for each program in the installer's file list (`innoextract -l`) with its `<name>.tmp`. A name that already has a `Version` of its own keeps it. The keys go by file name, so the session removes them when it ends; a session that ended early leaves their list in `/root/winsession-inno`, which the next one clears first.
- **An installer can finish normally while a further Inno Setup installer that it unpacks and runs stops on the Windows version.** Status: confirmed. The installer copied its files, but its post-install steps (registry values the program asks for, shortcuts) were missing, and the program asked for its disc. Evidence: the further installer is a post-install script runner in the installed program's folder, started with `/verysilent /SUPPRESSMSGBOXES`; its own setup log in `C:\users\root\Temp` shows Windows `4.10.2222`, "This program does not support the version of Windows your computer is running" answered OK for the suppressed message box, and `Got EAbort exception`, while the main installer's log shows Windows 10. The runner does not exist before the install, so a scan of D: does not find it. Fix: the file-list keys above, as the runner is in the main installer's file list; with them, a reinstall in an install session ran the runner as Windows 10 and it wrote the registry values.
- **Clicks reach a centred desktop at the right place.** Status: confirmed for one program: `xdotool` clicks on the X screen at its buttons' positions, with its 800x600 desktop centred on a 1000x600 screen, pressed those buttons. A real mouse moves the same X pointer [inferred].
- **Wine resizes its virtual desktop to the display mode a program sets, and with no window manager the window stays in the screen's top-left corner.** Status: confirmed, fixed in `xstart`. Evidence: a program that sets 640x480 on the 800x480 panel left a black strip on the right only, and `xdotool getwindowgeometry` showed the `Wine desktop` window at 640x480 at 0,0. `xstart` keeps every desktop that fits the screen centred while its Xorg runs; started through `play.sh`, the same program sat at 80,0 with equal bars and kept rendering.
- **A windowed program as tall as the panel loses its bottom rows.** Status: confirmed for one program at 640x480: in the 800x480 desktop its title bar takes the top rows, so the bottom of the client area is off the screen, and the window sits at the desktop's left edge. Its fullscreen mode sets the display mode instead, and the desktop is then centred (see above).
- **A fullscreen 8-bit DirectDraw mode runs.** Status: confirmed for one program at 640x480x8: the frame is complete with its palette and centred, and Wine's `+fps` channel counts its presents (`ddraw_surface_update_frontbuffer`). The same program's OpenGL mode on V3D is faster (below).
- **Wine's GDI renderer (`Direct3D` `renderer`=`gdi`) is no faster.** Status: confirmed for one program in its software mode: a lower frame rate than with the GL renderer, then the program exited.
- **Without VirtualGL, GL is software only.** Status: confirmed. `/dev/dri/card0` is the V3D render node without KMS, so Xorg fbdev gets llvmpipe, and a 3D program keeps all four cores busy.
- **VirtualGL's EGL back end puts GLX on V3D.** Status: confirmed. Evidence: `vglrun -d egl glxinfo -B` reports renderer `V3D 4.2`, OpenGL 2.1 (Mesa 22.3.6), and the program's process maps `v3d_dri.so` and `libvglfaker.so`; the frame comes back through VirtualGL's readback to the X window. Wine reaches the faker because box86 opens `libGL.so.1` with `dlopen`, which VirtualGL's `libdlfaker.so` intercepts [inferred]. Effect on one Direct3D program: the CPU load falls by about a third and the frame rate rises a little; the remaining limit is the program's own emulated code. `-d /dev/dri/renderD128` is refused ("Invalid EGL device"), because VirtualGL names the device by its `card0` path; `-d egl` selects it.
- **An OpenGL program of that era can stop on the length of Mesa's extension string.** Status: confirmed for one program; the overflow is inferred. Evidence: its OpenGL renderer printed `GL_VERSION` from V3D, then stopped on a page fault on a write, before printing `GL_EXTENSIONS`. With `MESA_EXTENSION_MAX_YEAR=1997` it printed a short extension list and ran on. That cap also hides `GL_ARB_pixel_buffer_object` from VirtualGL, whose default readback then stops the program (`[VGL] ERROR: in readPixels-- GL_ARB_pixel_buffer_object extension not available`); `VGL_READBACK=sync` reads back without it. With both, the program's OpenGL mode runs on V3D under Wine 9.0 and 11.0, faster than its own software renderer.
- **The box86 dynarec options `BOX86_DYNAREC_BIGBLOCK=2`, `BOX86_DYNAREC_CALLRET=1` and `BOX86_DYNAREC_SAFEFLAGS=0` do not change the frame rate measurably.** Status: confirmed for one Direct3D program on V3D, same level and view, against the defaults; the system load was a little lower.
- **Neither the Wine build nor the box86 build changes the frame rate.** Status: confirmed for one Direct3D program on V3D, same level and view: Wine 8.0.2, 9.0, 10.0 and 11.0 (each with its own copy of the prefix), and box86 master of 2026-12-06 against v0.3.8, run alike. Wine's own DLLs (wined3d, ddraw) are x86 code and run emulated whatever the build; box86 calls native code only for the libraries it wraps (GL, X11, sound) [inferred].
- **The limit is one emulated thread.** Status: confirmed by per-thread CPU time: the program's main thread uses a full core, wined3d's command-stream thread and Wine's sound mixer far less, and the CPU runs at its stock maximum clock without throttling. A faster program needs a faster core or less work per frame (the program's own detail settings).
- **A guest signal that lands inside a dynarec block between a helper call and the reload of the x86 flags corrupts the emulated flags.** Status: confirmed, fixed by `box86-signal-emu-state.patch`. Evidence: a program whose sound library suspends its main thread many times a second (`SuspendThread`, which Wine delivers as `SIGUSR1`) stopped with `EXCEPTION_BREAKPOINT` at a varying address under the dynarec and ran clean under the interpreter (`BOX86_DYNAREC=0`). In that window the ARM register that holds the x86 flags is scratch, and box86's signal entry copied it into the emulated flags, trap flag included. The patch snapshots the emulated registers and flags before the guest handler and restores them afterwards when the signal hit a dynarec block; the same run then had no exception.
- **A guest signal that lands while box86 takes one of its memory-tracking mutexes leaves the handler waiting on its own thread.** Status: confirmed with gdb, fixed by `box86-custommem-lock.patch`. Evidence: the thread waits in `pthread_mutex_lock` called from box86's signal handler, on a mutex whose lock word is taken but whose owner field is empty. glibc stores the owner after the atomic exchange that takes the lock, the signal arrived between the two, and box86's signal entry, which releases these mutexes when the interrupted thread holds them, got `EPERM` from the unlock. The other threads then block on the same mutex, and the program's window stops after its first frame. The patch's lock word holds the owner's thread id, so taking and owning are one step; it keeps the error-checking behaviour box86 relies on (a lock by the owner returns at once, because `protectDB` allocates while it holds the mutex and the allocator takes it again). A plain spin lock in its place hangs `wineboot`.
- **A program can depend on memory that Windows hands out zeroed.** Status: confirmed for one program; the Windows side is inferred. Evidence: an access violation in the program's own code at the same address under the dynarec and the interpreter. gdb, attached at Wine's "Unhandled page fault" message, shows a count field holding uninitialised `LocalAlloc` memory: the program ships a 0-byte data file, and its reader returns before writing the count when the first read fails. Wine's heap hands back reused memory, so the count is garbage. Fix: move the empty file out of the program's folder; the loader then takes its missing-file path, which writes zero, and the program runs on past that point without an exception.
- **An error about a bad length read from a data file can come from the content.** Status: confirmed for one program: its recorded-demo playback stopped with a length error. `strace` showed every read of the archive returning the file's bytes at the right offsets up to the end of the entry; the entry has no end marker, so the reader ran on into the next entry, whose first bytes are no valid length. Check the reads against the file before suspecting box86 or Wine.
- **Wine 11.0 needs `box86-epoll-pwait2.patch`.** Status: confirmed. Evidence: without it the wineserver stops with `PltResolver: Symbol __epoll_pwait2_time64(ver 14: __epoll_pwait2_time64@GLIBC_2.35) not found`; box86 v0.3.8 and master (2026-12-06) both lack the wrapper. The patch wraps it with the event array realigned like box86's `epoll_wait`.
- **Wine 11.0 needs a box86 newer than v0.3.8.** Status: confirmed. Evidence: under v0.3.8 `wineboot` loops on `Unimplemented Opcode (CC) 64 F7 05` (`test` with an `fs` prefix and an immediate); on the commit `chroot-setup.sh` pins, `wineboot` logs no such line and a Direct3D program's level runs.
- **Wine 11.0 keeps the virtual desktop at its configured size when a program sets a smaller display mode.** Status: confirmed for two programs at 640x480, one Direct3D and one OpenGL: the program's window sits in the desktop's top-left corner with the desktop background beside it, so `xstart` has no smaller desktop to centre. Wine 9.0 resizes the desktop instead (see above). Fix: a desktop of the program's size for that program alone, `AppDefaults\<program>.exe\Explorer` `Desktop`=`<name>` and `Explorer\Desktops` `<name>`=`640x480` (Running a program); `xstart` then centres it, and the OpenGL program's frame sat at 80,0 with equal bars.
- **Wine 11.0's wined3d asks VirtualGL for GL contexts that its EGL back end refuses.** Status: confirmed. Evidence: a `+wgl` trace shows a GL 4.4 core context (`EGL_BAD_MATCH`), then a forward-compatible one (`0x2094 0x2`) and a debug one (`0x2094 0x1`), both `EGL_BAD_ATTRIBUTE`, and the program exits. Fix: `HKCU\Software\Wine\Direct3D` `MaxVersionGL`=dword `0x20001` caps the request at the GL 2.1 that V3D offers, and `WINEDEBUG=-d3d` drops the debug flag, which wined3d sets while `err` messages of the `d3d` channel are on (the default). Either alone still fails. Wine 8.0.2 to 10.0 need neither.
- **A program that connects to its own built-in server through `localhost` needs `/etc/hosts` in the chroot.** Status: confirmed, fixed in `setup.sh`. Evidence: debootstrap writes no `/etc/hosts`, so `getent hosts localhost` fails in the chroot, and such a program repeated "Bad server address" in its console and never connected. `setup.sh` copies the unit's `/etc/hosts`, as it does `resolv.conf`; the same program then connected and loaded its map.
- **Not wrapped by box86 here:** `libresolv` (`dnsapi` logs "No libresolv support"), glibc's `pthread_mutexattr_setrobust` (Wine 11.0's `winepulse.so` does not load) and `libEGL.so.1` (Wine 11.0 logs `egl_init Failed to load libEGL.so.1`); `libvulkan.so.1` is not installed. None of them blocked a program: under Wine 11.0 DirectSound still initialised, and an OpenGL program still got V3D through GLX and VirtualGL.

## Open

- A higher CPU clock (the card's `config.txt`, a change outside the lab) against the same program.
- Whether the sound is audible.
- A DirectDraw program that blits sprites (an 8-bit fullscreen frame works, see Findings).
- Whether the firmware keeps the aspect ratio when it scales a framebuffer of another size to the HDMI output.
- A mode that a program first needs after its tile has a recorded screen smaller than that mode is not offered, so it is never recorded; removing `<id>.screen` probes again.
- An install session that is killed rather than ended leaves the prefix reporting Windows 98.
- Game pads in a session (`xstart` leaves them out), and keyboards or mice plugged in after the session started.
- A CD image mounted as a drive, for programs that read their disc.
- Removing a tile from the launcher (only by hand, see The Windows Games folder).
- The Install tile sorts among the program tiles by name, and the file browser opens at its default size rather than filling the screen.
