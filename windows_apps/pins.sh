# shellcheck shell=bash disable=SC2034
# pins.sh - sourced, not run: every pinned version, patch list and package list of the Windows-programs lab.
# chroot-setup.sh (on the unit) and build-component.sh (on the build host) both read it, so a pin has one
# home. The caller sets SRC to the directory holding the patches before sourcing; the patch paths are
# relative to it.
BOX86_URL=https://github.com/ptitSeb/box86
# v0.3.8-32-gbb716a2a: the v0.3.8 tag stops on an FS-prefixed TEST with an immediate that Wine 11 executes.
BOX86_COMMIT=bb716a2a6576cc06da811bf55e31e2f6f03b7596
BOX86_PATCHES=(
    # Wraps the time64 epoll_pwait2 entry point, which the Wine 11 wineserver calls and box86 lacks.
    "$SRC/box86-epoll-pwait2.patch"
    # Keeps the emulated registers and flags of a dynarec block intact across a guest signal handler, so a
    # program whose sound library suspends its main thread many times a second does not get corrupt flags.
    "$SRC/box86-signal-emu-state.patch"
    # Makes the memory-tracking locks recognisable as the interrupted thread's own at signal entry, so a
    # signal that lands while one is being taken no longer leaves the handler waiting on its own thread.
    "$SRC/box86-custommem-lock.patch"
    # Reports a read of a page without access as a read, not a write, to the x86 side, so a program that
    # loads files into reserved memory from its access-violation handler sees the right access.
    "$SRC/box86-fault-read-write.patch"
    # Wraps the x86 memcpy import: 64-byte NEON blocks for copies of 256 bytes and more. glibc's armhf memcpy
    # copies with 8-byte VFP loads, about three times slower on V3D's write-combined buffer mappings.
    "$SRC/box86-neon-memcpy.patch"
    # Passes all five arguments of the d3dadapter9 present callback GetWindowInfo to the x86 side; with
    # four, the x86 code writes the colour depth over its caller's saved frame pointer on every Present.
    "$SRC/box86-d3dadapter9-window-info.patch"
    # BOX86_PERFMAP=1 writes one perf JIT-map line per dynarec block to /tmp/perf-<pid>.map, so perf names
    # the emulated code instead of showing anonymous memory.
    "$SRC/box86-perfmap.patch"
    # x87 FIST/FISTP to 16, 32 and 64 bits pick an ARMv8 conversion by the control word's rounding instead of
    # writing FPSCR twice per store; saturated and NaN results take the FPSCR path, 64-bit ones the C helper.
    "$SRC/box86-x87-fist-round.patch"
)
# VirtualGL 3.1.5: GLX on the V3D render node through its EGL back end.
VGL_URL=https://github.com/VirtualGL/virtualgl
VGL_TAG=3.1.5
VGL_COMMIT=d045fcf1777e7b47913ea363d14f71b1fb26b2b9
VGL_PATCHES=(
    # VGL_READBACK=async: a reader thread reads each finished frame while the program renders the next.
    "$SRC/virtualgl-async-readback.patch"
)
WINE_VER=9.0
# sha256 of the WineHQ bookworm debs of WINE_VER: wine-stable-i386, wine-stable.
WINE_SHA=(e4fa2fa0869475988a1b847bac0f8a579a6369bd8db763e1f003cb6162df4669
          5ecf5899550b4e809ebf1698c9dc2c30629509b8f0f177d56f62796835b8f95d)
