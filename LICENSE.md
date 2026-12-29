# Licence

This project's own code is **MIT**. Everything it links against, builds from or redistributes is
enumerated below, because two of those things carry obligations that MIT does not.

**Why MIT and not Apache-2.0.** This repository publishes binaries that are **GPL-2.0-only** — the three
kernel modules under *usb\_host* — and Apache-2.0's patent-termination clause is incompatible with
GPL-2.0-only. MIT is compatible with GPL-2.0, GPL-2.0-or-later and GPL-3.0-or-later, all three of which
appear below. That is the whole reason for the choice.

**What is not here, deliberately.** No Steelcase firmware and no device configuration. `uImage-system` is
a 5.2 MB vendor binary and is never copied, never committed and never published. `release.sh` refuses to
publish either class of file rather than trusting each component to remember.

---

## MIT License

Copyright (c) 2026 Andras Varro and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
associated documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial
portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
THE USE OR OTHER DEALINGS IN THE SOFTWARE.

---

## What MIT covers

Everything committed in this repository **except the files named in the next section**: the C sources
and shared library under `native_apps/`, `vnc_client/`'s client and its renderer/input/settings, the
ScummVM backend port under `scummvm-arca/backend-files/`, `usb_host/`'s Python
tooling, every shell script (`arca.sh`, `deploy-all.sh`, `release.sh`, `provision.sh`, `lib/`, `rootfs/`'s scripts,
`device-files/`, `tests/`), `kernel/`'s `build-image.sh`, `build-modules.sh` and `tools/*.c`, `uboot/BUILD.md` and `gen-mux.py`, the `.ppm`
launcher icons, and the documentation. `kernel/dts/rw20.dts` is **not** MIT: its SPDX line says GPL-2.0-only and it includes the kernel
tree's own `.dtsi` files; it carries the vendor panel's timing
*numbers* and none of the vendor device tree's text.

⚠️ **The audio assets are NOT MIT and this used to say the opposite.** `native_apps/sounds/fx_*.wav` were
once the output of the committed `native_apps/sounds/fx_gen.c`, which made them MIT by construction; that
generator is **retired** and every shipped effect is now a sourced file. Both the effects and the music
beds are third-party content with their own terms — next section. `fx_gen.c` and `gen-sounds.sh` are still
committed and still MIT, but nothing that ships comes out of them.

⚠️ **MIT covers the *source*; it does not decide the licence of a *binary* it is linked into.** The
backend port under `scummvm-arca/backend-files/` is MIT as source and is compiled into ScummVM, so
the resulting `scummvm` binary is GPL-3.0-or-later as a whole. Same for `vnc_client`, which links
LibVNCClient. Both are listed under *Distributed binaries* below. Taking the backend port's source and
using it elsewhere is governed by MIT alone.

---

## Third-party code committed in this repository

Derived code artifacts and thirteen audio assets. ⚠️ **The audio rows are the only thing in this
repository that is not free for any use**, so read them before packaging a release:

