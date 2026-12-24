# screen_mirror — authoring guide

Rules and traps for the screen mirror. Device facts are in
[`../SYSTEM_ANALYSIS.md`](../SYSTEM_ANALYSIS.md). Open work is in
[`../IMPROVEMENT_PLAN.md`](../IMPROVEMENT_PLAN.md).

`arca_mirror` serves a copy of the display to a browser at `http://<ip>:5800/` (noVNC) and
to any VNC viewer on port 5900. It reads the display read-only (the KMS scanout buffer, or `/dev/fb0`
without KMS, see Capture source), converts each frame to the RFB pixel
format (`mirror_fb.c`) and marks changed 32-pixel tiles. It is **view-only**: pointer, key and clipboard
input is dropped, unless it is started with `--control` (see Remote control). It is a LibVNCServer
program and links the static libraries `../vnc_client` builds into `deps/`, plus
`../native_apps/common/product.c` for the desktop name (also the page title, `$DESKTOP` in `index.vnc`).

## Build and deploy

```bash
../vnc_client/build-deps.sh           # once: LibVNCServer, zlib, libjpeg-turbo into ../vnc_client/deps/
./build-and-deploy.sh                 # build only; fetches noVNC into www/ when absent or another version, copies index.vnc in
./build-and-deploy.sh <ip>            # build + deploy + start (no reboot)
./build-and-deploy.sh --bundle <dir>  # stage into an offline bundle (release.sh does this)
```

The deploy installs `/opt/screen_mirror/arca_mirror` and `/opt/screen_mirror/www/`, owned by root, plus
the init script and its boot link from the `mirror` group of `../device-files/provision-rules.conf`
(`/etc/init.d/screen-mirror`, `/etc/rc5.d/S93screen-mirror`). It stops the service before copying and
starts it after; start does nothing while the key is off. **It never writes
`/opt/screen_mirror/password` or the config.**

## Switch, password, ports

- **The switch is `screen_mirror=on` in `/opt/games/arca_config.conf`**; absent or any other value is off.
  `screen_mirror_control=on` (same rule, only read while the mirror is on) adds `--control` and loads the
  `uinput` module. The Control Panel page writes both and calls `/etc/init.d/screen-mirror {start|stop|restart|status}`.
- **The password** is `/opt/screen_mirror/password`, mode 0600, one line of 1 to 8 printable characters
  with no space, typed on the Control Panel page (masked keyboard, entered twice, written by temp file and
  rename, the running service restarted, which logs every viewer out). The init script never creates it, and the page never shows it,
  only whether one is set (the Control Panel runs as the unprivileged user and cannot read the 0600 file, so it takes that state from the privilege helper's status). The page refuses to switch the mirror on without one. VNC passwords are at most 8
  characters, and `arca_mirror` refuses to start on a longer or empty first line.
- **Ports are fixed**: HTTP 5800 (noVNC and its landing page `index.vnc`, where LibVNCServer substitutes
  `$PORT`), RFB 5900.
- **VNC authentication is not encryption.** The challenge response hides the password, but the screen
  travels in clear text and a short password is guessable offline from a captured exchange: **LAN only,
  never forward the ports to the internet.**
- `start` exits nonzero with one stderr line when the key is on and the daemon cannot run (binary or
  `www/` missing, no valid password file (absent, empty, or a first line over 8 characters), process gone right after it was started). The daemon's stderr goes to
  `/var/run/screen-mirror.log` (tmpfs), truncated at each start.

## Capture source

- **A KMS device wins over the framebuffer device.** At start and at every retry `mirror_drm_find` takes the
  first `/dev/dri/cardN` whose `DRM_IOCTL_MODE_GETRESOURCES` reports a connector (the render-only card has
  none). Without one the daemon reads `--fb` (default `/dev/fb0`) through `grab_fbdev`, the path of every
  kernel without KMS and of the RW20 board.
- **`arca_mirror --snapshot <file|->` is the one-shot of the same capture** (`snapshot()`): `mirror_drm_find`,
  `mirror_drm_open`, one `mirror_drm_frame`, written as a binary PPM by `mirror_ppm_write`; no password, web
  directory or switch needed, and a running daemon or the app holding the card is not disturbed. Exit 1 with
  a reason when there is no KMS device or no readable frame (it never reads fb0). `fbshot.sh` uses it on a KMS board,
  where the app scans out its own buffer and fb0 shows a stale frame.
- **No source yet is not an error.** `vc4` is a module and the daemon starts at boot, possibly before it
  loads. With neither source ready the RFB screen is `NO_SOURCE_W` x `NO_SOURCE_H` and black, one line
  (`no display yet ...`) is logged, and the search repeats every `SOURCE_RETRY_US` until one is found
  (`capturing from <source>`). A source that vanishes (`ENODEV` from the card, `ENOENT` opening it) is
  dropped the same way and found again.
- **The KMS grab uses raw DRM ioctls, no libdrm** (`mirror_drm.c`). The card is opened read-only with
  `DRM_CLIENT_CAP_UNIVERSAL_PLANES`; the frame is the framebuffer on the primary plane (property `type`) of
  an active CRTC, looked up again on every grab, described by `DRM_IOCTL_MODE_GETFB2` and mapped with
  `MAP_DUMB` and a read-only `mmap`. Only linear XRGB8888, ARGB8888 (alpha ignored) and RGB565 are
  readable (`mirror_drm_fmt`). Another format, a modifier other than linear (a tiled X server buffer) or a
  buffer that cannot be mapped shows a black frame of the framebuffer's size, and one line is logged per
  streak, not per framebuffer id.
- **`GETFB2` hands out buffer handles only to root or the master**, so the daemon runs as root (the init
  script, `arca_priv`) and gives up the master the kernel assigns to the first opener of a card
  (`DRM_IOCTL_DROP_MASTER` right after open): an app opening the card later must become master to
  modeset. Every `GETFB2` returns new GEM handles; they are closed at once, and the `MAP_DUMB` offset
  names the buffer behind them. The same offset keeps the mapping, a new buffer unmaps the old one and
  maps itself, and a mapping is dropped while nothing is scanned out.
- **The card is open only while a viewer is logged in.** An open descriptor keeps the kernel from
  restoring the console when the last app closes the card, and a mapping keeps its buffer alive.
- **The mirror takes the size of the frame it shows.** Under KMS that is the app's own buffer, before the
  display hardware scales it, so a viewer's coordinates are the app's coordinates. `fit_size` resizes the
  RFB framebuffer between grabs; `rfbNewFramebuffer` repaints it and sends the new size to clients that
  take it (noVNC does; a viewer that does not keeps its old size, inferred). The pointer path reads the
  size when the event arrives, so it follows.

## Logging and the event loop

- **LibVNCServer's `rfbLog` is silenced and `rfbErr` is rate-limited** (`RATE_MAX_LINES` per `RATE_WINDOW_US`, in
  `arca_mirror.c`): the library logs one line per HTTP file and statistics on every disconnect, and a
  hammered login would otherwise grow the log. The program's own messages are unaffected.