WINE_SRC_URL=https://dl.winehq.org/wine/source/9.0/wine-9.0.tar.xz
WINE_SRC_SHA=7cfd090a5395f5b76d95bb5defac8a312c8de4c070c1163b8b58da38330ca6ee
WINE_PATCHES=(
    # In exclusive mode, while one of the program's own windows is in front of its DirectDraw window, ddraw
    # draws the primary into each of the program's windows above that window instead of the screen DC, which
    # a virtual desktop clips by every top-level window, and skips the read-back from the screen.
    "$SRC/wine-ddraw-popup-windows.patch"
    # d2d1 rasterizes only the part of a glyph run on the render target, so a zoomed run stays within the
    # 4096-pixel texture limit of V3D's GL driver.
    "$SRC/wine-d2d1-glyph-clip.patch"
    # d2d1 Tessellate and Widen (without dashes) for every geometry, GetWidenedBounds, GetBounds and
    # Simplify of ellipses and rounded rectangles, Simplify of groups, and ellipse CombineWithGeometry for
    # union and xor.
    "$SRC/wine-d2d1-geometry.patch"
    # d2d1 ID2D1Mesh with its tessellation sink, and FillMesh.
    "$SRC/wine-d2d1-mesh.patch"
    # mcicda serves a drive that has Z:\tmp\wincd\<letter>.cue from that cue sheet and its .bin files: TOC, position
    # and the sectors that digital playback reads; other drives are unchanged.
    "$SRC/wine-mcicda-cue.patch"
    # ntdll takes the Windows version from an AppDefaults key named by the program's full path, with / for \,
    # before the key named by its file name, so two programs of the same name can report different versions.
    "$SRC/wine-ntdll-version-path.patch"
    # vkd3d-shader's shader model 1-3 disassembly (D3DDisassemble, linked into wined3d) reads like Windows',
    # which programs edit as text and reassemble (d3d8to9 for each D3D8 vertex shader): an undeclared vs.1
    # input is a warning, a full write mask is left out, the implicit vs.1 address register is a0.x, and def
    # operands are comma-separated decimals.
    "$SRC/wine-vkd3d-sm1-disassembly.patch"
    # ws2_32's host entry for the local name leaves out adapters without an IPv4 address instead of listing
    # 0.0.0.0 for them, so a reverse lookup of each listed address can succeed.
    "$SRC/wine-ws2_32-local-ips.patch"
    # dsound gets the registry option Resampler (HKCU\Software\Wine\DirectSound, or the program's AppDefaults
    # key): "linear" resamples a buffer whose frequency differs from the device's by interpolating two frames
    # instead of the FIR filter, which costs a core of emulated code per pitch-shifted buffer; unset keeps the FIR.
    "$SRC/wine-dsound-resampler-option.patch"
    # shell32's Paste in Explorer (DoPaste) builds the absolute source pidls from the clipboard's "Shell IDList Array"
    # without the array's folder pidl, so it bound the source folder to a bare file item, failed, and copied nothing.
    "$SRC/wine-shell32-paste-cida.patch"
    # shell32's drag-and-drop into a folder: ISFDropTarget_Drop was a FIXME stub, and a folder item handed out its
    # parent's drop target. The drop now copies (Shift moves) and binds the target folder's own IDropTarget.
    "$SRC/wine-shell32-dnd.patch"
)
# otvdm (a fork of winevdm with its own 16-bit CPU emulator, GPL-2.0): runs the 16-bit (NE) Windows programs
# that Wine cannot, because box86 has no LDT. Built with MinGW; winevdm-shim.c is the stand-in for
# Wine's winevdm.exe that hands every 16-bit program to it.
OTVDM_URL=https://github.com/otya128/winevdm
OTVDM_COMMIT=b88d7f8736d77baa5710eb0c35f81b489540c1a0
OTVDM_PATCHES=(
    # Lets the MinGW headers and import libraries build it: header names, union member names, two
    # Windows-SDK-only calls, and one file without NONAMELESSUNION.
    "$SRC/otvdm-mingw.patch"
    # Wine keeps the current directory of a 16-bit task per task thread, so switch_directory() has no shared
    # directory to save and restore at a task switch; it leaves the thread alone (a task keeps its own directory).
    "$SRC/otvdm-task-curdir.patch"
    # A 16-bit program that reads USER's data segment through GetWindowWord(desktop, GWW_HINSTANCE)
    # gets a private zeroed 64 KB segment instead of 0, which faults it.
    "$SRC/otvdm-desktop-hinstance.patch"
    # Win16 modal rule: a disabled window is never activated while it has a visible, enabled owned popup (the CBT hook
    # vetoes HCBT_ACTIVATE), so a modal dialog is not left behind its disabled owner.
    "$SRC/otvdm-modal-activation.patch"
    # PeekMessage looked for the CoreMessaging module on every message until it loaded; Wine has none, so it never did,
    # and each lookup of a bare module name scans every DLL search directory (about 113 directory scans a second at idle).
    # The patch drops the lookup and behaves as if the module is absent, which is Wine's actual state. WHY IT MATTERS:
    # a newer Wine that ships CoreMessaging, or a newer otvdm (a changed PeekMessage32_16), could make 16-bit programs
    # misbehave without an obvious cause; re-check the patch whenever either pin moves.
    "$SRC/otvdm-coremessaging-probe.patch"
)
# The PE DLLs rebuilt from the patched source; every other Wine DLL is WineHQ's, except the Unix part of win32u.
# kernel32, kernelbase and user32 carry no source patch: they are rebuilt for mingw-as-load.sh alone, because
# a program can copy the start of their functions (see there).
PE_DLLS=(ddraw d2d1 dsound kernel32 kernelbase mcicda ntdll shell32 user32 wined3d ws2_32)
# win32u's Unix part (win32u.so), rebuilt for i386 from the same Wine source and configured like WineHQ's build.
# A separate list: chroot-setup.sh applies WINE_PATCHES on the unit, where the lab keeps WineHQ's win32u.so.
WIN32U_PATCHES=(
    # An unforced display-device update within 100 ms of the last is skipped, which removes seven server
    # requests from every monitor, metrics and DPI query.
    "$SRC/wine-win32u-display-cache.patch"
    # After more than four empty PeekMessage calls less than 2 ms apart, each further one sleeps
    # WINE_IDLE_POLL_US microseconds (default 1000, 0 off); the cursor position is asked of the X driver at most
    # every 50 ms.
    "$SRC/wine-win32u-idle-poll.patch"
    # HALFTONE stretching steps through the source in 32.32 fixed point instead of float.
    "$SRC/wine-win32u-halftone-fixed.patch"
    # A message wait that began before any thread loaded 16-bit USER restores the Win16 lock with a count of 0
    # instead of an unset one, which re-entered the lock endlessly and hung a 32-bit setup that loads 16-bit code.
    "$SRC/wine-win32u-thunk-lock-race.patch"
)
# Mesa: Gallium Nine's d3dadapter9 for V3D, cross-built for armhf; Debian's armhf adapter has no v3d driver.
MESA_VER=24.3.4
MESA_URL=https://archive.mesa3d.org/mesa-24.3.4.tar.xz
MESA_SHA=e641ae27191d387599219694560d221b7feaa91c900bcec46bf444218ed66025
MESA_PATCHES=(
    # v3d in Nine's driver list, clip_halfz, persistent-coherent maps, two NULL faults, constants as user buffers.
    "$SRC/mesa-nine-v3d.patch"
    # v3d texture copies (resource_copy_region) on the GPU instead of a CPU de-tile and re-tile.
    "$SRC/mesa-v3d-copy-blit.patch"
    # v3d samples Direct3D's A4R4G4B4/X4R4G4B4 textures; Nine has no fallback order for them.
    "$SRC/mesa-v3d-bgra4.patch"
)
# wine-nine-standalone: the d3d9.dll that hands Direct3D 9 to the adapter, built as a 32-bit winelib.
NINE_VER=0.10
NINE_URL=https://github.com/iXit/wine-nine-standalone/archive/refs/tags/v0.10.tar.gz
NINE_SHA=911c64f62e99bdcbcbec86ac37c9d366bf7f468f50fdf86c6a6135568623b146
NINE_PATCHES=(
    # A present path for an X server without DRI3: dma-buf sync, copy into MIT-SHM, Present.
    "$SRC/nine-shm-backend.patch"
    # Matches the current display mode without its refresh rate while Wine reports 0 or 1 Hz, so
    # GetAdapterDisplayMode succeeds before the virtual desktop is up.
    "$SRC/nine-current-mode.patch"
    # A present that shows the previous frame: a copy thread moves the current frame's dma-buf into one of two
    # MIT-SHM stages while the program renders on, and the next present puts that stage. Applies after the two above.
    "$SRC/nine-shm-defer.patch"
    # When the adapter refuses a device, logs the refused present parameters and releases the present group
    # through a bridge-side call: box86 has replaced the group's vtable entries with native functions by then.
    "$SRC/nine-group-release.patch"
)
# d3d8to9 1.16.0 (BSD-2-Clause): the author's release build of a Windows DLL that implements Direct3D 8 on
# Direct3D 9; winnine links it into a program's folder as d3d8.dll beside the Nine bridge. The licence text is
# the tag's.
D3D8TO9_URL=https://github.com/crosire/d3d8to9/releases/download/v1.16.0/d3d8.dll
D3D8TO9_SHA=122928cfe225c25d30decf7184a5d37e490cecf3b58256ba3206c7e1853f8ab8
D3D8TO9_LICENSE_URL=https://raw.githubusercontent.com/crosire/d3d8to9/v1.16.0/LICENSE.md
D3D8TO9_LICENSE_SHA=fa65d158beefa55f270ee0c69c42cf5e92cc607d14336e7d74b8524b59a08902
# LAV Filters 0.83 x86 (GPL-2.0-or-later): the DirectShow splitter and decoders (LAVSplitter.ax, LAVVideo.ax,
# LAVAudio.ax) on FFmpeg, the release zip of the author. Wine's winegstreamer has no GStreamer to decode with in
# the lab, so a program that plays MPEG-1 and other video through DirectShow fails without it. run.sh registers it
# in each bottle. Its FFmpeg DLLs are built with --enable-gpl; libbluray.dll is LGPL-2.1. The source offer holds
# the tag's source and the two submodules at the commits the tag names (FFmpeg and libbluray, the author's forks).
LAV_VER=0.83
LAV_URL=https://github.com/Nevcairiel/LAVFilters/releases/download/0.83/LAVFilters-0.83-x86.zip
LAV_SHA=8189505b593f25ff939f4a070135ec09f417d1d505012f79f43cbb247c7f21b2
LAV_SRC_URL=https://github.com/Nevcairiel/LAVFilters
LAV_SRC_COMMIT=fefb6987994ed56e4525e8a125f5fbb53707bc52
LAV_FFMPEG_URL=https://gitea.1f0.de/LAV/FFmpeg.git
LAV_FFMPEG_COMMIT=599d3a140460e1b57c234fe064db5185fb76ee5b
LAV_BLURAY_URL=https://gitea.1f0.de/LAV/libbluray.git
LAV_BLURAY_COMMIT=2df828e7dfef1d8c3fe7ebc2e8b764064a3f69f3

