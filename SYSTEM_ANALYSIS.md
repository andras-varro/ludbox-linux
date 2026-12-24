# Arca system reference: cross-board rules

Everything known to be true about the boards Arca runs on, as a platform: the rules that hold across
boards (the frame model, the touch model, build rules, the kernel policy) and an index of the per-board
references that hold the silicon, the boot chain and the traps of one board. Verified on real units — where
something is inferred rather than measured, it says so.

**This document answers "what is true?".** It does not argue for changes. Open work, bugs and
feature proposals live in [`IMPROVEMENT_PLAN.md`](IMPROVEMENT_PLAN.md); the short must-know set
loaded into every session lives in [`CLAUDE.md`](CLAUDE.md). One fact, one home — if you find
something stated in two places, the other copy is the stale one. **Board-specific facts are not here:** they
live under `boards/<id>/`, see [2. Boards](#2-the-board).

Each subsystem below follows the same shape, so you can skim to the part you need:

| Field | Contains |
|---|---|
| **What's there** | parts, addresses, device nodes |
| **How to drive it** | the path, API or command that works today |
| **Gotchas** | what bites — stated next to the thing, not collected in a warnings chapter |
| **As shipped** | stock vendor behaviour, *only* where it explains the present |

**Provenance.** Software facts were read off live units. The RW20 ones are in
[`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md) (primarily RW09, on-device measurements across two further units), and
the hardware facts inherit the teardown and the continuity measurements recorded in
[`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md), which also holds the photos.

---

## Contents

1. [Read this first](#1-read-this-first)
2. [Boards](#2-the-board) — index; the RW20 hardware itself is [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md)
3. [Subsystems](#3-subsystems)
    - [3.1 SoC, memory and storage](#31-soc-memory-and-storage)
    - [3.2 Display](#32-display)
    - [3.3 Touch](#33-touch)
    - [3.4 Audio](#34-audio)
    - [3.5 Network and power](#35-network-and-power)
    - [3.6 USB](#36-usb)
    - [3.6b Peripherals: Bluetooth, hubs and input](#36b-peripherals-bluetooth-hubs-and-input)
    - [3.7 LEDs, backlight and PWM](#37-leds-backlight-and-pwm)
    - [3.8 GPIO and pinmux](#38-gpio-and-pinmux)
    - [3.9 I2C](#39-i2c)
    - [3.10 RTC and hold-up](#310-rtc-and-hold-up)
    - [3.11 ADC and temperature (TWL4030 MADC)](#311-adc-and-temperature-twl4030-madc)
    - [3.12 Serial ports](#312-serial-ports)
    - [3.13 Watchdogs](#313-watchdogs)
    - [3.14 What is not present](#314-what-is-not-present)
4. [Boot chain and recovery](#4-boot-chain-and-recovery)
5. [Software stack](#5-software-stack)
6. [Building for this device](#6-building-for-this-device) — 6.6 [32-bit userland](#66-32-bit-userland-any-armhf-board) applies to any armhf board
7. [Kernel policy](#7-kernel-policy)
8. [Hardware policy](#8-hardware-policy) — the board is used as delivered

---

## 1. Read this first

### What this device is

Arca (the codename; the product is Ludbox Linux) turns small ARM boards with a screen into a games/apps
platform: a launcher, native games and tools, ScummVM, a VNC client. Every board runs our own root
filesystem and kernel from a microSD card and is software-rendered. There is no local app to run: everything is
cross-compiled on a host and deployed over SSH. The boards, and where each one is described, are
in [2. Boards](#2-the-board). The first and best-measured one is the Steelcase RoomWizard RW20; what it is lives in
[`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md#what-this-device-is).

### What a boot-path write costs to undo

Every write here is allowed; what differs is the price of getting it wrong. Know it before the write. What each
write costs depends on the board's boot path: the RW20 table (NAND redirector, `mlo`/`u-boot.bin`/`ctrlblock.bin` on
p1, `uImage-system`) is in
[`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md#what-a-boot-path-write-costs-to-undo). The rules that hold on every
board:

1. **A known-good SD image is the recovery story** for everything except a board's non-SD boot parts (on the RW20, the
   NAND redirector). Keep it, and keep the vendor or previous file beside a replacement under a new name.
2. **The watchdog**: an app owning the screen for long must keep `/dev/watchdog` fed or the device hard-resets
   (timeout per board, [3.13](#313-watchdogs)).

Full detail: [Boot chain and recovery](#4-boot-chain-and-recovery).

### Physical safety

Boards are 3.3 V logic — **no 5 V TTL adapters**. The RW20's hazards (PoE voltage on the RJ45, the bezel and the
touch flex) are in [`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md#physical-safety).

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

The boards Arca runs on. A per-board reference holds the parts, the boot chain, the traps and the measurements of
that board only; the rules that cross boards are in this document.

| Board | Status | Where |
|---|---|---|
| Steelcase RoomWizard **RW20** (TI OMAP3503, Cortex-A8) | supported, reference unit | [`boards/rw20/SYSTEM.md`](boards/rw20/SYSTEM.md) (the board as we run it), [`boards/rw20/HARDWARE.md`](boards/rw20/HARDWARE.md) (parts, connectors, teardown photos), [`boards/rw20/STOCK_SYSTEM.md`](boards/rw20/STOCK_SYSTEM.md) (the vendor software as it shipped) |
| Raspberry Pi 4 / 400 (Cortex-A72) | supported | [`boards/rpi4/README.md`](boards/rpi4/README.md) (deltas from upstream only) |
| Raspberry Pi 3 | supported on the shared Pi card; booted by the operator on the earlier separate card (2026-12-02), the shared card is unbooted | [`boards/rpi4/README.md`](boards/rpi4/README.md) |
| BeagleBone Black (Cortex-A8) | not yet supported | photos in `boards/bbb/photos/` |

---

## 3. Subsystems

### 3.1 SoC, memory and storage

Per board, in its reference. RW20: [boards/rw20/SYSTEM.md#soc-memory-and-storage](boards/rw20/SYSTEM.md#soc-memory-and-storage).

**Gotcha — Cortex-A8 (RW20, BeagleBone) has no hardware integer divide.** This shapes every static build on those
boards; the Pi 4's Cortex-A72 has one. See [Building for this device](#6-building-for-this-device).

**The SD card is the entire failure surface**, and therefore the entire recovery story. A high-endurance card
(dashcam or surveillance line) is a sensible choice for hardware that gets hard power-cycled, and worth matching
when cloning to a larger card. Card throughput is a per-card measurement (RW20: read about 11.4 MB/s, write about
0.87 MB/s, in its reference): count the flush when timing a write, and note that read speed settles whether an
asset can be streamed rather than loaded, while per-read latency is a separate matter.

### 3.2 Display

**How to drive it.** `/dev/fb0`, memory-mapped, double-buffered. The display path is per board (RW20: legacy
omapfb/omapdss, no DRM/KMS, VRFB rotation, panel timings and the DSS overlay planes:
[boards/rw20/SYSTEM.md#display](boards/rw20/SYSTEM.md#display); Pi: [boards/rpi4/README.md](boards/rpi4/README.md#display)). Apps draw to the
**native display** (RW20: 800×480; an app on a board whose monitor is not fixed may ask for the monitor's own size) and do not use the hardware scaler.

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
--stride <bytes> [--bpp 16]`. **Rows sit at the framebuffer stride, not width×bpp** (measured 2026-11-30: RW20
omapfb 8192 bytes, Pi 4 3200; both 800×480 32bpp, pan 0,0, single-buffered). A packed 32bpp frame
(800×480: 1,536,000 bytes) is the size of two 16bpp pages, so a wrong-bpp decode looks size-correct but is garbage. **Run `fbset | grep geometry`
and believe it** rather than inferring the depth from which app you launched: an app killed
mid-session leaves the panel in a mode nothing running asked for. RGB565 read as 32bpp has a
recognisable signature — R == B with a low G, e.g. (64,8,64), (96,16,96). **A framebuffer grab shows the
primary plane only and misses any hardware overlay or plane** (RW20: the DSS overlays), so overlay work is
checked by looking at the display.

**Visible area.** A bezel may hide part of the panel (RW20: 10–15 px on the top and bottom edges only, measured; see
its reference). Apps never deal with this. `fb_init()` shrinks the drawing surface to the visible rectangle and
`fb_swap()` places it on the panel at the viewport origin, leaving the hidden bands black — so
`fb.width`/`fb.height` and `SCREEN_VISIBLE_*` are the **logical** (fully visible) screen (RW20: 800×450 at
the shipped 15/15/0/0 margins). (`SCREEN_SAFE_*` is a *different* rectangle — visible ∩ touchable;
see [§3.3](#33-touch).) Margins come from `/etc/touch_calibration.conf` line 2, default
`FB_BEZEL_*_DEFAULT` (`native_apps/common/framebuffer.h`; RW20 only, zero on a Pi 4), and are set on-device from
**Control Panel → Display → SCREEN EDGES**.

> **The constraint that actually binds interactive layout is digitizer reach, not the bezel** —
> and the two need not coincide. Touch may not be reported in a band at the edges of the
> *logical* surface, so keep interactive targets out of it; decoration can go to the edge.
> The measured figures live in [§3.3 Touch](#33-touch) and the board reference; do not restate them here.

### 3.3 Touch

**What's there and how to drive it.** evdev at `/dev/input/touchscreen0`. The controller, its handshake and its
register protocol are per board (RW20: Cypress CY8CTMG120 on I2C bus 2, with the measured burst format and the
two-finger bounding-box limit: [boards/rw20/SYSTEM.md#touch](boards/rw20/SYSTEM.md#touch)). A board without a
touchscreen hides the touch tools by capability detection (`control_panel/cp_caps.h`); the wizard and SCREEN EDGES
below apply only where touch exists.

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

Stage 1 is per-axis **piecewise linear** over the whole native panel (RW20: 800×480), bezel included: three
segments joined at two knots fixed at panel `dim/4` and `3*dim/4`. Raw is the controller range (RW20: 12-bit, 0–4095), and four
raw values per axis define the curve — the readings at panel `0`, `dim/4`, `3*dim/4` and `dim-1`:

```text
raw_min .. knot_lo   ->  panel       0 .. dim/4       outer segment
knot_lo .. knot_hi   ->  panel   dim/4 .. 3*dim/4     fitted interior
knot_hi .. raw_max   ->  panel 3*dim/4 .. dim-1       outer segment
```

`touch_map_axis_panel()` is the single implementation; a linear map is the `knot_lo == knot_hi == 0`
sentinel. There is **no affine transform, no rotation, no shear and no bilinear corner
correction** — each axis remains an independent monotone 1-D curve.

The three-segment format exists for one practical reason: changing line 1's field count is the single edit
that silently breaks a component linking a stale `touch_input.o` (the old 4-number `sscanf` returns 4
on an 8-number line and accepts it as a legacy config). Three segments also leave room to model a
genuinely non-linear panel if one ever turns up. (On the RW20 the measured model is linear across the panel and
hard-clipped at the raw limits, with the clipping starting inside the panel, so the fitted endpoints fall outside the
raw range and the curve reduces to one line: [boards/rw20/SYSTEM.md#touch](boards/rw20/SYSTEM.md#touch).)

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
(`fb_set_bezel(fb,0,0,0,0)`) on the full native panel, so a drawn pixel *is* a panel pixel and both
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
fit on the RW20 panel legitimately extrapolates outside it, and the clamp that used to do it asserted raw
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
after changing that file or its touch silently goes stale (see the stale-binary note below for how silently).

**Consequence: drawable ≠ pressable, and a dead band is a fact about the panel rather than a bug.** A band at the
end of an axis can be visible and fully drawable but cannot be pressed, so two rectangles exist —
`SCREEN_VISIBLE_*` (the full logical screen) and `SCREEN_SAFE_*` (visible ∩ touchable). On the RW20 the Y band
is large and the X band much smaller or zero; a non-zero X inset is not a fault, it arises by exactly the same
mechanism as Y, from fitted endpoints falling outside the raw range. Treat every one of these numbers as
per-unit and per-calibration; the reference capture's figures are in
[boards/rw20/SYSTEM.md#touch](boards/rw20/SYSTEM.md#touch).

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

⚠️ **A bezel press cannot locate where clipping starts** — raw hits `4095` whether that is panel 479 or
panel 450 — and nothing inferred *through* a calibration can measure that calibration. Every dead-band
figure this document carried before `touch_raw`'s `INSET` mode existed was wrong for one of those two
reasons, twice in *opposite* directions (a "~11 mm shorter electrode array" computed by mapping bezel
presses through the fit under test; then "every visible pixel is touchable, so a dead band is a bug",
whose clamp made the bottom edge measurably worse). **Design the measurement to answer one question and
state what it cannot answer.**

One further effect, measured on the RW20 reference unit:

- **A stale binary misparses the config instead of failing.** A `vnc_client` built before the 8-number
  line 1 read `0 1020 3074 4095  0 874 3215 4095` as `X [0..1020] Y [3074..4095]`, confining touch to the
  left quarter and the bottom strip — presenting as "touch is broken in vnc_client" rather than as a
  version mismatch. ⚠️ **The discriminator is `(piecewise)` in the binary's `Calibration loaded from:`
  line**, which only 8-number-aware code prints. It is *not* the presence of
  `Touch raw range set (linear):` — that string is live in `touch_set_raw_range()`, the `EVIOCGABS`/RESET
  path, and a current binary prints it whenever the hardware range is set.

### 3.4 Audio

RW20: codec, speaker, mixer controls, `hw:0,0` grants, clicks and level measurements:
[boards/rw20/SYSTEM.md#audio](boards/rw20/SYSTEM.md#audio). The vendor-era OSS `/dev/dsp` shim and its six bugs:
[boards/rw20/STOCK_SYSTEM.md#the-oss-shim-is-buggy-in-six-distinct-ways](boards/rw20/STOCK_SYSTEM.md#the-oss-shim-is-buggy-in-six-distinct-ways).

**The backend is ALSA only, and mixing is userspace.** `native_apps/common/audio_out.c` opens `plughw:N,0` for
`/dev/dspN` (the path-space name the audio resolver maps to ALSA PCM N), through the device's own dynamic `libasound`;
native apps and ScummVM (which links `audio_out.o`) are such clients. `plughw` converts rate, channels and format, so a
client may ask for what suits it: ScummVM 22050 Hz and native games 44100 Hz on the RW20 (`[inferred]` that 22050
halves OPL synthesis cost: arithmetic, never measured). The kernel does not mix on a one-subdevice card (RW20, measured),
so mixing two sounds is userspace work by construction. `audio_device` (`onboard` | `usb` | `auto`, default `auto`)
picks the card; [`native_apps/CLAUDE.md`](native_apps/CLAUDE.md) holds the one-home rule for resolving it.

⚠️ **Our root filesystem restores no mixer state.** It has no `alsa-state` init script (measured on an RW20, `/etc/init.d`
on `.188`), so `asound.state` is read only by a manual `alsactl restore`, and every control the output needs must be set by
the board's boot script (RW20: `device-files/audio-enable`, [boards/rw20/SYSTEM.md#audio](boards/rw20/SYSTEM.md#audio)).

- ⚠️ **`CONFIG_SND_SEQUENCER` is not set on the RW20 kernel**, so ScummVM's `--enable-alsa` is a trap: it is
  MIDI/sequencer support, not PCM output. PCM is hand-written, which is why `oss-mixer.cpp` exists.
- ⚠️ **After a USB audio card is removed, `snd_pcm_avail_update()` lies and `snd_pcm_avail()` tells the
  truth.** Measured 2026-10-01 on `.188` (alsa-lib 1.2.x, ARM, no mmap'd status page, so every query is
  `SYNC_PTR`): `avail_update` returned a frozen positive count with no error for the 25 s watched, while
  `avail` returned `-ENODEV` at once and `snd_pcm_writei` `-EBADFD`. On a healthy stream `avail_update`
  also lags `avail` by up to ~1.8k frames (under one period). `native_apps/common/audio_out.c`
  `alsa_space()` therefore asks `snd_pcm_avail`; a stream that only polls `avail_update` never notices a
  second unplug. Host regression: `native_apps/tests/audio_alsa_lost_test.c` over a stub ALSA header.
- ⚠️ **Test tones must be *self-identifying*.** The first attempt (RW20 phase test, `.188`) played three tones back to
  back and the operator reported *"I think I heard only two"* — which cannot distinguish "one was silent" from "I lost
  count". `audio_phase_test.sh` precedes tone *N* with *N* marker clicks, which made the answer decisive.
- **The two consumers attenuate differently:** the native synth pins a peak of **18000**
  (`AUDIO_PEAK` in `native_apps/common/audio_gen.h`, a constant rather than a shift); ScummVM does `>>1`
  post-mix. On the RW20 speaker the summing is why ~50 % looked about right, but the measured ladder
  ([boards/rw20/SYSTEM.md#audio](boards/rw20/SYSTEM.md#audio)) puts 18000 past clean at every pitch a canned sound
  uses, and no mixer control refunds the loudness that lowering it costs.
- ⚠️ **`/proc/stat`'s *total* column is not a usable CPU denominator on a `NO_HZ_IDLE` kernel with
  `TICK_CPU_ACCOUNTING`:** idle ticks are never sampled, so it under-counts (RW20 measured: three nominal-15 s windows
  reported totals of 1434, 1450 and 1179). Busy ticks are honest; the denominator is wall seconds × `CONFIG_HZ`
  (100 on the RW20 kernel).

### 3.5 Network and power

Ethernet MAC source and the power input differ per board. RW20: [boards/rw20/SYSTEM.md#network-and-power](boards/rw20/SYSTEM.md#network-and-power) (LAN9221 with the MAC in its own EEPROM, 802.3af PoE only, no radio). Wi-Fi exists on the Pi only; its measured traps: [boards/rpi4/README.md](boards/rpi4/README.md#networking-and-bluetooth). The vendor image's host name, network files and mDNS state: [boards/rw20/STOCK_SYSTEM.md#vendor-host-name-network-files-and-mdns](boards/rw20/STOCK_SYSTEM.md#vendor-host-name-network-files-and-mdns).

**Host name.** `set-hostname` (the overlay's `/usr/sbin/set-hostname`) fixes `/etc/hostname` and `/etc/hosts` together (and the vendor image's `/etc/dhclient.conf`), to
loopback-only (`provision.sh --hostname` calls it over SSH, and the unit's own
`S04firstboot-hostname` calls it at the first boot of a card image).

⚠️ **`.local` resolves from Windows but not from WSL**, whose `nsswitch.conf` is `hosts: files dns`
with no mDNS module — so `ssh root@rw09.local` works in PowerShell while the WSL-based build and
deploy scripts cannot resolve it until `libnss-mdns` is installed there.

### 3.6 USB

RW20: [boards/rw20/SYSTEM.md#usb](boards/rw20/SYSTEM.md#usb) (one micro-USB OTG connector, Cortex-A8/OMAP3 MUSB behaviour, the 100 mA budget, enumeration and VBUS). Bluetooth, hubs, the live device tree and application-side input are board-independent: [3.6b](#36b-peripherals-bluetooth-hubs-and-input).

**USB sticks (`device-files/arca-storage`).** The script mounts vfat, ext4 and exFAT sticks (`mount_spec`); `probe_fstype` recognises NTFS and reports it unsupported. ext4 is built in on both kernels; exFAT is a module (`CONFIG_EXFAT_FS=m` in `kernel/config-7.3.4`, and the Pi kernel ships it), and the exFAT mount is owner-only on the RW20 (`fmask=0077`). Measured 2026-12-22/23 through Files on an RW20 and a Pi 400 (the Pi as root and as the unprivileged `arca` user): list, copy both ways, eject, rescan. Host test: `tests/arca_storage_test.sh`.

**Disc images (Files).** RW20 `kernel/config-7.3.4` builds `CONFIG_ISO9660_FS` (Joliet, zisofs) and `CONFIG_UDF_FS` as modules; the Pi kernel ships `isofs.ko` and `udf.ko`. Files offers `.iso`, `.udf` and `.cue` (`fm_name_cd_kind`, `native_apps/file_manager/fm_core.c`), not `.img`, which DOS floppy images share. An image mounts read-only on `/media/cd0`, trying iso9660 then udf; as root (RW20) Files mounts it directly, and as the unprivileged `arca` user (Pi) through the setuid helper verbs `cd-mount` and `cd-umount` (`native_apps/arca_priv/arca_priv_verbs.c`: an absolute `.iso`, `.udf` or `.bin` path, opened with the caller's rights, regular file only, loop read-only, nosuid, nodev). EJECT leaves the empty `/media/cd0` directory behind. Measured 2026-12-22/23 through Files on an RW20 (`7.3.4-arca5`) and a Pi 400: ISO and UDF images mount, list, copy out and eject; on the Pi also as `arca` (ISO only). Not measured: a `.cue` on the Pi, a UDF image as `arca`.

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

**A hung controller is visible only when the host sends it a command, so recovery has two triggers.** During play nothing sends the controller a command: a controller that stops answering logs no kernel error, and its links stay "connected" in the kernel and in BlueZ, so the Bluetooth page shows devices that are gone and they cannot reconnect. `device-files/bluetooth` rebinds the controller (`recover-watch`) on two `hci0` command timeouts within 30 s, and `probe-watch` (a blocking `dbus-monitor` read, no polling) sends one scan when bluez replies `org.bluez.Error.Failed`, so a hang under A2DP reaches that rebind. With only a pad connected nothing fails, and the hang goes unnoticed; workaround: SCAN on the Bluetooth page. **A pad that loses power breaks up an A2DP stream for as long as its link supervision timeout, so pad links get 2 s and audio links keep BlueZ's default.** The default is 20 s (32000 slots), per connection, reset on every reconnect; with it a pad battery pull gave audio breakups at about 3 s and 20 s and a burst near 50 s, and with 2 s the link dropped after 2 s and one ~3 s burst remained, when `bluetoothd`'s input plugin paged the pad once about 30 s after the drop (`control_connect_cb ... Host is down`) (measured on a Pi 400 with a headset, [n=1] per side; the operator accepted the remaining burst). The watcher in `device-files/bluetooth` sets it on `Device1` `Connected=true` for a device with `org.bluez.Input1`, by HCI 0x0C37 through `arca_btlst`; a global `main.conf` `LinkSupervisionTimeout` was rejected because it would hit A2DP too. Restarting the watcher restarts `bluetoothd`: the headset reconnects and the pads did not (the host page fails until a button press). **`hid-xpadneo` is loaded at boot, before any pad connects,** because HID core gives a new device to the first registered driver that accepts it: through `60-xpadneo.rules` alone, the autoloaded `hid-microsoft` holds an Xbox-mode pad first and the rule moves it seconds later. Measurements: [boards/rpi4/README.md](boards/rpi4/README.md).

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
RW20: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#boot-chain-partitions-and-recovery). Raspberry Pi 3 and 4: no U-Boot, the firmware loads the kernel; `kernel/rpi4`, see [Kernel policy](#7-kernel-policy).

### 4.1 The chain

The chain, stage by stage and file by file, is per board. RW20 (ROM, a 12 KB NAND shim, `MLO`, U-Boot, `uImage-system`; the vendor's chain beside ours): [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#the-chain).

### 4.2 Partitions

A card is an MBR with a small FAT boot partition, a log partition and a root partition that is last so it can grow; the layout is `ARCA_LAYOUT` in `lib/arca-identify.sh` (measured on the RW20; on a Pi 4 card the roles follow from the same layout but no card was read back: [boards/rpi4/README.md](boards/rpi4/README.md#card-layout)). RW20 numbers, sizes and the vendor's card: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#partitions).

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

⚠️ **Ctrl+Alt+Del shows a screen, it does not reboot at once.** Mainline's VT keyboard handler sends init SIGINT [inferred from `drivers/tty/vt/keyboard.c`, not read this session]; `::ctrlaltdel:/usr/sbin/arca-ctrlaltdel` in `rootfs/board/arca/overlay/etc/inittab` runs that script, which starts `/opt/games/arca_cad` detached (installed by `native_apps`, no tile). While the screen is up the script reboots on a chord at least 2 s after the screen appeared and ignores an earlier one (a held Del repeats the chord); with no `arca_cad` installed it ends a Wine session by stopping Xorg, else reboots. `arca_cad` runs as root: it `SIGSTOP`s the default user's and the Wine user's processes and Xorg, snapshots `/dev/fb0` and draws over the visible page at the current bpp (`common/fb_attach.c`, no mode change), shows average/peak CPU, memory and temperature from the ArcaMon ring (`sysmon/mon_stats.c`), and takes `EVIOCGRAB` on the input nodes once every key is up (releasing the grab with a key held made the resumed app see a release it never saw pressed: Brick Breaker showed its pause dialog 4 of 4 times, 0 of 3 after the wait). **Esc** restores the frame and `SIGCONT`s everything; **Enter** ends the foreground app (the launcher respawns, or the boot target) or the Wine session; a **second chord** reboots. On the RW20 the retro frontend's DSS overlay plane is hidden while the screen is up (`common/omap_plane.c`, shared with the profile lock). Measured on a Pi 400: chord, Esc, Enter with two default apps, a `SIGSTOP`ped app, ignored repeat and second-chord reboot, all driven with `arca_tap` (uinput). [unverified] A real keyboard's hardware autorepeat and a pad button as the deciding key: `arca_tap` has no `EV_REP`. The generic inittab is card-only (`rootfs/board/overlay-card-only.list`), so an RW20 unit gets the screen from a new card image only; the Pi's inittab already named the script, so `provision.sh` updates it there.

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

### 5.4 Profiles are a lock against tapping, not privacy

Profiles (`native_apps/common/profiles.c`) give each person a folder `<home>/profiles/<id>/` for favourites, pins, hidden tiles, looks, retro and ScummVM saves, while programs stay installed once. **Every PIN, the parent PIN and the restricted-profile app list are enforced in the user interface only**, because every profile is the same account: a profile's files are readable over SSH, in a backup export (`native_apps/backup.d/profiles.item`) and in Files from any unrestricted profile. The text and the docs therefore say "lock", never "private". Four more edges, each from the code:

- **A reboot lands on the picker**, and any profile without a PIN can be picked. A restricted profile is left only through the parent PIN (the admin password when none is set).
- **The idle lock needs the panel to go dark** (`hardware.c` measures the dark time, `common/lock_decide.h` decides): an app that calls `hw_blank_set_enabled(false)` (Clock, Frame, Jellyfin and video playback while playing, Rescue) never blanks and so never locks, and `vnc_client` does the same, so it never locks; ScummVM blanks like a native app but links no lock, so a wake only lights the panel.
- **Wine programs run outside the shared library** as the `wine` account and have no lock screen.
- **Windows game saves live in the shared bottle**, so they are shared by every profile.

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

### 6.6 32-bit userland (any armhf board)

`sizeof(long) == 4` and `time_t` is 32 bits on every armhf board we build for (RW20, BeagleBone, Pi 3; a 32-bit Pi OS image).
Never compute `(now.tv_sec - epoch_0) * 1000000L`: it overflows. Baseline timers to *current* time, not epoch zero.

⚠️ **BusyBox `wc -c` on the Pi's 32-bit system silently wraps at 4 GB**: a larger file or stream is reported modulo 2^32, with no error and exit 0 (measured by the operator on a Pi unit, 2026-12-06; the wrap misled a series of size measurements). Never size anything that can pass 4 GB (an image, a backup archive, a `dd` stream) with `wc -c` on a unit; measure it on the host, or cross-check a device-side size against a second method (`stat -c %s`, `du`) [unverified that those two are exempt].

⚠️ **The unit's BusyBox `tar` has no `-z`, and its `tar` and `unzip` do not refuse `../` or absolute member names: they strip the leading `../` and `/` themselves** (measured on a Pi 3, BusyBox 1.37, 2026-12). Unpack a `.tgz` as `gunzip -c <file> | tar -x -f - -C <dir>`; such a member lands inside the target folder, so a path check on the member list is not what keeps an unpack contained. A symbolic-link member is the one to refuse (`unpack_start`, `native_apps/file_manager/file_manager.c`).

---

## 7. Kernel policy

**Policy, per board.** Compatibility with the vendor kernels is not required on any board.

| Board | Kernel | Where |
|---|---|---|
| RW20 | our own mainline Linux 7.3.4 (operator, 2026-11-15), built by `kernel/build-image.sh` from `kernel/config-7.3.4`, `kernel/patches/` and `kernel/dts/rw20.dts`; the vendor image is 4.14.52 | `kernel/README.md`; history and the 4.14.52 measurements: [boards/rw20/SYSTEM.md](boards/rw20/SYSTEM.md#kernel-history) |
| Raspberry Pi 3 and 4 | pinned `raspberrypi/linux`, no U-Boot; one kernel per model on one card | `kernel/rpi4` |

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
