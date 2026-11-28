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

**One request is outstanding: the first Raspberry Pi 4 boot (F171)**, which needs a Pi with a TV and the DSI panel rather than a RoomWizard. Past an app's first screen a check is scripted with `arca_tap` (`CLAUDE.md` → *Non-obvious
constraints*); what still needs a human is what an eye or a finger judges, and panel time is the project's scarce
resource: price the check before requesting it, group requests into **one checklist**, split an item when
only part of it is gated, and record the answer with the confidence it was given — "I think it works" is a
hedge, and a verdict is a weaker answer than a description, so say which one the next item needs.

---

## Correctness and verification

### B78. A key or pad-button press released within one poll is lost — open, confirmed 2026-11-26 in QEMU

`latch_key()` and the pad path in `common/gamepad.c` store the button's level, and `compute_edges()` derives `pressed` from that
level once per poll, so a press and its release read in the same poll leave no edge. **The mouse left button already has the
rule** (`mouse_left_down_ev`: a down event that ends released within the poll is a whole click); keys and pad buttons do not.
Measured in QEMU `raspi2b` on the rpi4 image: `sendkey right` (press and release about 10 ms apart in a raw evdev capture) does
nothing in the launcher, `sendkey right 300` moves the ring. [inferred] A loop idling at `FRAME_DELAY_IDLE_US` (`common/common.h`,
100 ms) can drop a quick tap by hand the same way on either board; not measured with a finger. **Done when** a per-button
down-event bit reports `pressed` and `released` for a press that ends within the poll, with a host regression that feeds a press
and its release into one poll and fails on the current source.

### B79. Hints name a touch gesture on a board without touch — open, confirmed 2026-11-26 in QEMU

An rpi4 card on HDMI is driven by pad or keyboard and `touch_present()` (`common/touch_input.h`) is false, but hints still ask
for a tap: Clock's `TAP FOR MENU` (`clock/clock.c`; any key opens the menu, measured in QEMU), and Brick Breaker's
`TAP TO LAUNCH BALL` has the same shape in the source [unverified on screen]. `grep -n '"[^"]*TAP' native_apps/*/*.c` lists the candidates; a hint that names an on-screen button
(`TAP SCAN`) still reads right with a focus ring. **Done when** every gesture hint is chosen by `touch_present()`.

### B80. The host gate fails on a clean Ubuntu 24.04 host — open, confirmed 2026-11-26

Measured in Ubuntu 24.04 WSL2 (util-linux `sfdisk` 2.39.3, `arm-linux-gnueabihf-gcc` 13.3.0, `shellcheck` 0.9.0) on an unchanged
clone, each failure reproduced alone:

- `tests/check_arm_safe_test.sh` prints only "fixture build failed (clean)": the fixture compile (`-mthumb -march=armv7-a`,
  stderr discarded) fails with `'-mfloat-abi=hard': selected architecture lacks an FPU`, because the armhf compiler defaults to
  hard float and `armv7-a` names no FPU. Fix: `-mfloat-abi=soft` (or `-mfpu=vfpv3-d16`) on both fixture lines, and keep stderr.
  The `idiv` fixture after it has not run on this host.
- `tests/card_layout_test.sh` "p2 start +2 sectors is rejected" and "p3 start +2 sectors is rejected": the shifted partition
  keeps its size, so the table overlaps and runs past the image, and `sfdisk` refuses to write it (`No free sectors available`).
  Fix: shrink the shifted partition by the same two sectors, so only its start is wrong.
- `tests/arca_identify_test.sh` exits 2: its "p2 moved" case skips on the same refusal, and `MIN_CASES` drops only when `sfdisk`
  is absent. The card_layout fix clears it. ⚠️ **While a harness error stands, phase 2 of `tests/run-all.sh` returns without a
  word**, so on such a host the full gate grades no C regression; `./tests/run-all.sh --only=ctests` runs them.
- The shellcheck ratchet baseline matches 0.7.0, and 0.9.0 reports file/code pairs over it on unchanged files. Fix: pin the
  version in `setup-build-env.sh`, or record it with the baseline.

**Done when** `./tests/run-all.sh` on a fresh 24.04 host fails only on what the tree changed.

## Features

Userspace.

---

### F137. Users other than root — open, operator wish 2026-10-09, not designed

The operator wants root not to be the default user on our root filesystem. Operator's answer, 2026-10-10: a normal user and
root; normal operation runs as the user; a change such as the SSH settings needs root (type the root password) and then runs as
root, like `sudo`. That touches `/dev/fb0`, `/dev/input`, `/dev/dsp`, `/dev/watchdog` and the `arca-app` respawn loop. If it
is too much effort it goes last. The terminal app (`native_apps/terminal/`) runs `/bin/login`, so it grants exactly what the accounts grant. **Done when** it is designed together with the operator and built.