# Needed only while compiling. The shipped lab omits all of it.
BUILD_PACKAGES=(
    # building box86 and the preload
    git cmake build-essential python3
    # building the CD helper, a Windows program (wincd-define), and Wine's ddraw, d2d1 and mcicda
    gcc-mingw-w64-i686-win32 flex bison
    # building VirtualGL
    libturbojpeg0-dev libx11-dev libxext-dev libxtst-dev libgl-dev libglu1-mesa-dev libegl-dev
    libopengl-dev libglx-dev
)

# What a running lab needs.
RUNTIME_PACKAGES=(
    # bare Xorg on the framebuffer, Mesa (llvmpipe)
    xserver-xorg-core xserver-xorg-video-fbdev xserver-xorg-input-evdev xinit x11-xserver-utils xauth
    libgl1 libgl1-mesa-dri libegl1 libgles2 mesa-utils
    # the shared libraries VirtualGL links
    libturbojpeg0 libopengl0 libxtst6 libglu1-mesa
    # the native libraries box86 wraps for Wine
    libx11-6 libxext6 libxrender1 libxrandr2 libxcursor1 libxi6 libxinerama1 libxcomposite1 libxfixes3
    libxxf86vm1 libfreetype6 libfontconfig1 fonts-dejavu-core libasound2 libasound2-plugins
    libsdl2-2.0-0 libgnutls30 libdbus-1-3 libudev1
    # the native libraries box86 wraps for the Nine bridge, and the ones the Nine adapter links
    libx11-xcb1 libxcb1 libxcb-dri3-0 libxcb-present0 libxcb-shm0 libxcb-xfixes0
    libdrm2 libexpat1 zlib1g libzstd1
    # the ALSA plugin for a Bluetooth headset (win.sh points the default PCM at it when the unit's audio routing says so)
    libasound2-plugin-bluez
    # fetching and unpacking programs, scripted input; procps for pkill and pgrep
    curl ca-certificates cabextract unzip xz-utils p7zip-full unshield xdotool procps
    # the Wine Cellar folder: tile icons from shortcut icons and programs
    imagemagick icoutils
    # winsession install: the programs an Inno Setup installer carries
    innoextract
    # Windows resolves the machine's own addresses to its name, and Wine's gethostbyaddr asks the Unix resolver,
    # which knows only /etc/hosts and DNS; a program that reads the host entry of its own address without a check
    # crashes when DHCP hands out an address that has no reverse entry. Its postinst adds it to nsswitch.conf.
    libnss-myhostname
)
