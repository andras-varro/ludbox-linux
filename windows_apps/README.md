# Windows programs on the Pi 4 (lab)

A research setup that runs 32-bit Windows programs of the Windows 9x era on a Pi 4 unit without a Windows installation: x86 Wine under [box86](https://github.com/ptitSeb/box86) in a Debian 12 armhf chroot, a bare Xorg on the firmware framebuffer, one Wine virtual desktop the size of the panel, and [VirtualGL](https://github.com/VirtualGL/virtualgl) for OpenGL on the V3D render node. It is not part of the card image or of `provision.sh`; everything lives under one lab directory on the unit (default `/home/root/winlab`), and the unit's own system is not changed.

Pi 4 only. The RW20 is out of scope (one Cortex-A8 core, 234 MB RAM) [inferred, not tried].

| File | What it is |
|---|---|
| `make-stage1.sh` | First stage of the chroot on the build host: `debootstrap --foreign` of Debian 12 armhf, packed as a tarball. |
| `setup.sh` | On the unit: unpacks the tarball, runs the second stage, installs `run.sh`, copies this folder to `/root/winlab-src` in the chroot and runs `chroot-setup.sh`. |
| `chroot-setup.sh` | In the chroot: Debian packages, box86 and VirtualGL (`/opt/VirtualGL`) from pinned commits, the stack preload, Wine 9.0 i386 from WineHQ checked against pinned hashes, the wrappers, the X config, a Wine prefix with `prefix.reg`. |
| `run.sh` | `<lab>/run.sh "<command>"`: runs a command in the chroot and mounts proc, sys, dev, pts, shm and tmp once. |
| `wine.sh`, `wineserver.sh` | `/usr/local/bin/wine` and `wineserver` in the chroot: the x86 binaries under box86, prefix `/root/.wine`, `win32`. `wine` preloads `growstack.so`; `WINE_DIR` selects another unpacked build. |
| `growstack.c` | The native preload `/usr/local/lib/growstack.so` (see Findings). |
| `get-wine.sh` | `get-wine <version> <dest> [<sha256>...]`: any other WineHQ stable i386 build for Debian 12, checked against the WineHQ index. |
| `xorg-fbdev.conf`, `xstart.sh` | `/etc/X11/xorg-fbdev.conf` (fbdev on `/dev/fb0`, the keyboard on `event0`, no hotplug) and `xstart`, which starts Xorg as `:0` and waits for it. |
| `prefix.reg` | Prefix defaults: the virtual desktop at 800x480, a fixed Direct3D video memory size. |

## Setting it up

```bash
# On the build host (WSL), as root:
windows_apps/make-stage1.sh stage1.tgz
# Copy stage1.tgz and windows_apps/ to the unit, then on the unit, as root (needs network access):
sh windows_apps/setup.sh stage1.tgz            # lab in /home/root/winlab; a second argument picks another directory
```

`setup.sh` builds box86 on the unit and downloads the Debian packages and Wine; the finished chroot holds build tools, X, Mesa and Wine.

## Running a program

```sh
/etc/init.d/arca-app stop                      # Xorg and the unit's app both draw to /dev/fb0
/home/root/winlab/run.sh xstart
/home/root/winlab/run.sh "DISPLAY=:0 wine notepad"
/home/root/winlab/run.sh "DISPLAY=:0 /opt/VirtualGL/bin/vglrun -d egl wine <program>.exe"   # OpenGL and Direct3D on V3D
/home/root/winlab/run.sh "wineserver -k; pkill -x Xorg"
/etc/init.d/arca-app start
```

Programs go under `/home/root/winlab/root/root/.wine/drive_c`. 16-bit installers do not run (Findings), so unpack the installer's archives in the chroot (`unshield` for InstallShield cabinets, `cabextract`, `7z`) and copy the program's files in. Keyboard and mouse reach the virtual desktop through Xorg; `xdotool` scripts them (screen coordinates; a program smaller than the desktop sits at its top-left corner).

Per-program settings live in `HKCU\Software\Wine\AppDefaults\<program>.exe`:

```sh
/home/root/winlab/run.sh "wine reg add 'HKCU\Software\Wine\AppDefaults\<program>.exe' /v Version /d win98 /f"
```

## Findings

Measured on a Pi 4 with the 32-bit `-v7l` kernel, box86 v0.3.8 and Wine 9.0, 2026-12-06.

- **Wine 9.0 i386 runs under box86 on the Pi 4 kernel.** Status: confirmed. Evidence: `wineboot` completes and Notepad draws in the virtual desktop. The kernel's 3G/1G split leaves the address space Wine's 32-bit layout expects.
- **A Direct3D game of that era runs in a level, with keyboard and mouse input.** Status: confirmed with one program's free demo (Direct3D on wined3d and llvmpipe; its own software renderer, which Wine still presents through wined3d, is faster). The PCM device is open and running while it plays; whether the sound is audible was not checked.
- **16-bit (NE) installers do not run.** Status: confirmed. Evidence: box86 logs `modify_ldt: Invalid argument` and the setup program crashes.
- **Native code called from Wine faults on PROT_NONE pages just below the main stack.** Status: confirmed, fixed by `growstack.so`. Evidence: `SIGSEGV` in `memset` (libc) on an address just below `[stack]` with `prot=0`, right after wined3d probes llvmpipe; Wine reports `handle_syscall_fault c0000005` and the GL calls fail. Cause: Wine's 32-bit `mmap_init` reserves the address space up to the next 256 MB boundary above its own stack pointer; under box86 that pointer is on the emulated stack, so the native main stack can no longer grow, and LLVM needs a deep one. With the preload (48 MB, `ulimit -s 65536`) the log has no `SIGSEGV` line.
- **llvmpipe reports system RAM as video memory, which older programs can misread.** Status: value confirmed, effect on a program not shown. `prefix.reg` sets `HKCU\Software\Wine\Direct3D` `VideoMemorySize` to `64`.
- **Programs that open registry keys with access mask 0 cannot save their settings unless Wine reports a 9x version.** Status: confirmed. Evidence: a relay trace shows `RegOpenKeyExA(..., access 0)` and every `NtSetValueKey` returning `c0000022`, so the program never stores its settings and keeps its defaults. Fix: `AppDefaults\<program>.exe` `Version`=`win98`; Wine then opens the keys with `MAXIMUM_ALLOWED`, and the program wrote its settings on the next run.
- **A program that insists on a display mode larger than the virtual desktop quits.** Status: confirmed for one program (its log: the mode "is not available"). Wine offers modes up to the desktop size. Fix: set the program's own resolution to a mode that fits, or enlarge the desktop.
- **Wine's GDI renderer (`Direct3D` `renderer`=`gdi`) is no faster.** Status: confirmed for one program in its software mode: a lower frame rate than with the GL renderer, then the program exited.
- **Without VirtualGL, GL is software only.** Status: confirmed. `/dev/dri/card0` is the V3D render node without KMS, so Xorg fbdev gets llvmpipe, and a 3D program keeps all four cores busy.
- **VirtualGL's EGL back end puts GLX on V3D.** Status: confirmed. Evidence: `vglrun -d egl glxinfo -B` reports renderer `V3D 4.2`, OpenGL 2.1 (Mesa 22.3.6), and the program's process maps `v3d_dri.so` and `libvglfaker.so`; the frame comes back through VirtualGL's readback to the X window. Wine reaches the faker because box86 opens `libGL.so.1` with `dlopen`, which VirtualGL's `libdlfaker.so` intercepts [inferred]. Effect on one Direct3D program: the CPU load falls by about a third and the frame rate rises a little; the remaining limit is the program's own emulated code. `-d /dev/dri/renderD128` is refused ("Invalid EGL device"), because VirtualGL names the device by its `card0` path; `-d egl` selects it.
- **The box86 dynarec options `BOX86_DYNAREC_BIGBLOCK=2`, `BOX86_DYNAREC_CALLRET=1` and `BOX86_DYNAREC_SAFEFLAGS=0` do not change the frame rate measurably.** Status: confirmed for one Direct3D program on V3D, same level and view, against the defaults; the system load was a little lower.
- **Not wrapped by box86 here:** `libresolv` (`dnsapi` logs "No libresolv support"); `libvulkan.so.1` is not installed. Neither blocked a program.

## Open

- Other Wine builds (`get-wine`) against the same program.
