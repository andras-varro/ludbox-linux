# Steelcase RoomWizard Device Reference

Everything known to be true about the Steelcase RoomWizard as a hardware and software platform:
the silicon, the board, the boot chain, the OS, and the traps. Verified on real units — where
something is inferred rather than measured, it says so.

**This document answers "what is true?".** It does not argue for changes. Open work, bugs and
feature proposals live in [`IMPROVEMENT_PLAN.md`](IMPROVEMENT_PLAN.md); the short must-know set
loaded into every session lives in [`CLAUDE.md`](CLAUDE.md). One fact, one home — if you find
something stated in two places, the other copy is the stale one.

Each subsystem below follows the same shape, so you can skim to the part you need:

| Field | Contains |
|---|---|
| **What's there** | parts, addresses, device nodes |
| **How to drive it** | the path, API or command that works today |
| **Gotchas** | what bites — stated next to the thing, not collected in a warnings chapter |
| **As shipped** | stock Steelcase behaviour, *only* where it explains the present |

**Provenance.** Software facts were read off live units (primarily RW09, `192.168.50.73`), plus
on-device measurements across two further units. The hardware facts here inherit the teardown and the
continuity measurements recorded in [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md), which also holds the photos.

---

## Contents

1. [Read this first](#1-read-this-first)
2. [The board](#2-the-board) — the hardware itself is [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md)
3. [Subsystems](#3-subsystems)
4. [Boot chain and recovery](#4-boot-chain-and-recovery)
5. [Software stack](#5-software-stack)
6. [Building for this device](#6-building-for-this-device)
7. [Kernel policy](#7-kernel-policy)
8. [Hardware policy](#8-hardware-policy) — the board is used as delivered

---

## 1. Read this first

### What this device is

A wall-mounted meeting-room display repurposed as a games/apps platform. TI **OMAP3503** ARM
Cortex-A8 at 600 MHz, 234 MB RAM, 800×480 LCD, projected-capacitive touch, vendor Linux 4.14.52 (our image: 7.3.4, [Kernel policy](#7-kernel-policy)) with
SysVinit, booting from a removable microSD card and powered over Ethernet. **No GPU and no DSP** —
all rendering is software. There is no local app to run: everything is cross-compiled on a host and
deployed over SSH.

### What a boot-path write costs to undo

Every write here is allowed; what differs is the price of getting it wrong. Know it before the write.

1. **`/dev/mtd*`** — the 12 KB NAND redirector in `mtd0` is the only non-SD part of the boot path, and a bad
   one is undone only by JTAG. Dump it (`cat /dev/mtd0`, read-only) before any write; reading is free.
2. **`mlo`, `u-boot.bin`, `u-boot-sd.bin`, `ctrlblock.bin` on p1** — a bad one leaves the unit dark, undone
   by editing p1 in a card reader (measured 2026-10-11: four failed `mlo`s on `.188`, each restored by
   renaming the vendor copy back). Keep the vendor file beside the replacement under a new name.
3. **`uImage-system`** — `bootcmd` is hardcoded to it; stage an experimental kernel under another name and a
   power cycle is a free undo.
4. **A known-good SD image** is the entire recovery story for everything except item 1.
5. **The watchdog**: an app owning the screen for long must keep `/dev/watchdog` fed (60 s) or the device
   hard-resets.

Full detail:
[Boot chain and recovery](#4-boot-chain-and-recovery).

### Physical safety

- **The unit is PoE-powered.** "Unplug it" means pulling the Ethernet cable — there is no other
  power lead and no barrel jack.
- **Up to 57 V sits on the RJ45 (`J3`) magnetics centre taps when powered.** Keep probes out of
  that corner. Everything downstream of the flyback is isolated and safe.
- **Releasing the bezel tears the touch flex if you don't disconnect `J2` first.** The touch glass
  bonds to the bezel; its flex lands on the board. They are tethered with no slack. This has
  already cost one unit its touchscreen.
- The board is 3.3 V logic — **no 5 V TTL adapters**. Note that the `P4` console header is behind a
  MAX3232 and is therefore at **RS-232** levels, not TTL. See [Serial ports](#312-serial-ports).

### How to read a claim in this document

**Every statement here is measured on this hardware unless it carries a tag**, and there are three:
**`[inferred]`** — derived from a datasheet, a driver source or another measurement, but not itself
observed (a good pedigree is not a measurement: two inferences read straight out of the kernel source
were refuted on hardware in one afternoon); **`[unverified]`** — nobody has tried it, no pedigree at all;
**`[n=1]`** — measured once, or on one unit, so the *shape* usually generalises and the digits do not.
⚠️ **Anything needing a test to resolve is an open item in `IMPROVEMENT_PLAN.md`, not a hedge here.** A
tagged claim is one this document is content to carry untested; a hedge is work nobody has filed.

---

## 2. The board

The board as a physical object — the parts inventory with markings, every connector and what it goes
to, the unpopulated `J5`/`J6` XBee socket with its measured pinout, the `P4` RS-232 console and `P3`
JTAG headers, the enclosure and how it comes apart, and the teardown photos placed beside the parts
they show — is [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md).

---

## 3. Subsystems

### 3.1 SoC, memory and storage

**What's there.** TI **OMAP3503 ES3.1.2**, GP (general-purpose, non-secure) silicon — the ARM-only
member of the OMAP34xx family. **No SGX530 GPU, no IVA2 DSP.** The DSS overlay hardware is the only
graphics acceleration that exists on this part.

```
$ cat /sys/devices/soc0/{family,machine,revision,type}
OMAP3 / OMAP3503 / ES3.1.2 / GP
$ dmesg | head -1
OMAP3503 ES3.1.2 (l2cache neon isp)
```

| | |
|---|---|
| CPU | ARM Cortex-A8 (part `0xc08`), 300 MHz base, **600 MHz** with cpufreq scaling active |
| BogoMIPS | 594.73 |
| Features | `half thumb fastmult vfp edsp thumbee neon vfpv3 tls vfpd32` |
| RAM | 239,904 KB (**234 MB**) usable of 256 MB; ~182 MB free in game mode |
| Swap | 258 MB, unused |
| Storage | microSD, 3.7 GB usable (SanDisk "Video Buffer" 4 GB, SDHC, UHS-I, **U3**) |
| NAND | 256 MB, **effectively unused** — see [Boot chain](#4-boot-chain-and-recovery) |

**Gotcha — this is an OMAP3, not an AM335x.** Worth stating because the two get confused and the
addresses differ throughout: GPMC `6e000000`; I2C1/2/3 `48070000`/`48072000`/`48060000`; UART2
`4806c000`; McBSP2 `49022000`; six GPIO banks (AM335x has four); MUSB glue `omap2430`; serial
naming `ttyO*` not `ttyS*`; companion PMIC TWL4030 (AM335x uses TPS65217).

**Gotcha — Cortex-A8 has no hardware integer divide.** This shapes every static build. See
[Building for this device](#6-building-for-this-device).

**The SD card is the entire failure surface**, and therefore the entire recovery story. "Video
Buffer" is SanDisk's OEM high-endurance line (dashcams, surveillance) — a sensible choice for
hardware that gets hard power-cycled, and worth matching when cloning to a larger card.

**Sequential read is ~11.4 MB/s; sequential write is ~0.87 MB/s — a 13× asymmetry, measured on `.188`
2026-08-20 and 2026-08-22** (read: one 3,898,628 B file whole; write: 9.8 MB by `scp`, 4.6 s plus 6.7 s of
`sync` — count the flush or the card reads twice as fast as it is). Read settles whether an asset can be
*streamed* rather than loaded: 44.1 kHz 16-bit mono needs 88.2 KB/s, **0.77 %** of it. ⚠️ **Both are
throughput, not per-read LATENCY** — the half a render loop feels, absorbed by a read-ahead refilled when dry.

### 3.2 Display

**What's there.** Sharp **`LQ070Y3LG4A`** — 7" WVGA TFT, 800×480, LVDS input, LED backlight. The
vendor DTS `compatible = "sharp,lq070y3lg4a"` is the literal part number. Signal path:

```
OMAP3 DSS (24-bit RGB888 DPI)
  -> U16 SN65LVDS83B  (parallel RGB -> LVDS)
    -> 40-pin FFC -> discrete twisted-pair harness
      -> JAE ~30-position connector (only ~14-16 positions wired: 4 data pairs + clock + power)
        -> Sharp T-CON board "K5784TP"
             60153F00B0 timing controller  +  JRC A770 gamma buffer
          -> panel
```

The panel is a **separate, field-replaceable module** and Sharp was still producing it in 2018 — a
cracked screen is a repair, not a write-off.

**How to drive it.** `/dev/fb0`, memory-mapped, double-buffered. Legacy **omapfb + omapdss**:

```
$ cat /proc/fb            -> 0 omapfb / 1 omapfb   (CONFIG_FB_OMAP2_NUM_FBS=2; we only use fb0)
$ ls /dev/dri /sys/class/drm
(neither exists - there is no DRM/KMS on this device at all)
```

Backlight: `/sys/class/leds/backlight/brightness`, 0–100.

**Rotation is VRFB or nothing, and the boot argument is `omap2fb.vrfb=y`.** The module is named `omap2fb`
(`drivers/video/fbdev/omap2/omapfb/Makefile`, `omap2fb-y`), so its parameters are `omap2fb.*`:
`omap2fb.vrfb=y` works, `omapfb.vrfb=y` is silently ignored (measured, `.188`). Without it `fb0/rotate_type`
is 1 (DMA) and **any rotate or mirror underflows the DISPC GFX FIFO, disables the overlay and blacks the panel**
(measured, 32 and 16 bpp). With it `rotate_type` is 2, `line_length` is 8192 at 32 bpp, and
`FBIOPUT_VSCREENINFO` `var.rotate` 0..3 works at 0 and 180 as is; **90 and 270 need `xres`/`yres` swapped
(480×800) in the same PUT** — at 800×480 DSS refuses them ("illegal configuration", measured). Writes cost
about 5–10 % more than plain (`vis_bench`, cached-row upscale 3.65 against 3.4 ms/frame), and a second
framebuffer must be sized for `omap_vrfb_min_phys_size` (frame plus wrap rows) or `OMAPFB_SETUP_MEM` fails
(retro's `fb1`, measured). Which of `var.rotate` 1 and 3 is clockwise on the panel is `[inferred]` from
`omapfb-main.c`'s `FB_ROTATE_*` handling; no panel check yet. The policy is `native_apps/common/rotation.h`.

**Gotcha — bpp is per-app and set at runtime.** `/dev/fb0`'s format is **global mutable state**:
whatever the running app last selected via `FBIOPUT_VSCREENINFO`.

| App | bpp |
|---|---|
| every native app — games, launcher, tools, diagnostics | **32bpp XRGB8888**, pinned via `fb_set_bpp(dev, 32)` before `fb_init()`. `app_launcher` also re-asserts it after every child exits |
| ScummVM, VNC remote session | **16bpp RGB565**, to halve write bandwidth |

`native_apps/common/framebuffer.c` is **bpp-aware**: its primitives dispatch on `bytes_per_pixel`
through `fb_pack565`/`fb_unpack565`/`fb_store`/`fb_load`, so the public API takes RGB888 at either
depth and no depth corrupts the back buffer. `fb_init()` accepts 16 and 32; on any other depth it
forces 32bpp and reports why on stderr. So the reason an app pins the depth is **determinism and
appearance** — 16bpp bands every gradient, and how an app looks must not depend on which app ran
before it — not memory safety.

When screenshotting: `./fbshot.sh <ip> out.png`, or by hand `cat /dev/fb0` then `fb565_to_png.py fb.raw fb.png
--stride <bytes> [--bpp 16]`. **Rows sit at the framebuffer stride, not 800×bpp** (measured 2026-11-30: RW20
omapfb 8192 bytes, Pi 4 3200; both 800×480 32bpp, pan 0,0, single-buffered). A packed 32bpp frame
(1,536,000 bytes) is the size of two 16bpp pages, so a wrong-bpp decode looks size-correct but is garbage. **Run `fbset | grep geometry`
and believe it** rather than inferring the depth from which app you launched: an app killed
mid-session leaves the panel in a mode nothing running asked for. RGB565 read as 32bpp has a
recognisable signature — R == B with a low G, e.g. (64,8,64), (96,16,96).

**Visible area.** The bezel hides **10–15 px on the top and bottom edges only**, and effectively
nothing left or right. Measured on two devices.

Apps never deal with this. `fb_init()` shrinks the drawing surface to the visible rectangle and
`fb_swap()` places it on the panel at the viewport origin, leaving the hidden bands black — so
`fb.width`/`fb.height` and `SCREEN_VISIBLE_*` are the **logical** (fully visible) screen, 800×450 at
the shipped 15/15/0/0 margins. (`SCREEN_SAFE_*` is a *different* rectangle — visible ∩ touchable;
see [§3.3](#33-touch).) Margins come from `/etc/touch_calibration.conf` line 2, default
`FB_BEZEL_*_DEFAULT` = 15/15/0/0 (`native_apps/common/framebuffer.h`), and are set on-device from
**Control Panel → Display → SCREEN EDGES**.

> **The constraint that actually binds interactive layout is digitizer reach, not the bezel** —
> and on this panel the two do not coincide. Touch is not reported in a band at the top and bottom
> of the *logical* surface, so keep interactive targets out of it; decoration can go to the edge.
> The measured figures live in [§3.3 Touch](#33-touch); do not restate them here.

**Panel timings — recovered, and worth preserving.** The device tree contains no timing block; the
timings were compiled into a vendor panel driver whose source does not exist in any tree we have.
omapdss exposes them at runtime, so they were read off a live device before anything could change:

```
$ cat /sys/devices/platform/omapdss/display0/timings
33230770,800/40/88/128,480/9/26/9
```

| Parameter | Value |
|---|---|
| Pixel clock | **33,230,770 Hz** |
| Horizontal | 800 active / 40 front / 88 back / 128 sync → **htotal 1056** |
| Vertical | 480 active / 9 front / 26 back / 9 sync → **vtotal 524** |
| Refresh | 33230770 / (1056 × 524) = **60.05 Hz** |
| Bus format | 24-bit RGB888 DPI (`data-lines = <24>`) |
| Panel GPIOs | pwrdn `gpio1[14]`, lvds `gpio1[15]`, backlight `gpio1[19]` — all active-high |
| Polarity | hsync, vsync **active-low**; DE **active-high**; data driven on the **falling** pixel-clock edge (DISPC `POL_FREQ` IPC=1, DT `pixelclk-active = <0>`): on the rising edge the panel draws red dotted contours and speckle across photo gradients that `/dev/fb0` does not contain — **measured** at the panel, IPC toggled live [n=1 unit]. Sync on the **falling** edge (RF=0); toggling RF changed nothing at the panel. The vendor driver's probe immediates were read as data-on-rising [unverified] |
| Power sequence | enable: DPI on, `msleep(50)`, then pwrdn → lvds → backlight high; disable: all three low, `msleep(100)`, DPI off — **measured** from the vendor `sharp_lq_enable`/`_disable` disassembly |

With these numbers the panel needs no custom driver on any kernel: it reduces to a stock
`panel-dpi` / `panel-simple` node with a `panel-timing {}` block. This was the single hardest
blocker to any future kernel work, and it now lives here rather than only inside a binary on a
2018 SD card.

**DSS overlay planes — three overlays, and the hardware scaler is proven but not used.** ⚠️ **Operator ruling
2026-10-04: low return, so nothing ships on it.** Native apps draw 800×480 into `fb0` and need no scaling;
ScummVM's software nearest-neighbour is sharp and already cheap (below), so the hardware path saves a few
percent of a CPU that is not the limit; and sharp output needs an unbuilt, untested kernel patch. A HUD
plane, colour-key sprites and YUV video go with it. The rest of this section is kept as measured fact. Two overlays scale:

```
$ ls /sys/devices/platform/omapdss/
display0  manager0  manager1  overlay0  overlay1  overlay2

overlay0: name=gfx   enabled=1  manager=lcd  input_size=800,480  output_size=800,480  zorder=0  global_alpha=255
overlay1: name=vid1  enabled=0
overlay2: name=vid2  enabled=0
manager0: lcd  trans_key_enabled=0  alpha_blending_enabled=0
manager1: tv   display=<none>
/dev/video0 = omap_vout (V4L2 output)
```

Each overlay exposes `output_size`, `position`, `zorder`, `global_alpha` and `pre_mult_alpha`;
`input_size` and `screen_width` are **read-only** — both `OVERLAY_ATTR`s pass `NULL` for the store
method (`dss/overlay-sysfs.c:375`) and `overlay_attr_store()` answers `-ENOENT` when there is none
(`:429-430`), so a write *fails* — and they track the bound framebuffer's mode, so input geometry is
set with `fbset -fb /dev/fb1` and never by writing sysfs. ⚠️ **`screen_width` is the SOURCE row stride
in pixels, not a destination width**: it is `line_length / (bits_per_pixel >> 3)`
(`omapfb-main.c:897`, stored into the overlay info at `:909`, shown at `dss/overlay-sysfs.c:126-133`)
and is consumed only as the DMA row stride (`dss/dispc.c:1917-1918,2012,2135`). So `screen_width 320`
under a 320×200 RGB565 `fb1` is **correct and is not a blur cause** — do not go hunting there.

⚠️ **Three overlays enumerate but only TWO framebuffers exist, so `vid2` can never be funded from
userspace.** Measured on `.188` 2026-09-11: `/sys/class/graphics/` holds `fb0` and `fb1` only, against
three `overlay*` directories under `omapdss`, because the running kernel has
`CONFIG_FB_OMAP2_NUM_FBS=2` (`/proc/config.gz`). There is no `fb2` node to bind, so an `overlay2`
plane has no way to get memory and the third plane is out of reach until an image is built with the
value raised — a **config-only** change with no source patch. `vid1` is the only scaling plane
userspace can actually use.

The manager exposes
`trans_key_enabled` (colour keying) and `alpha_blending_enabled`. ⚠️ **`gfx` (`overlay0`) has NO
scaler**, so the input and output sizes are *not* freely independent on the plane the apps use:
`omap3430_dss_overlay_caps[]` omits `OMAP_DSS_OVL_CAP_SCALE` for it (`dss/dss_features.c:341`) and
`dss_ovl_simple_check()` returns `-EINVAL` for any `width != out_width` (`dss/overlay.c:116`). Only
`vid1`/`vid2` scale, and the limits are **per axis and different in each direction — measured in the
vanilla tree**: **downscale 4×**, which is `FEAT_PARAM_DOWNSCALE = {1,4}` (`dss/dss_features.c:436`)
and is downscale-only; **upscale 8×**, refused by `out_width > width * 8` and the matching height test
(`dss/dispc.c:2515` and `:2518`). Two further gates: **maximum single-line width 1024 px**
(`FEAT_PARAM_LINEWIDTH`, `dss/dss_features.c:437`, enforced at `dss/dispc.c:2378` and `:2411-2420`),
and the output must be framed — `pos + out <= res` on each axis or `-EINVAL` (`dss/overlay.c:174-186`).
**[inferred]** a *pure* upscale is the cheapest case for the core-clock gate: `calc_core_clk_34xx()`
returns plain `pclk` unless an axis shrinks (`dss/dispc.c:2259-2272`).

**Measured on `.188`: `vid1` upscaling 400×240 → 800×480 full-screen, over the app, with no reboot,
no boot parameter and no kernel work.** `fb1` is the second framebuffer
(`CONFIG_FB_OMAP2_NUM_FBS=2`, see above) and is *already* bound to `overlay1` — a 1:1 default at probe
(`omapfb-main.c:1924`), readable as `/sys/class/graphics/fb1/overlays`. The one thing missing is
memory: **omapfb allocates vram for `fb0` only** (`omapfb-main.c:1551`), so `fb1` starts `size=0`, and
an overlay whose `paddr` is 0 is refused (`dss/dispc.c:2620`) or disabled again on the next apply
(`omapfb-main.c:958`). The whole recipe is four writes, in this order because a bad geometry is
rejected at write time: `echo 384000 > /sys/class/graphics/fb1/size` (allocates from the existing
`vram=12M` pool — `fb0` holds 1,536,000 of it, so most is free), `fbset -fb /dev/fb1 -g 400 240 400
240 32`, `output_size`, then `enabled=1`. Undo is `enabled=0` then `size=0`. `zorder` is **not
writable** on this SoC and does not need to be: the fixed order is GFX < VID1 < VID2, so `vid1`
composites above the app with `alpha_blending_enabled=0`.

⚠️ **`fb1/size` and `overlay1/enabled` both reading `0` is the IDLE state, not a capability limit.**
Measured on `.188` 2026-09-11, with `omap_vout: failed to allocate DMA Channel for video-1` in that boot's
log: funding `fb1` from sysfs worked (128000 written for 320×200 RGB565, **131072 read back** — page
rounding), `enabled` read `1`, the upscale was **visible on the panel**. That error is a V4L2 failure and
bears only on `/dev/video0`.

**⚠️ A scaled overlay is ALWAYS filtered — there is no nearest-neighbour path and no filter-off bit.**
Measured in the vanilla tree. `dispc_ovl_setup_common()` calls `dispc_ovl_set_scaling()` for any plane
carrying `OMAP_DSS_OVL_CAP_SCALE` (`dss/dispc.c:2771-2775`); that function (`dss/dispc.c:1720-1734`)
unconditionally reaches `dispc_ovl_set_scale_param()` (`dss/dispc.c:1597-1599`), which writes all
**8 FIR phases** into the coefficient registers (`dss/dispc.c:654-697`). The only hardware bypass is
the `RESIZEENABLE` attribute bit, and it is set purely on size *inequality*
(`dss/dispc.c:1603-1605`) — so the moment input ≠ output the FIR is in the path, and nothing can ask
for point sampling.

**Which coefficients you get is decided by the scale ratio alone.** `fir_hinc = 1024 * orig_width /
out_width` (`dss/dispc.c:1490-1491`), and `dispc_ovl_get_scale_coef()` buckets on `inc / 128`
(`dss/dispc_coefs.c:289-325`, bucket select at `:320`). Horizontal is hardcoded to the **5-tap** table
(`dss/dispc.c:661` passes `true`); vertical is **3-tap** for any upscale, because
`*five_taps = in_height > out_height` (`dss/dispc.c:2354`) is false whenever the output is taller.

⚠️ **Above 2× upscale the driver DELIBERATELY picks a softer kernel, and says so** — the comment is at
`dss/dispc_coefs.c:310-314`: above 2× the M8 tables show "blockiness and outlines around the image", so
M11/M16/M19 are substituted to hide it. A 320 → 800 upscale gives `fir_hinc` 409, bucket 3, hence
`coef5_M11` phase 0 `{-5,23,92,23,-5}` (`dss/dispc_coefs.c:190-199`) and `coef3_M11` phase 0
`{0,14,100,14,0}` (`:58-67`). Neither is an identity kernel, so **pixel-art text is smeared at exactly
the ratio a 320×200 engine wants.**

**Exact 2× is the sharpest ratio reachable, and it rings.** `inc = 512` lands in bucket 4, which is
`coef5_M8` / `coef3_M8`, and phase 0 of both is the identity `{0,0,128,0,0}`
(`dss/dispc_coefs.c:26,158`). **[inferred]** at exactly 2× the FIR accumulator alternates phase 0 and
phase 4, so half the output pixels pass through untouched — that step is register arithmetic beyond
what the source states, while the coefficient values themselves are measured. But horizontal phase 4 is
`{0,-14,78,78,-14}` — **negative lobes, i.e. a sharpening kernel that overshoots at a high-contrast
edge** — where vertical phase 4 is a clean `{0,64,64,0,0}`. So the other half of the columns ring.

**None of it is tunable from userspace at any ratio.** All 24 tables are file-scope `static const`
(`dss/dispc_coefs.c:25-287`), the sole selector is `dispc_ovl_get_scale_coef()`, and it is called only
from `dss/dispc.c:661-662`. The overlay's whole sysfs attribute set is listed at
`dss/overlay-sysfs.c:372-403` — the writable members are the ones named above — and contains nothing
coefficient-related. ⚠️ **No sysfs attribute and no ioctl in this tree reaches the filter**: the only
choice a caller has is the ratio. ⚠️ **And a kernel *module* cannot reach the tables either** — measured
on `.188` from `/proc/config.gz`, `CONFIG_FB_OMAP2_DSS=y` and `CONFIG_FB_OMAP2=y` are **built in**, no
DSS module is loaded and no `omapfb`/`omapdss` module file exists under `/lib/modules`. Changing a
coefficient table means a full image, which inherits the standing rebuild blocker in
[Kernel policy](#7-kernel-policy).

⚠️ **A framebuffer screenshot cannot see an overlay.** `cat /dev/fb0` returns the gfx plane's own
memory, not the composited panel — so overlay work is the one screen check in this repo that no
`fb565_to_png.py` decode can perform, and it is verified by looking at the display.

**Userspace hardware upscale: measured cheap, and rejected on image quality.** ⚠️ **Software
nearest-neighbour stays the ScummVM path; no hardware configuration wins on pixel-art text from
userspace at either reachable ratio, and none is selectable.** *Cost, measured on `.188`, 200 frames each:*
rendering the same scene into a 400×240 surface on `vid1` costs **5,510 µs CPU per frame against 26,075 µs
at 800×480 on `fb0`**, and enabling the overlay costs nothing measurable; a funded 800×480 `fb1` as device
control came within 0.4 % of `fb0`, so the win is the pixel count and not the node.
The scene was fractions of the surface and printed its own pixel count; two runs whose counts are not in the
ratio of their areas are not an A/B.
Against that, ScummVM's NEON nearest-neighbour resample spends 6.4–12.9 ms of a 33 ms frame where the
hardware path spends 0.1–0.2 ms, but *Full Throttle* plays at 12–13 % CPU, so nothing is short. *Quality,
operator at the panel, `.188`:* a 320×200 → 800×480 hardware arm is blurry and the blur **followed the
hardware arm when the two halves were exchanged**, so viewing angle is excluded; on a real *King's Quest II*
frame the hardware arm was *"very bad"*, its text *"barely readable"*, the software arm *"very sharp"* —
a SCUMM dialogue box is a 1-px-stroke bitmap font, the worst case for any filter. Exact 2× (`output_size`
`640,400`, `position` `80,40`, poked live while `vid1` held the plane) was *not* an improvement: ringing
from the phase-4 negative lobes above, on a picture smaller than the 672×420 ScummVM produces itself. A
nearest-neighbour hardware path would need an unbuilt, untested kernel patch (the **[inferred]**
all-identity 8-phase table in `dss/dispc_coefs.c`; it would also need `NUM_FBS=3` for a third plane). The A/B drew a soft, a hard and a split arm with a `--swap` viewing-angle control and a
real frame by PPM; `fb_to_game_ppm.py` inverts the software upscale off an `fb0` grab. The `vid1` state before any
funding is `enabled=0`, `fb1/size` 0, and `overlay1` has no `trans_key*` attribute of its own.

`/dev/video0` (`omap_vout`, V4L2 output, YUV with hardware colour-space conversion) is untried and **not needed: the CPU decodes
video in software** — MPEG-1 326×240 + MP2 mono (pl_mpeg), YUV→RGB565 at 2× into mmapped `fb0`, paced at 23.976 fps: **48 % CPU,
3 late of 1439 frames** (32bpp 50 %, 0 late), measured on `.115` 2026-10-23; video 8.6, MP2 8.1 ms/frame on `.73`.

> ⚠️ This is a **legacy omapdss sysfs** interface. It does not exist under `omapdrm`. Anything
> built on it is cheap today and would need rewriting as DRM atomic plane programming after a
> **mainline** `omapdrm` port (neither 4.14.52 nor our 7.3.4 image uses it) — see [Kernel policy](#7-kernel-policy).

**As shipped.** X11/Xorg (`Xorg -br -nolisten tcp -nocursor -pn -dpms vt8 :0`, started by
`/etc/init.d/x11`) hosting a WebKit browser. All removed in game mode; apps render straight to the
framebuffer.

### 3.3 Touch

**What's there.** A **projected-capacitive** panel on I2C bus 2 at address `0x03`. The controller
silicon is a **Cypress `CY8CTMG120-56LTXI`** — a PSoC **TrueTouch Multi-Touch Gesture** chip, `IC1`
on an orange flex marked `EDT REV.A 40-0016-2` (56-QFN, date code `1043`).

> **"Panjit" is the touch-module vendor, not the chip vendor**, despite the kernel driver being
> called `panjit_ts`. This matters: the CY8CTMG120's I2C register map is published Cypress
> documentation, so reaching the controller directly is *implementing a documented protocol*, not
> reverse-engineering an unknown one.

**How to drive it.** evdev at `/dev/input/touchscreen0` (also `/dev/input/event0`); the vendor's driver
is `panjit_ts`, ours is `kernel/drivers/cy8ctmg120_ts/`. DT node `tsc_panjit@03`: reg `0x03`, IRQ
`gpio1[23]` (the DT cell says falling; the vendor driver requests **level-low**), reset `gpio1[16]`
active-high. The symlink comes from the device's `/etc/udev/rules.d/local.rules`, keyed on
`ENV{ID_INPUT_TOUCHSCREEN}=="1"` — udev's classification, not the driver name.

**The controller needs a host handshake, and the vendor driver is the only record of it.** Read from
the vendor kernel's disassembly (probe `@c05e8e10`, work fn `poscheck` `@c05e8b48`): pulse reset high
~10–20 ms, release, wait 100 ms; `reg0=0x00`; write `reg1=0x00` until it reads 0 (10 tries); request
the IRQ `IRQF_TRIGGER_LOW`; `reg0=0x08`. The ISR masks the IRQ and queues work that polls every 10 ms
while a finger is down, writing `reg1=0x00` after **every** read (`X2`/`Y2` are read at count 2 and
discarded); on lift `reg0=0x08`, `reg1=0x00`, release, IRQ re-enabled. **Measured on our image**
(2026-09-23, `.188`): with nothing bound the part NAKs (reset held); released it reads `08 81 00 ff…`;
without the per-read ack it reports one touch then stalls in ~2.7 s cycles of all-zero bursts with
`reg1` back at `0x81`; `cy8ctmg110_ts.c`'s `0x10` to `reg0` wedges it until reset. With the handshake,
level IRQs track touch and I2C errors stay at zero.

**Gotcha — capture coordinates BEFORE the press event.** The event order is:

```
ABS_X  ->  ABS_Y  ->  BTN_TOUCH  ->  SYN_REPORT
```

Read the coordinates on `ABS_X`/`ABS_Y` and latch them; if you wait for `BTN_TOUCH` you get stale
values. Reference implementation: `native_apps/common/touch_input.c`.

**Coordinate model — two independent stages.** A raw reading becomes an app coordinate in two
steps, each owned by a different concern and configured on its own line of the config file:

| Stage | Maps | Owner | Config |
|---|---|---|---|
| 1. Calibration | raw digitiser → **panel** pixel | `scale_coordinates()` in `touch_input.c` | line 1 |
| 2. Bezel viewport | panel pixel → **logical** pixel | the same function, from the framebuffer globals | line 2 |

Stage 1 is per-axis **piecewise linear** over the whole 800×480 panel, bezel included: three
segments joined at two knots fixed at panel `dim/4` and `3*dim/4`. Raw is 12-bit (0–4095), and four
raw values per axis define the curve — the readings at panel `0`, `dim/4`, `3*dim/4` and `dim-1`:

```text
raw_min .. knot_lo   ->  panel       0 .. dim/4       outer segment
knot_lo .. knot_hi   ->  panel   dim/4 .. 3*dim/4     fitted interior
knot_hi .. raw_max   ->  panel 3*dim/4 .. dim-1       outer segment
```

`touch_map_axis_panel()` is the single implementation; a linear map is the `knot_lo == knot_hi == 0`
sentinel. There is **no affine transform, no rotation, no shear and no bilinear corner
correction** — each axis remains an independent monotone 1-D curve.

**Why the format has three segments — and why the curve is currently a straight line.** The model
consistent with every measurement is **linear across the panel, hard-clipped at raw 0 and 4095**. The
clipping starts *inside* the panel: on Y, raw 4095 is first emitted around panel 450 and raw 0 around
panel 30 (see **Reach** below). A single line fitted to the interior therefore extrapolates outside
the emittable range — the reference capture's Y fit is `-279..4382` against a hardware range of
`0..4095` — and **that overshoot is the correct answer, not an error.** With the endpoints stored
unclamped, the three-segment curve reduces to exactly that line; the host regression asserts *zero*
deviation.

The format is kept anyway for one practical reason: changing line 1's field count is the single edit
that silently breaks a component linking a stale `touch_input.o` (the old 4-number `sscanf` returns 4
on an 8-number line and accepts it as a legacy config). Three segments also leave room to model a
genuinely non-linear panel if one ever turns up.

> ⚠️ **Outer-band slope compression is NOT established, and nothing may be built on it.** One run's
> per-segment slopes suggested a ~12 % steeper interior; residuals against the interior line are
> **±80 raw** (≈±8 px of finger placement) with no consistent sign, which over ~100 px baselines accounts
> for ±8 % of slope on its own. One run cannot distinguish 12 % from noise. Settling it needs `touch_raw`'s
> `TARGETS` mode repeated — three or more runs on one panel, compared *across* runs, not within one.

Stage 2 subtracts the viewport origin (`screen_view_x`/`screen_view_y`), which is exactly the
offset `fb_swap()` draws at. A touch on the bezel therefore clamps to the nearest logical edge, and
drawing and touch always share one coordinate system.

Keep the stages apart: calibration must be fitted against **panel** coordinates. Fitting it against
logical coordinates bakes the bezel into line 1, and stage 2 then subtracts it a second time.

**`/etc/touch_calibration.conf`**, loaded automatically by `touch_init()` and `fb_init()`:

- Line 1: `x0 x_knot_lo x_knot_hi x1  y0 y_knot_lo y_knot_hi y1` — the raw→panel curve, per axis the
  raw readings at panel `0`, `dim/4`, `3*dim/4`, `dim-1`. Endpoints may legitimately fall outside
  `0..4095`; that is the measurement.
  A legacy **4-number** line (`min_x max_x min_y max_y`) is still accepted and migrated on load:
  the knots go onto the line it described and the endpoints are left exactly where that line puts
  them, so the legacy mapping is reproduced rather than "improved". A legacy file carries no edge
  measurement, so there is no basis for moving its endpoints — if it described a map with a dead band,
  the migration keeps the dead band and `TOUCHABLE:` reports it. The migration is logged.
- Line 2: `bezel top bottom left right` — panel pixels hidden by the bezel. Omit the line to get the
  compiled defaults (15/15/0/0).
- Line 3 (optional, keyword-tagged): `reach x_lo x_hi y_lo y_hi` — the raw values the **physical**
  edges actually emit, from the wizard's `REACH` sweep. Absent means "assume the `EVIOCGABS` limits",
  which yields a zero inset. Tagged and trailing on purpose: an old parser reads lines 1–2
  positionally and ignores what it does not recognise, so the file stayed back-compatible.

**Control Panel → Input → CALIBRATE** (and Display → SCREEN EDGES) owns both lines, through **one wizard** — `touch_wizard_run()` in
`native_apps/control_panel/touch_wizard.c`. Everything it does runs with the bezel zeroed
(`fb_set_bezel(fb,0,0,0,0)`) on the full 800×480 panel, so a drawn pixel *is* a panel pixel and both
lines are measured against the same premise:

| Step | Measures | How |
|---|---|---|
| `TAP` | line 1 | 11 targets × 3 taps, median; least-squares per axis from **interior targets only** |
| `CHECK` | — | the derived curve, per-axis dead-band verdict, edge-probe residuals; ACCEPT / REDO / RESET |
| `EDGES` | line 2 | numbered 2 px ladders at each panel edge; raise each margin until its line clears the plastic |
| `REACH` | line 3 | slide a finger along each of the four edges; 16 coverage cells per edge, all four live at once. An unswept edge falls back to the hardware limit; a *completed* sweep that fell short widens the reported band |
| `REPORT` | — | visible rectangle vs touch-safe rectangle and the per-side inset in px, with the reminder that the band is still drawable. Amber on **magnitude** (`DISP_INSET_SUSPECT`, 24 px), not on "non-zero" |
| `CONFIRM` | — | goes live on the new mapping with a 20 s countdown; reverts unless you press KEEP |

`CALIBRATE` runs the whole thing, Display's `SCREEN EDGES` jumps to the `EDGES` step for a margins-only
tweak, and `RESET` restores the hardware `EVIOCGABS` range and the default margins. ⚠️ **Nothing is
written until CONFIRM, and the wizard hit-tests its own buttons through the *entry* calibration until
then** — so a bad fit can never leave you unable to press the button that rejects it.
`touch_calib_backup()` copies the old file to `.bakN` first.

> **One flow and one fit, deliberately.** This was two flows plus a third copy of the same defective fit
> in a standalone `unified_calibrate`, and they disagreed. ⚠️ **An edge adjuster that draws its reference
> frame on the *logical* edge is measuring the bezel through the bezel**, and a crosshair inset only
> 40 px sits inside the band where raw compresses, so its fit comes out shallow.

**One implementation of the fit, in `native_apps/common/touch_calib.c`** — the target set, the per-axis
interior masks (≥100 px from each end on X, ≥80 px on Y), the least-squares, the unclamped endpoints, the
per-axis dead-band verdict, the reach→inset calculation, the edge-sweep accumulator, the sanity gate and
the `.bakN` backup. Both the wizard and `touch_raw` link it, so the diagnostic validates the very code
the wizard calibrates with. ⚠️ **The fitted endpoints must never be clamped into `0..4095`** — a correct
fit on this panel legitimately extrapolates outside it, and the clamp that used to do it asserted raw
4095 is emitted at panel 479 when it is emitted at panel ~450, running the reported position **ahead of
the finger by up to +19 px across the bottom quarter**. The library rules, the deleted legacy-migration
clamp and the sanity gate's actual criterion are `native_apps/CLAUDE.md` → *Touch model*.

**`touch_raw`** (`native_apps/tests/touch_raw.c`, deployed to `/opt/games/`, hidden from the
launcher; reachable from Control Panel → Input → `DIAGNOSTIC`) is the diagnostic that settled
reach, and the only tool that shows the panel with **no calibration and no bezel**: it resets the raw
range to the `EVIOCGABS` values and calls `fb_set_bezel(fb,0,0,0,0)`, so the dot is
`raw × 799 / 4095`. It logs to `/tmp/touch_raw.tsv` with a monotonic millisecond column and can write
the interior fit to line 1 after a `.bakN` backup. Four modes, and the split between the middle two is
the whole point:

| Mode | Question it answers | Method |
|---|---|---|
| `LIVE` | free tracking | crosshair, trail, session extremes, pin flag when raw sticks at a hardware limit |
| `SWEEP` | *what raw does the physical edge emit?* | slide a finger along each edge; per-bucket extreme along the edge, so a corner reading differently from the middle shows up instead of averaging away |
| `INSET` | *where does raw first reach that value?* | tap a bar walked inward from each edge at 0/10/20/35/55 px; the answer localises where the flat band starts |
| `TARGETS` | the interior line | 11 targets × 3 taps, then a hard press on each bezel; fits interior-only vs all-points and reports what each predicts at the edges, per axis |

⚠️ **Only `INSET` decides the curve.** `SWEEP` alone cannot: a finger sliding along an edge yields no
position information, so it reads identically whether clipping begins at the edge or 30 px inside it,
and conflating the two questions kept the endpoint bug alive across three sessions. Nor may a slope come
from two adjacent `INSET` bars — that rule and its numbers are `native_apps/CLAUDE.md` → *Touch model*.

**ScummVM and `vnc_client` each link their own copy of `touch_input.o`** — rebuild and redeploy both
after changing that file or its touch silently goes stale (see *Reach* below for how silently).

Accuracy: ~3 px at centre, 14–27 px error at the corners before calibration.

**Reach at the border — every edge drives raw to its limit, but not at the edge.** Settled on
2026-08-01 with `touch_raw`'s `SWEEP` and `INSET` modes, with the calibration and bezel zeroed so a
drawn pixel is a panel pixel. Raw capture:
[`touch_raw-2026-08-01-rw09.tsv`](touch_raw-2026-08-01-rw09.tsv), 16:53.

> **Every number below is the reference capture, not the live calibration of any unit** — the fit is
> re-run per unit and per wizard run (see *Provenance* at the end of this section for what RW09 carries).
> What generalises is the *shape*: linear interior, a saturated band inside each Y edge, a much smaller
> one on X. Not the digits. The host regression replays this capture's medians rather than reading a
> device, which is what makes it a regression and not a snapshot.

`SWEEP` first: **all 16 buckets on all four edges** drive raw to `0`/`4095`, uniformly, with no
corner-vs-middle variation. So the electrode array is not short.

`INSET` then asks where that limit is *first* reached, and this is the part a bezel press cannot see:

| Axis end | raw limit first emitted at panel | panel extent | flat (saturated) band |
|---|---|---|---|
| X left | ~0–12 | 0 | ~0–12 px |
| X right | ~790–799 | 799 | ~0–9 px |
| **Y top** | **~30** | 0 | **~30 px** |
| **Y bottom** | **~450** | 479 | **~29 px** |

Confirmed independently: the 11-target interior fit (`X 10..4076`, `Y -296..4376`), which never sees
an edge sample, predicts a bezel press landing at panel **30 / 450** — the same numbers from a
different method. Whether the cause is a short electrode array or controller clipping is not
distinguished by this data and does not matter for calibration. (Two fits of that panel are quoted in
this section — the one above and `X 17..4084 / Y -279..4382`, which the host regression replays. They
differ by ≤7 raw, an order below the ±80 raw tap residual.)

**Consequence: drawable ≠ pressable, and a dead band is a fact about this panel rather than a bug.** The
band at each end of Y is visible and fully drawable but cannot be pressed, so two rectangles exist —
`SCREEN_VISIBLE_*` (the full logical screen) and `SCREEN_SAFE_*` (visible ∩ touchable). On the reference
capture at bezel T=11 B=14 the inset is **~17 px top / ~16 px bottom** with X ≈ 0; RW09's live
calibration gives 19/16 **and ~6 px on each side of X** (see *Provenance*). **X's band is much smaller
than Y's and can be zero, but a non-zero X inset is not a fault** — it arises by exactly the same
mechanism as Y, from fitted X endpoints falling outside `0..4095`. Treat every one of these numbers as
per-unit and per-calibration.

The inset is **measured at runtime, never hardcoded** — the four raw edge extremes are pushed through the
production mapping, so it is correct in portrait and under any bezel and is `0` until an edge sweep has
been recorded. Read it from Control Panel → Display → `TOUCHABLE:`, the wizard's `REPORT` screen, or the
display test's `SAFE AREA` page (red rect = visible, green = touchable). Which rectangle a call site
wants, the cap on the inset and the drawing policy are `native_apps/CLAUDE.md` → *Screen edges*.

**The mapping lives in the config file, so deploying code never fixes a bad stored curve.** Line 1 of
`/etc/touch_calibration.conf` is what `touch_init()` uses; a unit whose line 1 was written by older
code keeps that behaviour, symptom intact, across any number of correct deploys until the wizard is
re-run. Corollary for handovers: "the fix is deployed" and "the device behaves correctly" are separate
claims.

**Provenance — what a live unit carries.** The figures above are the 16:53 diagnostic run; RW09's stored
config is a *different* fit of the same panel, from the wizard run that was kept at 18:50 the same day:

```text
line 1  -33 1007 3087 4122   -296 875 3217 4379
line 2  11 14 0 0
line 3  reach 0 4095 0 4095    -> published inset: X 6..793  Y 19..438  of 800x455
```

`reach 0 4095 0 4095` means the sweep found the hardware limits on all four edges — the "assume the
hardware limit" case, contributing *nothing* — so this unit's entire published inset comes from the fit's
endpoint overshoot (`-33`/`4122` on X, `-296`/`4379` on Y against a `0..4095` hardware range), which is
the model working as designed. ⚠️ **The inset and the ~30/29 px flat band are therefore not the same
measurement and must not be reconciled:** the inset is *logical rows the current curve cannot address*,
the flat band is *panel pixels over which the sensor's reading is saturated*, measured by `INSET` with no
calibration in the path. Both are true at once, of different things. No `touch_raw` capture exists for
the 18:50 calibration — the wizard writes the config, only the diagnostic writes `/tmp/touch_raw.tsv`.

⚠️ **A bezel press cannot locate where clipping starts** — raw hits `4095` whether that is panel 479 or
panel 450 — and nothing inferred *through* a calibration can measure that calibration. Every dead-band
figure this document carried before `touch_raw`'s `INSET` mode existed was wrong for one of those two
reasons, twice in *opposite* directions (a "~11 mm shorter electrode array" computed by mapping bezel
presses through the fit under test; then "every visible pixel is touchable, so a dead band is a bug",
whose clamp made the bottom edge measurably worse). **Design the measurement to answer one question and
state what it cannot answer.**

Two secondary effects, measured at the same time:

- **Finger-centroid scatter is real, and it shifts the intercept rather than the slope.** Nine hard
  presses on the top bezel returned raw `22, 76, 105, 111, 93, 79, 90, 118, 47` — pressing flat near the
  saturation zone gives a tall contact patch whose centroid is pushed inward, and it scatters widely.
  Prefer target taps for anything quantitative; use a bezel press only for the yes/no question "does raw
  reach its limit here?".
- **A stale binary misparses the config instead of failing.** A `vnc_client` built before the 8-number
  line 1 read `0 1020 3074 4095  0 874 3215 4095` as `X [0..1020] Y [3074..4095]`, confining touch to the
  left quarter and the bottom strip — presenting as "touch is broken in vnc_client" rather than as a
  version mismatch. ⚠️ **The discriminator is `(piecewise)` in the binary's `Calibration loaded from:`
  line**, which only 8-number-aware code prints. It is *not* the presence of
  `Touch raw range set (linear):` — that string is live in `touch_set_raw_range()`, the `EVIOCGABS`/RESET
  path, and a current binary prints it whenever the hardware range is set.

Every touch measurement in this section is **`[n=1]`** — the digits are RW09's. Touch itself is
confirmed working on two or more units; no second panel has been *swept* and recorded.

**Two points are a bounding box, not two fingers — measured 2026-09-23/24 on `.188`.** Point 1 is (min X, min
Y), point 2 (max X, max Y): the diagonal is lost, `X2` is the marker below in every two-finger frame, and `Y2`
can hold one stale in-range value for 2 s while both fingers move. **The fingers survive in the profiles — one
delta byte per electrode, 27 columns at `0x13..0x2d` and 15 rows at `0x2e..0x3c`** (self-capacitance; X ≈
156.5·col, Y ≈ 288.7·row, rms 64/110 raw over 1748 one-finger frames): two peaks per axis. A firm thumb peaks
~2× a light fingertip on **both** axes, which pairs them; equal fingers carry no pairing. Burst and profiles
each rewrite every **60 ms, 30 ms out of phase** `[n=1]`. The vendor `panjit_ts` reports only `ABS_X`/`ABS_Y`/
`BTN_TOUCH`; on the vendor kernel the chip is reachable only via `/dev/i2c-2`, no `unbind` ([Kernel policy](#7-kernel-policy)).

**A nine-byte burst from register 3 at address `0x03` is the entire protocol**, read against a live
finger on 2026-09-21: `X1` at bytes 3–4, `Y1` at 5–6, `X2` at 7–8, `Y2` at 9–10 and the finger count at
11, every coordinate **big-endian 16-bit**. That is byte-for-byte the map in
`drivers/input/touchscreen/cy8ctmg110_ts.c:41-50`, so the 110→120 delta is closed — same family, same
map. The count reads **0, 1 and 2**. Two corrections to that driver, both measured here:
**coordinates are 12-bit `0..4095`, not its hardcoded `759x465`** (observed `X1` 272..3832, `Y1`
4..4081, `Y2` max 4090); and ⚠️ **`X2 = 0x408E` exactly is an "unresolved" marker, not a coordinate** —
masked it becomes 142, a dot on the left. After a two-finger touch ends, **every later one reads it until the
chip is reset**; single touches do not cause it; near the right edge it can persist a whole touch. **Quiescent, registers 0..12 read
`08 00 00 ff ff ff ff ff ff ff ff 00 00`**: coordinates park at `0xffff` and the count at 0, identically
on both units — so "no finger" is distinguishable from a failed read with no previous sample to compare
against, which is what lets a reader of this map validate itself.

**`ABS_PRESSURE` carries no measurement.** The vendor driver declares it `0..255` (`capabilities/abs =
1000003` → bits 0, 1, 24) and reports a constant 255 while down and 0 on release — read from disassembly.
`touch_input.c` discards it.

**As shipped.** The stock stack used `xinput_calibrator` and `/etc/pointercal.xinput`. Both belong
to the removed X11 stack and are **not** used by anything current.

### 3.4 Audio

**What's there.** TWL4030 (`U14` TPS65930) HiFi codec driving a **single** metal-can speaker
(`SPKR1`, ~20 mm) through the HandsfreeL/R class-D bridge.

**There is no microphone, no 3.5 mm jack, and no jack footprint.** Confirmed by teardown. The
codec registers a capture PCM and exposes 62 mixer controls including `Analog Left Main Mic`,
`Analog Left Headset Mic`, `AUXL/AUXR`, `TX1`, `TX2` and digital loopback — and the stereo
`Headset` output path is distinct from the `PreDriv` path that drives the speaker. **All of it goes
nowhere.** Mono, one small speaker, is a hardware fact and not a driver limitation.

**How to drive it.** ALSA card `rw20`, `hw:0,0` (`twl4030-hifi` ↔ `49022000.mcbsp`). OSS shim at
`/dev/dsp`, `/dev/audio`, `/dev/mixer`. **GPIO12 must be HIGH to unmute the amplifier; on 7.3.4 a gpio-hog in `kernel/dts/rw20.dts` holds it from boot (the sysfs export of 12 fails: global gpio base 512).**

```
DAC1 (app rate -> 48000 SRC) -> HandsfreeL Mux (AudioL1) -> HandsfreeL Switch -\
                              -> HandsfreeR Mux (AudioR1) -> HandsfreeR Switch --> SPKR1
```

| Control | Range | Use |
|---|---|---|
| `DAC1 Digital Fine Playback Volume` | 0..63 | 63 |
| `DAC1 Digital Coarse Playback Volume` | 0..2 | 0 (0 dB) |
| `PreDriv Playback Volume` | 0..3 | 0 = mute, 3 = +6 dB |

Boot setup is `device-files/audio-enable` (→ `rc5.d/S29audio-enable`): the Handsfree
controls above, **and the Predrive path** — `PreDriv Playback Volume` 3, the `PredriveL/R Mixer`
inputs on, `DAC2` analog 4 / coarse 2. ⚠️ **Without the Predrive settings the speaker is silent, and the
codec boots with them muted** — measured on `.188` 2026-10-11: a card with an empty `/var/lib/alsa/`
played nothing under either bootloader; loading a playing card's mixer state, then the script alone,
each restored sound by ear. ⚠️ **Our root filesystem restores no mixer state** — it has no
`alsa-state` init script (measured, `/etc/init.d` on `.188`), so `asound.state` is read only by a
manual `alsactl restore`, and every setting the speaker needs must be in `audio-enable`.

Native rate is 48000 Hz; `plughw` and the OSS shim both sample-rate-convert automatically. ScummVM runs 22050 Hz
(`[inferred]` halves OPL synthesis cost — arithmetic, never measured), native games 44100 Hz.

⚠️ **A native ALSA client works through the device's own dynamic `libasound`, on both cards.** Kernel:
`CONFIG_SND`, `SND_PCM`, `SND_SOC`, `SND_OMAP_SOC`, `SND_OMAP_SOC_MCBSP`, `SND_SOC_TWL4030` all `=y`
(`usb_host/device_config:2711`, `:2713`, `:2757`, `:2778-2779`, `:2855`); OSS is `SND_PCM_OSS` emulation
(`:2718-2720`) over the same cards. Userspace ships `libasound.so.2.0.0` (**alsa-lib 1.2.1.2**), `aplay`,
`amixer`, `alsactl`, 238 files under `/usr/share/alsa` — which **`libasound` itself needs**: every
`snd_pcm_open` loads `alsa.conf`, and `plughw`/`plug` are defined only there [inferred from alsa-lib] — but no headers — a same-version alsa-lib build
supplies them (§6.3); git tag `static-only-last` is the last commit before that dynamic build. Measured 2026-09-27 on our kernel: a soft-float client played on `plughw:0,0` and
`plughw:1,0`. **Native apps and ScummVM are such clients, and ALSA is their only output** — `audio_out.c`
opens `plughw:N,0` for `/dev/dspN`; on `.188` 2026-09-28 native apps and ScummVM held `/dev/snd/pcmC1D0p`, and ScummVM's 22050 Hz
1 ch request was granted 1 ch, so `plughw` converts. Dynamic, not raw ioctls: `bluez-alsa` is a plugin.

- ⚠️ **`CONFIG_SND_SEQUENCER` is not set** (`:2731`), so ScummVM's `--enable-alsa` is a trap: it is
  MIDI/sequencer support, not PCM output. PCM is hand-written, which is why `oss-mixer.cpp` exists.
- ⚠️ **After a USB audio card is removed, `snd_pcm_avail_update()` lies and `snd_pcm_avail()` tells the
  truth.** Measured 2026-10-01 on `.188` (alsa-lib 1.2.x, ARM, no mmap'd status page, so every query is
  `SYNC_PTR`): `avail_update` returned a frozen positive count with no error for the 25 s watched, while
  `avail` returned `-ENODEV` at once and `snd_pcm_writei` `-EBADFD`. On a healthy stream `avail_update`
  also lags `avail` by up to ~1.8k frames (under one period). `native_apps/common/audio_out.c`
  `alsa_space()` therefore asks `snd_pcm_avail`; a stream that only polls `avail_update` never notices a
  second unplug. Host regression: `native_apps/tests/audio_alsa_lost_test.c` over a stub ALSA header.

**What `hw:0,0` actually grants — measured on `.188`, 2026-08-14**, with
`native_apps/tests/alsa_probe.sh`. That probe needs nothing cross-compiled: the vendor's `aplay`
has `--dump-hw-params`, which is the same `SNDRV_PCM_IOCTL_HW_REFINE` any client calls.

| Parameter | Range | Consequence |
|---|---|---|
| `CHANNELS` | **2, exactly** | ⚠️ stereo-only, see below |
| `RATE` | `[8000 96000]`, continuous | 8000/11025/22050/32000/44100/48000/96000 all granted **exactly** (`exact rate 22050 (22050/1)`), so no userspace resampling is ever needed |
| `FORMAT` | `S16_LE`, `S32_LE` | `S16_LE`, as today |
| `PERIOD_SIZE` | `[4 16384]` frames | ⚠️ the shim always takes 2048, see gotcha 1 |
| `BUFFER_SIZE` | `[640 32768]` frames | 13 ms … 683 ms at 48000 |
| `PERIODS` | `[2 255]` | |
| `ACCESS` | `MMAP_INTERLEAVED`, `RW_INTERLEAVED` | a plain `write()` loop is fine; no mmap needed |

⚠️ **`hw:0,0` is stereo-only. The hardware is mono; the interface is not.** `CHANNELS: 2` is a point,
not a range, and `aplay -c 1` is **refused at every one of seven rates**. **The speaker sums L and R —
measured, see below** — so mono remains the right *source* model, but the device boundary must hand the
kernel **interleaved stereo frames** with the sample duplicated into both. The interleave arithmetic is
*confined to that one place* rather than removed. Frame/byte confusion is the bug to guard against
(`bytes == frames * 2ch * 2B`), not the interleaving itself.

**`SPKR1` sees L + R, not L − R — measured on `.188`, 2026-08-14.** Three 48 kHz stereo tones identical
but for channel phase (`native_apps/tests/audio_phase_gen.py`, played by `audio_phase_test.sh`):

| Tone | L, R | Heard |
|---|---|---|
| `left` | `s`, `0` | audible — reference |
| `dup` | `s`, `s` | **slightly louder than `left`** |
| `anti` | `s`, `−s` | **inaudible** |

Complete cancellation on anti-phase is possible only if the speaker is driven by the **sum**. So
**duplicating a mono sample into both channels is correct, and is the loudest of the three options.**
⚠️ **"HandsfreeL/R class-D bridge" above means each amp is internally bridge-tied — it does NOT mean
`SPKR1` bridges L against R.** That ambiguity is worth spelling out because the wrong reading predicts
silence for exactly the write a mono backend performs, and the two readings are indistinguishable by
playing music: real stereo content never has `L == R`. The harness self-checks (equal peaks, and
`R==0` / `R==L` / `R==-L` in every loud frame) so that a loudness comparison cannot be measuring
differing content instead of phase.

- ⚠️ **The tones must be *self-identifying*.** The first attempt played all three back to back and the
  operator reported *"I think I heard only two"* — which cannot distinguish "one was silent" from "I lost
  count". `audio_phase_test.sh` precedes tone *N* with *N* marker clicks, which made the answer decisive.
- **Consequence for streamed stereo content**: a stereo file plays as an analogue `L+R` downmix. So
  storing music **mono on disk and duplicating at playback halves the file and the SD read bandwidth
  at no audible cost** — a mono `(L+R)/2` source, duplicated, reproduces what the speaker already does.
- ⚠️ **A pure sine at peak 18000 does NOT reproduce cleanly, and the ceiling is FREQUENCY-DEPENDENT — the
  driver is excursion-limited, not amplitude-limited.** Measured `.188` 2026-08-16/17 **[n=1, by ear against
  a signal generator]** through the vendor's `aplay`, so none of this repo's audio code is in the path. A
  peak-6000 *square* is harsh and audibly **louder** than the sine (3 dB more RMS at equal peak — the
  control showing the listener was discriminating). At 440 Hz the ladder is monotonic: 6000 clean, 8000
  *"woodwind"*, 12000 *"brass", harsher*, 18000 distorted. At a **constant** 18000 it instead **falls with
  pitch**: 220 Hz *"clearly a square wave"*, 440 Hz noisy, 1320 Hz *"cleaner"*. So **≈55 % is not a safe
  acoustic ceiling**, the overdrive is amp-or-cone below every digital stage, and ⚠️ **one global peak is
  the wrong shape of limit** — it over-quietens the nearly-clean band and still leaves 220 Hz square.
- ⚠️ **The usable BAND is narrow, and low pitches fail on LEVEL rather than on reproduction.** Sharp
  rolloff below ~700 Hz; below ~300 Hz inaudible at viewing distance, audible only with an ear at the
  panel; below 500 Hz hard to hear at the shipped level. A continuous glide is what measures this — one
  `aplay` per tone restarts the stream and cannot. **An effect centred below ~700 Hz is unusable on this
  hardware whatever its shape**, and everything audible in the tree today is ≥ 880 Hz.
- ⚠️ **TWO sustained sines INTERMODULATE, and no level law fixes it — the fix is source material.** Measured
  `.188` 2026-08-20 the same way, a **pre-mixed** two-sine WAV through the vendor's `aplay` with no mixer,
  generator or pump in the path: *"same distortion as on the device"*. 440 + 880 (peak 12287, RMS 6143) is
  far worse than a lone 440 (peak 16383, RMS 11585), so it is not level in either sense — what the ear gets
  is |m·f1 ± n·f2|, inharmonic to both inputs unless they are octaves. ⚠️ **Two BROADBAND streams at the
  same level are CLEAN** (`officerunner1-mono` + `officerunner2-mono` overlapping in full), so **effects must be
  broadband, not sustained tones, whatever their source**; per-frequency budgeting is comfort, not the fix.
- ⚠️ **The +12 dB of apparently unused analog gain is NOT headroom — spending it distorts.** `DAC1 Analog
  Playback Volume` (numid=6) sits at **12 of 18** on a −24 … +12 dB scale and `DAC1 Digital Fine` (numid=2)
  is already at 0 dB, so the codec looks able to pay for a lower digital peak. It cannot: measured `.188`
  2026-08-17 **[n=1, by ear]**, peak 6000 is clean at 0 dB analog and *"louder but distorted"* at +12 dB —
  **identical samples**, so the limit is **acoustic**, downstream of every gain stage the codec exposes.
- ⚠️ **The kernel will NOT mix — a second concurrent stream is refused.** One card, **one playback
  subdevice** (`/proc/asound/pcm`), and `default` is `plug` over raw `hw:0,0` (`aplay -v`; `/etc/asound.conf`
  is an empty comment), so a second `aplay` during a first dies `Device or resource busy` — measured `.188`
  2026-08-17. `aplay -D plug:dmix` **does** take two streams, but only via `libasound`, which ships
  **shared**-only. **Mixing two sounds is userspace work by construction, not an optimisation.**
- ⚠️ **Audio on this device cannot be measured acoustically — there is no microphone, and the codec's
  loopbacks run the wrong way.** `arecord` works and the card really does have a capture subdevice
  (`/proc/asound/pcm`), so this looks possible and is not: with `TX1 Capture Route` on `Analog`, both main-mic
  and AUXL capture switches on and gain at maximum, a recording is **railed 50 Hz mains hum**, and the 440 Hz
  bin is *identical* between a silent capture and one taken during a loud 440 Hz playback — measured `.188`
  2026-08-17, so there is no acoustic and no electrical coupling to find. Nor can the codec be turned into a
  loop: **both loopback families route capture → playback** (mic-to-speaker), not playback → capture
  (`../usb_host/linux-4.14.52/sound/soc/codecs/twl4030.c:1553-1579`). ⚠️ **So every timbre and loudness
  finding in this section is necessarily `[n=1, by ear]`, and no future session can promote one by
  instrumenting the device.** What *can* be measured objectively is the byte stream we send it
  (`native_apps/tests/oss_play.c --dump`), which is a different claim.
- ⚠️ **There is no AVLS, AGC or output limiter — and no external amplifier.** `SPKR1` is driven from the
  TPS65930 itself (`boards/rw20/HARDWARE.md`), and the driver's only playback-side dynamics are an **anti-pop ramp**
  on output enable (`handsfree_ramp()`, `headset_ramp()`, `twl4030.c:593-720`, ramping *up*) plus a one-time
  offset cancellation at init. So a *"starts distorted, then settles"* onset cannot be an AVLS.
- ⚠️ **Every audible click is a stream transition, not the samples, and there are TWO** — `.188` 2026-08-17,
  operator at the panel, each prediction stated before the listen, `[n=1, by ear]`. **(a)** A lone click ~5 s
  after the last sound is the ASoC power-down: `/sys/devices/platform/sound/TWL4030 HiFi/pmdown_time` reads
  **5000**, and writing a large value removes it — an 8 s gap then stays silent. **(b)** A click still ends
  every sound with the power-down held off, and it survives **400 ms of trailing silence appended to the
  file**, so it is the stream *stop* (DAI teardown, which `pmdown_time` does not guard), not a truncated tail
  — `oss_play.c:336` already drains with `SNDCTL_DSP_SYNC`. Heard as *"an old CB radio push-to-talk"*: a step
  through the class-D bridge. **Native ALSA clicks too** (*"clinking then a klack then a beep"*, below), so
  no userspace path avoids it — only not stopping the stream does. ⚠️ **(b)'s scope is one stop in
  isolation, and it does not yet reconcile with repeat presses** — a diagnostic screen pressed again
  inside the default `pmdown_time` was reported inaudible (`.188` 2026-09-05, `[n=1, by ear]`), whereas (b)
  was measured with the power-down held *off*. The two have never been listened to together, so neither
  bounds the other; do that before promising any screen is click-free.
- **The OSS shim adds no conversion when the parameters already match — it cannot reshape a waveform.**
  Every plugin in `snd_pcm_plug_format_plugins()` is gated on a mismatch (`sound/core/oss/pcm_plugin.c:414`
  onward: mu-law, channel reduction, resample, format), and with `S16_LE`/2/44100 granted at **both** layers
  — `SOUND_PCM_READ_*` on our side, `/proc/asound/card0/pcm0p/sub0/hw_params` on the slave's — none is
  built, so the write is a plain copy into the same ring `aplay` fills. `direct` is 0 here, but that only
  runs the *builder*, which then adds nothing. **[source-read, with both endpoint states measured]**
- ⚠️ **The production OSS buffer is 743 ms in 46.4 ms periods, and the shim grants 2048 frames and 16
  periods at EVERY rate and channel count tested** — measured `.188` 2026-08-17 and again 2026-08-18
  (`native_apps/tests/oss_geom.c`, both client configurations) with no `SNDCTL_DSP_SETFRAGMENT`:
  `period_size` **2048** frames, `buffer_size` **32768**, `fragsize` scaling with the frame size alone
  (8192 B stereo, 4096 B mono), against `aplay`'s 5512 / 27560. So at 22050 mono that same 2048 frames is
  **92 ms** and the ring **1486 ms**. It is what any OSS client gets.
- **The two consumers attenuate differently:** the native synth pins a peak of **18000**
  (`AUDIO_PEAK` in `native_apps/common/audio_gen.h`, a constant rather than a shift); ScummVM does `>>1`
  post-mix. The summing is why ~50 % looked about right, but the ladder above puts 18000 past clean at
  every pitch a canned sound uses, and no mixer control refunds the loudness that lowering it costs.
- ⚠️ **Digital attenuation inside the codec does not fix a distortion introduced upstream of it, and that
  is what makes it a probe.** Cutting `DAC1 Digital Fine Playback Volume` by 20 dB with `amixer` (numid=2,
  63 → 43) made the app's tone quieter with the timbre **unchanged** — measured `.188` 2026-08-16 — which
  localises a corruption **above** that control, where a cleaned-up timbre would localise it below.
  ⚠️ **On its own it localises nothing**, because a controlled comparison then found no corruption to
  localise. Restore with `amixer cset numid=2 63,63`.

⚠️ **A `-c 1` probe fails on CHANNELS at every rate, which reads as "no rate is accepted"** — that is how
`alsa_probe.sh`'s first run produced seven REFUSED lines from one mistake; the number was the harness. Same
cause: the shipped `/opt/sound/*.wav` are mono, so `aplay -D hw:0,0 asl_click.wav` fails and **that is not
a broken audio path** — use `plughw:0,0`, or generate stereo (`speaker-test -c 2`).

**Native ALSA is audible on hardware — confirmed by the operator at `.188`, 2026-08-14.** Both paths
of `alsa_probe.sh` step 7 exited 0 *and* were heard: the three mono WAVs through `plughw:0,0`, then a
440 Hz sine **straight at `hw:0,0`** — no plug, no conversion.
Reported as *"some clinking then a klack then a beep"*. So the native path is proven end to end
independently of anything this project writes.

- The **"klack"** falls between the two, i.e. at a stream open — and a start-of-stream pop is now the
  *measured* explanation of the ~60 ms minimum-tone rule rather than a plausible one: see gotcha **6**
  below, where keeping a stream continuously fed drops the audible floor to 5 ms.

⚠️ **Native ALSA's latency win over the shim is ~2× at the period, not the ~24× a 506 ms period would
imply.** `period_size=1024, buffer_size=4096` is **granted exactly** at 48000 (`period_time: 21333` µs)
and at 22050; vanilla `omap-pcm.c:49-52` (`period_bytes_min = 32`, `periods_min = 2`,
`buffer_bytes_max = 128 * 1024`) puts the floor at 8 frames and the ceiling at 32768. **A client that
does not ask for a small period gets a big one, and the shim cannot ask because
`SNDCTL_DSP_SETFRAGMENT` is ignored** — but it settles for 2048 frames, so it is 21 ms against 46 ms.

**Gotcha — the OSS shim is buggy, in six distinct ways.** All of these are in `snd-pcm-oss`
emulation, not the hardware. ALSA itself works correctly.

1. **A blocking `write()` stalls for hundreds of ms — the ~506 ms figure is that STALL, not a period.**
   The period is 2048 frames (46 ms) and the ring 32768 (743 ms), both measured twice (above), so a
   blocking write waits on the RING draining rather than on a period; the exact 506 ms is unaccounted
   for, and the ~22,317-frame "period" it was read as reproduces in **no** configuration `oss_geom.c`
   tested. Measured effect: 185 ms of audio, 321 ms of silence, repeating — the "bru-bru-bru-KLICK"
   artifact, diagnosed with `native_apps/tests/oss_diag.c`. **Always open `/dev/dsp` with `O_NONBLOCK`**
   and handle `EAGAIN` with a ~5 ms sleep.
2. **Speaker distortion at full scale.** Apply ~50 % software attenuation (`>>1` on int16) before
   writing. ScummVM does this post-mix.
3. **ioctls reset each other.** `SNDCTL_DSP_STEREO` is **silently ignored** (returns `rc=0,
   stereo=1` while the device stays mono — verified with `native_apps/tests/ch_test.c`);
   ⚠️ note the PCM underneath is **stereo-only** (measured above), so what stays mono is the *shim's*
   view of it, with `SND_PCM_OSS_PLUGINS` converting below — *inference from the two measurements, not
   itself measured.*
   `SNDCTL_DSP_SPEED` may reset format and/or channels; `SNDCTL_DSP_SETFMT` may reset speed; and
   set-ioctl output values may not reflect actual device state. **Workaround:** set SPEED → FMT →
   CHANNELS in that order, then read back the truth with `SOUND_PCM_READ_RATE`,
   `SOUND_PCM_READ_BITS`, `SOUND_PCM_READ_CHANNELS`, and use the read-back rate **and the read-back
   channel count**. *Evidence:* at
   22050 Hz music played at half speed; at 48000 Hz it got proportionally worse (~4×), consistent
   with `_outputRate` not matching the real device rate. No client in this tree opens the shim —
   `native_apps/common/audio_out.c` (which ScummVM also links) is ALSA-only.
4. **32-bit `time_t` overflow.** `sizeof(long) == 4`. Never compute
   `(now.tv_sec - epoch_0) * 1000000L` — baseline timers to *current* time, not epoch zero.
5. ⚠️ **The shim only hands ALSA WHOLE PERIODS, and an underrun DISCARDS what it was staging.**
   Measured on `.188` 2026-08-15 with `native_apps/tests/audio_mix_test` holding `/dev/dsp` open, from
   `/proc/asound/card0/pcm0p/sub0/`: our `O_NONBLOCK` open negotiates **`period_size` 2048 frames
   (46 ms) / `buffer_size` 32768 (743 ms) / 16 fragments of 8192 B**, and `appl_ptr` steps
   2048 → 4096 → 6144 and **never lands between two periods** — while `SNDCTL_DSP_GETOSPACE` counts the
   partial period the shim is still accumulating. So **a write smaller than one period is invisible to
   ALSA until the period completes**, and a writer that keeps only 1.7 periods queued leaves ALSA one
   playable period: it drains that, `state` goes **`XRUN`**, and the recovery throws the staged bytes
   away. Polled 14 × 40 ms, the cycle is `RUNNING → XRUN → RUNNING` about every **120 ms**, which is
   also the crack rate an operator counted by ear in a 3 s tone.
   **Consequence for any incremental writer here: measure the period and queue a whole number of them,
   at least three.** `native_apps/common/audio_gen.c`'s `audio_pump_lead_frames()` is that rule.
   ⚠️ **`GETOSPACE` over-reports what is really buffered by ~1.3 periods (~60 ms), so a nominal lead is
   worth that much less in real audio.** Measured `.188` 2026-08-18 by `native_apps/tests/oss_keepalive.c`,
   reading `GETOSPACE` and `/proc/asound/card0/pcm0p/sub0/status` at the same instant: `in_flight` stands
   **2650–2670 frames** above the kernel's own `buffer_size − avail` on every `RUNNING` row. A 3-period
   139 ms target therefore holds ~79 ms, falling to **44 ms** at its shallowest under a 33 ms service loop.
   ⚠️ **Hence a never-reset stream must be serviced every ~66 ms or better: 33 and 66 ms produce ZERO dry
   windows, 100 ms empties the ring on 15 of 59 services, and 150 and 200 ms on every one** (one run, one
   continuous stream, swept clean-to-dirty; 150/200 are the probe's own positive control, since both
   exceed the lead arithmetically). ⚠️ **An underrun here is otherwise INVISIBLE** — the shim swallows it,
   and `CONFIG_SND_PCM_XRUN_DEBUG` is unset (`usb_host/device_config:2730`) so neither `xrun_debug` nor a
   `dmesg` trace exists. The two `/proc` witnesses, and the way each of them lies, are in that probe's header. **Known limit, measured `.188` 2026-09-28:** the Mix Bus Test cracks from about 6 simultaneous 440 Hz voices while the screen is fully redrawn (7th with only the readout band repainted), not from clipping (`clip=0 lim=0`); the mechanism is an underrun at `snd_pcm_writei` hidden by `alsa_recover()` **[inferred]**, and the per-sample `sin()` in `audio_gen.c` is the suspected cost. Accepted, not fixed.
6. ⚠️ **The minimum audible tone length is a property of RESTARTING the stream, not of
   `SNDCTL_DSP_RESET`** — removing the reset does not change it. Measured on `.188` 2026-08-15: with the
   ring allowed to empty between sounds, 5–40 ms is inaudible, 60 ms partial, 100 ms clean; with the
   stream **continuously fed** (silence written between sounds; repeated 2026-08-18 on the never-reset
   stream), **5 ms is audible and 20 ms recognisable**. Any claim about
   a minimum tone length must say which regime it was measured under; nothing in the tree clamps it.

**A USB DAC is a second card, and it is the only route to stereo and to a headphone jack.** Four
modules — `snd-hwdep`, `snd-rawmidi`, `snd-usbmidi-lib`, `snd-usb-audio` — load with plain `insmod`, no
`-f` and no unresolved symbols, from `/etc/init.d/usb-audio-modules`, whose header holds the OSS minor
and why it is deterministic. `/proc/asound/cards` then gains `1 [Device]: USB-Audio` and the shim appears
at `/dev/dsp1`. Which card an app opens is the `audio_device` key — `onboard` | `usb` | `auto`, default
`auto`; [`native_apps/CLAUDE.md`](native_apps/CLAUDE.md) holds the one-home rule for resolving it.

⚠️ **A USB card advertises a different parameter set, so the `hw:0,0` table above cannot speak for it.**
`[n=1]` on a C-Media `0d8c:0014`, and the same on `.188`'s dongle 2026-09-28: `/proc/asound/card1/stream0`
offers `S16_LE`, `Channels: 2` and rates **48000 and 44100** only — no 22050, no mono; 44100 needs no SRC.

⚠️ **But the OSS shim reports the client's REQUEST back as the grant, on either card, so
`SOUND_PCM_READ_*` is not a capability probe.** A mixer asking 22050/1 is answered `granted 22050 Hz
16-bit 1 ch` on `/dev/dsp1` — the card just described, which advertises neither — and identically on
`/dev/dsp`, an A/B whose only variable was the `audio_device` key. Reading the grant back is still
correct, because it is what the shim will deliver; it simply cannot reveal what the card underneath
would have refused. **So a per-device rate preference has nothing to prefer** — the conversion is the
shim's either way, and moving it into a caller would double that caller's mixing and synthesis cost to
remove it.

**PIO costs about 0.6 pp of the one core, so bandwidth is not the objection to USB audio.** Busy ticks
over a wall-clock denominator, three interleaved 20 s runs each proving the stream still alive 2 s before
the end: onboard 41/35/34 ticks ≈ **1.8 %**, USB 51/50/41 ≈ **2.4 %** `[n=1]`. The figures are `aplay`,
not our mix bus, and carry no valid process-versus-IRQ split. ⚠️ **`/proc/stat`'s *total* column is not a
usable denominator on this kernel** — `NO_HZ_IDLE` with `TICK_CPU_ACCOUNTING` never samples idle ticks,
so it under-counts: three nominal-15 s windows reported totals of 1434, 1450 and 1179. Busy ticks are
honest and `CONFIG_HZ=100`, so the denominator is wall seconds × 100.

**As shipped.** The vendor's `init_amixer.sh` never unmutes any mic — corroborating that nothing
was ever wired to the capture path.

### 3.5 Network and power

Ethernet MAC source and the power input differ per board. RW20: [boards/rw20/SYSTEM.md#network-and-power](boards/rw20/SYSTEM.md#network-and-power) (LAN9221 with the MAC in its own EEPROM, 802.3af PoE only, no radio). The vendor image's host name, network files and mDNS state: [boards/rw20/STOCK_SYSTEM.md#vendor-host-name-network-files-and-mdns](boards/rw20/STOCK_SYSTEM.md#vendor-host-name-network-files-and-mdns).

**Wi-Fi (measured on a Raspberry Pi 400; the RW20 has no radio).** Three measured traps, on a Pi 400. (1) **Without `/lib/firmware/regulatory.db` cfg80211 stays in the world domain `00`**: a scan saw 13 networks, 23 with `US`; the rootfs ships it (`BR2_PACKAGE_WIRELESS_REGDB=y`) and `device-files/wifi` writes `country=` from the timezone. (2) **DHCP discovers sent in the first seconds after association are lost**: BusyBox `udhcpc` defaults gave a lease after 13-30 s; started once `operstate` is up with `-t 5 -T 1 -A 3` it is a steady 9 s. (3) **The Wi-Fi default route is re-added at metric 600** (`device-files/wifi-dhcp.script`), so the wired interface keeps the default route. The client is `wpa_supplicant` with the `nl80211` driver; the Control Panel page and component are described in `README.md` and `DEVELOPING.md`.

**Host name.** `set-hostname` (the overlay's `/usr/sbin/set-hostname`) fixes `/etc/hostname` and `/etc/hosts` together (and the vendor image's `/etc/dhclient.conf`), to
loopback-only (`provision.sh --hostname` calls it over SSH, and the unit's own
`S04firstboot-hostname` calls it at the first boot of a card image).

⚠️ **`.local` resolves from Windows but not from WSL**, whose `nsswitch.conf` is `hosts: files dns`
with no mDNS module — so `ssh root@rw09.local` works in PowerShell while the WSL-based build and
deploy scripts cannot resolve it until `libnss-mdns` is installed there.

### 3.6 USB

RW20: [boards/rw20/SYSTEM.md#usb](boards/rw20/SYSTEM.md#usb) (one micro-USB OTG connector, Cortex-A8/OMAP3 MUSB behaviour, the 100 mA budget, enumeration and VBUS). Bluetooth, hubs, the live device tree and application-side input are board-independent: [3.6b](#36b-peripherals-bluetooth-hubs-and-input).

### 3.6b Peripherals: Bluetooth, hubs and input

⚠️ **The 8BitDo Pro 2 works over Bluetooth in X mode (recommended) and in A mode; its radio shows three classic
identities and one LE** (measured 2026-10-01, `.188`, RTL8761CU, BlueZ 5.66). **X mode, hold pair ~3 s:** it
answers classic inquiry as "8BitDo Pro 2" (`E4:17:D8:2D:15:4A`), Just Works pairing with a `NoInputNoOutput`
agent succeeded first try, and it presents as an Xbox One S controller (`045e:02e0`, version `0903`) bound by
`hid-generic` — `event0` + `js0` + a kbd handler, ten keys `0x130`..`0x139` (`BTN_SOUTH`..`BTN_TR2`) plus `KEY_MENU` and **no `BTN_SELECT`/`BTN_START`**, `ABS` 0-5
and `HAT0X/Y`. ⚠️ **Same hardware, different codes: View/Menu arrive as `0x136`/`0x137`, where `xpad` sends `BTN_SELECT`/`BTN_START`** (pad-tester numbers, code minus `0x130`, measured by the operator: 8BitDo bottom 0, right 1, left 2, top 3, Select 6, Start 7; Xbox 360 `xpad` bottom 0, right 1, left 3, top 4, Back 10, Start 11), and the order is positional (A,B,X,Y,LB,RB,View,Menu,LS,RS), not the 8BitDo's Nintendo labels. The operator verified it in the Control Panel pad tester
and Office Runner, and with a USB `xpad` pad live at the same time (the tester attributes events per source). **A
mode** answers as "Wireless Controller" (`E4:17:D8:2A:36:F9`, class `0x002508`, modalias `usb:v054Cp05C4d0100`, a
DualShock 4); its first pairing attempt gave `AuthenticationCanceled` (cause not investigated), the second
succeeded, and `hid-generic` makes one node with `BTN_SOUTH`..`BTN_THUMBR`. In S mode only the LE identity was
seen. That one, `8ap` (`E4:17:D8:D2:53:5F`, LE public), is connectable `ADV_IND` with AD flags `0x02` (no "BR/EDR
not supported" bit); its GATT has **no HID service (`0x1812`)**, so connecting yields no input node **[inferred:
8BitDo's companion-app channel]**; `pair` pages it over BR/EDR and fails with Page Timeout. ⚠️ **Witness an
advertisement by btmon's event matched on the address — not by `bluetoothctl`'s `NEW` line nor by btmon's
abbreviated title** (`btmon -T` prints `Inquiry Result` for an Extended one): X mode was first recorded as silent
from a busybox `grep` of `bluetoothctl` output, while btmon had logged 96 EIRs. ⚠️ **A scripted `bluetoothctl` needs ~2 s between starting and `agent` or the registration fails** (measured 2026-08-08), and a classic HID keyboard ("BT Keyboard 5.1", class `0x002540`) paired Just Works with no PIN, `hidp` → `hid-generic` making one node for keys and touchpad that `app_launcher` hot-plugged.

⚠️ **BlueZ 5.66 starts no BR/EDR connection on adapter power-up or re-add** (measured from source: `plugins/policy.c` reconnects only after a link loss, and `src/device.c` `device_set_auto_connect` is LE-only), so a bonded headset or pad stays off after a panel reboot or a hub reset until something calls `Device1.Connect`; `device-files/bluetooth` does that from its `watch` subcommand (measured 2026-10-05, `.188`, reboot: `reconnect: hci0 appeared`, then both bonded devices connected ~13 s and ~20 s later). Non-interactive `bluetoothctl --timeout N connect` exits 0 on failure and always runs to its timeout (measured), so judge a connect by `Device1` `Connected`. The device has udevd 243 and no mdev; `kernel/build-bt-modules.sh` builds `rfkill.ko`, because without `/dev/rfkill` bluetoothd logs an error at every start (measured 2026-10-15, `.188`).

Hubs work, including combo devices with a built-in hub; multiple simultaneous devices are fine.

⚠️ **Plugging a USB pad re-enumerates the whole tree, so the Bluetooth dongle's `hci0` is recreated and every BT
link drops** (measured 2026-10-01, `.188`: hub `1-1` re-found, dongle `1-1.3`). Bonds in `/var/lib/bluetooth`
survived and the pad reconnected on its Home button once `hci0` was powered; without `/etc/bluetooth/main.conf`
BlueZ 5.66 leaves the new adapter `Powered: no`. We ship `AutoEnable=true` ([`device-files/bluetooth-main.conf`](device-files/bluetooth-main.conf)); **measured 2026-10-01, `.188`:** after a musb-hdrc unbind/bind (then done by `usb-host recover`, since replaced by the Control Panel RESCAN), `btusb` reloaded the `rtl8761cu` firmware and `bluetoothctl show` read `Powered: yes` with no manual step. **Boot start also works** (measured, same unit): after a reboot `/etc/init.d/bluetooth` (S91) started `bluetoothd`, the modules loaded, `hci0` was `Powered: yes`, the bonds survived, and the 8BitDo Pro 2 (X mode) reconnected on a Home press, drove `app_launcher` (which holds its event node by hot-plug) and stayed connected 4 m 39 s. ⚠️ **The operator's hub is effectively unpowered — it claims a supply and has none — and that is why a wired pad drops everything** (measured 2026-10-05, `.188`): plugging an Xbox 360 pad disconnects `usb 1-1` (the hub) and everything behind it, the BT dongle included; all re-enumerate within ~1.5 s, and the `watch` reconnect in `device-files/bluetooth` re-connects the bonded devices about a minute later. A low-power 2.4G receiver did not drop it; musb logs a VBUS error only at `KERN_DEBUG`. **Use a hub with its own working supply.**

⚠️ **BlueALSA (and any GIO/GDBus program) fails on this device unless `DBUS_SYSTEM_BUS_ADDRESS=unix:path=/run/dbus/system_bus_socket` is set.** `/var/run` is not a symlink to `/run` here; the vendor libdbus compiles in `/run/dbus/system_bus_socket` (the real socket) but the vendor libgio 2.62.6 compiles in `unix:path=/var/run/dbus/system_bus_socket`, which does not exist, so the daemon dies with `Couldn't obtain D-Bus connection: No such file or directory` (measured 2026-10-01, `.188`: `grep -a` on both libraries plus `ls`). The vendor libasound's external-plugin directory is `/usr/lib/alsa-lib` (compiled in, absent on stock), and its `alsa.conf` load hook reads `/etc/alsa/conf.d`, not `/usr/share/alsa/alsa.conf.d` (same measurement).

⚠️ **`plug:bluealsa` with no `DEV` opens the most recently connected sink; with none connected the open fails `-19` ENODEV** (measured 2026-10-01, `.188`). Its `hw_params` ranges are period 480..262144 and buffer 960..206158430 frames, so **a client that leaves the buffer at max gets a ~5 s first period and silence** — set both; the A2DP SBC grant was S16_LE stereo 48000 Hz. ⚠️ **Open `plug:bluealsa` with 2 channels: a 1-channel stream breaks up on some speakers** (measured 2026-10-29, `.115`, by ear plus the client's log): mono at 44100 Hz broke up on a Sony VT360 and played clean on the WI-C310, and 2 channels was clean on both, granted 44100 Hz 2 ch; the cause inside the plug/SBC path was not found. A2DP adds ~150-250 ms latency [inferred]; the Sony WI-C310 reported 180 ms (measured, same unit). BlueALSA starts at boot from `/etc/init.d/bluetooth` as `bluealsa -S -p a2dp-source -p hfp-ag` after `bluetoothd`, with the D-Bus address above exported. **`DEV=<addr>` of an absent sink fails at once** (`ENODEV` "PCM not found", 60 ms, measured 2026-10-02, `.188`).

⚠️ **BlueZ 5.66 clears the kernel bondable flag while no agent is registered, unless `main.conf` `[General]` has `AlwaysPairable=true`** (`src/adapter.c` `adapter_set_io_capability`; measured 2026-10-01, `.188`): without it `bluetoothctl pair` gave `Paired: yes` / `Bonded: no`, stored no LinkKey, and the headset fell into pairing mode at each power-on. We ship it in `device-files/bluetooth-main.conf`, and it must stay: `device-files/bluetooth-input.conf` sets `ClassicBondedOnly=true` (BlueZ 5.66 reads it, measured from source; 5.71 only flipped the default), which rejects an unbonded pad. **BlueZ 5.66 does not expand `%h` in `Name=`** (measured `.188`: the adapter advertised a literal `%h`), so `device-files/bluetooth` starts `bluetoothd -f` on a tmpfs copy of `main.conf` with `Name=$(hostname)`. **A bonded headset (Sony WI-C310) powered on pages back only a host that offers Handsfree Audio Gateway** (measured, same unit, n=1 device): with A2DP alone `btmon` showed no Connect Request; with `-p hfp-ag` it connected within seconds, as it does to a phone. HFP needs `rfcomm.ko` (`BT_RFCOMM`, built by `kernel/build-bt-modules.sh`). ⚠️ **`btmon -w` read with `btmon -r` while still running can lack the newest events** (not yet flushed): a reconnect looked absent and was there a minute later. `btmon` ships at `/usr/bin/btmon`.

**After pairing an audio device, if `bluetoothctl info` lists only the PnP UUID, `disconnect` then `connect`.** The first pairing of a Sony WI-C310 left SDP incomplete, so `connect` failed `br-connection-profile-unavailable`; the reconnect re-ran SDP (Audio Sink, Headset, Handsfree, AVRCP) and A2DP connected (measured 2026-10-01, `.188`, n=1 device).

**A BlueZ AVRCP link delivers media keys as an evdev node made through `/dev/uinput`, so `uinput` must be loaded before `bluetoothd`.** `profiles/audio/avctp.c` creates one input device per connected sink; without the module every connect logs "AVRCP: failed to init uinput" (measured, `.115`, Linux 7.3.4; `device-files/bluetooth` `load_modules` loads it). An Echo Dot sent, for Alexa voice commands, resume/play `KEY_PLAYCD` (200), pause `KEY_PAUSECD` (201), next `KEY_NEXTSONG` (163), and **"stop" as `KEY_PAUSECD`, not `KEY_STOPCD`, so stop cannot be told from pause**; it works with no music playing (measured, n=1 device). The node has no letter keys, which is why a "20 or more letter keys" keyboard test ignores it. Previous, fast-forward, rewind and `KEY_STOPCD` are handled from the standard key codes and are `[unverified]` on hardware.

**Reading the live device tree.** `/sys/firmware/devicetree/base/` is the unflattened tree as the running
kernel holds it, and `/sys/firmware/fdt` the raw blob.
⚠️ **`find /proc/device-tree -name X` silently finds nothing**: `/proc/device-tree` is a *symlink* to the
sysfs path and `find` does not follow it. Use the `/sys/firmware/devicetree/base` path — that is how the
booted `mode` value was confirmed against the running kernel rather than against the decompiled
`usb_host/original.dts`.

**Application-side input.** All input is evdev (`/dev/input/event0`–`event31`). Native apps use
`native_apps/common/gamepad.c`, which abstracts touch + USB keyboard + USB mouse + Xbox pad behind
abstract button IDs (`BTN_ID_UP` … `BTN_ID_BACK`) and is configurable via `/etc/input_config.conf`.
**New apps should use it rather than reading evdev directly.** ScummVM has an independent evdev
implementation carrying the same fixes. Analogue stick centre is computed as
`(axis_min + axis_max) / 2` rather than trusting the kernel-reported value; default dead zone 25 %.

### 3.7 LEDs, backlight and PWM

RW20: [boards/rw20/SYSTEM.md#leds-backlight-and-pwm](boards/rw20/SYSTEM.md#leds-backlight-and-pwm). Generic rule: at a fixed backlight duty, perceived brightness follows what is drawn, so judge a brightness claim with identical content on both panels; `native_apps/common/hardware.c` is the one implementation.

### 3.8 GPIO and pinmux

RW20: [boards/rw20/SYSTEM.md#gpio-and-pinmux](boards/rw20/SYSTEM.md#gpio-and-pinmux).

### 3.9 I2C

RW20: [boards/rw20/SYSTEM.md#i2c](boards/rw20/SYSTEM.md#i2c) (bus table, TWL4030). ⚠️ **Do not probe I2C bus 1 on the RW20: it carries the PMIC** (the rule is in that section).

### 3.10 RTC and hold-up

A wall clock that is stepped after boot stalls any interval timer built on it, so time-driven UI uses `CLOCK_MONOTONIC`; `device-files/time-sync` sets the clock from the network at boot and `/etc/localtime` is written by the Control Panel only. RTC, hold-up and the measurements (RW20): [boards/rw20/SYSTEM.md#rtc-and-hold-up](boards/rw20/SYSTEM.md#rtc-and-hold-up).

### 3.11 ADC and temperature (TWL4030 MADC)

RW20: [boards/rw20/SYSTEM.md#adc-and-temperature-twl4030-madc](boards/rw20/SYSTEM.md#adc-and-temperature-twl4030-madc).

### 3.12 Serial ports

RW20: [boards/rw20/SYSTEM.md#serial-ports](boards/rw20/SYSTEM.md#serial-ports) (console on `ttyO1`, the dark UART3 radio port).

### 3.13 Watchdogs

**Keep the hardware watchdog.** `/dev/watchdog` is fed by `/sbin/watchdog` from `rcS.d/S06watchdog`; once opened it must be fed continuously, so an app that owns the screen for long periods must not stop it. The timeout is per board. **Measured on a Pi 400 (2026-12-01):** the "Broadcom BCM2835 Watchdog timer" runs with timeout 60, state active, fed by `/sbin/watchdog -t 10 -T 60` (the kernel's `[watchdogd]` bridges the chip's short hardware maximum); Raspberry Pi OS leaves it off, our image enables it.

RW20 (OMAP WDT2, 60 s): [boards/rw20/SYSTEM.md#watchdogs](boards/rw20/SYSTEM.md#watchdogs). The Steelcase cron watchdog, which reboots a game-mode unit about every 70 minutes, exists only on the vendor root: [boards/rw20/STOCK_SYSTEM.md#steelcase-cron-watchdog](boards/rw20/STOCK_SYSTEM.md#steelcase-cron-watchdog).

### 3.14 What is not present

RW20: [boards/rw20/SYSTEM.md#what-is-not-present](boards/rw20/SYSTEM.md#what-is-not-present) (no radio, light sensor, microphone, jack, second USB port, camera; SPI, EHCI and gadget mode gated on the image).

---

## 4. Boot chain and recovery

**Every board boots ROM -> first stage -> loader -> kernel.** The SoC's mask ROM reads a small first-stage program from the boot medium whose only job is to wake SDRAM; a bigger loader follows (U-Boot on the RW20; the Raspberry Pi's `start.elf` firmware on the Pi 4), then the kernel, then init. What each stage is called, where it lives and how a bad one is recovered is per board.
RW20: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#boot-chain-partitions-and-recovery). Raspberry Pi 4: no U-Boot; `kernel/rpi4`, see [Kernel policy](#7-kernel-policy).

### 4.1 The chain

The chain, stage by stage and file by file, is per board. RW20 (ROM, a 12 KB NAND shim, `MLO`, U-Boot, `uImage-system`; the vendor's chain beside ours): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#the-chain).

### 4.2 Partitions

A card is an MBR with a small FAT boot partition, a log partition and a root partition that is last so it can grow; the layout is `ARCA_LAYOUT` in `lib/arca-identify.sh` (measured on the RW20; on a Pi 4 card the p2/p3 roles are unverified). RW20 numbers, sizes and the vendor's card: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#partitions).

⚠️ **Never identify a partition or a card by filesystem UUID.** A UUID is assigned at mkfs time, so it names one card: two units on identical firmware share none of theirs, and assigning one to a second card so it "matches" produces two cards claiming one UUID. Nothing on the device consumes a UUID (the kernel is given `root=` by device name). Identify by layout and by content: `lib/arca-identify.sh`, `lib/CLAUDE.md`.

**Licence policy (operator ruling 2026-10-12): an image we publish carries nothing of the vendor's.** U-Boot is GPL-2.0, the vendor builds are modified, and no source is published, so a redistributor could not offer the corresponding source; `rootfs/make-card-image.sh` writes the partition table itself and puts only our own files on p1.

### 4.3 NAND is effectively unused

RW20: there is NAND, but only the 12 KB boot redirector in `mtd0` is on it; the unit is a pure SD-boot device. Never run a bare `blkid` there. [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#nand-is-effectively-unused).

### 4.4 The U-Boot environment cannot be persisted

RW20: neither the vendor's U-Boot nor ours has a persistent environment, so a reset always restores the compiled-in defaults. [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#the-u-boot-environment-cannot-be-persisted).

### 4.5 Control block and `boot_tracker`

Vendor-only (RW20, never read by our chain): [boards/rw20/STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md#control-block-and-boot_tracker).

### 4.6 Integrity checking — what is and is not verified

Nothing is cryptographically signed on any board we ship; there is no secure boot. RW20 (uImage CRC order, the vendor's MD5 layers): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#integrity-checking), [boards/rw20/STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md#the-vendor-upgrade-package-and-its-md5-layers).

### 4.7 Recovery

Principle, on every board: stage an experiment under a new filename so a failed one is undone by a power cycle; pulling the card and re-imaging it is the working recovery loop; a serial console shows why a boot stopped. RW20 (the three layers, the side-LED boot-code table, when JTAG is needed): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#recovery).

---

## 5. Software stack

### 5.1 As shipped

RW20 only: the Steelcase stack (X11, Epiphany, Jetty, OpenJRE, HSQLDB) and its per-unit firmware releases, [boards/rw20/STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md#the-stock-software-stack-as-shipped).

### 5.2 As we run it — game mode

Native apps render straight to the display (the framebuffer on the RW20), so X11, the browser and Java are unnecessary. Our Buildroot root starts only the services listed in `rootfs/CLAUDE.md`. RW20 specifics (what is absent from the stock stack, the measured boot timings): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#software-stack-as-we-run-it).

⚠️ **OpenSSH `sshd` does not listen until the kernel's crng is initialised, and with no seed that takes ~2 min after boot.** BusyBox `seedrng` (`rootfs/board/arca/overlay/etc/init.d/seedrng`, link `S01seedrng`) cuts it to about 1 s; the first boot of a new card has no seed and stays slow. Numbers (measured on RW20): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#software-stack-as-we-run-it). A first boot with no seed also prints a handful of "uninitialized urandom read" lines, which cannot be avoided (a baked-in seed would be shared by every card).

⚠️ **`syslogd` holds its log files open.** Unlinking one on a running device leaves `syslogd` writing to an unlinked inode and logging silently stops until reboot: truncate instead (the same applies to `wtmp` and `lastlog`, which `sshd` and `login` hold open). `/var/log` is a symlink to the log partition's mount, so offline it dangles: name the log-partition path. The extra files the stock image's `syslogd` holds: [boards/rw20/STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md#stock-image-details).

### 5.3 App launcher and manifests

`/etc/init.d/arca-app` reads `/opt/arca/default-app` and **respawns that binary
whenever it exits** — which is how quitting a game returns you to the launcher.

`app_launcher` scans `/opt/arca/apps/*.app` manifests and renders them as a touch grid; the manifest and
backup-item formats are in [DEVELOPING.md](DEVELOPING.md#plug-in-file-formats).

**Seeing what is running: use `ps`, never `ps w`.** This busybox (v1.31.1) treats `ps w` as "processes
with a controlling TTY" — on the stock RW20 image **3 lines against plain `ps`'s 51**, the two gettys and the header. An
app started at boot or by the launcher has no TTY, so `ps w` shows nothing and the process looks absent.

| Want | Command |
|---|---|
| everything | `ps` (shows `comm`, i.e. the **executable's** basename) |
| the Arca apps, with exe and cmdline | `/etc/init.d/arca-app status` |
| find one by name | `pidof <basename>` — matches `comm` **or** `basename(argv[0])` |
| what a PID really is | `readlink /proc/<pid>/exe` |

`comm` comes from the file being executed and **not** from `argv[0]`, so it is trustworthy even when a
parent sets a display title: `killall`/`pidof` match a process whose `cmdline` reads `VNC Client`.
`/proc/<pid>/cmdline` is the one that can lie about identity.

---

## 6. Building for this device

Everything cross-compiles on the host and deploys over SSH. **There is no CI**; what does run before a
deploy, and what is an interactive diagnostic rather than a test, is in `tests/CLAUDE.md`.

Host toolchain and build prerequisites: `CLAUDE.md`, and `DEVELOPING.md` → *Before anything builds*.

### 6.1 Cortex-A8 has no hardware integer divide

**Scope: Cortex-A8 (RW20, BeagleBone).** The Raspberry Pi 4 (Cortex-A72) has hardware `sdiv`/`udiv`, so none of this binds a Pi 4 build; still run the check on every ARM artifact, it costs nothing.

The core does **not** implement `sdiv`/`udiv` (those need ARMv7ve, Cortex-A15 and later).
Executing one raises **SIGILL** — the binary dies instantly with exit code 132, no output, no log
files. `dmesg` may not even show the trap on 4.14.52.

The conventional advice is to build with `-mcpu=cortex-a8 -mfpu=neon`. **On this toolchain that
makes no difference to the emitted code** — app-level 32-bit `int` division already compiles to a
call to the software helper `__aeabi_idiv`, and the output is byte-identical with and without the
flags (verified). Keep them for explicitness, but they are not what saves you.

| Component | Flags actually used |
|---|---|
| Native apps, ScummVM, their ARM dependency libraries | `arm-linux-gnueabi` `-march=armv7-a -mtune=cortex-a8 -mfpu=neon -mfloat-abi=softfp`, dynamic (§6.3) |
| `vnc_client` | `arm-linux-gnueabihf` `-march=armv7-a -mfpu=neon -static` ([`vnc_client/Makefile`](vnc_client/Makefile)) |

**`-march=armv7-a` has no idiv, so it is safe; `armv7ve`, or a `-mcpu` of a core that has idiv
(Cortex-A7/A15), is what would break it.** The softfp builds need an explicit `-march` because
`arm-linux-gnueabi` otherwise targets armv5.

**Checking a binary — the expected count is a hard zero.** Use
[`native_apps/check-arm-safe.sh`](native_apps/check-arm-safe.sh), which all three component build scripts
run before every deploy and on build-only runs too. It reports zero across every ARM artifact, skips
anything whose `objdump -f` architecture is not ARM, and says how many it skipped.

Two ways to get a wrong answer out of it, both measured on this repo:

> ⚠️ **Match the tab-delimited mnemonic field, not the line.** A bare `grep 'sdiv\|udiv'` matches the
> *substring* `udiv` inside the **names** of the software-divide helpers — `__udivsi3`, `__udivmoddi4`
> and their call sites. Those are symbol names and branch targets, and their presence is positive
> evidence that division is being done in software. `libgcc.a` on this toolchain contains **zero**
> hardware `sdiv`/`udiv`, so there is nothing to allowlist and any correctly-matched hit is real.
>
> ⚠️ **Gate the *unstripped* artifact.** `objdump` needs the symbol table to tell **Thumb-2 from ARM**,
> and these binaries are Thumb-2; stripped, it re-reads the same `.text` bytes as 32-bit ARM words and
> manufactures divides that are not in the file — 9 phantom hits on ScummVM, 1 on `vnc_client`. The
> phantom operands are not reliably invalid, so eyeballing them is not triage. The gate therefore
> **refuses to judge** a stripped target: **0** clean, **1** a real hit, **2** could not be judged.
> ScummVM's gate sits inside `strip_binary` *before* the `strip` call for this reason — the strip is
> in-place, so that is the only moment an unstripped artifact exists. Harness rules, including why the
> status must not be read through `xargs`: `tests/CLAUDE.md`.

The check itself:

```bash
arm-linux-gnueabihf-objdump -d BIN | awk '/\t(sdiv|udiv)(\.w)?\t/ {print}'
# Expected output: nothing.
```

What must hold is: **no `sdiv`/`udiv` instruction anywhere in the binary.**

It applies to the code we compile and to static `libgcc.a`, linked static or dynamic; the device's own
shared libraries are the vendor's and run.

### 6.2 Never use `--whole-archive` with `-lpthread`

Use plain `-lpthread`; nothing links with `--whole-archive` now. The crash record that motivated the rule (a static hard-float ScummVM build, SIGSEGV before `main()`, cause unproven): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#crash-record-static-hard-float-scummvm).

### 6.3 Cross-compiled dependencies must be built from source

Ubuntu Focal under WSL cannot do armhf multiarch — `dpkg --add-architecture armhf` fails and the
standard mirrors carry no armhf. This is why ScummVM and the VNC client each build their own zlib,
libpng and libjpeg into a local prefix.

The soft-float ABI of the RW20 userspace and the libraries on its rootfs: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#soft-float-abi-and-the-rootfs-libraries).

**libpng needs `-DPNG_ARM_NEON_OPT=0`.** With `-mfpu=neon`, libpng's build system detects NEON and
enables NEON code paths in the C source — but the actual NEON assembly files
(`png_do_expand_palette_rgba8_neon`, `png_riffle_palette_neon`,
`png_do_expand_palette_rgb8_neon`, `png_init_filter_functions_neon`) are not compiled by our manual
build, producing undefined-reference link errors. Disabling the paths costs nothing measurable for
the small PNGs in use.

### 6.4 Verify artifacts on disk, not config flags

Generated `config.mk` / `config.h` files go stale. A leftover `USE_PNG = 1` once made the build
compile `image/png.cpp` with no `libpng.a` present. **Test for the `.a`, not the flag.**

### 6.5 Software rendering techniques that paid off

ScummVM went from 80 % to 32 % CPU using these; the VNC client independently reused the same set:
*(Numbers below were measured on the RW20, `.188`, 800x480.)*


- precomputed palette LUTs
- a precomputed source-column table plus row-pointer lifting, to remove per-pixel division
- border-only clearing, and skipping `fb_swap` entirely on unchanged frames
- a rotated (portrait) copy writes the **uncached framebuffer sequentially** and reads **strided from the cached back buffer**: the earlier order cost 63 % CPU against 54 % for Frogger in portrait on `.188` (landscape 51 %; `/proc/<pid>/stat` over 10 s, 2026-10-02; the old order's exact access pattern was not re-read, so the mechanism is **[inferred]**) (`framebuffer.c` `fb_swap`, byte-identical by `fb_rotate_test`)
- 16bpp RGB565 to halve write bandwidth
- **never write the mapped front buffer pixel by pixel**: an 800x480 32bpp frame written per pixel costs 20.4 ms, one cached 800-px row memcpy'd twice per source row costs 3.4 ms, and upscaling into the back buffer + `fb_swap` costs 14.3 ms (6.0 + 8.3; standalone bench, apps stopped, `.188` 2026-11-20); `fb_present_indexed2x()` is that cached-row path
- NEON `vst1q_u16` 8-pixel blits
- row deduplication via an L1-resident temp row (~57 % of scaled rows are duplicates)


---

## 7. Kernel policy

**Policy, per board.** Compatibility with the vendor kernels is not required on any board.

| Board | Kernel | Where |
|---|---|---|
| RW20 | our own mainline Linux 7.3.4 (operator, 2026-11-15), built by `kernel/build-image.sh` from `kernel/config-7.3.4`, `kernel/patches/` and `kernel/dts/rw20.dts`; the vendor image is 4.14.52 | `kernel/README.md`; history and the 4.14.52 measurements: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#kernel-history) |
| Raspberry Pi 4 | pinned `raspberrypi/linux`, no U-Boot | `kernel/rpi4` |

Asking Steelcase for their source is ruled out and needed for neither. The vendor kernel's forensics (what it carries that vanilla lacks): [boards/rw20/STOCK_SYSTEM.md](boards/rw20/STOCK_SYSTEM.md#the-vendor-kernel-and-what-an-image-of-ours-must-supply).

**Module or image: decide it from the device's own config, not from the subsystem.** A feature whose
symbols are tristate is reachable as an out-of-tree `.ko` built against this tree with no image at all —
the `joydev`/`xpad`/`ff-memless` set is the worked precedent — and this kernel takes them readily
(`CONFIG_MODULE_FORCE_LOAD=y`, `CONFIG_MODVERSIONS=y`, `CONFIG_MODULE_SIG` unset). A feature the vendor
built **in** cannot be reached that way at all: (RW20) the DSS and MUSB are both `=y`, so an overlay-plane change
or `CONFIG_USB_INVENTRA_DMA` needs the image and nothing cheaper will do. ⚠️ **A `=y` driver can still be
evicted if its bus exposes `unbind`**, which is what decides whether a replacement can be rehearsed on a
running vendor kernel — measured yes for `panjit_ts`, no for the panel.

**Why build one: the image becomes publishable.** A kernel compiled here ships with its own
corresponding source and can go in a release; the vendor's `uImage-system` never can (`LICENSE.md`).
That retired the byte-patch route into p1, which reached the USB power budget by rewriting a firmware
image we may not redistribute; only our own image is supported now. **The argument is deployment
stability, not performance.** The config defects a rebuild also fixes (USB host/DMA, `PREEMPT_NONE`/`HZ=100`) are
real, but none of them limits anything measured.

---

## 8. Hardware policy

**Use the device as delivered: no modification to the board** (operator, 2026-09-06). It is a scope rule, not a feasibility claim. RW20 specifics (the one spent exception, what the rule excludes and what it does not): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#hardware-policy).
