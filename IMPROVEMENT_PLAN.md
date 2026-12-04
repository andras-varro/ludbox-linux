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

**No request is outstanding.** Past an app's first screen a check is scripted with `arca_tap` (`CLAUDE.md` → *Non-obvious
constraints*); what still needs a human is what an eye or a finger judges, and panel time is the project's scarce
resource: price the check before requesting it, group requests into **one checklist**, split an item when
only part of it is gated, and record the answer with the confidence it was given — "I think it works" is a
hedge, and a verdict is a weaker answer than a description, so say which one the next item needs.

---

## Bugs

Operator reports against v3.2.2 (2026-12-03); not reproduced unless the status says so.

### B83. SELECT drops a native game to its main menu with no confirmation — open, operator report 2026-12-03

Pressing SELECT in a running native game leaves it for the game's main menu at once, losing the session. Expected: the
same confirm-before-leaving step the games give elsewhere. Seen across games, so look for the mapping in the shared input
layer (`native_apps/common/start_menu.c`, `common/gamepad.c`) before any one game. **Done when** SELECT mid-game asks
before leaving, in every native game, by pad and keyboard.

### B84. Ludfin breaks now and then on the Pi 3 and Pi 4 — open, operator report 2026-12-03

Triggers seen: starting the visualiser (low resolution), and sometimes just moving the mouse. Whether it is a crash or a
freeze is not known; read the app's log and `app_stdout.log` on the unit first. **Done when** the cause is named and
neither trigger breaks it.

### B85. Pictures, Import from Jellyfin: the top face button selects — open, operator report 2026-12-03

Everywhere else the bottom face button selects; in this screen the top one (X) does. **Done when** the screen uses the
shared mapping.

### B86. Files: keyboard navigation differs from every other app — open, operator report 2026-12-03

**Done when** `file_manager` moves, selects and backs out with the same keys as the other list apps.

### B87. Mix-bus test GUI: header, exit and navigation unlike the other apps — open, operator report 2026-12-03

**Done when** it uses the shared header, exit path and focus navigation the other apps use.

### B88. Control Panel SSH page shows the password in clear — open, operator report 2026-12-03

The Wi-Fi password field already masks its input. **Done when** the SSH password field masks the same way, through the
same widget.

### B89. Networking stops after an address change until reboot — open, operator report 2026-12-03, future

Joining Wi-Fi and then unplugging the LAN cable leaves the unit without working networking until a reboot. **Done when**
an address or interface change keeps the unit reachable without a reboot.

### B90. Ludkino tile grid stops scrolling and loses posters — open, operator report 2026-12-03

Scrolling down fast: after a while the grid will not go further down, the top-left tile flickers a poster and the other
tiles load none; scrolling up a long way recovers it, after which it moves one screen at a time. Also wanted: PgDn and
mouse-wheel scrolling, here and in the other apps' lists. The list cap (now 3000, `jv_core.h`) is fixed; operator
2026-12-04: a swipe moves about one row, with no free rolling (the drag steps `gtop` by whole rows, `jv_ui.c`, and there
is no fling). **Done when** fast scrolling reaches the end with posters loading, a swipe rolls freely and keeps rolling
after release, and PgDn and the wheel scroll every list; F171 is the intended route.

### B92. The shipped retro cores are in no source offer — open, measured 2026-12-03

The eight libretro cores shipped under `home/root/data/retro/cores/` (pins and URLs in `retro/build-cores.sh`) are GPL
or similar and absent from the source offer (also true of v3.2.1). **Done when** `make-source-offer.sh` archives each
shipped core at its pin with `source-map.tsv` rows, and the built-in check passes `--tree` on a test image.

### B93. make-source-offer.sh silently omits the Buildroot package list — open, measured 2026-12-03

When `buildroot/packages-file-list.txt` is not at `$(dirname legal-info)/build/`, `make-source-offer.sh` leaves it out
without a word, and `check-source-offer.sh --tree` then reports many unmapped files. **Done when** the script refuses
instead, and the release recipe exports that file from the Docker volume next to `legal-info`.

### B94. Ludkino on the RW20: every film plays a black screen with the libavcodec decoder — open, confirmed 2026-12-04