### F145. Update a unit from a bundle — open, operator request 2026-10-10, not designed

Two package kinds: a ready-to-use generic card image (`.img`) and a bundle update. The bundle update installs only what changed
(per component), and the upstream it fetches from is configurable (today `deploy-all.sh --from-release` fixes one). A bundle-based
update normally avoids reflashing, so the unit keeps its host keys. **Done when** a unit updates from a bundle with only the changed
components installed, from a configured upstream.

### F160. Does BT/USB audio need the speaker's `>>1` ceiling? — open, operator decision 2026-10-24

`AUDIO_MASTER_SHIFT` (`common/audio_gen.h`, set in `common/audio.c`) halves every output: it is the internal speaker's ceiling,
but it is spent on BT and USB sinks too, which is 6 dB of headroom they may not need. The system volume's top step (+12 dB,
soft-limited) already sounds right on a BT speaker [operator, by ear]. **Next:** an A/B on one BT and one USB sink, shift 1 vs 0
at the same volume step, listening for clipping and limiter pumping. **Done when** the shift per sink class is decided and, if it
differs, set by the output route rather than the app.

### F106. Support BeagleBone Black boards — open, operator idea 2026-10-01, future

The operator inherited many BeagleBone Black boards (photos: `beaglebone/image/beaglebone-black-board-{1,2}.jpg`). **Measured from the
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

### F171. Raspberry Pi 4: first boot on hardware — open, not run on a Pi

`rootfs/make-card-image.sh --board rpi4` builds the card, and its userland is smoke-tested in QEMU `raspi2b` only: board
detection, growroot to the end of the card, the launcher and Clock by keyboard. QEMU covers neither the Pi firmware stage nor the
SoC's display, touch, audio, radio or watchdog, and the full `rcS` boot does not finish there [inferred: the watchdog fires under
TCG]. Unverified on hardware: HDMI scaling and aspect, the DSI panel and its touch, which PCM `audio_out` picks for HDMI and the
jack, Ethernet, a Bluetooth pad, growroot on a real card, the Shutdown tile, a watchdog reset. **Done when** one Pi 4 has booted
the image on HDMI and on the DSI panel with each of those checked, and the measured facts are in their homes: `SYSTEM_ANALYSIS.md`
and `HARDWARE.md` describe the rw20 only.

### F172. Wi-Fi on the Pi 4 — open, not designed

The rpi4 card carries the `brcmfmac43455` firmware and the kernel builds `CONFIG_BRCMFMAC=m` (`kernel/rpi4/arca.config`), but
there is no Wi-Fi client: `rootfs/configs/arca_defconfig` selects no `wpa_supplicant` and nothing configures `wlan0` (grep of
`rootfs/`). Open: where the network name and key come from (a file on p1 written before the first boot, or a Control Panel page),
and how a package only the Pi uses stays off the rw20, which has no radio. **Done when** a Pi joins a WPA2 network from a setting
made without SSH, by a path the operator chose.

### Potential ideas (not planned)

Recorded so they are not lost; none has an owner or a design.

- Meeting or home dashboard: clock, weather and a calendar (ICS) feed, with the red and green LEDs as busy and free, the device's original role.
- Home Assistant or MQTT control panel: buttons on the touch screen, state shown on the LEDs. Operator decision: Alexa integration is not a goal (no public local API).
- Notification display: an HTTP push (for example ntfy) shown on screen with an LED flash.
- Touch drawing board or whiteboard.
- Ambient sound or white-noise generator on `common/audio_gen.c`.

## Structural and cleanup

### D19. A Pi 4 card cannot be published yet — open

Both gaps are on the release path only; the card builds without them.

- `rootfs/make-source-offer.sh` emits neither `linux-rpi` nor `rpi-firmware`, the components `rootfs/source-map.tsv` maps a Pi
  card's kernel, modules and p1 firmware to, so the offer for a Pi card is not assembled ([`LICENSE.md`](LICENSE.md), the Pi
  kernel paragraph). Fix: add both components to `make-source-offer.sh`, and check the result with `check-source-offer.sh`.
- The licence of p3 `/lib/firmware/brcm/brcmfmac43455-sdio.txt` is an open question in `LICENSE.md`'s Pi firmware table:
  `debian/copyright` in `RPi-Distro/firmware-nonfree` gives it to Cypress by one glob and lists the upstream NVRAM files as GPL-2.
  Fix: settle it from that package's history and record the answer there.

**Done when** `check-source-offer.sh` passes a Pi card's offer and `LICENSE.md` holds no open question for the Pi card.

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