- **The main loop slices its wait while HTTP is busy.** `rfbProcessEvents` polls the HTTP sockets once
  per call with no wait while the RFB `select` blocks for its whole timeout, so a page of many files
  loads at about one file per frame period. While an HTTP connection is open or was seen within
  `HTTP_BUSY_US`, the wait is capped at `HTTP_SLICE_US`; idle, it is the full frame period.
- **An HTTP accept gate keeps a page's parallel requests from killing each other.** When the HTTP
  listen socket is readable, `rfbHttpCheckFds` (LibVNCServer 0.9.14 `httpd.c`) closes the open
  `httpSock` and accepts the new connection, so a browser opening several requests at once drops the
  ones in flight. While a connection is open and younger than `HTTP_HOLD_US`, the main loop swaps an
  `eventfd` that is never readable in for the listen sockets around each `rfbProcessEvents`; the waiting
  connections queue in the kernel and are accepted afterwards. `arca_mirror` exits 1 with one line when
  the `eventfd` cannot be created.
- **Only a logged-in viewer starts the grab.** Frames are grabbed while at least one client is in
  `RFB_NORMAL`; a login page waiting for its password is a connected client and costs no frames.
- **A static screen is grabbed at the slow rate.** After `IDLE_AFTER_US` without a changed tile the
  frame period becomes `IDLE_PERIOD_US` (or the `--fps` period when that is longer). The first changed
  frame, and with control any key or pointer event from a viewer, restore the full rate; input during a
  slow wait cuts it short. A change made at the unit while the mirror is slow shows up to one slow
  period late.
- **A viewer that vanishes is dropped by TCP keepalive.** A laptop that sleeps or loses Wi-Fi sends no
  close, and while the screen is static nothing is sent to it either, so its socket never errors and the
  grab would run for it indefinitely. Every RFB socket (in `newClientHook`) and every HTTP socket gets
  keepalive probes and an unacknowledged-data timeout (`KEEPALIVE_*`, `UNACKED_TIMEOUT_MS`).
- **Each frame is copied out of the framebuffer row by row before it is converted.** The mapping is
  uncached, and reading it pixel by pixel in the conversion costs several times more than one bulk copy
  per row (measured on a Pi 4 with the framebuffer device, 2026-12-07; the KMS buffer is copied the same
  way).

## Remote control

`--control` (passed by the init script when `screen_mirror_control=on`; the Control Panel page writes
that key and restarts the service) makes a viewer's keyboard and mouse act on the unit.