The RW20 software path moved from pl_mpeg to libavcodec (FFmpeg 6.1.2 static, LGPL: `native_apps/build-ffmpeg.sh`,
`jfvideo/vid_dec_lavc.c`; request 800x480 MPEG-1/MP2 at 2.5 Mbit/s, `jfvideo/jv_url.h`; 1:1 draw, `jfvideo/vid_plan.c`).
On the RW20 test unit the stream request returns 200, then `ludkino.log` has no `player:` line and no error (measured); the path fails
silently. swscale's NEON store needs a 16-byte-aligned frame ring (`vid_ring.c`, a SIGBUS without it). **Done when** a film
plays with picture and sound on the RW20, every lavc open/probe failure logs a line, the `player:` stats and CPU are recorded,
and the docs that still describe the RW20 stream as 400 wide (`boards/rpi4/README.md`, `boards/rw20/SYSTEM.md`,
`native_apps/CLAUDE.md` video section) and `make-source-offer.sh` (an FFmpeg row) match.

### B95. Ludkino on the Pi 3: a 0.2–0.5 s picture stall about once a minute — open, confirmed 2026-12-03

Hardware-decoded playback. The decoder is ruled out (measured: its gaps are ring-full backpressure); the player side shows
236 of 240 frames shown per 10 s and an A/V error near 112 ms. **Done when** the present/consumer side of
`jfvideo/vid_player.c` is instrumented over a ten-minute run, the cause is named, and the stall is gone.

### B96. The native_apps build is not at zero warnings — open, measured 2026-12-03

`native_apps/CLAUDE.md` says it is; the build prints pre-existing `-Wformat-truncation` warnings (`log_sources`, `arca_tap`,
`file_manager`, `jf_ui`, `jf_core`, `jv_ui`, `retro_*`). **Done when** `build-and-deploy.sh` prints none.

---

## Features

Userspace.

---

### F145. Update a unit from a bundle — open, operator request 2026-10-10, not designed

Two package kinds: a ready-to-use generic card image (`.img`) and a bundle update. The bundle update installs only what changed
(per component), and the upstream it fetches from is configurable (today `deploy-all.sh --from-release` fixes one). A bundle-based
update normally avoids reflashing, so the unit keeps its host keys. **Done when** a unit updates from a bundle with only the changed
components installed, from a configured upstream.

Operator 2026-12-04, three more parts, in this order:

1. **Pi 3 and Pi 4 updates.** The device side already picks its asset by board: `device-files/arca-update` `board()` reads
   `/proc/device-tree/compatible` and asks for `<stem>-update-rw20` or `-rpi4` (a Pi 3 also maps to `rpi4`). The gap is
   `release.sh`, which builds and signs only `UPDATE_BOARD=rw20`. Build, sign and publish one asset per board, each with
   that board's provision groups (`arca_provision_board_groups`); a board-specific step goes in the asset's own plan.
2. **Kernel and deeper system parts**, with a way back: the RW20's U-Boot fallback kernel and the Pi's `tryboot`
   (boot the new kernel once, commit only after it comes up). Not designed.
3. **Hybrid update signing, Ed25519 plus ML-DSA**, both required to verify, through OpenSSL (no own cryptography, no
   separate library); today `native_apps/update/arca_sigtool.c` is Ed25519 only. Needs an OpenSSL with ML-DSA (3.5+) on the
   device and on the signing host: check the Buildroot version. TLS and SSH key exchange get post-quantum groups by keeping
   OpenSSL and OpenSSH current.
4. **Side-loading for testing:** apply a signed update from a USB stick (`usb0/update`) and from one fixed directory on
   the device, through the same verify-backup-install path as a download.

Operator 2026-12-04: the kernel update with fallback may be implemented and tested on the three desk test units (RW20 and
both Pis); they exist for this.

### F171. One shared tile grid for posters and thumbnails — open, operator request 2026-12-04