| File | Licence | What it is |
|---|---|---|
| `windows_apps/box86-*.patch`, `wine-ddraw-popup-windows.patch`, `wine-dsound-*.patch`, `wine-d2d1-*.patch`, `wine-mcicda-cue.patch`, `wine-ntdll-*.patch`, `wine-shell32-*.patch`, `wine-ws2_32-*.patch`, `wine-vkd3d-*.patch`, `wine-win32u-*.patch`, `virtualgl-async-readback.patch` | the patched project's: box86 **MIT**, Wine **LGPL-2.1-or-later**, VirtualGL **wxWindows Library Licence 3.1** (read in `virtualgl-3.1.5/LICENSE.txt`) | Patches that `windows_apps/build-component.sh` (and, on one unit, `chroot-setup.sh`) applies. The patched programs ship in the optional Wine Cellar release asset, so these patches are part of its source offer: see *The Wine Cellar component* below. |
| `windows_apps/otvdm-mingw.patch` | **GPL-2.0** (otvdm's: a patch is a derivative of the files it edits; some of those carry LGPL-2.1-or-later headers) | A patch to otvdm at the pinned commit (header and union member names, two Windows-SDK-only calls) so that MinGW builds it. Part of the Wine Cellar source offer. `windows_apps/winevdm-shim.c` is this project's MIT code. |
| `windows_apps/otvdm-task-curdir.patch` | **GPL-2.0** (otvdm's: a patch is a derivative of the files it edits) | A patch to otvdm at the pinned commit: a task switch no longer saves and restores a current directory that Wine keeps per task thread (`krnl386/task.c`). Part of the Wine Cellar source offer. |
| `windows_apps/otvdm-desktop-hinstance.patch` | **GPL-2.0** (otvdm's: a patch is a derivative of the files it edits) | A patch to otvdm at the pinned commit: `GetWindowWord(desktop window, GWW_HINSTANCE)` returns a private zeroed 64 KB segment instead of 0 (`user/window.c`). Part of the Wine Cellar source offer. |
| `windows_apps/otvdm-modal-activation.patch` | **GPL-2.0** (otvdm's: a patch is a derivative of the files it edits) | A patch to otvdm at the pinned commit: the CBT hook in `user/message.c` vetoes `HCBT_ACTIVATE` of a disabled window that has a visible, enabled owned popup. Part of the Wine Cellar source offer. |
| `windows_apps/otvdm-coremessaging-probe.patch` | **GPL-2.0** (otvdm's: a patch is a derivative of the files it edits) | A patch to otvdm at the pinned commit: `PeekMessage32_16` no longer looks up the CoreMessaging module on every message (`user/message.c`); Wine has no such module, so the lookup only ever failed. Part of the Wine Cellar source offer. |
| `windows_apps/mingw-as-load.sh` | This project's MIT code | A wrapper that `build-component.sh` and `chroot-setup.sh` install over the MinGW assembler while the Wine PE DLLs build: it encodes every register-to-register `mov` in the load form, as MSVC does. It is a build tool and is not shipped. It changes the machine code of the LGPL-2.1-or-later `kernel32.dll`, `kernelbase.dll` and `user32.dll` (rebuilt from the unpatched Wine 9.0 source for this alone) and of the other PE DLLs listed below, so it belongs to the Wine Cellar source offer as a build script: it is in this repository's `windows_apps/`, which the release notes name as where the patches live, and its hash is in `winlab.id`. |
| `windows_apps/mesa-*.patch` | Mesa's: **MIT** (the patched files carry the MIT text or `SPDX-License-Identifier: MIT`, read in the 24.3.4 tarball) | Patches to Mesa 24.3.4 (the V3D driver and Gallium Nine's frontend) that `windows_apps/build-component.sh` applies before cross-building the Direct3D 9 adapter. Part of the Wine Cellar source offer. |
| `windows_apps/nine-*.patch` | wine-nine-standalone's: **LGPL-2.1-or-later** (its `LICENSE` is the LGPL-2.1 text and its source files carry `SPDX-License-Identifier: LGPL-2.1-or-later`, read in the v0.10 tarball) | Patches to wine-nine-standalone 0.10 (a present path through MIT-SHM for an X server without DRI3, with a deferred copy; the current-mode match; the release of a refused device's present group) that `windows_apps/build-component.sh` applies. Part of the Wine Cellar source offer. |
| `scummvm-arca/vkeybd_arca.zip` | **GPL-3.0-or-later** | A 2× scaled derivative of ScummVM's own `vkeybd_small.zip` virtual-keyboard pack, produced by the committed `make_vkeybd_scaled.py`. Derived from ScummVM, so it carries ScummVM's licence, not this project's. |
| `scummvm-arca/backend-files/*.patch` | **GPL-3.0-or-later** | Patches to ScummVM source at the pinned commit (`configure`, engine fixes), authored in this project. A patch is a derivative of the file it edits, so it carries ScummVM's licence. |
| `kernel/patches/*.patch` | **GPL-2.0-only** | Patches to Linux 7.3.4 source, authored in this project. A patch is a derivative of the file it edits, so it carries the kernel's licence, not this project's. They apply to the **kernel image** and, through its tree, to the modules `build-image.sh` installs; the 4.14 module recipes (`kernel/patches-modules/`) are separate. |
| `kernel/drivers/*/` | **GPL-2.0-only** | Out-of-tree kernel drivers; `cy8ctmg120_ts.c` is adapted from the kernel's `drivers/input/touchscreen/cy8ctmg110_ts.c`, so it carries the kernel's licence, not this project's. |
| `uboot/rw20-board.patch` | **GPL-2.0-or-later** (the `.dts` hunk is **GPL-2.0-only**, per its SPDX line) | Adds board `rw20` to U-Boot v2026.10, authored in this project. A patch is a derivative of the tree it edits, so it carries U-Boot's licence, not this project's. `uboot/BUILD.md` beside it is our own documentation. |
| `native_apps/common/font_table.inc` | **Public domain** (the source's BDF header: `COPYRIGHT "Public domain font.  Share and enjoy."`) | Generated by `native_apps/gen_font.py`. The Latin-1, Latin Extended-A, Greek, Cyrillic and punctuation glyphs come from the misc-fixed `6x9.bdf` (ISO10646-1) in Markus Kuhn's ucs-fonts package, `https://www.cl.cam.ac.uk/~mgk25/download/ucs-fonts.tar.gz`, described at `https://www.cl.cam.ac.uk/~mgk25/ucs-fonts.html`; its authors are undocumented. The ASCII glyphs are this project's earlier table. Only the generated table is committed, not the BDF. |
| `native_apps/common/stb_image.h` | **Public domain / MIT** (dual-licensed in the file's own footer; Sean Barrett and contributors) | Verbatim copy of v2.30 from `https://github.com/nothings/stb`, last upstream change to the file commit `013ac3beddff3dbffafd5177e7972067cd2b5083` (2024-05-31). Used only by `common/jf_img.c` (JPEG decode of Ludfin album art). Do not edit; update by replacing the file. |
| `native_apps/common/pl_mpeg.h` | **MIT** (`SPDX-License-Identifier: MIT` in the file's own header; Dominic Szablewski) | Verbatim copy from `https://github.com/phoboslab/pl_mpeg` (md5 `b08a46a7476c24eed194bc5bfbfe72b6`; the upstream commit was not recorded **[unchecked]**). MPEG-1 video, MP2 audio and MPEG-PS demuxer; used only for MP2 audio, by `native_apps/jfvideo/vid_mp2.c` in Ludkino's hardware path. Do not edit; update by replacing the file. |
| `native_apps/data/ca-certificates.crt` | **MPL-2.0** (Mozilla Contributors) | The Mozilla root-certificate bundle, copied unmodified by `native_apps/refresh-ca-bundle.sh` from the WSL Ubuntu `ca-certificates` package, whose `/usr/share/doc/ca-certificates/copyright` declares `Copyright: Mozilla Contributors`, `License: MPL-2.0` (read 2026-10-21). Installed as `/opt/arca/ca-certificates.crt` and read by `common/http.c` for TLS verification; MPL-2.0 file-level terms apply, so the file stays unmodified. |
| `native_apps/common/stb_image_write.h` | **Public domain / MIT** (same footer) | Verbatim copy from the same repository (fetched 2026-10-21). Moved from `native_apps/tests/` when the picture frame needed it: encodes the stored library JPEG in `native_apps/frame/frame_core.c` (a device binary), and still generates the JPEG fixtures of `jf_art_test.c` and `frame_core_test.c`. |
| `native_apps/retro_picker/icons/<system>.ppm` (fourteen files: amiga, arcade, atari5200, c64, dos, dreamcast, ep128, gba, megadrive, n64, nes, psx, snes, zx) | **CC-BY-4.0** (libretro RetroArch Assets contributors; stated in the repository's `COPYING`, `https://github.com/libretro/retroarch-assets/blob/master/COPYING`) | Launcher tiles for the Retro "Add to home" shortcuts. Derived from the XMB Monochrome theme, `https://github.com/libretro/retroarch-assets/tree/master/xmb/monochrome/png` (256 px white-on-transparent PNGs, fetched 2026-12-17 at about upstream commit `dd61d066d981` **[unchecked]**: that is the `HEAD` `git ls-remote` reported afterwards): each glyph was scaled to fit and centred on the launcher's dark rounded tile, 96×96 binary PPM. Changed from the original, so this entry says so. Stylised controller and computer silhouettes, not logos. Attribution required: this entry is it. |
| `native_apps/sounds/fx_*.wav` (eleven files) | **Not for commercial use**, AND **attribution to ElevenLabs (`elevenlabs.io`) is required** — both settled 2026-08-23, see the paragraph below | AI-generated by the project author at `https://elevenlabs.io` on a **free** account (2026-08-21; `fx_gameover` 2026-08-22), then peak-normalised and format-converted with `ffmpeg` by this repository. Not our own synthesis; the prompts are recorded in `native_apps/sounds/prompts.md`. |
| `native_apps/music/<stem><n>-mono.wav` (every bed in that directory) | Royalty-free, commercial use permitted | AI-generated by the project author at `musely.ai` — **all of them, stated by the operator 2026-08-22**; `officerunner{1,2}` came from `musely.ai/tools/platformer-level-music` on 2026-08-14. Downmixed to mono/44100/16-bit with `ffmpeg`, byte-for-byte the mix bus's internal format so nothing resamples at runtime, and `-ac 1` averages rather than sums so the downmix cannot clip on the way down; not our composition. No attribution required per that generator's FAQ. **Two limits on that clearance, and do not widen past them:** the FAQ asserts clearance but **not ownership**, so these cannot be licensed onward as this project's own; and no copy of its text as it stood on the generation dates is archived here, so the claim is only as good as the page. ⚠️ Every one carries the literal string `made with suno` in its WAV `ICMT` metadata (measured with `grep -a` on the committed bytes; `strings` does not exist in Git Bash and returns nothing, which reads as absence) — consistent with `musely.ai` being a Suno front end, and **not** an independent licence claim of its own. Removing any bed is safe: a game whose configured bed is missing plays its effects and carries on. |
| `kernel/3rdparty/xpadneo/` (`hid-xpadneo` Xbox pad driver) | **GPL-2.0-only** | Upstream source, unmodified, with its licence text and provenance in its `README.md`; built by `kernel/build-xpadneo.sh` into `hid-xpadneo.ko` on every card image, so the source offer carries it. Upstream's udev rules are GPL-3.0-or-later and are not copied. |
| `kernel/3rdparty/realtek/bluetooth/rtl8761cu_{fw,config}.bin` | **Realtek redistributable firmware licence** — binary redistribution **without modification** only, and only with `LICENCE.rtlwifi_firmware.txt` (committed beside them) | Vendor firmware for the RTL8761CU Bluetooth dongle, loaded by `btrtl.ko` from `/lib/firmware/rtl_bt/`. Byte-for-byte from linux-firmware commit `35e542439e8a` — **measured** by git blob ID; full provenance and md5s in that directory's `README.md`. Not our work and never modified here, so it is not MIT. |
| `device-files/bluetooth.conf` | **GPL-2.0-or-later** | BlueZ 5.66's own `src/bluetooth.conf` dbus policy, byte for byte (md5 `440007ba…`), installed to `/etc/dbus-1/system.d/`. BlueZ's tree is GPL-2.0-or-later (SPDX lines; `COPYING` is GPLv2); the file carries no header of its own. Not our work, so not MIT. |
| `device-files/bluealsa.conf`, `device-files/20-bluealsa.conf` | **MIT** (BlueALSA's licence; copyright 2016-2023 Arkadiusz Bokowy) | BlueALSA 4.3.1's own dbus policy (`bluealsa.conf`, → `/etc/dbus-1/system.d/`) and ALSA integration file (`20-bluealsa.conf`, → `/etc/alsa/conf.d/`), byte for byte what its build installs. Measured: neither file carries a header, and the tarball's `LICENSE` is MIT. Same licence as this repository, but the copyright notice is upstream's and is reproduced in `NOTICE`. |
| `boards/rw20/photos/*`, `boards/bbb/photos/*.jpg`, `Screenshots/*`, `docs/manual/*.png` | **The project author's own photographs and captures** — no third-party rights | Taken by the operator (teardown and BeagleBone Black boards) or captured from the device's own panel; stored in Git LFS. Covered by this repository's terms as documentation. The third-party content visible in them is credited in MANUAL.md. |

⚠️ **The eleven `fx_*.wav` carry TWO obligations, and both are now SETTLED** — ElevenLabs answered the
author's enquiry and the operator relayed the answer on 2026-08-23, which closes the ⏳ that stood here:

1. **Not for commercial use.** Audio generated on a free account, which is the account these were
   generated on, is not cleared for commercial use.
2. **Attribution is REQUIRED, and it is required in this file.** The credit is to **ElevenLabs**, given as
   **`elevenlabs.io`**. It is not optional and not satisfied by the provenance column alone, so it is
   stated as an obligation here and reproduced verbatim in a release bundle's `NOTICE`.

**The attribution, in the form the obligation asks for:**

> Sound effects generated with ElevenLabs — `elevenlabs.io`.

So: this repository's *code* is MIT and stays MIT, but a **commercial** redistribution of the repository or
of a release bundle must replace or remove those eleven files, and **any** redistribution must carry that
credit line. The only other committed files under a narrower condition are the Realtek firmware and `device-files/bluetooth.conf` (their rows above). **Do not widen this row from inference** — what is
established is exactly the two obligations above, no more, and the sourced-asset facts that are technical
rather than legal live at `native_apps/CLAUDE.md` → *Sound assets*.

Nothing else third-party is committed. Every other dependency is either **downloaded at build time** or
**built from a tree the developer clones themselves**, and neither is redistributed by this repository.

---

## Built from sources this repository does not contain

Cloned or downloaded by the build scripts, into a local prefix. Listed with the versions the scripts
actually pin, because "current upstream" is not a fact anyone can check later.

| Component | Version | Licence | Fetched by |
|---|---|---|---|
| ScummVM | commit `7d2709da5136866589f7602f5f5a7b17de03420e` (tag v2026.4.0), pinned in `scummvm-arca/upstream-commit` (the build refuses any other HEAD) | **GPL-3.0-or-later** | `setup-build-env.sh --scummvm` clones and checks it out into `scummvm/` (gitignored); `scummvm-arca/build-and-deploy.sh` builds it |
| LibVNCServer / LibVNCClient | 0.9.14 (sha256-pinned tarball) | **GPL-2.0-or-later** | `vnc_client/build-deps.sh` |
| noVNC | 1.7.0 (sha256-pinned tarball) | **MPL-2.0** core and `app/*.js`; HTML and CSS BSD-2-Clause; font SIL OFL 1.1; `app/images/` CC-BY-SA 3.0 (its `LICENSE.txt`) | `screen_mirror/fetch-novnc.sh`, which changes `app/ui.js`, `vnc.html` and the SVGs (its comments say how) |
| libjpeg-turbo | 2.1.5.1 (sha256-pinned tarball) | IJG · BSD-3-Clause · zlib | `vnc_client/build-deps.sh` |
| zlib | 1.2.13 (`vnc_client`), 1.3.1 (ScummVM), both sha256-pinned | zlib licence | both build scripts |
| libpng | 1.6.43 (sha256-pinned tarball) | PNG Reference Library License v2 | `scummvm-arca/build-and-deploy.sh` |
| libogg, Tremor, libFLAC | libogg 1.3.5, Tremor (xiph.org git commit `820fb32`), FLAC 1.4.3 (all sha256-pinned tarballs; libFLAC only) | BSD-3-Clause | `scummvm-arca/build-and-deploy.sh` (static into `scummvm`) |
| libmad | 0.15.1b (sha256-pinned tarball) | **GPL-2.0-or-later** (compatible with ScummVM's GPL-3.0-or-later as a whole) | `scummvm-arca/build-and-deploy.sh` (static into `scummvm`) |
| FreeType | 2.13.3 (Debian `+dfsg` orig tarball of the upstream release, sha256-pinned; built without HarfBuzz, Brotli, bzip2, PNG and zlib) | **FTL OR GPL-2.0-or-later** (taken under the GPL, compatible with ScummVM's GPL-3.0-or-later as a whole) | `scummvm-arca/build-and-deploy.sh` (static into `scummvm`, for the Glk engines) |
| libjpeg-turbo (ScummVM) | the same 2.1.5.1 tarball `vnc_client` pins | IJG · BSD-3-Clause · zlib | `scummvm-arca/build-and-deploy.sh` (static into `scummvm`, for the Glk engines) |
| BlueZ | 5.66 (sha256-pinned tarball) | **GPL-2.0-or-later** (SPDX lines of `src/`, `lib/`, `client/`; `COPYING` is GPLv2) | `bluetooth/build-bluez.sh` |
| BlueALSA (bluez-alsa) | 4.3.1 (sha256-pinned tarball) | **MIT** (`LICENSE`; sources say "licensed under the terms of the MIT license") | `bluetooth/build-bluealsa.sh` |
| sbc (SBC codec library) | 2.0 (sha256-pinned tarball), linked statically into `bluealsa` | **LGPL-2.1-or-later** (library sources `sbc/*.c`, `sbc/*.h`: "version 2.1 of the License, or (at your option) any later version"; `COPYING.LIB` is LGPL 2.1). `COPYING` is GPLv2 and covers only `src/` tools, which are built `--disable-tools` | `bluetooth/build-bluealsa.sh` |
| libvterm | 0.3.3 (sha256-pinned tarball), linked statically into `terminal` | **MIT** (`LICENSE`: Copyright (c) 2008 Paul Evans) | `native_apps/build-libvterm.sh` |
| FFmpeg (libavformat, libavcodec, libswscale, libavutil) | 6.1.2 (sha256-pinned tarball), linked statically into `ludkino` | **LGPL-2.1-or-later** (the libraries' own source headers; `COPYING.LGPLv2.1`). Configured by `native_apps/build-ffmpeg.sh` without `--enable-gpl`, `--enable-nonfree` or `--enable-version3`, `--disable-everything` plus the `mpegps` demuxer, the `mpeg1video` and `mp2` decoders and their parsers, so no GPL file is compiled in. LGPL-2.1 §6 relinking: this repository and the pinned tarball are what a relink needs | `native_apps/build-ffmpeg.sh`; the source is offered as `native_apps/ffmpeg-6.1.2.tar.xz` in the source offer (`rootfs/make-source-offer.sh`) |
| Linux kernel | 7.3.4 upstream for our image (`kernel/patches/`); the same 7.3.4 tarball is also Buildroot's kernel-headers tree | **GPL-2.0-only** | `kernel/build-image.sh` (tarball pinned in `rootfs/package-hashes/linux-headers.hash`) |
| glibc (on the card) | 2.41 (git snapshot `2.41-161-g5dd252cf`) — the card's `/lib/libc.so.6`, from Buildroot's internal toolchain, **soft-float EABI** (`arm-buildroot-linux-gnueabi`, loader `/lib/ld-linux.so.3`) | **LGPL-2.1-or-later** (library); GPL-2.0-or-later (programs), BSD-3-Clause, MIT parts (Buildroot `legal-info`) | `rootfs/build-rootfs.sh` |
| glibc (linked into our binaries) | the host cross toolchain's: `native_apps` build with `arm-linux-gnueabi-gcc` (soft-float, **dynamic** against the card's glibc); `vnc_client` is **static, hard-float** (`gnueabihf`) and so embed the host toolchain's glibc, **Ubuntu `2.31-0ubuntu9.9` [unverified]**: the version comes from the plan note the source offer was written from, not from a package query of the toolchain that built the binaries; `rootfs/make-source-offer.sh` pins the `.dsc` of that version (`UBUNTU_GLIBC_DSC_SHA256`) and ships it | LGPL-2.1-or-later | the distribution's cross toolchains |

⚠️ **These are cross-compiled from source on purpose, not vendored.** This host cannot do armhf
multiarch, so each component builds its own copies
([`SYSTEM_ANALYSIS.md` §6](SYSTEM_ANALYSIS.md#6-building-for-this-device)). The consequence for this file
is that *nothing here is redistributed as source by this repository* — the obligations attach to the
**binaries** a release publishes, which is the next section.

**The libretro emulator cores on an image are offered as source** (`rootfs/make-source-offer.sh`, `retro/` in the offer). `retro/build-cores.sh` builds each from a
pinned upstream commit, and `retro/build-and-deploy.sh` copies the `.so` files to a unit's data partition;
an image carries every core except the `IMAGE_EXCLUDE` three (VICE, Fuse, ep128emu, below). Each core's licence, read at its pin, is in the
[candidate cores table](retro/README.md#3-content-and-licensing-policy-operator-rule): GPL, or a non-commercial
licence named there (MAME 2003-Plus, Snes9x, PicoDrive), which this non-commercial project accepts. **uae4arm is
taken as GPL-2.0-or-later, by assumption (operator, 2026-10-29).** **a5200 (pin `40c6f2f`) is GPL-2.0-or-later** (`License.txt` is
GPL v2, file headers say "or any later version") **and embeds the AltirraOS 5200 OS ROM** (`emu/altirra_5200_os.c`, notice: "Copyright (C)
2008-2010 Avery Lee. Copying and distribution of this file, with or without modification, are permitted in any medium without royalty provided
the copyright notice and this notice are preserved. This file is offered as-is, without any warranty."); Altirra's own licence file was not
read, and Atari's BIOS is not shipped. **gpSP (pin `5819380`) is GPL-2.0-or-later** (`COPYING` is GPL v2, `main.c:5-8` says "or (at your option)
any later version", `arm/arm_codegen.h` is MIT) **and embeds an open replacement GBA BIOS** (`bios/open_gba_bios.bin`, by Normmatt and the VBA-M team,
"distributed under the GPL2 license", `bios/README.md`), so the core ships under GPL-2.0; Nintendo's BIOS is not shipped. The uae4arm repository has no `COPYING`; 27 of its
source files at `26f444f` carry the GPL-2.0-or-later header (measured by grep) and the rest carry UAE copyright
lines with no grant, which we read as parts of the same GPL work. Its bundled `capsimg` (non-commercial,
"not free software") is not built: the build passes `CAPS=` empty. **Fuse embeds the Spectrum 48/128 ROMs, whose
redistribution grant (Amstrad, 1999) names emulator writers only; Debian files the ROM package in `non-free`. The
status is UNCLEAR (read 2026-10-30), so Spectrum stays out of every image and release** (see the table row).
**ep128emu-core embeds the Enterprise EXOS, IS-BASIC and EXDOS ROMs, and the ZX Spectrum 48/128, Amstrad CPC and
Videoton TVC ROMs too** (`roms/roms.hpp` at its pin, measured by grep); the file's only licence note is the Amstrad
one above. The Enterprise ROMs were written for Intelligent Software Ltd, which collapsed with Enterprise Computers
by 1986; no current rights holder and no redistribution grant was found (web search, 2026-10-30, partial: the
Enterprise Forever forum refused the fetch, and Companies House online lists no 1980s company of that name). **Their
status is UNCLEAR, so the Enterprise stays out of every image and release** too. Both systems stay in the source and
the test build (operator, 2026-10-30).

### The root filesystem (`rootfs/`, Buildroot 2025.02.18)

Every package in the card's p3 comes from one Buildroot build (`rootfs/configs/arca_defconfig`,
pinned and sha256-checked by `rootfs/build-rootfs.sh`). **Measured 2026-10-10** by running Buildroot's
`make -k legal-info` over that tree in WSL: its `manifest.csv` lists the target packages below (25 when measured; libarchive, xz and bzip2 added 2026-12-24 from the same build), and
the licence strings are Buildroot's own `<PKG>_LICENSE` for that version, not ours. Buildroot itself
(GPL-2.0-or-later) and the host build tools are not shipped. Shared libraries pulled in as dependencies
are on the card too, so they have rows.

| Package | Version | Licence (per Buildroot) |
|---|---|---|
| glibc | 2.41 | see the glibc row above |
| gcc runtime (`libgcc_s`, `libstdc++`) | 13.4.0 | **GPL-3.0-or-later with the GCC Runtime Library Exception** |
| BusyBox | 1.37.0 | **GPL-2.0-only**; bzip2-1.0.6 for the bundled bzip2 code |
| bash | 5.2.37 | **GPL-3.0-or-later** |
| readline | 8.2 | **GPL-3.0-or-later** |
| OpenSSH | 9.9p2 | BSD-3-Clause, BSD-2-Clause, public domain |
| OpenSSL (`libopenssl`) | 3.5.8 | Apache-2.0 |
| dbus | 1.14.10 | AFL-2.1 **or** GPL-2.0-or-later (library and tools) |
| avahi | 0.8 | **LGPL-2.1-or-later** |
| libdaemon | 0.14 | **LGPL-2.1-or-later** |
| alsa-lib | 1.2.13 | **LGPL-2.1-or-later** (library); GPL-2.0-or-later (`aserver`) |
| alsa-utils (`aplay`, `amixer`, `alsactl`) | 1.2.13 | **GPL-2.0-only** |
| GLib (`libglib2`) | 2.82.5 | **LGPL-2.1-or-later** |
| libffi | 3.4.6 | MIT |
| PCRE2 | 10.46 | BSD-3-Clause |
| expat | 2.8.4 | MIT |
| zlib (`libzlib`) | 1.3.2 | zlib licence |
| libarchive (`bsdtar`, `libarchive.so`) | 3.8.9 | **BSD-2-Clause** (most files), BSD-3-Clause, CC0-1.0, OpenSSL, Apache-2.0 (Buildroot lists them; the licence file is `COPYING`). `bsdtar` unpacks `.7z`, `.rar`, `.tar.xz` and `.tar.bz2` for the Files UNPACK and the Retro ADD; it is a separate program the apps start, not linked into them |
| xz (`liblzma`; the `xz` tools) | 5.6.4 | 0BSD for the library; the tools carry GPL-2.0-or-later and GPL-3.0-or-later (Buildroot's string: 0BSD, GPL-2.0+, GPL-3.0+, LGPL-2.1+, public domain). A dependency of libarchive |
| bzip2 (`libbz2`) | 1.0.8 | the bzip2 licence (BSD-style). A dependency of libarchive |
| ncurses | 6.4-20230603 | MIT (with the advertising clause) |
| nano | 8.2 | **GPL-3.0-or-later** (a separate program, `/usr/bin/nano`, linked to ncurses only; the Files app starts it through the Terminal app) |
| eudev | 3.2.14 | **GPL-2.0-or-later** (programs), **LGPL-2.1-or-later** (libraries) |
| kmod | 33 | **LGPL-2.1-or-later** (library); the tools are GPL-2.0-or-later (unverified: the manifest names only the library) |
| libxcrypt | 4.4.38 | **LGPL-2.1-or-later** |
| util-linux (+ `util-linux-libs`) | 2.40.4 | **GPL-2.0-or-later**, BSD-4-Clause, LGPL-2.1-or-later (libblkid, libfdisk, libmount), BSD-3-Clause (libuuid), BSD-2-Clause, ISC, MIT |
| ethtool | 6.14 | **GPL-2.0-only** |
| tzdata | 2026b | public domain |

The Linux kernel headers (7.3.4, GPL-2.0 with the syscall exception) are build-time only. ⚠️ Buildroot's
`make legal-info` aborts on them with the stock hash file, which carries the 6.x trees' hashes: a hash file
under `BR2_GLOBAL_PATCH_DIR` does not fix it (it is checked together with the stock one), so
`rootfs/external.mk` overrides `LINUX_HEADERS_HASH_FILES` and `LINUX_HEADERS_LICENSE_FILES` with
`rootfs/package-hashes/linux-headers.hash`, and `rootfs/build-rootfs.sh` runs `legal-info` and fails with it
(measured: the pre-change tree exits 2). The manifest is otherwise complete, and the
copyright texts of each package (Buildroot's `licenses/` directory holds them; nothing here copies that
directory onto the card yet).

---

## Distributed binaries, and the obligations they carry

A release bundle (`./release.sh`) publishes ARM binaries. Its `NOTICE` file — generated by `release.sh`
and shipped inside every tarball — is the per-release half of this; **this file is the repo-level half,
and the two must agree.**

⚠️ **Every source obligation here is discharged by *availability*, not by correspondence.** The
repository these releases are published from is public, and the kernel the three modules are built
against is unmodified upstream from kernel.org — so the written offer in `NOTICE` never has to be
exercised: the source sits at the same address as the binaries. That rests on one condition, which is
therefore a licence condition and not a preference: **the repository must stay public for as long as any
release published from it is available**, because the offer is honoured for the lifetime of the release.

| Published artifact | Effective licence of the binary | Obligation |
|---|---|---|
| `scummvm` | **GPL-3.0-or-later** | Corresponding source: upstream ScummVM plus `scummvm-arca/backend-files/`. Written offer in `NOTICE`. |
| `scummremastered.zip`, `gui-icons.dat` | **GPL-3.0-or-later** | ScummVM's own theme and GUI data, staged verbatim from the ScummVM tree. Same offer. |
| engine data files (`dists/engine-data/*`, `dists/pred.dic`) | **GPL-3.0-or-later** | The set ScummVM's `make install` ships for the configured engines (`DIST_FILES_ENGINEDATA`), staged verbatim from the ScummVM tree. Same offer. `classicmacfonts.dat` holds Classic Mac OS fonts (`dists/engine-data/README`); its own licence is **[unchecked]**. |
| `vkeybd_arca.zip` | **GPL-3.0-or-later** | Derivative of ScummVM's `vkeybd_small.zip` (see above). Same offer. |
| `arca_mirror` | **GPL-2.0-or-later** | Links LibVNCServer statically. Corresponding source: LibVNCServer 0.9.14, zlib, libjpeg-turbo, plus `screen_mirror/` in this repository. |
| `/opt/screen_mirror/www` (noVNC) | MPL-2.0 and the per-file licences above | Its `LICENSE.txt` is installed beside it. The changed MPL file (`app/ui.js`) ships as source, and `NOTICE` names the upstream tarball and the changes. |
| `vnc_client` | **GPL-2.0-or-later** | Links LibVNCClient. Corresponding source: LibVNCServer 0.9.14, zlib, libjpeg-turbo, plus this repository. |
| `xpad.ko`, `joydev.ko`, `ff-memless.ko`, `usb-storage.ko`, the USB audio modules | **GPL-2.0-only** | Kernel modules. ⚠️ **Written source offer required**, and it is in `NOTICE`: unmodified upstream Linux 7.3.4 from kernel.org, plus `kernel/patches/` and `kernel/config-7.3.4`. They are in-tree drivers built by `kernel/build-image.sh`. |
| `bluetoothd`, `bluetoothctl`, `libbluetooth.so.3` | **GPL-2.0-or-later** | BlueZ 5.66. Written offer in `NOTICE`: the upstream tarball plus `bluetooth/build-bluez.sh`. They link the device's own glib, dbus and readline dynamically. |
| `bluealsa`, `bluealsa-aplay`, `libasound_module_{pcm,ctl}_bluealsa.so` | **MIT** (BlueALSA 4.3.1); `bluealsa` additionally contains **LGPL-2.1-or-later** sbc 2.0 | Only `bluealsa` links sbc (`libsbc.a`, static) — measured by `grep -a` for `sbc_encode`/`sbc_decode`: present in `bluealsa`, absent from `bluealsa-aplay` and both plugins. LGPL-2.1 §6 relinking: the sbc tarball, BlueALSA's tarball and `bluetooth/build-bluealsa.sh` reproduce the binary and a relink. Written offer in `NOTICE`; BlueALSA's MIT copyright notice is reproduced there too. |
| the Bluetooth `.ko`s under `/lib/modules/7.3.4-arca<N>` | **GPL-2.0-only** | Kernel modules. ⚠️ **Written source offer required**, in `NOTICE`: upstream Linux 7.3.4 plus `kernel/patches/` (`0011` modifies `btusb.c`) and `kernel/config-7.3.4`. |
| our `uImage-system` (`kernel/build-image.sh`), `cy8ctmg120_ts.ko`, `ca8_ibe.ko`, `hid-xpadneo.ko` (both boards) | **GPL-2.0-only** | Not in a bundle; they enter a card image (`make-card-image.sh`). Source: upstream Linux 7.3.4 + `kernel/patches/`, `kernel/dts/`, `kernel/drivers/`, `kernel/3rdparty/xpadneo/` (upstream source, unmodified) and the full config `kernel/config-7.3.4` (committed). The offer tar below carries the source; ⚠️ **no written offer text ships with an image yet** (see the gaps below). |
| `rtl8761cu_{fw,config}.bin` | **Realtek redistributable firmware licence** (row above) | Staged unmodified with `LICENCE.rtlwifi_firmware.txt` beside them on the device; the notice is reproduced in `NOTICE`. |
| `wpa_supplicant` (`/usr/sbin/wpa_supplicant`, 2.12) | **BSD-3-Clause** (the option taken from its BSD/GPL dual licence) | Built by Buildroot from `rootfs/configs/arca_defconfig`, staged onto the device by the `wifi/` component. Written offer in `NOTICE` (generated by `release.sh`): the upstream tarball plus `rootfs/configs/arca_defconfig` and `rootfs/build-rootfs.sh`. Reproducing its BSD notice in `NOTICE` is **unverified**. |
| `libnl-3.so.200`, `libnl-genl-3.so.200` (libnl 3.11.0) | **LGPL-2.1** | Shared libraries used by `wpa_supplicant`. LGPL-2.1 §6 relinking: the upstream libnl 3.11.0 tarball and the build configuration reproduce the libraries and a relink. Same written offer in `NOTICE`. |
| `regulatory.db` (Buildroot `wireless-regdb`, `BR2_PACKAGE_WIRELESS_REGDB=y`) | **ISC** | Wireless regulatory database, built from `rootfs/configs/arca_defconfig`. Version **unverified** (not found in the WSL Buildroot tree). The ISC notice is not on the card yet (see the note under the Buildroot table). |
| the `native_apps` games and tools, `app_launcher` | MIT. The `native_apps` binaries link the device's own glibc and `libasound` dynamically; `terminal` also links libvterm (MIT) statically, its copyright notice reproduced in `NOTICE`; `ludkino` also links FFmpeg (LGPL-2.1-or-later) statically | LGPL-2.1 §6 relinking: the objects and this repository are what a relink needs. |
| `/opt/sound/fx_*.wav` (eleven sound effects) | **Not for commercial use** + **attribution to ElevenLabs (`elevenlabs.io`) required** (free account — see above) | ⚠️ **The one artifact that makes a bundle non-commercial.** A commercial redistribution must remove or replace them; every game falls back to its note tables without them, so removal breaks nothing. Stated in `NOTICE`. |
| `/opt/sound/<stem><n>-mono.wav` (every music bed) | Royalty-free, commercial use permitted (musely.ai — see above) | None. No attribution required. Not this project's composition; stated in `NOTICE` anyway so a bundle carries its own provenance, along with the fact that removing any bed is safe. |

### The Wine Cellar component (optional release asset, Raspberry Pi 4 and 400)

`ludbox-update-winlab-rpi4.tar.gz` (signed, installed on demand by `arca-update component`) is not in the app bundle or the card image. It
holds a Debian 12 armhf root filesystem with Wine 9.0 i386 (**LGPL-2.1-or-later**), box86 (**MIT**), VirtualGL 3.1.5 (**wxWindows Library
Licence 3.1**, an LGPL-2-or-later with an exception for object code) and the Debian packages they need, **each under its own licence**
(`/usr/share/doc/*/copyright` inside it). `ddraw.dll`, `d2d1.dll`, `dsound.dll`, `mcicda.dll`, `ntdll.dll`, `shell32.dll`, `ws2_32.dll`, `wined3d.dll` (Direct3D shader disassembly, `wine-vkd3d-*.patch`), `kernel32.dll`, `kernelbase.dll`, `user32.dll` (these three unpatched, rebuilt through `mingw-as-load.sh`) and `wincd-define.exe` in it are built with MinGW from the Wine 9.0 source, each patched DLL
with its `wine-<dll>-*.patch` files; `win32u.so` (Wine's Unix part of win32u) is built for i386 from the same source by `build-component.sh --inside-win32u`, with the
`wine-win32u-*.patch` files, in place of WineHQ's; `growstack.so`, `noaffinity.so` and `wincue` are this project's MIT code. For Direct3D 9 on the V3D GPU it holds
Mesa 24.3.4's Gallium Nine adapter `d3dadapter9.so.1.0.0` with the V3D driver (**MIT**, cross-built for armhf by `build-component.sh --inside-mesa`,
with the `mesa-*.patch` files) and the Nine bridge `d3d9-nine.dll.so` (wine-nine-standalone 0.10, **LGPL-2.1-or-later**, a 32-bit winelib built by
`build-component.sh --inside-nine` against Debian's Wine 8.0 headers and import libraries, with the `nine-*.patch` files). For Direct3D 8 it holds d3d8to9 1.16.0's
`d3d8to9.dll` (**BSD-2-Clause**, the author's release build, fetched by `build-component.sh --inside-nine` and checked against its sha256 in `windows_apps/pins.sh`; the
licence text is `/usr/share/doc/d3d8to9/copyright` in the tree; no source duty). For DirectShow video it holds LAV Filters 0.83 x86 (**GPL-2.0-or-later**, [file headers and `COPYING`, not a lawyer's reading] the author's release zip, fetched by `build-component.sh --inside-nine` and checked against its sha256 in `windows_apps/pins.sh`; `COPYING` is `/usr/share/doc/lav-filters/copyright` in the tree): the three `.ax` filters and their FFmpeg DLLs (built with `--enable-gpl`, read from the DLLs' configure strings) and `libbluray.dll` (**LGPL-2.1**), which `run.sh` registers in each bottle. No Windows program and no part of Windows
is included. It also holds **otvdm** (a fork of winevdm, built from source with MinGW by `build-component.sh --inside-otvdm`), **GPL-2.0**, whose
CPU core is MAME's i386 emulator (**BSD-3-Clause**) with Bochs/SoftFloat 2b floating-point code (its own free licence; keep the notices) and whose
`libwine`, `krnl386` and related parts are **LGPL-2.1-or-later** (Wine heritage), combined under the GPL-2.0 [read from the headers and licence
files in the otvdm tree, not a lawyer's reading]; its `haxmvm`, `gvm` and `whpxvm` hypervisor modules are not built or shipped. `winevdm.exe` in it is built from
`windows_apps/winevdm-shim.c` (MIT). The source duty is met by a second release asset, `ludbox-update-winlab-rpi4-sources.tar` (with `.sha256`; `release.sh --winlab-sources`),
which holds the Debian source package of every installed package at its installed version, the box86 and VirtualGL sources at the pinned
versions, `wine-9.0.tar.xz`, `mesa-24.3.4.tar.xz`, `wine-nine-standalone-0.10.tar.gz`, the otvdm source tarball at its pinned commit, the LAV Filters source and the FFmpeg and libbluray source it was built from (`lav-*.tar.gz`, at the commits `pins.sh` names) and the patches (`otvdm-mingw.patch`, `otvdm-task-curdir.patch`, `otvdm-desktop-hinstance.patch` and `otvdm-modal-activation.patch` among them); `release.sh --tag` refuses `--winlab` without it, and the bundle's `NOTICE` names both
files. It is **not** read by `rootfs/make-source-offer.sh` or checked by `rootfs/check-source-offer.sh`, which cover the card image only.

### Firmware on a Raspberry Pi 4 card (board `rpi4`)

A card built with `rootfs/make-card-image.sh --board rpi4` carries binary-only firmware that is **not in this repository**: `rootfs/board/rpi4/fetch-firmware.sh` downloads each file from a URL pinned to a commit, checks its sha256, and the card builder checks it again. `rootfs/board/rpi4/firmware.list` is the authority for every URL and hash below. None of these files is free software, and none has a source to offer: the offer tar covers GPL code only. The licence column is the one each source repository's own licence file records.

| File on the card | Source (repository, commit, path) | sha256 | Licence as recorded |
|---|---|---|---|
| p1 `start4.elf` | `raspberrypi/firmware` `dce3a7f35498e1a6340748f599e7d74d9001c1fe` (release 1.20260408), `boot/` | `77260733037721d20209325b01b1fbc167f0bef387c18888b07bd57e06e7ce26` | `boot/LICENCE.broadcom`: redistribution in binary form without modification; use only for developing for, running or using a Raspberry Pi device; the notice is reproduced |
| p1 `fixup4.dat` | same | `80fde48a87ec7ee94e150680b754db53e9800887694e58299c65630c952b5fd9` | same |
| p1 `LICENCE.broadcom`, p3 `/usr/share/doc/arca-licenses/firmware/LICENCE.broadcom` | same, `boot/LICENCE.broadcom` | `c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b` | the licence text itself |
| p3 `/lib/firmware/brcm/BCM4345C0.hcd` | `RPi-Distro/bluez-firmware` `924fde7d1f0613d796e4512ac44ac33e4b91c4e3` (branch `pios/trixie`), `debian/firmware/broadcom/` | `51c45e77ddad91a19e96dc8fb75295b2087c279940df2634b23baf71b6dea42c` | `debian/copyright`, stanza `debian/firmware/broadcom/*`: Copyright (c) 2000-2003 Broadcom Corporation, Cypress Wireless Connectivity Devices Driver End User License Agreement |
| p3 `/lib/firmware/brcm/BCM4345C5.hcd` | same | `fb9f4ec2df5301bd35f416384e103c012c5983024c49aa72fbbaf90177512caa` | same |
| p3 `/usr/share/doc/arca-licenses/firmware/bluez-firmware.copyright` | same, `debian/copyright` | `5f6acad870790f7e23150a30cab85c643f926266bf16e6a63acbde4257b957d4` | the licence record itself |
| p3 `/lib/firmware/brcm/brcmfmac43455-sdio.bin` | `RPi-Distro/firmware-nonfree` `b1833f18a816cf8fd73ca86e27f9eecea11bf991` (branch `trixie`), `debian/added-firmware/cypress/cyfmac43455-sdio-standard.bin` | `eaff8d2b6d2501bb5c477ba343900c7487af915898eac13bc91b33b1285dadce` | `debian/copyright`, stanza `debian/added-firmware/*/*43455*`: Cypress Semiconductor Corporation, `binary-redist-Cypress` |
| p3 `/lib/firmware/brcm/brcmfmac43455-sdio.clm_blob` | same, `debian/added-firmware/cypress/cyfmac43455-sdio.clm_blob` | `9823842cae9fb9a5dd1e5fb31f595516ec7deee341354bef30bb3026eee29cc1` | same |
| p3 `/lib/firmware/brcm/brcmfmac43455-sdio.txt` | same, `debian/added-firmware/brcm/brcmfmac43455-sdio.txt` | `ca709be81a78bdb6932936374f39943acbd7af07fae6151011127599a3ce9e3d` | `debian/copyright`, stanza `debian/added-firmware/*/*43455*`: Cypress Semiconductor Corporation, `binary-redist-Cypress`. **Settled** (stanza text read, measured; that no other stanza matches is inferred from the glob rules): the package's GPL-2 stanza (Linaro, Raspberry Pi) lists `brcm/brcmfmac43455-sdio.*.txt`, which needs a second dot in the name and a path that starts at `brcm/`, and this file is `debian/added-firmware/brcm/brcmfmac43455-sdio.txt`, so only the Cypress stanza names it. Shipping it is permitted either way: object-code redistribution for Cypress chips (the 43455 is one), or, were it GPL-2, a text file that is its own source |
| p3 `/lib/firmware/brcm/brcmfmac43456-sdio.bin` | same, `debian/added-firmware/brcm/brcmfmac43456-sdio.bin` | `dc4429f13b59f8c271e940c28b2a197455a8e02270fcc7a2f9036aa1e4c739fb` | `debian/copyright`, stanza `debian/added-firmware/*/*43456*`: Synaptics, Synaptics Wireless Connectivity Devices Driver End User License Agreement (binary distribution) |
| p3 `/lib/firmware/brcm/brcmfmac43456-sdio.clm_blob` | same, `debian/added-firmware/brcm/brcmfmac43456-sdio.clm_blob` | `2dbd7d22fc9af0eb560ceab45b19646d211bc7b34a1dd00c6bfac5dd6ba25e8a` | same |
| p3 `/lib/firmware/brcm/brcmfmac43456-sdio.txt` | same, `debian/added-firmware/brcm/brcmfmac43456-sdio.txt` | `44e0bb322dc1f39a4b0a89f30ffdd28bc93f7d7aaf534d06d229fe56f6198194` | same |
| p3 `/usr/share/doc/arca-licenses/firmware/firmware-nonfree.copyright` | same, `debian/copyright` | `07082fd0bb65e32c73af39a2292dd6c83f169be7427d338ba1fe34f9b86c0e30` | the licence record itself |

### Firmware the Raspberry Pi 3 adds to the shared Pi card

The one card from `rootfs/make-card-image.sh --board rpi4` serves the Pi 3 and the Pi 4 family and carries the Pi 3's files besides the Pi 4 set above, fetched, pinned and checked the same way; `rootfs/board/rpi4/firmware.list` is the authority for every URL and hash below, and the same statements about licence and source offer apply. The Pi 3 has no EEPROM, so its GPU firmware is on p1. No Pi card carries U-Boot. The shared card has not been booted [unverified].

| File on the card | Source (repository, commit, path) | sha256 | Licence as recorded |
|---|---|---|---|
| p1 `bootcode.bin` | `raspberrypi/firmware` `dce3a7f35498e1a6340748f599e7d74d9001c1fe` (release 1.20260408), `boot/bootcode.bin` | `e8b59fe10a4daa3cd2b127479f40b9856cfe3677154e8f24ae2aa70e3bb7c8eb` | `boot/LICENCE.broadcom`, as for the Pi 4 card |
| p1 `start.elf` | same, `boot/start.elf` | `6e96ec6693735621d139850cfdef416f1a6707ad43436fc438922a0526dc69d0` | same |
| p1 `fixup.dat` | same, `boot/fixup.dat` | `96ea3daddfac8e1fb0c991c177f6d9b50fdef49367b0c8c0b7fa7216b60c6ef3` | same |
| p1 `LICENCE.broadcom`, p3 `/usr/share/doc/arca-licenses/firmware/LICENCE.broadcom` | same, `boot/LICENCE.broadcom` | `c7283ff51f863d93a275c66e3b4cb08021a5dd4d8c1e7acc47d872fbe52d3d6b` | the licence text itself |
| p3 `/lib/firmware/brcm/BCM43430A1.hcd` | `RPi-Distro/bluez-firmware` `924fde7d1f0613d796e4512ac44ac33e4b91c4e3` (branch `pios/trixie`), `debian/firmware/broadcom/BCM43430A1.hcd` | `c096ad4a5c3f06ed7d69eba246bf89ada9acba64a5b6f51b1e9c12f99bb1e1a7` | same |
| p3 `/usr/share/doc/arca-licenses/firmware/bluez-firmware.copyright` | same, `debian/copyright` | `5f6acad870790f7e23150a30cab85c643f926266bf16e6a63acbde4257b957d4` | the licence record itself |
| p3 `/lib/firmware/brcm/brcmfmac43430-sdio.bin` | `RPi-Distro/firmware-nonfree` `b1833f18a816cf8fd73ca86e27f9eecea11bf991` (branch `trixie`), `debian/added-firmware/cypress/cyfmac43430-sdio.bin` | `0717f8e798f3962230e76e9d840385ba127a38d31d6a55acd5c97cf53e4acc9d` | `debian/copyright`, stanza `debian/added-firmware/*/*43430*`: Cypress Semiconductor Corporation, `binary-redist-Cypress` |
| p3 `/lib/firmware/brcm/brcmfmac43430-sdio.clm_blob` | same, `debian/added-firmware/cypress/cyfmac43430-sdio.clm_blob` | `3376b9c9b32d16bf762e21c7fafb665365070ae240d092498d0d1987c22022aa` | same |
| p3 `/lib/firmware/brcm/brcmfmac43430-sdio.txt` | same, `debian/added-firmware/brcm/brcmfmac43430-sdio.txt` | `fc3949a4c32f07c18308e7e145c7615be314158e7d714a80e04e4791f16495f9` | Settled like the 43455 `.txt`: the `debian/added-firmware/*/*43430*` stanza above names it, while the GPL-2 stanza's `brcm/brcmfmac43430*.txt` starts at `brcm/`, not `debian/added-firmware/brcm/` (inferred from the glob rules); redistributable either way |
| p3 `/lib/firmware/brcm/brcmfmac43430-sdio.raspberrypi,3-model-b.bin` | same, `debian/added-firmware/brcm/brcmfmac43436s-sdio.bin` | `68b9bcc9855d91733cd44c21de4cb507c91b0d32d838c0696def5eb96c99e2de` | `debian/copyright`, stanza `debian/added-firmware/*/*43436*`: Synaptics, licence `Synaptics` (redistribution in object code form, for use with Synaptics chips only) |
| p3 `/usr/share/doc/arca-licenses/firmware/firmware-nonfree.copyright` | same, `debian/copyright` | `07082fd0bb65e32c73af39a2292dd6c83f169be7427d338ba1fe34f9b86c0e30` | the licence record itself |

The kernel of a Pi card is **GPL-2.0-only**: `raspberrypi/linux` at the commit pinned in `kernel/rpi4/linux.hash` plus `kernel/rpi4/arca.config`, built by `kernel/rpi4/build-image.sh`. Its `zImage`, DTBs, overlays and `.ko` files map to the component `linux-rpi` in `rootfs/source-map.tsv`; the three firmware files on p1 map to `rpi-firmware`. `rootfs/make-source-offer.sh --board rpi4` (`rpi3` is accepted too, the same offer) emits both: `linux-rpi` is the pinned `raspberrypi/linux` archive (one source for both Pis; neither carries U-Boot), `rpi-firmware` carries `LICENCE.broadcom` only, since the GPU blobs have no source. The Pi 3 files (`bootcode.bin`, `start.elf`, `fixup.dat`, modules `6.12.61-v7`, `kernel7.img`) are mapped in `rootfs/source-map.tsv` but not run through the checker with an image [unverified]. The text of each firmware licence is not reproduced here; it is the licence record the card carries in `/usr/share/doc/arca-licenses/firmware/`, and what the Pi board pack states is in `rootfs/board/rpi4/README.md`.

### The GPU stack on the Pi card (`--gpu`, on by default)

The shared Pi card (`rootfs/make-card-image.sh --board rpi4`, one card for Pi 3 and Pi 4/400) carries the payload of `rootfs/board/rpi4/build-gpu.sh` unless built with `--no-gpu`; `--gpu <tar>` names another payload, and the rw20 card refuses both. The payload pins the versions and sha256 below. Only a Pi 4/400 can use it (the V3D render node); a Pi 3 carries the files and never reaches the GLES 3 check. The licence texts travel in p3 `/usr/share/doc/arca-licenses/gpu/`.

| Component | Version | Licence | On the card (p3) |
|---|---|---|---|
| Mesa (Gallium V3D, EGL, OpenGL ES, GBM) | 24.0.9 (sha256-pinned tarball), with Buildroot's `package/mesa3d` patches | **MIT** (core), SGI Free Software License B and Khronos for named parts (`docs/license.rst`, copied as `mesa-license.rst`) | `/usr/lib/libEGL.so*`, `libGLESv2.so*`, `libgbm.so*`, `libglapi.so*`, `/usr/lib/dri/v3d_dri.so`, `/usr/share/drirc.d/` |
| libdrm | 2.4.124 (sha256-pinned tarball), core library only | **MIT** (the header of `data/meson.build`, the file Buildroot's `libdrm.mk` names, copied as `libdrm-license.txt`) | `/usr/lib/libdrm.so*` |
| mupen64plus-next with GLideN64 | commit `8623e490a8773fcb6c10f424cebbdb0ac44e88ea`, pinned in `retro/build-cores.sh` | **GPL-2.0** (`LICENSE` and `GLideN64/LICENSE`, copied as `mupen64plus-next-LICENSE.txt` and `GLideN64-LICENSE.txt`) | `/opt/arca/retro/cores/mupen64plus_next_libretro.so`, `/opt/arca/retro/systems/n64.sys` |
| flycast (Dreamcast) | commit `3ca60892cc2d852cec41a49f9398ec0cf22ed15b`, pinned in `retro/build-cores.sh` | **GPL-2.0** (`LICENSE`, copied as `flycast-LICENSE.txt`) | `/opt/arca/retro/cores/flycast_libretro.so`, `/opt/arca/retro/systems/dreamcast.sys` |
| PPSSPP (PSP) | commit `fa50bb1976065c4f8b1b47af227d367fe9771555` (v1.20.4), pinned in `retro/build-cores.sh`, with its submodules (FFmpeg `1e3b4965`, built static as LGPL-2.1-or-later with no `gpl`/`nonfree` option) | **GPL-2.0-or-later** (`LICENSE.TXT`); the built `.so` is **effectively GPL-3.0-or-later** because it links libkirk (GPL-3.0) and Apache-2.0 libraries; libatomic (GCC, GPL-3.0 with the runtime library exception) is linked statically. Assets: the `.pgf` fonts are free fonts converted by upstream (attribution and licence texts shipped), our dialog atlas `ppge_atlas.zim` is rendered from Noto Sans and Noto Sans CJK JP (OFL-1.1, text shipped); upstream's atlas (proprietary fonts) is never shipped; ini and VFPU data files are PPSSPP's own | `/opt/arca/retro/cores/ppsspp_libretro.so`, `/opt/arca/retro/ppsspp/`, `/opt/arca/retro/systems/psp.sys` |

The Mesa and libdrm files map to the components `mesa3d` and `libdrm` in `rootfs/source-map.tsv`, and the Pi offer of `rootfs/make-source-offer.sh` carries both tarballs. The N64 core is offered like every other core: `retro/` in the offer holds `mupen64plus-libretro-nx` at the pinned commit, because `retro_shipped_cores` (`rootfs/check-source-offer.sh`) lists every core a `retro/systems/*.sys` names except `IMAGE_EXCLUDE`, and `n64.sys` is not excluded.

### The source-offer duty for a distributed card image, and where this repository stands

Publishing a **card image** (`rootfs/make-card-image.sh`), as opposed to the bundle above, distributes the
whole root filesystem and the kernel modules in it. The duty, stated as the licences word it and not as
legal advice: whoever distributes **GPL-2.0** binaries (kernel, BusyBox, alsa-utils, ethtool, eudev,
util-linux) must pass on the complete corresponding source, or a written offer for it (GPL-2.0 §3);
**GPL-3.0** programs (bash, readline, the GCC runtime pieces under their exception, ScummVM) carry the
equivalent §6; **LGPL-2.1** libraries (glibc, avahi, alsa-lib, GLib, kmod, libxcrypt, libdaemon, sbc)
additionally require that the recipient be able to relink — shared libraries on the card satisfy that by
construction, static ones need the objects. Licence texts and notices must
travel with the binaries (BSD, MIT, Apache-2.0, zlib and the OpenSSH family require the notice).

What the repository **does** today: the kernel image's source is upstream Linux 7.3.4 plus the committed
`kernel/patches/`, `kernel/dts/` and `kernel/config-7.3.4`, built by
`kernel/build-image.sh`; the bundle's `NOTICE` carries written offers for the bundle's own binaries (rows
above); `release.sh` refuses to tag what is not on the public remote. **The GPL-2.0 §3(a) mechanism for a card
image is `rootfs/make-source-offer.sh`**: it builds, outside the repo, one tar holding the source of everything
on the image (Buildroot's `legal-info` sources and licences, the pinned kernel tarball, U-Boot at its pinned
commit, ScummVM at `scummvm-arca/upstream-commit`, the `vnc_client` dependency tarballs, the BlueZ family, the
Ubuntu glibc source behind the static binaries, and this repository), each against the sha256 or commit its
build script pins. `rootfs/check-source-offer.sh` verifies the tar and maps every ELF, `.ko` and p1 file on the
image to a source row of `rootfs/source-map.tsv`; `tests/arca_source_offer_test.sh` is its regression. Built
once as a development offer and checked (PASS, no unmapped program).

**Gaps, stated plainly:**

- **The offer ships through `release.sh --source-offer`**, which runs `make-source-offer.sh` under the release's tag and attaches the tar and its `.sha256`;
  `NOTICE` names that source asset **only when `--source-offer` is given** (otherwise it says the bundle was staged without a source file). The image carries
  its own notices: `make-card-image.sh` puts this file, Buildroot's `manifest.csv` and `licenses/`, and `SOURCE-OFFER.txt` in p3 `/usr/share/doc/arca-licenses/`.

The three `.ko`s are the reason the choice of licence for this project's own code mattered at all: a
GPL-2.0-**only** binary in the same distribution is what rules Apache-2.0 out.

⚠️ **The vendor's `uImage-system` may never be published, patched or not, and "it is only one byte
different" does not change that.** It is Steelcase's build of Linux, so it is **GPL-2.0-only** and
redistributing the binary obliges **Steelcase's** corresponding source, which this project does not have
and has ruled out requesting
([`SYSTEM_ANALYSIS.md` §7](SYSTEM_ANALYSIS.md#7-kernel-policy)). ⚠️ **That bar is a licence obligation,
not this project's build policy, and nothing about building a kernel here lifts it** — an image compiled
from the vanilla tree would carry its own corresponding source and could ship; the vendor's cannot,
whatever else is decided about kernels. The obligation cannot be met, so the
image cannot ship: not as a release asset, not as a tarball, not as a bundle file. This is already
enforced rather than merely intended — `usb_host/build-and-deploy.sh` stages the `usb` group *without* it
and says why, and `.gitignore` keeps whole-card dumps and their extracted partition trees out of the repo.
The consequence for anyone meeting an unrecognised firmware release is that the patch has to be **derived
on the operator's own card** — the p1 gate knows one firmware release and refuses every other, and
publishing a prebuilt one is not an available shortcut.

---

## No warranty, and one hardware note

The MIT text above disclaims warranty, and that disclaimer is meant literally here. Two specifics:

- **Imaging a card replaces everything on it, and there is no in-place rollback.** Keep the card
  image you wrote; `provision.sh` exports a backup archive before it
  changes a running unit. Neither writes the boot partition.
- **Recovering a unit that will not boot means reaching the SD card, and that means opening the case.**
  It is feasible and it takes experience; an inexperienced attempt can break the enclosure. Nobody
  associated with this project is responsible for a broken case, a broken card or a bricked unit.

Steelcase and RoomWizard are trademarks of their respective owner. This project is unaffiliated with,
and not endorsed by, Steelcase.