- **Three uinput devices are created once, before `rfbInitServer`**: `arca-mirror virtual keyboard` (all
  key codes), `arca-mirror virtual pointer`, an absolute pointer (`ABS_X` and `ABS_Y` over
  0..`MIRROR_ABS_MAX`, the wheel, left, right and middle buttons, `INPUT_PROP_POINTER`, no `BTN_TOUCH`),
  and `arca-mirror virtual mouse`, a relative mouse (`REL_X`, `REL_Y`, `REL_WHEEL`, the same three
  buttons). The pointer declares `EV_MSC`: joydev (`drivers/input/joydev.c`, `joydev_dev_is_absolute_mouse`)
  leaves an absolute mouse alone only when its event types are one of a few exact sets, and with the
  wheel's `EV_REL` that set includes `EV_MSC`; without it the pointer also gets a `js` node. The mouse
  declares `EV_MSC` as well.
  All are `BUS_VIRTUAL` with vendor and product 0. Apps rescan `/dev/input` periodically
  (`INPUT_SIG_CHECK_MS`), so devices made at daemon start are found everywhere. `input_classify`
  (`../native_apps/common/input_scan.c`) takes an absolute device with a left button and no `BTN_TOUCH`
  as a mouse; with a touch bit it would be a touchscreen, which no mouse reader opens. The relative
  device is a mouse everywhere (`REL_X`, `REL_Y` and a left button): the Control Panel input page lists
  it, the launcher cursor moves by it through `gamepad.c`'s sensitivity and acceleration, and a reader
  that caps its mice (the retro frontend takes two) can skip a physical mouse when control is on.
  `arca_mirror` exits 1
  with one stderr line when any cannot be made (no `uinput` module, no node); it never falls back to
  view-only. All are destroyed at shutdown, after every held key and button is released; a viewer that
  disconnects releases them too.
- **The password is entry 0 of LibVNCServer's password list, and `authPasswdFirstViewOnly` is 1 only with
  control.** LibVNCServer 0.9.14 (`main.c`, `rfbCheckPasswordByList`) marks a login at or above that index
  view-only and then drops its key and pointer events before `kbdAddEvent` and `ptrAddEvent` run, so at 0
  control silently does nothing.
- **Keys** map from X11 keysyms to Linux key codes in `mirror_input.c` (US layout; a keysym with no key
  is dropped). The key that went down is the key that comes up, so Shift released first still releases
  the letter. At most `MIRROR_HELD_MAX` keys are held at once; further downs are ignored.
- **The pointer is absolute until a viewer asks for relative motion.** Each pointer event writes the viewer's position as `ABS_X` and `ABS_Y`,
  scaled from the served framebuffer size to 0..`MIRROR_ABS_MAX`, then the button edges, then the wheel
  detents (`mirror_ptr_event`). The position goes first, so a click lands where the viewer clicked. The
  apps map the value back to framebuffer pixels and then through the rotation and the view origin, the
  chain touch uses (`input_abs_point` in `input_scan.c`), so the pointer is where the viewer points from
  the first event on, also after an app switch. The fixed range keeps the device valid when the served
  frame changes size.
- **Relative mode follows the QEMU Pointer Motion Change pseudo-encoding (-257), per client.** A client
  whose latest SetEncodings lists -257 is relative: the server sends it one FramebufferUpdate with a -257
  rectangle (x 0, y 0, the framebuffer size) and reads its PointerEvent x and y as a signed delta plus
  `MIRROR_REL_CENTER` (0x7FFF), written as `REL_X` and `REL_Y` to the mouse device (`mirror_rel_event`;
  a button change without motion sends 0x7FFF twice). Buttons and wheel behave as in absolute mode, on
  the mouse device. A later SetEncodings without -257 returns the client to absolute with no message.
  LibVNCServer 0.9.14 has no SetEncodings hook, so a protocol extension (`g_motion_ext`) records the
  message number that listed -257 per client (`MirrorMode`, in `cl->clientData`) and `client_sync` compares
  it with the client's SetEncodings counter (`rfbStatLookupMessage`) before each pointer event and after
  each `rfbProcessEvents`; the rectangle is written under the client's `sendMutex`, after its pending
  update bytes. Each mode change releases the held buttons of both pointer devices.