Ludkino's poster grid (`jfvideo/jv_ui.c`) and the Pictures library (`frame/frame.c` `library_grid`, its own paged
four-column grid that acts at the release point only, so a swipe opens a picture) are two copies of one control. Build
`common/tile_grid.c` beside `icon_grid.c`: a pure model plus draw like `list_view`, a source with count/cell/image/has-more,
events changed/tap/activate/need-more/long-press, touch through `LvDrag` and the `IconGridGesture` rule (a swipe never
activates), pixel scrolling that follows the finger with fling (B90), central key repeat, and a scroll or paged mode the
**app** picks at init (not a user setting). Ludkino and Pictures move first; the launcher and Control Panel home move onto
the paged mode later. **Done when** both apps use it, a swipe rolls freely and never opens a tile, and host tests cover
the gesture and both modes.

### F172. Ludkino picks its decoder by capability, not by board name — open, operator request 2026-12-04

Today `jfvideo/jfvideo.c` sets `cfg.lavc = !cfg.hw && board_profile() != BOARD_RPI4`, and the requested stream size is
per board (`jfvideo/jv_url.h`). **Done when** a V4L2 memory-to-memory decoder that is present is used, libavcodec is the
fallback on any board, and the stream request follows the screen and the chosen decoder.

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

### Potential ideas (not planned)

Recorded so they are not lost; none has an owner or a design.

- Meeting or home dashboard: clock, weather and a calendar (ICS) feed, with the red and green LEDs as busy and free, the device's original role.
- Home Assistant or MQTT control panel: buttons on the touch screen, state shown on the LEDs. Operator decision: Alexa integration is not a goal (no public local API).
- Notification display: an HTTP push (for example ntfy) shown on screen with an LED flash.
- Touch drawing board or whiteboard.
- Ambient sound or white-noise generator on `common/audio_gen.c`.

## Structural and cleanup

### C10. Make a deep game state reachable without playing to it — open

`brick_breaker`'s indestructible bricks only exist from **level 5 up**, so verifying them costs a full
play session of somebody's time. A `--level N` argument or a debug entry in the pause dialog turns it into
one launch, and would serve any future level-dependent bug; generalise to the other games where a state is
expensive to reach. **Operator ruling: a test-only command-line switch is acceptable** — the launcher
passes no arguments, so such a flag is reachable over SSH and deliberately not from the panel, which is
what a test entry point wants. `brick_breaker` already has both halves (`--test` and a pause toggle), so
its level-5 problem is open on the level number, not on the mechanism. A pause-dialog toggle (the shape
Office Runner's TRAINING toggle in `platformer.c` uses) is reachable by `arca_tap` taps, so a mode
with no CLI entry is still script-checkable; a CLI switch only makes the deep state cheaper to reach.

### C15. The bare plan-ID scan collides with function-key names — open, measured 2026-09-03

`bare_sites()` in `tests/doc_check.sh` matches an `F`-numbered ID in parentheses or after `see`/`is`/
`was`, and F1-F12 are key names as well as plan IDs here — a ScummVM key-table row such as
`Save/load dialog (F5)` counts as a citation, and it turns into a dangling one the moment an entry of that
number closes. **So the reported citation count carries false positives, and the next F-numbered entry to
close can fail the gate on unrelated documentation.** Narrow the scan rather than excluding a file: a hit
on a line that also carries a key-binding marker (`Ctrl+`, `Alt+`, `Shift+`), or one inside a two-column
key table, is not a citation. ⚠️ Needs a control in both directions — a real bare citation must still fire,
and it must fire in a file of the same kind, or the scan goes blind where it used to see.

### C20. Shared controls: fold the per-app tuning into the widgets — open, read-only audit 2026-12-04

The same tuning is repeated around the shared controls; each becomes a widget option or helper: (1) the list focus glue
(`active`, `ring_hidden`, `tap2_any` set by hand per zone, seven sites in five apps; retro_picker's ring never hides) into
one helper or `uz_input`; (2) JUMP as activate behind a `list_view` option, deleting Control Panel's `cp_list_fold_keys` and
the Pictures workaround; (3) tap-able page arrows owned by `list_view`, replacing the own up/down buttons in three Control
Panel pages and Ludkino; (4) top-bar helpers (touch, the clock tick, adding it as a zone), repeated in six apps;
(5) one `icon_grid_touch` call for the launcher and Control Panel home; (6) `lv_mark_set` for Ludfin and Backup.
Row content, the Files mark keys, two-pane switching and Control Panel's focus model stay in the apps. **Done when** each
is in the widget and no app keeps a copy.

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