- **Known effects** (measured on a Pi 4 with framebuffer grabs, 2026-12-07, unless marked). The pointer
  lands on the viewer's point in the launcher, the Control Panel and the ScummVM GUI; ScummVM's theme
  arrow draws its first row one pixel below its hotspot, and after a start ScummVM's arrow stays where
  ScummVM puts it until the first pointer event. The retro frontend reads only relative mouse motion
  (`../retro/README.md`), so the absolute pointer does not move inside a core; the relative mode is
  the one that does (inferred); X apps are not checked.
  In relative mode (measured with headless Chrome, whose real pointer lock is refused, so the page's
  lock was stubbed) the locked moves arrive on the mouse device as `REL_X` and `REL_Y` summing to the
  page's `movementX` and `movementY` divided by noVNC's display scale (page pixels per framebuffer pixel),
  a button as its two edges, and after the lock is left only absolute events follow. In desktop Edge the
  real lock engages and the unit's arrow follows the motion (operator, 2026-12-08); above
  `mouse_low_threshold` counts per poll it moves faster than the hand: the browser's motion already carries
  the desktop's pointer acceleration (inferred), and `gamepad.c` applies the unit's mouse sensitivity and
  acceleration (`input_config_defaults`) on top, as for a physical mouse.
  The Control Panel input tester reads only `EV_REL` and shows the pointer's buttons but no motion. A
  viewer without the cursor pseudo-encoding draws LibVNCServer's X cursor into the picture. The virtual
  keyboard takes a player slot (P1 to P4, `native_apps/common/input_slots.h`) for as long as control is on.
- **Control widens what the password protects.** VNC authentication is an 8-character password over an
  unencrypted link: with control on, anyone on the LAN who has it can type and click on the unit.

## noVNC

`fetch-novnc.sh` downloads the pinned release, checks its sha256, unpacks it into the gitignored `www/`
(without tests and docs) and adds the tracked `index.vnc` and `relative-mouse.js`. It strips the SVGs'
`inkscape:export-filename` (a path on the noVNC author's machine, which the release leak gate
refuses) and fails when any `/home/` path is left. It writes the sha256 of
itself followed by `relative-mouse.js` to `www/.fetch-id`, which `build-and-deploy.sh` compares with the
current pair to decide whether to fetch again.

**One module for relative mouse mode.** `relative-mouse.js` is loaded by a single
`<script type="module">` tag that `fetch-novnc.sh` adds to `vnc.html` after the error handler (and counts).
It wraps `RFB.prototype._sendEncodings`, `_handleRect`, `_handleMouse`, `_sendMouse` and
`RFB.messages.clientEncodings`, and uses `RFB.messages.pointerEvent`, `extendedPointerEvent` and
`RFB._convertButtonMask`; `fetch-novnc.sh` fails when `core/rfb.js` or `app/ui.js` lacks one of them, and
the module logs an error and adds no button when one is missing at run time. A control-bar button locks the
pointer to the canvas and adds -257 to the SetEncodings list. Nothing is sent as relative until the
server's x=0 rectangle arrives; with no answer within about a second the lock is left and the status line
says the unit offers no relative mode. A refused lock (`pointerlockerror`) leaves the mode at once and
the status line says the browser refused it; the
promise Chrome's `requestPointerLock` returns is caught, because noVNC's error handler
(`app/error-handler.js`) covers the viewer with its error page on any unhandled rejection. Locked mouse movement goes out as offsets from 0x7FFF (large moves
are split into 16-bit steps); Esc leaves the lock, drops -257 from the list and noVNC's absolute handling
resumes.

**One change to noVNC: a rejected password is forgotten.** `index.vnc` opens the viewer with
`reconnect`, so a tab survives a service restart (the REMOTE CONTROL switch, a reboot). noVNC 1.7.0
(`app/ui.js`) reconnects with the last password and its `securityFailed` handler does not stop that, so
a tab open across a password change would retry the old password forever and never ask. `fetch-novnc.sh`
clears `UI.reconnectPassword` in that handler, so the next attempt opens noVNC's password dialog, and
fails the fetch when the handler is not there to change.

**To bump noVNC:** change `VERSION` and `SHA256` in `fetch-novnc.sh` (the hash of the new release
tarball, measured), run `./build-and-deploy.sh`, and check the page in a browser. The licence text
(`www/LICENSE.txt`) travels with the files; the NOTICE section in `../release.sh` names the version.

## Tests

`../tests/arca_screen_mirror_test.sh` grades the init script through a stub daemon;
`../native_apps/tests/mirror_fb_test.c` grades the pixel conversion, the tile diff, the DRM format
acceptance and the mapped span of a DRM buffer;
`../native_apps/tests/mirror_input_test.c` grades the keysym map, the held-key table, the absolute and relative pointer models and the mode
sequence (list, rectangle, back to absolute). Blind: BusyBox's `sleep` on a unit, the uinput devices and
how the apps classify them, the SetEncodings and rectangle exchange with a real client, the HTTP gate,
`relative-mouse.js` in a browser (`fetch-novnc.sh` checks only that the noVNC names it uses exist), the
daemon against a real framebuffer and browser, and the whole KMS path on a `vc4` unit (`GETFB2` as root,
mapping a scanout buffer, master and console restore, a size change in a viewer).
