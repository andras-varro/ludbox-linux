# native_apps — authoring guide

Guidance for writing code in this directory. Device facts live in
[`../SYSTEM_ANALYSIS.md`](../SYSTEM_ANALYSIS.md); open bugs and planned work live in
[`../IMPROVEMENT_PLAN.md`](../IMPROVEMENT_PLAN.md); what each app *is* lives in
[`README.md`](README.md). This file is only about **how to write correct code here**.

`native_apps/` = a shared C library (`common/`) + games + on-device tools + the launcher.

## Build

```bash
./build-and-deploy.sh                          # build only
./build-and-deploy.sh <ip>                     # build + deploy
./build-and-deploy.sh <ip> set-default         # + make it the boot app
```

`set-default` is the only mode this script accepts. Cleanup and boot-service install live in
`../provision.sh`.

All targets compile with `-Wall -Wextra -Wno-unused-parameter` and the tree is at **zero warnings** —
keep it there, so a new warning means a new problem. Not `-Werror`, so a warning will not block a
deploy; that is your job. Every build then runs `./check-arm-safe.sh` (root `../CLAUDE.md` for why);
it also takes one binary: `./check-arm-safe.sh <path>`.

Every app links `$COMMON_OBJ` = `framebuffer.o fb_native.o fb_drm.o kms_probe.o touch_input.o hardware.o board.o common.o highscore.o
keyboard.o audio.o audio_gen.o audio_out.o audio_wav.o config.o`; games add `gamepad.o input_scan.o input_slots.o` (`GAMEPAD_OBJ`; **every binary naming `COMMON_OBJ` must also name `GAMEPAD_OBJ`**, because `common.o` / `keyboard.o` call into it); some add `ui_layout.o ppm.o
logger.o`; `control_panel` also links `GAMEPAD_OBJ` and `ui_focus.o`; the two tools that measure the touch mapping (`control_panel`, `touch_raw`) add
`$CALIB_OBJ` = `touch_calib.o`. Add new objects to `build-and-deploy.sh`. `audio_gen.o` is not optional — `audio.c` calls into it for every frame count, byte count, envelope and write.

**A new *binary* goes in `GAMES_BINARIES` and nowhere else** (root `../CLAUDE.md` for what that array drives). Do not add a second list.

**The deploy verifies itself.** After `chmod`, every executable is md5-compared against `build/` and a
mismatch is fatal with a per-file diff — a truncated scp, a full filesystem and a surviving process
holding an old inode otherwise all look like a clean deploy. `./build-and-deploy.sh <ip>` validates the
IP and the mode *before* compiling anything, and `cd`s to its own directory, so it can be invoked by path.

## The common library

| Module | Use it for | Never do this instead |
|---|---|---|
| `rotation.h` | the one rotation policy (setting `rotation=`, degrees CW; plan, `var.rotate` table, bezel, touch point); see *Coordinates, dimensions, rotation* | deciding an angle in an app |
| `hidden_apps.h` | the hidden-apps list (and, beside it, the `grid_view` file: `small` or `list`, none = normal, `grid_view.h`, written by the Apps page VIEW button, read by the launcher), its own file `/opt/games/hidden_apps.list` (not a config key: a value there holds 63 bytes): one `.app` stem per line, whole-entry match, no length limit (a heap string), the `.app` stems the launcher gives no tile; saved by temp file + rename, an empty list deletes the file (RESET DEFAULTS does, through the Apps page's `reset_defaults`); header-only, shared with the Control Panel Apps page; the Control Panel home keeps its own three files in `/opt/games/cp_tiles/` (`hidden_apps.list`, `app_order.list`, `grid_view`, same formats, dir made on first write; `control_panel` is the binary, hence the separate dir), written by the CONTROL PANEL SETTINGS page and the home hold menu; `control_panel` is an ordinary entry; the grid composition and rules (any tile hideable, `pinned` is order only, the `keep=yes` fallback) are in `tile_set.h` (row below); a launcher folder (`app_launcher FB TOUCH --folder DIR TITLE`) keeps its own `DIR/hidden_apps.list` through the same calls. The tile menu (`common/grid_menu.h`, one for home and folders: hold 600 ms or hold the launch key, which acts on release) has HIDE THIS, GAME SETTINGS... (the manifest has `settings=`, format in `DEVELOPING.md`), MOVE (arrows/D-pad one place, a row up/down; tapping another tile moves it there; pressing the tile and holding still `ICON_GRID_DRAG_DWELL_MS` starts a drag (`IconGridDrag` in `icon_grid.h`, pure, `icon_grid_drag_test.c`; `handle_move_drag()` in `app_launcher.c`): the tile follows the pointer, resting at a screen edge for the dwell flips the page, releasing drops it in the slot under the pointer; Enter/A/tap on it/Esc/B ends and saves the order; `app_order_move()`, `app_order_text()`) and TILES... (no CANCEL: a tap outside closes it, `ModalDialog.close_outside`), which runs `control_panel apps --grid DIR LIST` (`launcher_folder_test.c`, `grid_menu_test.c`). The same header holds the order list, `app_order.list` beside each grid's hidden list (same format and save rules): `app_order_sort()` puts the stems it names first, in list order, and the rest after them in the default order (pinned, then name); an unknown stem is ignored and kept; the Apps page moves rows (MOVE UP / MOVE DOWN, HIDE HIDDEN leaves hidden rows out) and RESET DEFAULTS deletes it; test `hidden_apps_test.c` | a second parse of the list, a name match by prefix, or moving it back into a config key |
| `tile_set.h` | one tile set for every grid (home, folders, the Apps page): manifests or caller tiles, hidden list, default and order list, the `keep` fallback, tile-menu buttons, move; header-only, no drawing; the rules are in its header comment; the Control Panel home is a second source: `tile_set_add_table()` takes names, icons and a keep index from the page table, `tile_set_stem_of()` and `tile_set_find()` map a page name to a stem, a table set defaults to registry order, not name order; tests `tile_set_test.c`, `tile_table_test.c` | a private scan, sort or hide rule in a launcher or page |
| `shortcut.h` (editing) | `shortcut_rename()` / `shortcut_set_icon()` rewrite one key of a shortcut `.app` (`shortcut_set_key`, temp file + rename, value one clean line) and `shortcut_icon_list()` lists the pickable icons (the console icons, the icons shortcuts already use, the window icon); the Apps page RENAME and ICON... buttons (shortcut rows only; ICON... is a full-screen picker on `icon_grid.h`) call them; test `shortcut_test.c` | a second manifest rewriter, a picker widget of its own |
| `control_panel/cp_pane.h` | `cp_pane_step()`: Tab / RB / Shift+Tab / LB over a page with a top bar plus up to two body panes (`CpPage.pane_split`: the list, then the controls under it), pure; test `cp_pane_test.c` | a per-page Tab rule |
| `framebuffer.c` | double-buffered draw, `fb_swap_rect()` (band-only present, byte-identical to `fb_swap()` inside the rect; `tests/fb_rotate_test.c`), `fb_present_indexed(fb, src, sw, sh, pal, n)` (an 8-bit indexed image at an integer factor n >= 1 straight into the front buffer: one cached row, memcpy n times per source row, bezel bands untouched; `fb_present_indexed2x()` is n = 2, byte-identical to what it always drew; portrait and 16bpp fall back to `fb_store` + `fb_swap`; `tests/framebuffer_present_test.c`), `fb_ui_scale_pct()` / `fb_ui_px_x/y()` / `fb_ui_pc(px)` / `fb_ui_text(s)` (design pixels and an integer text scale at the live scale: 100 at the boot size, else `min(w/800, h/480)` in percent, never below 100, so 150 at 1280x720 and 240 at 1920x1200; `fb_ui_scale_test_override(pct)` is for host tests only), `Framebuffer.native_mode`, `fb_request_native_mode()` / `fb_set_native()` / `fb_set_size()` (see the `fb_native.c` row and *Native mode on the Pi 4*), sprite blit, the `SCREEN_VISIBLE_*` / `SCREEN_SAFE_*` macros | writing `/dev/fb0` yourself |
| `fb_native.c` (`fb_native.h`) | the Raspberry Pi 4/400 native display mode: the size is the monitor's EDID preferred mode, read through the `/dev/vcio` mailbox (needs root), divided by an integer above `FB_NATIVE_MAX_W` x `FB_NATIVE_MAX_H` (1920x1200); a Pi 400 on an HP E242 gave 1920x1200 `[measured]`. The contract is in `framebuffer.h` and uses plain types only (ScummVM hand-declares the prototypes): `fb_request_native_mode()` **before** `fb_init()` and after `fb_set_bpp()`; `fb_set_native(fb, on)` at run time (returns 0 when now in the asked mode or the board has none, -1 on no EDID or a refused PUT; the caller re-reads `fb->width/height` and calls `touch_set_screen_size()` and the gamepad bounds); `fb_set_size(fb, w, h)` any size clamped to `FB_BOOT..FB_NATIVE_MAX`, rounded even, bpp kept (Ludkino). **On the RW20 and any non-rpi4 board it is a complete no-op** (no ioctl, no sysfs read). **A crash in native mode heals in three layers**: `fb_init`/`fb_set_bpp` PUT the boot size unless native was requested, `fb_close` restores it, and `device-files/arca-app` runs `fbset` after a child exits on a Pi (measured on a Pi 400: `kill -9` at 1920x1200 respawned at 800x480, stride 3200). Tests `tests/fb_native_test.c`, `tests/gamepad_latch_test.c` section 9 (mouse clamp follows a run-time size change), `../tests/arca_app_test.sh` heal group (its negative control forces the Pi check true and must fail) | calling `FBIOPUT_VSCREENINFO` for a size yourself, or assuming 800x480 after a media app ran |
| `fb_drm.c` (`fb_drm.h`), `kms_probe.c` | the Pi 4's KMS display, raw DRM ioctls, no libdrm. `kms_probe()` (sysfs only, also linked by `arca_audio_pcm`) finds a DRM card with an HDMI connector; then `fb_init()` takes the KMS path: `Framebuffer.kms` is true and `fd` is -1, the surface is a dumb buffer at the app's own size and depth (16 or 32 bpp) on the CRTC's primary plane, and the HVS scales it to the display mode. Three config keys choose the display (`config_display_*_stored()`): `display_output` (`auto` or a connector name), `display_mode` (`auto` = the connector's preferred mode, else `WxH`) and `display_fit` (`fit` keeps the aspect with black bars, `fill` covers the mode); the Control Panel Display page writes them (`control_panel/display_modes.h`, `tests/display_modes_test.c`). The first opener is DRM master; `fb_close()` drops master and leaves the last frame on the plane, so a child app (or X) takes the display and the parent's next `fb_init()` takes it back. `fb_kms_poll()` (a forced connector probe at most every 3 s while master; 1 when the modes or the keys changed) and `fb_kms_apply()` (re-reads the keys, keeps the surface size) are the hotplug and settings path: the launcher calls both in its loop, the Display page calls `fb_kms_apply()` after a save. Blanking is CRTC ACTIVE off (`hw_blank_set_blank_hook`), and rotation is not applied on KMS. On KMS `fb_drm.c` installs a `SIGCONT` handler (`SA_RESTART`) that re-commits the app's buffer after a stop, and `SA_RESTART` does not restart `poll`, `select` or `nanosleep`: **a wait loop in any app must treat `EINTR` as "retry", not as failure** (`vnc_client` `WaitForMessage` and `bt_lst.c` did not). Without KMS (the RW20, the Pi on `dtoverlay=v3d-only`) none of it runs. Zero-copy scanout for a GPU core (`retro/retro_hw.c`, `retro_video.c`): `fb_drm_scanout_new()` makes a dumb buffer plus its dma-buf, and the caller must import it with `DRM_FORMAT_MOD_LINEAR` (an import naming no modifier on the render node alone is taken as UIF-tiled, so the picture is garbled, inferred from the driver); `fb_drm_scanout_show()` is a non-blocking plane-only commit with a flip event (returns 1 = drop the frame while the last commit is unflipped, the display blanked or the kernel says EBUSY), `fb_drm_scanout_busy()` reads the flip events, so rotate three buffers and draw only into a non-busy one; `fb_drm_own()` takes the plane back for the pause screen or before a free (freeing a buffer on screen turns the plane off), and the `SIGCONT` re-put restores the GPU buffer showing, not only the library's own. All of them take the same `busy_enter`/`busy_leave` lock as the normal present path. Test `tests/kms_probe_test.c` | opening `/dev/dri/card*` in an app, or reading `fb->fd` as the display |
| `touch_input.c` | touch events, the raw→panel→logical map, publishing the touch inset; touch is optional (`touch_init` returns -1 with an inert struct, `touch_present()` false, `requires=touch` apps hidden) | reading evdev directly |
| `touch_calib.c` | measuring that map: targets, fit, verdict, edge sweep, reach→inset, sanity gate, backup | a second copy of the fit or the sweep |
| `gamepad.c`, `pointer.c` | **all** input: touch + USB keyboard/mouse + up to 4 pads → abstract buttons; `gamepad_poll()` is any-device, and is the one place key repeat is made: `ButtonState.repeat` pulses for UP/DOWN/LEFT/RIGHT and PGUP/PGDN/HOME/END only, 400 ms after the press and every 80 ms (`GAMEPAD_REPEAT_DELAY_MS` / `GAMEPAD_REPEAT_INTERVAL_MS` in `gamepad.h`; the pad D-pad gets it too, a kernel autorepeat adds no pulse; `gamepad_latch_test.c` section 12), read through `btn_step(&b)` = `pressed || repeat` by menus and never by games, `gamepad_take_media()` pops one queued `InputMedia` per key press (opt-in, no `ButtonId`; media keys of a keyboard too; `jf_media_event` and `jv_media_event` are the pure Ludfin and Ludkino mappings; an Echo sends PAUSE for "stop", `SYSTEM_ANALYSIS.md`), `gamepad_player(gm, slot)` one P1..P4 slot (each pad, and each keyboard with all its nodes, keyed by `input_slots.c`; a mouse node that also has a full keyboard (BT keyboard+touchpad) owns a slot as a keyboard, `mouse_is_keyboard` in `gamepad.c`; other mice and touch are in no slot) (`InputState.mouse_dx/dy`; a click shorter than one poll is kept; an absolute pointer (`InputAbs` in `input_scan.h`, the screen mirror's) lands on the point it reports, through touch's rotation and view-origin chain (`input_abs_point`), without the acceleration and the native-mode scale, and sets `InputState.mouse_abs` for that poll, `gamepad_latch_test.c` section 10). `pointer.c` is the mouse pointer of the launcher and the Control Panel (`pointer_init/update/invalidate/repaint/paint`; pure `pointer_model_init/step`, `pointer_route_touch`; `pointer_test.c`; with `mouse_abs` set it takes `mouse_x/y` as its position instead of adding the delta, which is measured from `gamepad.c`'s cursor, group 10): **one shared position** (tmpfs `/tmp/arca-pointer`, `arca-pointer 1 <nx> <ny>`, 0..65535 across `SCREEN_SAFE_*` so another surface scales it; world-writable, rewritten in place; `pointer_init` reads it and a missing or corrupt file means the centre; `pointer_update` writes it 200 ms after the mouse settles, so no app needs an exit hook; focus restore stays per app; test group 11), a 12x19 arrow, drawn at an integer scale (1 at 800x480, 2 on a 1920 surface, capped at `POINTER_SCALE_MAX` 4), over a saved copy; `gamepad.c` re-takes the mouse bounds whenever the `screen_base` size changes (`mouse_follow_surface`, `gamepad_latch_test.c` section 9), only the old and new rects go out via `fb_swap_rect`, so a still mouse paints nothing (launcher idle 4 ticks / 30 s, 0.1 %, same as without it). ⚠️ **`pointer_invalidate` is for a full frame only; after a partial present (`top_bar_info_present`, a band) call `pointer_repaint`**: invalidate forgets an arrow that is still on the panel, so the next move does not erase it and a moving mouse leaves pieces of arrow behind (measured on a Pi 4 with a uinput mouse, 2026-11-28; `pointer_test.c` group 9). The left click is written into the app's `TouchState`, so it acts on release over the same target everywhere; it shows on motion, hides on touch or a nav key, starts hidden at the `SCREEN_SAFE` centre, a click hides the focus ring, a finger beats the mouse; the wheel is `InputState.mouse_wheel` (detents, + = up), consumed by `list_view` (3 rows per detent); right/middle unused; the right stick moves it (dead zone 20 %, quadratic, 800 px/s, time-scaled; `pointer_stick_active()` keeps both loops at the active rate) and R3 (`BTN_ID_STICK_CLICK`, fixed code) is the left button, the left stick and A never do; ⚠️ **after a full-screen run or a child app, drain the pointer together with the touch/keys (`pointer_drain`, `common/pointer.c`)**, or the click that started the run replays | per-app evdev scanning; a per-app cursor |
| `input_scan.c`, `input_slots.c` | the evdev scan: classify (pad, mouse (also an absolute pointer: `ABS_X`/`ABS_Y` and a left button, no `BTN_TOUCH`, its range in `InputNode.abs`, mapped by `input_abs_point`; `input_scan_test.c`), keyboard, then `INPUT_KIND_MEDIA`: a node with media keys and none of the other shapes, e.g. a Bluetooth AVRCP link; `input_media_action()` maps a key code to `InputMedia`), open every node of a kind, skip held nodes, rescan by calling again (`gamepad.c`, `control_panel`, `vnc_client` and ScummVM all call it). `input_nodes.c` is the helper thread that runs that scan and the `close()` of vanished nodes off the frame loop (`gamepad.c` and `retro/retro_input.c` share it; without a helper it falls back to the caller's thread). `input_slots.c` (pure, `input_slots_test.c`; called by `gamepad.c`) is the P1..P4 table: a device keeps its slot across a disconnect, by the identity rule in its header | a fourth copy of the classifier or scan loop |
| `hardware.c` | LEDs, backlight, non-blocking `LedPulse` | writing `/sys/class/leds/*`, or a `usleep()` LED loop |
| `common.c` | `get_time_ms()` is CLOCK_MONOTONIC: **every interval or deadline timer uses it, never wall time (`gettimeofday()`, `time()`), which is only for a displayed time of day** (`audio.c` and `audio_out.c` follow; host test `tests/clock_monotonic_test.c` fails on a wall-clock source but cannot see a real clock step), buttons (`button_rect()` / `toggle_hit_rect()` are the one hit-box arithmetic: draw, hit-test and focus all derive from them), `ModalDialog` (focus index `modal_dialog_set_focus()` / `modal_dialog_focus_step()`; `modal_dialog_input()` answers `cancel` on Start/Esc, pad B or Select/Backspace: the active button is always highlighted and all four arrows step prev/next with wrap; default -1 leaves games' pause dialogs unchanged), `GameOverScreen`, safe-area screens, `acquire_instance_lock()`; `Button`/`ToggleSwitch` carry `disabled` and a disabled one refuses all input itself (touch, tap, press, keyboard hit-test) and draws grey, so set `.disabled` from state | hand-rolled widgets; per-use guards, hand-rolled greying or early returns in a page |
| `ui_layout.c`, `ui_flow.c` | grid/list layout; `ui_flow_place` wraps buttons into rows, `ui_label_fits` is the ink-width fit rule (used by the Input and Display pages; host test `tests/ui_flow_test.c`) | manual pixel arithmetic |
| `icon_grid.c` | the paged icon-tile grid (layout + receipt, tile, paging, hit-test, 96 px icon load; three views, normal, small icons and a list, from `grid_view.h`: `icon_grid_layout_view()` takes the view, the slot gaps and icon size live in `IconGrid`, small icons are scaled down at draw time; small tiles draw the name on two lines, `icon_grid_wrap_label()`; test `grid_view_test.c`) — the launcher's, and the home screen of any tile menu; `icon_grid_nav()` / `icon_grid_nav_bar()` are the one keyboard/pad navigation for both (reading order across pages, Left/Right wrap last<->first on a fresh press only (a held key, `fresh=false`, stops at the edge and does not cross from the bar back into the grid), Up from a top row stays; **the top bar is a pane**: LB/RB/Tab/Shift+Tab (`pane` arg of `icon_grid_focus_frame`) toggle grid <-> bar (left to right the network mark `ICON_GRID_NAV_NET` and the message `ICON_GRID_NAV_MSG`, each when its bit is in the `bar` mask (`ICON_GRID_BAR_NET`, `ICON_GRID_BAR_MSG`), then the X), Left/Right move inside the bar, Down or `back` (B/Esc/Select, only when the caller sees `sel < -1`) returns to the grid, a stop that went falls to the X; `icon_grid_layout()` takes the bar's `TOP_BAR_GRID_RESERVE` as `top_reserve`); **`IconGridFocus`** (`icon_grid_focus_init/_dir/_frame/_land`, pure, `icon_grid_focus_test.c`) is the one ring-visibility/selection state of both homes: a touch press hides the ring and keeps the selection, the first nav key reveals without moving, one direction per frame (U>D>L>R), a touch page flip re-anchors so Enter never acts on an unseen tile, Enter with the ring hidden only reveals, returning to home lands on the tile used. Both homes act on touch **release** over the same tile, and a press that moves past `lv_drag_deadzone()` is a swipe that never activates: a mostly horizontal one of at least a third of a tile flips the page (no wrap), anything else cancels (`icon_grid_gesture_*`, `icon_grid_nav_test.c` group 5); **`icon_grid_touch(&state, grid, count, &page, ts, top_bar_grid_target(...))` is that whole home touch rule in one call per frame** (bar target pressed and released over, edge-band page flips on the press, swipe, tile release; returns the absolute tile, `ICON_GRID_NAV_BACK`, `ICON_GRID_NAV_POWER`, `ICON_GRID_NAV_MSG`, `ICON_GRID_NAV_NET` or -1; `icon_grid_nav_test.c` group 6), so a home keeps no press state of its own; Esc/Backspace/pad Select-Start on home = leave (launcher power dialog, Control Panel goes up a level or quits via `page_back()`, there pad B too; a Control Panel page's bar, BACK + the title drop-down, is a pane the same way: arrows stay in the body, LB/RB/Tab switch, B on the bar returns to the body); ring only (the one focus look of every app is `focus_ring.h` `ui_focus_ring`: 2 px near-white, outset or inset; state marks such as a playing row or an on toggle are not focus), no tile highlight, no key-hint line; the mouse acts through `pointer.c` | a second tile grid or a per-app `focus_shown`; the launcher's frame was md5-identical before and after the extraction |
| `top_bar.c` | the one bar across the top of the launcher and every Control Panel page: seven sections (back arrow `<`, network mark, Bluetooth mark, message tap target, centred title, an optional CPU chip (`topbar_cpu`, default hidden, a tap opens the Monitor page: load number in a pinned square, colour from a ~4 s EMA, `status_line.c` `cpu_mark_*`; /proc/stat is read only while it is on) + clock, power button; each optional). It starts at `SCREEN_VISIBLE_TOP` and **deliberately reaches into the untouchable band**: `top_bar_bottom()` = `max(VISIBLE_TOP+44, SAFE_TOP+40)`, so 40 px of every target is pressable at any inset. Pure geometry (`top_bar_compute`, `top_bar_hit`; host test `tests/top_bar_test.c`), the 1/s info refresh (`top_bar_info_due/_sample`, whose clock follows the system `clock_24h` setting, re-read each sample; `status_clock_text()` in `status_line.c` is the one 12/24 h text) and `top_bar_draw`; the bar draws its own keyboard-focus ring with `top_bar_draw_focus(fb, L, TB_BACK/TB_NET/TB_MSG/TB_EXIT)` (its corner radius, `TOP_BAR_RING_RADIUS`; callers pick only the target). The `TOP_BAR_*` constants scale by `fb_ui_pc()`, so the bar is taller in native mode (Ludfin, Ludkino, Files). Re-run `top_bar_layout()` after `fb_init()` + `touch_init()` and after any `fb_set_bezel()`. Games do not carry it. **`top_bar_info_present(fb, bar, rect_or_NULL)` is the 1 Hz CPU/clock repaint for every app with this bar** (`ludfin`, `app_launcher`, `control_panel`, `file_manager`): it repaints and presents only the info rectangle, comparing against `TopBar.drawn` (the layout last DRAWN, because a hit-test re-layout overwrites the live one and a shorter value would leave the old text's left edge), and returns false when a full frame is needed (another section moved, or the bar was never drawn). Call it only when nothing covers the bar; an app that paints a mouse pointer calls `pointer_repaint()` and `pointer_paint()` afterwards. `top_bar_mark_present(fb, bar, i, ring)` is the same for mark `i` of `TopBar.marks` (network, Bluetooth, CPU; `net_lit` and friends) and returns false when that mark came or went. A new mark is one `TbMark` entry in `common/top_marks.c` (plus its state in `TopBar`); nothing else changes. The message comes from `status_line.c` (NOT CALIBRATED, whose tap opens `control_panel input`). `top_bar_info_sample` calls `tzset()` before each `localtime_r()` because a long-running process caches the zone at its first call (measured on `.188`: without it the launcher stayed on the old zone after `/etc/localtime` was swapped; host test `tests/top_bar_test.c`) | **The touch, tick and zone rules are shared too**: `top_bar_touch(bar, ts)` once per frame returns the target (`TB_BACK`/`TB_NET`/`TB_BT`/`TB_MSG`/`TB_EXIT`; `ICON_GRID_NAV_BT` is the pad stop between net and msg) a press and its release both landed on, else `TB_NONE` (the press is kept in `TopBar.press`; clear it with `bar.press = TB_NONE` after a child app returns; pure rule `top_bar_press_step`), `top_bar_tick(bar, now)` is the 1 Hz due+sample, `top_bar_zone_add(_bar)` puts the bar's buttons into a `ui_zone` (a target the bar lacks adds nothing), `top_bar_grid_target()` feeds `icon_grid_touch` (`tests/top_bar_test.c` group I) | a per-app `exit_press` flag, a hand-drawn BACK/exit button or title strip, or bezel arithmetic for the top edge |
| `net_mark.c` | the top bar's network mark in the launcher and the Control Panel: `net_mark_tick(m, now)` samples every `NET_MARK_SAMPLE_MS` (`/sys/class/net`: a `wireless` child is Wi-Fi, a `device` link with `type` 1 is wired; connected = link up plus a routable IPv4 from `getifaddrs`, no internet probe; the `wpa_supplicant` STATUS over `control_panel/wifi_ctl.c` only while its socket exists; bars from `/proc/net/wireless`), steps the searching animation and returns true when the look changed. A connected cable wins over Wi-Fi; searching holds `NET_MARK_HOLD_MS` after the last busy state. Pure half `net_mark_kind`, `net_mark_scan(sysdir, ...)` (`tests/net_mark_test.c`). A tap opens the Control Panel Wi-Fi page for the fan, Network for the wired glyph | a per-app connectivity poll |
| `eq_panel.c` `EqHSlider` | the horizontal mode of the equaliser slider widget, used by the Audio page VOL row: `eq_hslider_value_at` / `eq_hslider_x_of_value` (pure, tested in `tests/eq_hslider_test.c`), `eq_hslider_touch` (tap or drag), `eq_hslider_step` (Left / Right); the page ignores the panel synthetic centre tap so ACTION never jumps the value |
| `audio_mark.c` | the top bar speaker mark (switch `topbar_audio` on the Audio page): `audio_mark_kind(has_hw, volume)` (grey with no non-AUTO entry in `audio_out_entries`; red cross at 0 or with AUDIO ENABLED off, `audio_mark_level`; 1-4, 5-9, 10-14 one, two, three waves), blue waves when `audio_out_device_for` is the bluealsa path; one sample per 1.5 s from the config file, never per frame; `top_marks.c` carries it as the fourth mark, tap opens page `audio`. Test: `tests/audio_mark_test.c` |
| `bt_mark.c` | the Bluetooth mark beside the network mark, from the kernel alone: `/sys/class/bluetooth` (`hciN` = adapter, `hciN:<handle>` = a link; **named from the 4.14 source, not measured on the 7.3.4 target**), `HCIGETDEVINFO` `HCI_UP` for powered, re-read on a bluetooth uevent and on the device events (up/down/registered/gone) of a raw HCI socket bound to `HCI_DEV_NONE`, no periodic timer (two bounded confirm re-reads at +1 s and +3 s after an event, a fallback timer only if a socket could not open). Pure `bt_mark_kind`, `bt_mark_uevent_is_bluetooth`, `bt_mark_scan` (`tests/bt_mark_test.c`, `bt_mark_events_test.c`). **A mark never waits**: non-blocking sockets, event-driven. Keys `topbar_net` / `topbar_bt` (`topbar_cfg.h`, default shown; set by the "ICON" switches on the Wi-Fi page (network) and the Bluetooth page power row): hidden = init/tick never called, no socket, no read; the Control Panel's own bar follows at once (`cp_topbar_sync`), the launcher at its next start. A tap opens the Control Panel Bluetooth page | a bluetoothctl or D-Bus poll for the mark |
| `bt_lst.c` | a 2 s link supervision timeout for one Bluetooth link, by address, set again on every connect: the controller's 20 s default makes a pad battery pull starve a headset's A2DP stream (measured on a Pi 400: several breakups a minute at 20 s, one at 2 s), and a global `main.conf` value would also hit the audio link. The one-shot tool `arca_btlst <BD_ADDR>` (exit 0 set or already right, 1 no link, 2 error) is run by the `device-files/bluetooth` watcher on a `Device1` `Connected=true` signal for a device that has BlueZ's `Input1` interface, and in the watcher's catch-up for pads already connected; this file does not decide which links. Raw HCI `HCIGETCONNLIST` + commands 0x0C36/0x0C37 on hci0, no BlueZ headers. Pure parts: `tests/bt_lst_test.c`; the HCI exchange itself is a device check | a global `LinkSupervisionTimeout`, a daemon or timer, or a per-app hook (apps are foreground-only) |
| `arca_audio_pcm/arca_audio_pcm.c` | the one-shot tool `arca-audio-pcm` (`/opt/games`): applies the stored Control Panel output choice and pinned headset as `audio.c` does, then prints `audio_out_device_pcm(audio_out_device_path())` on one line; prints `null` when AUDIO ENABLED is off; exit 1 and nothing on stdout when nothing resolves; `--check <pcm>` opens that PCM for playback and exits 0 or 1. The Wine Cellar's `win.sh` reads it to point the chroot's ALSA default at the same output (`windows_apps/README.md`) | resolving the output a second way in a script |
| `ui_focus.c` | pure (no framebuffer, no widget type): spatial focus `ui_focus_move()` (nearest centre in the pressed direction, wraps at the edges), the synthetic tap `UiTap` (press frame then release frame at the focused rect's centre) and `ui_hold_progress()` hold timing, `ui_chord_button()`/`ui_hold_either()` (the mouse tester's two-button hold); linked by `control_panel` and `vnc_client` (the pad hold-Select and Settings focus); tests `ui_focus_test.c`, `icon_grid_nav_test.c`. **`ui_zone.c`/`.h` is the zone-based keyboard/pad focus over it**: `uz_input()` sorts buttons and lists into zones. **Pane-cycle mode (`uz_begin_cycle`) is what a screen with several controls uses instead of ad-hoc arrow walks**: Tab / pad RB (`BTN_ID_NEXT`) go to the next pane, Shift+Tab (`gamepad.c` latches it as `BTN_ID_PREV`, not NEXT+RUN) / pad LB (`BTN_ID_PREV`) to the previous (wrap, empty panes skipped, the last item per pane remembered in `UiZoneFocus.mem`); arrows never leave a pane; ACTION/JUMP set `UzOut.activate` (button pane) or `UzOut.activate_row` (list pane, the caller fires the activate); Esc/Backspace/pad B set `UzOut.back` (`BTN_ID_CANCEL` is pad B only, so Shift is not back); a `UZ_SLIDER` pane reports Left/Right as `UzOut.left_right` instead of moving. `ludfin` uses it on every screen; host test `tests/ui_zone_test.c` | a per-page focus walk, an ad-hoc arrow walk per screen, or a page that reads keys to activate its own widgets |
| `list_view.c` | the scrolling list: the caller keeps the data (`LvSource` count + row fill), the widget keeps scroll, cursor, index-keyed marks and the drag gesture. Whole-row scroll, so no clip; a press is a tap until it leaves `LV_DRAG_DEADZONE`; `lv_input(lv, &ts, &in, now)` returns `LV_EV_TAP` / `LV_EV_ACTIVATE` (second tap on the cursor row of the ACTIVE list, or ACTION; `lv_reset()` puts the cursor on row 0, so the first tap on row 0 of a fresh list already activates, while a tap on a row a drag merely carried the cursor to does not); keys act only when `lv->active` (UP/DOWN/PGUP/PGDN/HOME/END through `btn_step`, so held keys repeat from `ButtonState.repeat` in `gamepad.c`, not in the widget; the four paging ones are keyboard-only `BTN_ID_*`); a mouse wheel detent = 3 rows (keys path); a fast drag released keeps scrolling (fling, whole rows, stopped by a press, key, `lv_move_to` or the list end); marks come in through `lv_key()` (user keys) or `lv_mark_set(lv, i, on)` (a mirror of caller-owned state, cursor untouched); `lv_focus_look(lv, focused, edge)` is the one way an app sets `active` and `ring_hidden` from its own focus model each frame (a touch hides the edge, a key shows it), never by hand; `multi_keys` (opt-in; Files, Retro ADD) makes the widget take Space/Insert (`InputState.kb_mark_pressed`: mark and step down), Shift+movement keys (`lv_extend`, range from `anchor`), Ctrl+click (toggle) and Shift+click (range), with `mark_skip` rows never marked and the modifiers from `InputState.kb_shift`/`kb_ctrl` (`gamepad.c` tracks both); a list that keeps its marks itself (Retro ADD: by path, across folders) sets `ext_is_marked`/`ext_set_mark`/`ext_ctx` and every one of those keys, `lv_mark_set` and the drawn marks go through them instead of the bitmap (with `multi_keys`, keyboard Space marks and no longer activates under `jump_activates`); `jump_activates` (opt-in) makes pad A activate like ACTION, so no app folds JUMP itself; `page_arrows` (opt-in) has the widget draw and hit-test two tap-able page arrows (grey box + triangle, yellow while pressed, `LV_ARROW_W` x up to `LV_ARROW_H`, scaled by `fb_ui_pc()`) in a column `LV_ARROW_GAP` right of `rect`, shown only while the list scrolls, paging on release over the arrow that was pressed (`lv_arrow_rects()` is the geometry): the caller leaves `fb_ui_pc(LV_ARROW_COL)` free right of the list and keeps no UP/DN buttons (Control Panel Apps, Backup, Wi-Fi use it; touch-only, pad and keyboard page by their own keys). Call `lv_sync()` per frame and `lv_reset()` after any change but an append/trim, `lv_free()` at exit. `lv_fit()` keeps case (`text_truncate` upcases). A row icon (`LvRow.icon`) is blitted with colour key `0xFFFFFFFF`, so a pure-white pixel of a PPM is transparent: keep drawn content at 254 or below (`jellyfin/gen_fmt_icons.py`). **Native-mode scaling:** geometry and text go through `fb_ui_pc()` / `fb_ui_text()` (see *Native mode on the Pi 4*); the text scale is judged on `row_h` in design pixels (`row_h * 100 / pct >= 28 ? 2 : 1`, then `fb_ui_text`), because a caller such as `frame` passes an already-scaled `row_h`; `LV_BORDER`, `LV_BAR_W` and `LV_DRAG_DEADZONE` are NOT scaled (apps use them for their own geometry); `lv_drag_deadzone()` is the dead zone at the live scale (never below `LV_DRAG_DEADZONE`), used by the Ludkino poster grid (a drag scrolls whole rows and never opens a poster, `lv_drag_move_dz()`) and by `icon_grid_gesture_*`. Linked by `file_manager`; pure half tested by `list_view_test.c` | a hand-rolled scroll list, or `ui_layout.c` |
| `tile_grid.c` | the scrolling or paged tile grid for posters and thumbnails (Ludkino, Pictures): the caller keeps the data (`TgSource` count + cell + image + has-more), the widget keeps pixel scroll, cursor and the gesture; the mode (`TG_SCROLL` follows the finger with `list_view`'s fling, `TG_PAGED` flips a page on a horizontal swipe) is the app's pick at `tg_init`, never a user setting. A press is a tap until it leaves `lv_drag_deadzone()`, a swipe never activates, a press that stops a fling is no tap, the first tap selects and shows the ring, a second tap on it (or ACTION) activates; `tg_input` returns `TG_EV_CHANGED` / `TAP` / `ACTIVATE` / `LONGPRESS` / `EDGE` / `NEED_MORE` (`tg_reach()` = max(cursor, last visible tile) within the last two rows, repeats each frame: the caller dedupes). Test: `tests/tile_grid_test.c`. |
| `start_menu.c` | the arcade start menu and attract cycle (MENU, DEMO, SCORES); per-game entries; the pure core is `start_menu_step` (`tests/start_menu_test.c`); layout and text scale by `fb_ui_pc()` / `fb_ui_text()` in native mode (exact old values at 100); `hs_draw` (the high-score table) is not scaled | a loop that skips OR-ing `start_menu_needs_redraw()` into its redraw test: the marker freezes |
| `round_save.c`, `game_pause.c`, `save_slots.c` | saving a round: `round_save_write/read` keep `/home/root/data/<game>.sav` (slot 0, the last game) and `.s1`–`.s3` behind a checksummed header; `round_save_probe()` says `RS_ABSENT` / `RS_OK` / `RS_OTHER_LAYOUT`; `RsCursor` packs fields (`rs_put_float` stores the bits). **The layout key changes whenever a save would misload** (positions in screen pixels: hash the geometry; in cells or tiles: a constant), **and the format version changes with any level edit.** `game_pause_init()` is the pause dialog (RESUME / SAVE / RETIRE / EXIT on `ModalDialog`), `save_slots_*` the SAVE / LOAD picker (overwrite asks once). The game's half is `<game>_save.c`, pack and validate with no framebuffer (`tests/<game>_save_test.c`); slot 0 is written on pause entry and on SIGTERM mid-round, deleted by RESUME, RETIRE, game over and DISCARD; copy any of the eight games. ⚠️ **The SAVE picker is a screen of its own and still a live round:** a `save_round()` guard that accepts only play and pause refused every slot save, on the device, in four games | a game's own save file or pause menu |
| `audio.c` | beeps, tones, streaming, the per-frame mix pump | opening `/dev/dsp` yourself |
| `audio_gen.c` | the audio logic with no device in it: frame/byte arithmetic, the tone envelope, the one gliding oscillator, the mix bus, mono→interleaved, the frame-aligned write loop | a second sine loop, a `frames * 4` with the channel count spelled into the constant, or an audio thread |
| `audio_wav.c` | the one streaming RIFF reader: chunk walk, `(L+R)/2` downmix, the `AudioVoiceFill` adapter | assuming a 44-byte header, or loading a whole file to play it |
| `http.c` | the one HTTP/HTTPS client (polled non-blocking, buffer or stream mode; `http_take_fd` + `http_stream_read/close` hand a stream to `AudioFdIo` in `audio.h`/`audio_wav.h`, so audio code stays OpenSSL-free). **TLS is OpenSSL 3, verification is never skippable**: SNI, host-name / IP check, TLS 1.2 floor, CA bundle `/etc/ssl/certs/ca-certificates.crt` else `/opt/arca/ca-certificates.crt` (`data/ca-certificates.crt`, regenerated by `refresh-ca-bundle.sh`, uploaded by `build-and-deploy.sh`). **Only `ludfin` (the music app; its name has one home, `jellyfin/jf_app.h`: `JF_APP_NAME`/`JF_APP_TITLE`/`JF_APP_BIN`, `JF_CONF_DIR`, `JF_DATA_DIR`; the source directory and `jf_*` identifiers keep the Jellyfin server's name) links SSL** (`build-openssl-deps.sh` takes headers and `libssl.so.3`/`libcrypto.so.3` from Buildroot staging in `~/br-rw`, with `--unresolved-symbols=ignore-in-shared-libs` because staging needs glibc 2.33+ and the WSL cross glibc is 2.31; the device's glibc is newer; measured on `.115`, 2026-10-21). A body with no Content-Length ends at close, so EOF without `close_notify` ends it and a forced early close can truncate a reply (denial of service only, accepted). A reply-head line over `HttpHead.line` (1280 B) keeps only its prefix and is skipped unless it is the status line, Content-Length, Transfer-Encoding or has no colon in the kept prefix; `Location` is captured (`HttpHead.location`, 1100 B, "" when too long) for `http_fetch.c` (used by `update/arca_fetch.c`: https only, at most `HTTP_FETCH_MAX_HOPS` = 5 redirects). `HttpReq.defer_chunked` (HTTP_STREAM only) lets the caller check `http_chunked()` after the status; `ludfin` does not set it. Tests: `tests/http_test.c`, `tests/http_tls_test.c` (loopback TLS server), `tests/measure_http_tls_sabotage.sh` | a second socket client, or a TLS option that skips verification |
| `avrcp_player.c`, `avrcp_logic.c` | `ludfin` only (links libdbus via `build-dbus-deps.sh`): registers a player with BlueZ (`Media1.RegisterPlayer` on `/org/bluez/hci0`, MPRIS `PlaybackStatus` + `PropertiesChanged`) so a speaker's AVRCP buttons see the real state, and returns its Play/Pause/Stop/Next/Previous calls from `avrcp_player_poll()` as `InputMedia` (waking a dark panel); no bus = silent no-op; the pure half is `avrcp_logic.c` (`tests/avrcp_player_test.c`) | a second D-Bus client, or reading the AVRCP key node alone while a player is registered |
| `config.c` | `/opt/games/arca_config.conf`, and a game's sound set | ad-hoc config files |
| `cpu_hold.c` | holding the CPU at its top clock for one app: `cpu_hold_max()` saves each `cpufreq/policy*/scaling_governor` and writes `performance`, `cpu_hold_release()` restores, `cpu_hold_reset()` (launcher start) puts a stranded `performance` back to `ondemand`; no-op without cpufreq; linked by `app_launcher` and `retro`; manifest key `cpu=max`, retro per core via `<core>_retro_hold=cpu` in `builtin_defaults`; test `cpu_hold_test.c` | writing `scaling_governor` yourself |
| `product.c` | the product name: `product_name()` reads `NAME=` from `/etc/os-release` (the rootfs installs `rootfs/board/arca/os-release` via `lib/arca-os-release.sh`; host twin `lib/product.sh`), falls back to `"Linux"` when unreadable; linked by `app_launcher` and `vnc_client`, not by `common/config.c`, `gamepad.c` or `touch_input.c`, which ScummVM links too (their file headers carry no name); test `product_test.c` | a literal product name in a title or banner |
| `profiles.c` (`profiles.h`), `arca_user.h` `arca_pdata_path` / `arca_pconfig_path` / `arca_plauncher_path`, `profile_access.h` | people on one device: the registry and per-profile folders `<home>/profiles/<id>/` (CLI `arca_profiles`, `profiles_cli/`); the three `arca_p*_path` resolvers return the active profile's path (`$ARCA_PROFILE`, else the launcher's tmpfs file) and the account's own path when no profile is active; `profile_access_denied()` is the one deny predicate (Control Panel, Files, terminal, privileged manifests) the launcher asks at tile build and again at launch. A restricted profile lists only its `allowed` file plus its own pins. Tests `profile_paths_test.c`, `profiles_test.c`, `profile_pick_test.c`, `allowed_logic_test.c`; `../tests/profile_gate_test.sh` fails when a path listed in `profile_items.h` is built without a resolver | `getenv("HOME")` or `arca_home()` for anything one person owns (saves, favourites, pins, hidden and order lists, looks): it writes into the account's shared folder and every profile sees it. Use `arca_p*_path`; machine-wide settings stay on `arca_config_path` |
| `idle_lock.c`, `lock_decide.h`, `fb_lock_check()` in `framebuffer.c` | the idle lock: `hardware.c` records how long the panel was dark and `fb_lock_check()` (called from `fb_swap`, `touch_poll` and `gamepad_poll`) hands that to a handler, by default `idle_lock_run()` reached through a weak reference, so only binaries that link `idle_lock.o` (every native app) lock and ScummVM and `vnc_client` never do. **The launcher replaces the handler with `fb_set_lock_handler()`** (its picker; the lock screen for a restricted profile). **An app opts out by keeping the panel lit**: `hw_blank_set_enabled(false)` while it plays or shows (Clock, Frame, Jellyfin, video); a panel that never goes dark never locks. The lock screen keeps its own mouse `Pointer` (it is not the home, so it has none to borrow). Per-profile delay `lock_min` (off, immediately, 5, 15, 30; 5 with two or more profiles); test `lock_decide_test.c` | testing for idleness with your own timer, or a lock screen drawn by an app |
| `pin_gate.c`, `pin_hash.c`, `pin_lock.h`, `keyboard.c` `KB_LAYOUT_PIN` | PIN entry: `pin_gate_ask()` shows the shared masked keyboard in its digits layout (`KB_LAYOUT_PIN`, big keys, touch, pad and keyboard), checks the sha512crypt hash (`pin_hash.c`) and counts tries (`pin_lock.h`: 5 wrong, 60 s, persisted per profile and for the parent PIN). `AUTH_PARENT` means the parent PIN, else the admin password when a restricted profile exists, else free; admin-verify always checks root | a second PIN pad, a plain-text PIN or a lockout kept in memory |
| `keyboard.c` | on-screen keyboard (ALPHA / ALPHANUM / FULL / NUMERIC). A physical keyboard types into it: `keyboard_enter` switches `gamepad_text_entry(gm, true)` on, so `gamepad.c` queues key presses for `gamepad_take_keys()` (`GamepadKeyEv`) and W/A/S/D/Space no longer latch as pad buttons; `kb_apply_key` maps each through the header-only `common/term_keymap.h` per layout. Host-tested only (`gamepad_text_test.c`, `keyboard_typed_test.c`); **not working on the panel with a Bluetooth keyboard that has a touchpad** (see the keyboard-and-mouse entry in `IMPROVEMENT_PLAN.md`) | — |
| `usb_watch.c` | the shared `/dev` scan for USB disk nodes: `usb_is_disk_name()` (pure, `tests/usb_watch_test.c`) and `usb_disk_sig()` (a signature polled once a second). Files and the Control Panel Backup page mount only when it changes | a private `/dev` readdir or a second disk-name test |
| `remote_tap.c`, `remote_tap.h` | the pure half of `arca_tap`, the remote-tap tool: command parsing and swipe geometry (`drag` takes an optional via point VX VY DWELL, a rest before the last leg, to cross a page edge; `mdrag`, the same by a throwaway relative mouse, is for a unit with no touch panel) (`tests/remote_tap_test.c`). Its one setting is the `remote_tap` config key, off by default, switched on the Control Panel Input page | a second copy of the command parser |
| `highscore.c`, `ppm.c`, `logger.c` | scores, icons, logging. **Every `localtime_r()` in a process that can outlive a zone change calls `tzset()` first** — glibc reads the zone once, and the Control Panel rewrites `/etc/localtime` from another process (it calls `tzset()` itself after). `logger_write()`, `wall_hms()` in `audio_out.c` and the top bar do; measured on `.188` 2026-10-13: a launcher started under UTC logged its shutdown in UTC+2 after the swap. Host test `tests/logger_tz_test.c` | a bare `localtime_r()` in a long-running loop |

`keyboard_enter(fb, touch, gm, "Title", buf, max_len, KB_LAYOUT_ALPHA)` — `buf` must hold `max_len + 1` bytes. Pad / keyboard drive a focus frame (D-pad or arrows move, JUMP / ACTION press, BACK deletes, PAUSE (Esc, Start) and CANCEL (pad B) cancel, Enter with the frame hidden is OK); touch hides it, the next key shows it.

**`fb_draw_text()` does not interpret `'\n'`.** A newline takes the unprintable-character branch and just
advances 6·scale px, so a multi-line string renders as one long line. Anything with embedded newlines must
be split per line by the caller — `sm_draw_block()` in `start_menu.c` does this.

The game draws nothing of its own on the start menu (`common/start_menu.h`): `start_menu_draw()` lays out and draws
the entries, `start_menu_draw_scores_page(fb, title, table)` the one scores page (attract and game over share it), and
`start_menu_set_warning()` adds the amber "needs a controller and none is connected" block (`'\n'`-split by `sm_draw_block`,
the one splitter). PAUSE (Esc / pad Start) and CANCEL (pad B) exit like BACK; `start_menu_reopen(m, now)` returns to the menu from a game.
In every game, pause EXIT / BACK return to the start menu; only the menu's EXIT leaves for the launcher.
**No game draws an on-screen menu or exit button: two fingers held 1 s pause it** (`touch_set_hide_multi` after init,
`touch_take_two_finger_hold` each frame into the pad pause, `two_finger_hint_draw(fb, ms, touch_present(&touch))` last while playing, which draws nothing on a unit without touch; a change-only redraw forces `TWO_FINGER_HINT_MS` + 100 ms; ref. `snake.c`).

`ModalDialog`: `modal_dialog_init()` → `modal_dialog_set_button()` per button → `modal_dialog_draw()` after
all other content but before `fb_swap()` → `modal_dialog_update()` returns `MODAL_ACTION_BTN0..BTN4` or
`-1`. Two buttons render side-by-side; 1 and 3 to 6 stack (six use shorter buttons so they fit 480) (`MODAL_MAX_BUTTONS` 6). While a dialog is active, route **all** input to it
and skip every other handler. **`close_outside` (off after init, the tile menu sets it) closes the dialog on a press and a release both outside the box: the caller tests `modal_dialog_tapped_outside()` and hides it (test `tests/modal_dialog_outside_test.c`).** **Pad and keyboard enter through `modal_dialog_input(dlg, &in, cancel)`**
(before `modal_dialog_update()`, after `modal_dialog_set_focus(dlg, 0)` on open; test `tests/modal_dialog_input_test.c`). **Geometry is the pure `modal_dialog_layout()` (`common/common.c`), which scales by `fb_ui_pc()` / `fb_ui_text()` inside itself (a caller's own `dialog_height` is design pixels; the box is clipped to the screen only above 100 %) and which `modal_dialog_draw()` uses: the message area never overlaps a button (a 3+ button dialog grows); host test `tests/modal_dialog_layout_test.c` pins it.**
**A dialog can also be a progress modal:** `modal_dialog_set_progress(dlg, pct)` adds a bar under the message (0..100 fills it, -1 draws it empty for "unknown"), `modal_dialog_set_buttonless()` draws and hit-tests no buttons, and `keep_open` makes a press return its action without auto-hiding, so the caller hides the dialog itself. All three are off after `modal_dialog_init()`; the bar rectangle is `ModalDialogLayout.bar`. The caller polls its job and calls `modal_dialog_set_progress()` each frame (`control_panel/update_page.c`, `winlab_page.c`).

## App lifecycle

```c
int main(int argc, char *argv[]) {
    /* 0. Line-buffer stdout — at boot it is a LOG FILE, not a tty */
    setvbuf(stdout, NULL, _IOLBF, 0);

    /* 1. Parse args (fb_device, touch_device) */
    /* 2. Singleton guard */
    int lock_fd = acquire_instance_lock("my_app");
    if (lock_fd < 0) return 1;

    /* 3. Signal handlers */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    /* 4. Hardware init + apply configured backlight */
    hw_init();
    hw_set_backlight(100);      /* 100 = 100% OF THE CONFIGURED MAX, not raw 100 */

    /* 5. Audio (non-fatal if no output device opens) */
    Audio audio;  audio_init(&audio);

    /* 6. Framebuffer BEFORE touch - touch_init() reads the screen dims fb_init() sets.
     *    Pin the depth first: /dev/fb0 keeps whatever the last process set. */
    fb_set_bpp(fb_device, 32);
    Framebuffer fb;    fb_init(&fb, fb_device);
    TouchInput  touch; touch_init(&touch, touch_device);

    /* 7. gamepad_init() BEFORE registering any TouchRegion - it memsets the manager */
    GamepadManager gp; gamepad_init(&gp);
    /* ...register touch regions here... */

    /* 8. Main loop */
    while (running) { /* ... */ }

    /* 9. Cleanup, reverse order */
    hw_leds_off();
    hw_set_backlight(100);      /* restore for the next app */
    audio_close(&audio);
    gamepad_close(&gp);
    touch_close(&touch);
    fb_clear(&fb, COLOR_BLACK);
    fb_swap(&fb);
    fb_close(&fb);
    return 0;
}
```

Three rules in there are load-bearing, and every one has been violated in shipped code:

- ⚠️ **`setvbuf(stdout, NULL, _IOLBF, 0)` FIRST, or a printf receipt never arrives.** At boot stdout is
  `/var/log/arca/app_stdout.log`, so glibc block-buffers 4 KB: `compute_grid_layout()`'s layout
  receipt was absent from that log while `grep -ac 'launcher: safe'` on the deployed binary returned 1.
  `common/logger.c` line-buffers its OWN file, which is why this reads as a missing printf rather than a
  buffering one. The seven games, `app_launcher` and `control_panel` have it; ⚠️ the OTHER tools do not.
- **`fb_init()` before `touch_init()`** — `touch_init()` reads `screen_base_width/height`, which
  `fb_init()` sets. Reversed, portrait mode silently gets 800×480 instead of 480×800.
- **`gamepad_init()` before registering `TouchRegion`s** — it `memset`s the manager and zeroes
  `touch_region_count`. Nothing in the tree registers any, so the rule has no live example; get it
  right in the app that revives it.

**`app_launcher` launches children with `argv[0]` = `exec_path`, not the manifest's `name=`.** The display
name is for the grid, not the process table. Why a wrong `argv[0]` costs a session, and why `comm`-based
killing was never affected: [`../SYSTEM_ANALYSIS.md#53-app-launcher-and-manifests`](../SYSTEM_ANALYSIS.md#53-app-launcher-and-manifests).

## Pixel format — pin it, and never assume it

`/dev/fb0`'s depth is **global mutable state** and which component runs at which depth is
[`../SYSTEM_ANALYSIS.md#32-display`](../SYSTEM_ANALYSIS.md#32-display). On the Pi's KMS display each app's
buffer carries its own depth and `/dev/fb0` is only the console's (the `fb_drm.c` row). Two authoring rules, and the
codebase once broke both:

- **Every app calls `fb_set_bpp(dev, 32)` before `fb_init()`.** `grep -n 'fb_set_bpp\|fb_init(&' */*.c
  tests/*.c` is the check, and every `fb_init(&` must have an `fb_set_bpp` immediately above it.
- **The primitives dispatch on `fb->bytes_per_pixel`.** Four helpers in `framebuffer.c` (`fb_pack565` /
  `fb_unpack565` / `fb_store` / `fb_load`) are the only code that knows the format; **the API is
  unchanged, callers always pass RGB888**. If you add a primitive, go through `fb_store()`/`fb_load()` —
  do not index `back_buffer` as `uint32_t`, which at 16bpp overruns the back buffer by exactly 2×.

Two subtleties worth not rediscovering: a sprite's **colour key is compared in the source's 32-bit
space, before packing** (two RGB888 colours can share one RGB565 word, so a key tested after packing
turns opaque pixels transparent), and `fb_unpack565` **replicates high bits rather than dividing**,
because a `/31` in the alpha inner loop is a call into `__aeabi_uidiv` on a core without hardware divide (Cortex-A8: RW20, BeagleBone; the Pi 4 has one).

Covered by `tests/framebuffer_bpp_test.c` (host gcc, build line in its header): guard bytes after a
16bpp back buffer turn an overflow into an assertion, every primitive is driven over the whole surface
*including its last pixel*, and the same sweep runs again at 32bpp so a fix cannot regress the depth
every app actually uses.

## Hardware API rules

1. **LEDs: `hw_set_led()` / `hw_set_leds()`.** Never write `/sys/class/leds/` directly — these
   respect the `led_enabled` and `led_brightness` config. **The nodes belong to the board**: `common/board.c` reads `/proc/device-tree/compatible` once (`board_id()`; `board_profile()` runs an unknown board as rw20, and `board_set_compat_path()` is the test hook). rw20 has `/sys/class/leds/{red_led,green_led,backlight}`; rpi4 has no LED node (the calls return 0) and takes the first writable of `/sys/class/backlight/{rpi_backlight,10-0045,backlight}`, scaled by `max_brightness` [unverified on a Pi]. With no backlight node (HDMI) blanking is `FBIOBLANK` powerdown on `/dev/fb0` (`blank_fb`, unblank on wake and at every process start), which `hdmi_blanking=1` in the Pi `config.txt` makes HDMI off on the firmware framebuffer; on the KMS display it is CRTC ACTIVE off through the blank hook (`fb_drm.c` row); the Control Panel hides pages and controls by capability, never board name (`control_panel/cp_caps.h`: `CpPage.needs`, `cp_caps()` from `touch_present`, `hw_backlight_present`, `hw_leds_present`, VRFB `rotate_type`; touch tools, backlight, LEDs, rotation vanish when absent; `tests/cp_caps_test.c`); the USB page shows everywhere and re-probes the port only where the musb driver exists (`usb_has_musb()`); every full-screen test leaves on `cp_key_back()` (Esc, pad B, Select, Start) or a tap on the test bar's back arrow (`test_bar_draw` / `test_bar_back_step`, `check_touch`); any other tap, Enter or A does not leave. The keyboard, mouse and gamepad testers use the same bar (arrow = touch exit; keys keep their hold-to-exit rule, because Esc and B are keys under test), and the safe-area test pattern has no bar (it shows the edges) but a centre BACK button; the touch_raw diagnostic and the Screen edges wizard keep their own buttons.
2. **Backlight: `hw_set_backlight()`.** It scales by the configured `backlight_brightness`
   percentage, so `hw_set_backlight(100)` means "the user's chosen maximum". The one exception is a settings slider *previewing* a value — it is choosing that percentage, so scaling by the outgoing one shows the wrong brightness. `hw_set_backlight_raw()` is for that, and it exists so a preview does not carry its own copy of the sysfs path: two did, both naming a node that does not exist here.
3. **Call `hw_set_backlight(100)` at both startup and exit.** Startup so the app matches the user's preference; exit so the next app inherits a sane value. `snake.c` misses the exit call and `app_launcher.c` misses both — do not copy them.
4. **`hw_leds_off()` deliberately bypasses config** and always writes 0, so cleanup works even when LEDs are disabled.
5. Direct sysfs writes are acceptable **only** in test functions that intentionally exercise raw hardware.
6. **Screen blanking is already in `common/`; an app adds nothing.** `hw_blank_poll()` runs from `fb_swap`, `touch_poll` and `gamepad_poll`, and every input wakes the panel (the hat, and a stick only beyond its calibrated dead zone, `blank_abs_is_input` in `common/blank_decide.h`); the waking touch or key is swallowed there, except a media key, which wakes the panel and still acts (`poll_media`, `poll_keyboard_fd`; `tests/gamepad_wake_test.c`). A video or remote app opts out with `hw_blank_set_enabled(false)` after `fb_init` (`vnc_client.c`; Ludkino only while a film is PLAYING, `jv_keeps_screen_on`, with `hw_blank_keepalive()` on the way back so the first poll does not blank at once; paused, fetching and idle blank normally); a loop that blocks over 5 s without polling restarts the idle clock and restores the panel. **The idle lock rides the same wake**: `hw_blank_take_wake()` reports how long the panel was dark, `fb_lock_check()` (top of `fb_swap`, `touch_poll`, `gamepad_poll`) hands it to the handler, and `common/idle_lock.c` (linked into every `COMMON_OBJ` binary; weak reference, so ScummVM, which blanks but links no lock, and `vnc_client`, which never blanks, get none; ScummVM reports its keyboard, mouse and pad input in `arca-events.cpp` with the same `hw_blank_note_activity` and `hw_blank_keepalive`, and the waking input is swallowed) draws the lock over the app on the app's own thread and blocks it until unlock (the app is not killed; audio has no thread, so it goes silent meanwhile); the launcher home registers `fb_set_lock_handler` and shows the picker instead; the retro overlay path calls `fb_lock_check()` from `ov_present` with the plane switched off. Decision: `lock_decide.h`.

**Config cache is per-process.** `hardware.c` caches config on the first `hw_set_*()` call to avoid
re-reading during animations. A `fork()`/`exec()` child gets a fresh cache, so launched apps always see
current settings — but a long-running parent (the launcher) must call `hw_reload_config()` after a child
that may have changed settings exits. Config changes never propagate into a running process on their own.

## Rendering: dirty flag + adaptive sleep

RW20 (600 MHz, no GPU; the budget every app is written to). Unconditional 60 fps redraws burn 40 %+ CPU; tracking `needs_redraw`, drawing only when
set and sleeping longer when idle takes a static UI from ~40 % to under 5 %. Static UI (launchers, menus,
settings): draw only on state change. Games: dirty-flag start-menu/paused/game-over, render every gameplay frame.

```c
bool needs_redraw = true;               /* first frame always draws */

while (running) {
    int old_selected = state.selected;

    touch_poll(&touch);
    gamepad_poll(&gp);
    /* ...handle input, update state... */

    if (state.selected != old_selected /* || other visible change */)
        needs_redraw = true;

    bool drew = needs_redraw;           /* capture BEFORE clearing */
    if (needs_redraw) {
        draw_screen(&state);
        fb_swap(&fb);
        needs_redraw = false;
    }

    usleep(drew ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US);
}
```

The `bool drew` matters: testing `needs_redraw` in the `usleep` *after* clearing it inside the `if` always
yields the idle delay, pinning the app to 10 fps — a shipped bug. Capture it first, or clear the flag last.

**While a modal dialog is up, its backdrop freezes the background: no periodic full frame under it** (a 1 Hz clock or CPU tick included). A full frame under the backdrop blend costs ~50-65 ms `[inferred]`, which plus the 33 ms loop sleep exceeds the ~55 ms audio-pump service ceiling and breaks music up once a second; Ludfin's `jf_ui_update` asks for no tick frame while any dialog is open. Measured at the panel on `.115`, 2026-10-22: no breakup with the CLEAR / EXIT / I-MIX dialogs, and `top` shows 9 % (was 16 -> 27 %) playing with EQ + enhancer under the clear-playlist confirm.

**An app that repaints only on change must OR `button_take_dirty()` into its redraw test** — a `Button`'s look
change is the widget's to report (semantics: the `common.h` comment); without it a button stays yellow.
**A static screen repaints only when something changed**: a full 800x480 clear+redraw+swap costs ~15-17 ms CPU, so frame rate alone sets cost (measured: Snake ~10 % at ~7 fps, Frogger 51 % at 30 fps; idle `keyboard_enter`/input testers fell from 45-70 % to <= 2 % once gated, paced at `FRAME_DELAY_ACTIVE_US`).

**A component whose `update()` both draws and reads input has to tell the caller when it still needs
frames** — the loop's dirty flag sees only what the loop can see. `gameover_update(gos, in)` is the arcade flow
SHOW (3 s) → NAME (only if `hs_qualifies`) → SCORES (15 s) → `GAMEOVER_ACTION_MENU` (pure step: `gameover_phase_next`), and
its timed phases need frames without any input. It exposes `gameover_needs_redraw(gos, in)`, ORed into the flag
(`if (current_screen == SCREEN_GAME_OVER && gameover_needs_redraw(&gos, &in)) needs_redraw = true;`). Corollaries:

- **Do not fix it in the caller.** An unconditional redraw while `SCREEN_GAME_OVER` cures one game, leaves the
  others broken and pins a static overlay to 30 fps.
- **The transition frame's own press lands in front of the new screen's buttons.** `TouchState.pressed` is a
  rising edge surviving until the next `touch_poll()` and a draw-then-check-input component draws before it
  reads, so it must ignore input on its first drawn frame (`GameOverScreen.armed`); SHOW also ignores input for 1 s.
- **But do not make every state fall through — NAME deliberately keeps its `return`.**
  `hs_enter_name(fb, touch, gm, buf, score)` is a **blocking** keyboard that repaints and swaps the framebuffer itself, so
  drawing the next page in the same call composites it over the keyboard's last frame; it leaves `pending_draw` set and
  takes one clean frame.

**And the predicate must cover pending *input*, not just a pending draw.** If the component reads its buttons
inside the draw path, a frame the loop declines to run is also **an input event it never sees** — which
shipped as a game-over screen drawn correctly and completely unresponsive, only killable over SSH. Do not
rely on the caller having an input-activity `else` branch; a pure visible-state diff sees nothing in a tap on
an overlay. Three grounds, each load-bearing:

| Ground | Why |
|---|---|
| `pending_draw` | the multi-frame machine owes the screen a frame |
| `ts.pressed \|\| ts.held` | there is input to act on, and only a drawn frame lets us act on it |
| any button's `was_pressed` | `button_check_press()` clears that latch only on a frame where the button is **not** touched. At `FRAME_DELAY_IDLE_US` a press and its release can both land in one `touch_poll()`, so there may be no `held`/`released` frame at all — and then the *next* press is silently eaten. Ask the buttons, not the touch state |

Idle still costs nothing: with no finger down and nothing latched all three are false and the static overlay
produces no frames. `FRAME_DELAY_ACTIVE_US` = 33 333 (~30 fps) and `FRAME_DELAY_IDLE_US` = 100 000 (~10 fps)
are in `common/common.h` — use them, don't hardcode `usleep()` values. Reference: `app_launcher/app_launcher.c`.

**The only `usleep()` in a game is the one at the bottom of the main loop.** Anything else stops the world:
no `touch_poll()`, no `gamepad_poll()`, no redraw. Two shapes, both with a replacement:

| Shape | Was | Use instead |
|---|---|---|
| "flash an LED for N ms" | `hw_set_led(); usleep(); hw_leds_off();` — up to 1.2 s in tetris and pong | `LedPulse` + `hw_led_pulse_start/update/stop()` in `hardware.c` |
| "hold this screen for N ms" | `while (...) { draw; fb_swap; usleep; }` — samegame's 300–1500 ms pre-game-over hold | a state in the app's existing animation machine (`ANIM_GAMEOVER_DELAY`) |

Three things about that, learned from doing it:

- **`hw_led_pulse_update()` takes `now_ms` as an argument rather than calling `get_time_ms()`**, because
  `vnc_client` links `hardware.c` but **not** `common.c` — same reasoning as `gamepad_poll()`'s touch
  coordinate, and it makes the pulse host-testable. `hw_blink_led()`/`hw_pulse_led()` are still blocking:
  correct for exactly one case, the exit flourish before `running = false`.
- **The render-loop shape is the one that hides a dead button** — a screen held without polling leaves MENU
  and EXIT dead. As an animation state it costs nothing: the dirty flag already forces frames on
  `anim_state != ANIM_NONE`, and `handle_input()` checks the buttons *before* it gates the grid on the
  animation — check that order if you add one.
- **A pulse outlives the state that started it, so whoever can leave that state must cancel it** —
  `reset_game()` / `init_level()` call `hw_led_pulse_stop()`, or a game-over flourish flashes into the next
  round. If a code path writes the LED directly, stop the pulse first or the next update re-lights it.

**Game logic works in its own units — cells or fractions of the playfield — and speeds are those units per
SECOND of elapsed time (`get_time_ms()` delta), never pixels per frame; only drawing converts to pixels.** Frogger
scaled speed by `width/800` but laid out from the height, so portrait ran ~3.4× slow in cells; tetris' gravity counter ran ~3× slow while idle, and any per-frame motion slows whenever a frame costs more.
Every game is time-based (px/s = old px/frame × 30), in one of two idioms: variable dt plus substeps against tunnelling (frogger, pong), or a fixed tick
accumulator with constants per tick, at most 4 ticks per frame (platformer at 1/20 s, brick_breaker at 1/30 s). Both re-baseline the clock on entering play, so pause/resume never jumps.

**Derive state; don't accumulate it, and don't let a marker mean two things.** One shape produced three game
bugs: a multiplier re-applied to a figure that already contained it (so **SLOW DOWN made the ball faster**), a
sentinel every other site read as something else (`health = -1` for "indestructible" against `health <= 0`
"destroyed", so the brick had no collision), and a published slot nothing wrote (`length++` exposing a
`body[length]` the shift never fills). Each fix made the derived value derived rather than patching the failing
site: **one writer**, everyone else reads from it (`ball_apply_speed()` is the only writer of `Ball.speed` and
reads a separate `base_speed`; `brick_is_destroyed()` is the only test). Two things make the class quick to
confirm and safe to fix: **the dead code proves the diagnosis** — brick_breaker had a bounce path and a
diagonal-stripe renderer for indestructible bricks, neither reachable, and deliberate-looking unreachable code
tells you which value is being misread — and **when a clamp moves, ask what it was protecting**:
`BALL_MAX_SPEED` stayed on the *effective* speed because 11 px/tick is what bounds the substeps that stop the ball tunnelling through
a brick. At effect level 0 the emitted behaviour must come out byte-identical; that is what preserves the
default feel.

## Coordinates, dimensions, rotation

- **Never hardcode 800, 480, or 400.** Use `fb.width` / `fb.height`, `screen_base_width` /
  `screen_base_height`, and the `SCREEN_VISIBLE_*` / `SCREEN_SAFE_*` / `LAYOUT_*` macros. Hardcoding
  `400` as the centre-X has been the single most common bug in this codebase. Pick between the two
  screen rectangles by asking whether the thing has to be *pressed* or only *seen* — see *Screen edges*.
- **Compute layout at init, not compile time.** Replace `#define`d grid/tile constants with
  runtime values computed after `fb_init()`. See `compute_grid_layout()` in `app_launcher.c`
  and `init_brick_layout()` in `brick_breaker.c`.
- **Scale element counts to available area** (`count = space / (size + padding)`), don't fix
  them for one orientation.
- **Touch and drawing must share a coordinate space.** Call `touch_set_screen_size()` with the
  virtual dimensions. A mismatch produces the "cursor runs ahead of the finger" symptom.
- **Guard game logic by state** — ball physics, AI and scoring must not run on the start menu
  page.

Rotation (`rotation=0|90|180|270` in `arca_config.conf`, degrees clockwise; device facts: `SYSTEM_ANALYSIS.md#32-display`):

- `common/rotation.h` is the **one** policy (`rotation_plan`, `rotation_var_rotate`, `rotation_bezel`, `rotation_point`); never
  re-decide an angle in an app. With VRFB (OMAP3 DSS, a Cortex-A8 / RW20 feature) `fb_init()` applies it by one `FBIOPUT` before mmap; without VRFB only 270 survives
  (software copy in `fb_swap()`), 90/180 become 0. A landscape-only app calls `fb_declare_landscape_only()` **before**
  `fb_init()` (0/90 give 0, 180/270 give 180). A one-run layout receipt: write `rotation=270` into the config.
- Touch rotates **after** stage 1 (raw→panel curve) and **before** the bezel subtract (`rotation_point`, `touch_input.c`).
- Use `fb.portrait_mode` (logical surface is tall) to branch only when the layout must differ fundamentally (3×2 vs 2×3);
  otherwise let the runtime dimensions do the work.
- **Calibrate at rotation 0.** The wizard and `touch_raw` refuse a rotated fb; `arca_tap` refuses a non-zero setting.

Surface smaller than the panel (`fb_init(fb, device)` takes any node and accepts whatever geometry it finds):

- **Design pixels convert by the surface:panel ratio.** `fb_scale_ui_px()` / `fb_ui_px_x()` / `fb_ui_px_y()`
  in `common/framebuffer.c`; `fb_apply_viewport()` also publishes `screen_true_panel_width`/`_height`,
  separate from the surface-valued `screen_panel_*`. ⚠️ **The ratio is surface:panel, never a fixed
  800×480 reference** — portrait is 480×800 at full resolution and a fixed reference shrinks every control
  there to 60 %. Converted: the `BTN_*_WIDTH`/`_HEIGHT` and `LAYOUT_*` constants in `common/common.h` and
  `FB_TOUCH_INSET_MAX`; bit-exact no-op at both shipped geometries. `tests/ui_scale_test.c` **group 8
  drives the wrappers and is not optional**: measured, a fixed-reference wrapper and a transposed one each
  fail group 8 and nothing else.
- **Bezel margins are panel pixels** (RW20; zero elsewhere): `fb_init()` reads the panel's true size from the display mode
  timings and converts them with the pure `fb_scale_bezel_to_surface()` (rounds down; `tests/bezel_scale_test.c`).
- **Touch on a scaled node needs no divide** — measured: the published dims are surface dims, so stage 1
  already tracks the surface. Dividing breaks 12 assertions in `tests/touch_map_test.c` group J (one
  calibration over 800×480, 400×240, 200×120).
- **Not converted, measured:** `common/common.c` has zero `fb_ui_px_*()` calls, so `gameover_init()` and
  `modal_dialog_draw()` mix scaled and flat units (about 40 layout literals; `button_draw()`'s `- 20`
  icon inset is at 51 call sites); the icon stroke floors (3 px bars) cannot scale down; text is an
  integer multiplier with no rung below 1, so a scaled label can overrun its button (`"PLAY AGAIN"` is
  120 px against a scaled 110) and `text_measure_width()` over-measures by 33 % (8 px/6 px font-width
  confusion at `common.c:92` and `:131`). Per-game fixed bands and `TILE_SIZE`/`PADDLE_*` constants are
  unconverted too; `platformer.c` is the most expensive. (`modal_dialog_layout()` now also applies `fb_ui_pc()`, the native-mode rule of *Native mode on the Pi 4* below; that is a different scaling, by percent, not by the surface:panel ratio.)

**Native mode on the Pi 4.** Every app starts in the boot mode, 800x480x32 (scaled to the monitor by the HVS on KMS, by the firmware on the firmware framebuffer), and **stays there unless it asks**: only Pictures (`frame`), `vnc_client`, the Ludfin visualiser and Ludkino request a larger surface (`fb_request_native_mode()`, `fb_set_native()`, `fb_set_size()`; the `fb_native.c` row). "Pi apps run at 800x480" is therefore the default and no more. On the RW20 the whole mechanism is a no-op. After any size change an app re-reads `fb->width/height`, re-runs its layout and tells touch and the gamepad. The shared widgets (`list_view`, `top_bar`, `ModalDialog`, `start_menu`) scale by `fb_ui_scale_pct()` through `fb_ui_pc(px)` = `px * pct / 100` and `fb_ui_text(s)` = `max(1, (s * pct + 50) / 100)`: exact old values at 100, so the RW20 is unchanged; `hs_draw` is not scaled. `fb_ui_scale_test_override(pct)` is for host tests only; `tests/ui_native_scale_test.c` fails 26 assertions on the old widgets and none after (registered in `tests/run-all.sh`).

- **Pictures:** chrome scales through `US()` / `TS()` and the grid metrics are computed at run time. Grid thumbnails are stored at tile size and made at import; a thumbnail smaller than the tile **and** smaller than its picture is stale, and backfill remakes it (`frame_thumb_stale()` in `frame/frame_grid.c`; `tests/frame_grid_test.c`). `frame_image_size()` reads only the header (`stbi_info`, 128 KB; `tests/frame_core_test.c`). Stored copies are cover size and the library is not re-imported when a copy was made smaller (the README `frame` row has the caps).
- **Ludfin visualiser:** switches to native size on entering and back on leaving (`fb_set_native`). The VISU DETAIL setting (`visu_detail` in the login: AUTO, HIGH, MEDIUM, LOW; default AUTO) chooses the integer factor n; the engine renders at screen/n. AUTO starts from the width (a screen of 800 or less keeps the RW20's n) and `jf_visu_pace()` raises n by one when the mean step + present over a 30-frame window exceeds 22 ms; the engine re-inits at the new n and keeps the scene. Leaving it writes `ludfin: visualiser detail <S> final n <n> internal WxH mean frame X ms` to `/home/root/log/arca/app_stdout.log`. `JF_VISU_MAX_DIM` is 1920 and the radial table `JF_VISU_TAB` 1360: the table was once 384 entries and overran into the sin/atan tables above 640 px wide, a spiral in every scene. The RW20's 400x240 output is byte-identical (hash check). Scenes start from a random seed (`jf_visu_seed()` from time and pid after init; a fixed seed repeated the same start every launch). A bilinear upscale was rejected: 36 ms a frame on the Pi `[measured]`. Tests `jf_visu_test.c`.
- **Ludkino:** `jfvideo.c` picks the decoder by capability, `jv_decoder_choose(vid_v4l2_available())`: a V4L2 H.264 decoder that passes the probe in `vid_v4l2.c` (`vid_dec_hw.c`, TS demux `vid_ts.c`, MP2 audio from `pl_mpeg.h` via `vid_mp2.c`), else libavcodec on any board (`vid_dec_lavc.c` + `vid_ring.c`, static FFmpeg from `build-ffmpeg.sh`, MPEG-1 + MP2). The request is `jv_stream_request(decoder, screen_w, screen_h)` in `jfvideo/jv_url.c`: the display mode on KMS (`fb_drm_mode_size()`), else the monitor's EDID size where `fb_native_probe()` gives one, else the fb surface; hardware clamped to 1920x1080 at 8 Mbit/s, libavcodec to 800x480 at 2.5 Mbit/s. **A hardware decoder that fails to open (always before the first picture) ends the player with code 2 and the core re-requests the stream once with the libavcodec limits (`jv_sw_retry_wanted()` in `jv_url.c`); a failure after the first picture, or a second one, takes the ordinary one-retry then "PLAYBACK FAILED" path. Test-only switch: env `LUDKINO_TEST_HW_FAIL=1`, read in `vid_player.c` `dec_main`, skips the hardware open (the launcher sets no env).** Measurements: `boards/rpi4/README.md` and `boards/rw20/SYSTEM.md`. `vid_plan(video_w, video_h, is_pi)` (`jfvideo/vid_plan.c`, pure) decides the surface: a picture above 400x240 is drawn 1:1 (the RW20 on its fixed 800x480; the Pi on a surface of its own size through `fb_set_size()`, the firmware scaling it to the monitor); a smaller one stays doubled on 800x480; the surface is never below 800x480, with even sides; the OSD scales with the surface (`jv_ui_layout`). Tests `vid_plan_test.c`, `jv_url_test.c`, `jv_ui_layout_test.c`.

## Screen edges — two rectangles, both handled by the library

The RW20's plastic bezel hides a band of panel pixels at top and bottom (zero on a Raspberry Pi 4; `board_id`), and **apps never compensate for it** —
`fb_init()` sizes the drawing surface to the visible rectangle and `fb_swap()` places it on the panel,
leaving the hidden bands black. Never subtract a bezel margin yourself; that double-corrects. The geometry,
the margin defaults and where they are set:
[`../SYSTEM_ANALYSIS.md#32-display`](../SYSTEM_ANALYSIS.md#32-display). `fb_set_bezel()` changes them on a
live framebuffer and **resizes the back buffer**, so re-run any layout computed from `SCREEN_SAFE_*`
afterwards — see `rebuild_ui()` in `control_panel.c`.

**Visible is not the same as touchable.** The digitizer's reading saturates *before* the physical
panel edge — badly on Y, mildly and calibration-dependently on X — so a band at each end is drawable
but unpressable. Hence two macro families:

| Macro family | Means | Use for |
|---|---|---|
| `fb.width` / `fb.height` | drawing surface | all drawing calls, unchanged |
| `SCREEN_VISIBLE_*` | the full logical screen | backgrounds, borders, titles, status/score rows, game playfields, read-only info pages |
| `SCREEN_SAFE_*` | visible **∩** touchable | buttons, toggles, tab bars, touch grids, anything hit-tested |

The band's measured extent, the per-unit inset digits, why a non-zero X inset is the model working rather
than a fault, and where to read the live numbers on the device are all
[`../SYSTEM_ANALYSIS.md#33-touch`](../SYSTEM_ANALYSIS.md#33-touch) — which also records why two earlier
revisions of this rule got it wrong in *opposite* directions. **Treat every one of those numbers as
per-unit and per-calibration.** What belongs here is what an app must do about them:

- The inset is **measured at runtime, never hardcoded**: `touch_input.c`'s `publish_safe_area()` pushes the
  four raw edge extremes through the production `scale_coordinates()` and calls `fb_set_touch_inset()`. It
  is capped at `FB_TOUCH_INSET_MAX` (48 px) with a loud warning, and is `0` on an unswept panel.
- `SCREEN_SAFE_*` is only correct **after** `touch_init()`. Compute layout after both `fb_init()` and
  `touch_init()` — the documented lifecycle anyway — and re-run it after any `fb_set_bezel()`.
- The band **stays fully drawable and is good screen area** — a status bar, score row, title or background
  belongs there. Do not shrink the drawing surface or grow the bezel to make visible == touchable. **This
  is a native_apps policy, not a device-wide one:** `scummvm-arca` and `vnc_client` display
  third-party content nobody can audit for what must be pressable, so they confine the *content rectangle
  itself* to `SCREEN_SAFE_*` and leave the band black. See their own `CLAUDE.md` files.
- Not every playfield can move: Tetris' board and Brick Breaker's play area are drawn and collided
  against but never pressed (touch is X-only), so they use `SCREEN_VISIBLE_*`; SameGame's grid *is*
  tapped cell-by-cell, so it stays inside `SCREEN_SAFE_*`.
- **A top button row is `LAYOUT_MENU_BTN_X/Y` + `LAYOUT_EXIT_BTN_X/Y`, never a literal `10, 10`** — and
  **the reserve below it derives from the row**, not from a second literal. A playfield starting under the
  row is `LAYOUT_MENU_BTN_Y + BTN_MENU_HEIGHT + <gap>`, and its height comes off
  `SCREEN_VISIBLE_BOTTOM`, not `fb.height - <sum of the gaps>`. A literal offset loses its top rows to the
  inset; a literal reserve leaves the row on the playfield once it moves; a literal reserve *smaller* than
  the row draws the buttons on the playfield *and* runs it off the bottom (tetris, `SAFE_TOP + 55` against
  a row occupying `+10 .. +60`). If the row lives inside a fixed-height HUD band, **the band has to grow
  with it** (`frogger.c`'s `hud_height = SCREEN_SAFE_TOP + HUD_HEIGHT`). Count the **frame** too: a
  `fb_draw_rect()` outline sits *outside* the content rect on every side, so its thickness belongs in the
  vertical budget, from the same named constant the drawing uses. Where a drawn rect and a hit-test
  describe the same target, compute both from **one** helper (`icon_grid.c`'s power button, which draws it and reports the tap).
  `grep -n 'button_init(&[a-z_]*, *[0-9]'` is the check. **When you replace a literal, choose the
  expression that is byte-identical to it at inset 0** — then an uncalibrated panel is provably unaffected
  and the diff can only move pixels on a panel that has been swept, which is what makes this class of
  change safe in bulk without re-testing every unit.
- **A capped row is positioned from the count you draw, not the count you have.** `frogger.c` computes
  `lives_shown = min(lives, 5)` and lays out from `lives_shown * LIFE_ICON_PITCH` — right. Positioning
  from `game_lives * 16` while drawing `min(game_lives, 5)` agrees at 3 lives and diverges the moment
  something grants more, which stranded five icons mid-HUD when Office Runner's training mode gave 10.
  Cap first, lay out from the capped number, and **say what the cap hid** — one icon plus `x10`, never
  five icons meaning ten. `brick_breaker` still truncates silently at nine — an open bug, not the model.
- **Put a status row in the band above the button row, not below it.** HUD text is only *seen*, so it
  belongs in `SCREEN_VISIBLE_TOP` — the band the two-rectangle split exists to keep usable. Stacking it
  under `SCREEN_SAFE_TOP` put tetris' `LVL` and frogger's lives icons **behind** the buttons, which are
  drawn after them. The pattern both games use, and why it is safe on an uncalibrated panel:

  ```c
  int band_h = LAYOUT_MENU_BTN_Y - SCREEN_VISIBLE_TOP;   /* == inset + 10 */
  int row_y  = (band_h >= text_h)
               ? SCREEN_VISIBLE_TOP + (band_h - text_h) / 2   /* in the band */
               : LAYOUT_MENU_BTN_Y + (BTN_MENU_HEIGHT - text_h) / 2;  /* level with the row */
  ```

  At inset 0 the band is 10 px and cannot hold 14 px of text, so the row drops level with the buttons —
  safe only because **horizontally it is confined to the gap between MENU and EXIT**
  (`LAYOUT_MENU_BTN_X + BTN_MENU_WIDTH` → `LAYOUT_EXIT_BTN_X`). Lay it out from a *measured* total width
  so it stays centred as the numbers grow. That gap is also where a full-width bar goes: frogger's timer
  bar once spanned the grid and covered the bottom of both buttons.

Minimum comfortable touch target is about 60×40 px, with the 200 ms `BTN_DEBOUNCE_MS`.

## Touch model

Two stages, in `scale_coordinates()`:

```text
raw -> panel    piecewise-linear, 3 segments, knots at panel dim/4 and 3*dim/4  [calibration]
                  raw_min    .. knot_lo  ->  panel      0 .. dim/4    outer
                  knot_lo    .. knot_hi  ->  panel  dim/4 .. 3*dim/4  fitted interior
                  knot_hi    .. raw_max  ->  panel 3*dim/4 .. dim-1   outer
     -> rotate 90° CCW if portrait
     -> logical  = panel - view_origin                                      [bezel viewport]
     -> clamp to the logical screen
```

`touch_map_axis_panel()` is the single implementation, and `touch_calib_predict_*()` delegate to it
so a predicted reach can never disagree with the live mapping. Stage 2 is the exact inverse of what
`fb_swap()` does, which is what keeps touch and drawing in one coordinate system.

**The panel is linear, and hard-clipped at raw 0 and 4095** — the model, the per-edge dead band and the
refuted "~8.8 vs ~9.9 raw/px" claim: [`../SYSTEM_ANALYSIS.md#33-touch`](../SYSTEM_ANALYSIS.md#33-touch).

Calibration therefore has two parts. Least squares over 11 targets × 3 taps gives the interior **line**,
and **only targets far from the ends enter it** — ≥100 px on X, ≥80 px on Y
(`touch_calib_interior_x/y()`). Then `touch_calib_curve_from_fit()` turns that line into the curve that
ships: knots on the line at panel ¼ and ¾, and the endpoints **exactly where the line puts them**
(`c->v0 = f->in0`, `c->v1 = f->in1`) — so with the endpoints unclamped the stored three-segment curve *is*
a straight line, and the host regression asserts **zero** deviation. The three-segment format is kept
anyway, because changing line 1's field count is the one edit that silently breaks a component linking a
stale `touch_input.o`. File format is in `../SYSTEM_ANALYSIS.md`.

⚠️ **Never clamp a fitted endpoint into `0..4095`** — a correct fit legitimately extrapolates outside the
emittable range (the reference Y fit is `-279..4382`), because the line reaches raw 0/4095 before the panel
edge. The measurement that settles it, and what the clamp did to the cursor:
[`../SYSTEM_ANALYSIS.md#33-touch`](../SYSTEM_ANALYSIS.md#33-touch). Both that clamp and `touch_input.c`'s
legacy-migration `clamp_to_hw()` are deleted; `overshoot_lo/hi` survives as *reporting only*. Never
reintroduce either. And ⚠️ **the sanity gate is not "reject outside `0..4095`"** — that is the same bug in
gate form. It requires `2 × overlap(fit, hw) ≥ max(fit_span, hw_span)`, which **accepts** the measured-good
`-279..4382` and rejects a skewed `0..60000`.

**`common/touch_calib.c` is the only implementation of the fit.** It holds the target set, the interior
masks, the per-axis verdict, the reach calculation, the edge-sweep accumulator (`TouchCalibSweep`,
`touch_calib_sweep_*`), the sanity gate and the `.bakN` backup. `control_panel`'s calibration wizard (`control_panel/touch_wizard.c`) and the
`touch_raw` diagnostic both link it — which is what lets the diagnostic validate the code the wizard
actually calibrates with. Do not write a second copy; there were three of the fit and two of the sweep, and
they drifted.

After changing it, run the host-side regression. It replays the reference capture's 11 target medians and
asserts the interior fit still lands on `X 17..4084` / `Y -279..4382`, that the derived curve reproduces
that line with **zero** deviation, that the endpoints are **not** clamped (`Y v0 -279 / v1 4382`), and that
the per-axis verdict reports the real dead band (`Y: sensor saturates 28 px inside the low edge, 30 inside
the high`). It is host gcc, so `build-and-deploy.sh` does not run it:

```bash
gcc -Wall -Wextra -Wno-unused-parameter -I common -o build/touch_calib_test \
    tests/touch_calib_test.c common/touch_calib.c common/touch_input.c \
    common/framebuffer.c common/hardware.c common/config.c -lm && ./build/touch_calib_test
```

**Rules that are easy to get wrong:**

| Rule | Why |
|---|---|
| Fit calibration against **panel** coordinates, not logical ones | Targets are drawn in logical space, so add `fb->view_x/view_y` and pass `screen_panel_width/height` as the dim before calling `touch_fit_axis_range()`. Otherwise the bezel is baked into line 1 and stage 2 subtracts it again. |
| **Never clamp a fitted endpoint into the emittable raw range** | The sensor clips before the panel edge, so a correct line legitimately passes raw 0/4095 inside the panel. Clamping fabricates a steeper outer segment and the cursor runs ahead of the finger. Endpoints outside `0..4095` are the measurement, not an error. |
| Derive a slope from the multi-target fit, never from two adjacent near-edge samples | ±80 raw of tap noise over a 10–20 px baseline is nonsense: `touch_raw`'s old INSET report printed "raw reached at panel 594, 614, 817, −4" on a 480-row panel. Near-edge taps are only good for locating *where* the reading goes flat, which is a comparison, not a division. |
| Validate with `touch_map_raw()`, not a private copy of the maths | It runs the production path, so the summary screen cannot drift from what apps actually see. |
| Call `touch_set_screen_size()` (or `touch_set_viewport()`) after any `fb_set_bezel()` | The `TouchInput` caches the panel size and viewport origin. |
| Extend the config file with new **keyword-tagged trailing lines**, never by changing line 1's arity | An old parser reads lines 1–2 positionally and ignores what it does not recognise, so a tagged line 3 is back-compatible by construction. This is how the measured edge reach was added. |
| A UI whose buttons sit on a screen that is itself **sampling edge touches** must keep them clear of all four edge bands, **on both axes** | An edge-sweep collector treats a finger anywhere in the outer sixth of an axis as a sample for that edge. `WIZ_REACH`'s CANCEL at the normal button row (`y=384..440`) is inside the BOTTOM band (`y > H*5/6 == 400`), so pressing CANCEL would record its own tap as a bottom extreme. Its row sits at `y=258`, `x` in `[200,610]` — clear on both axes. `touch_raw` hit the same trap and solved it the same way; if you move either row, re-check both. |
| Report the touch-safe area by reading `screen_touch_inset_*`, never by re-deriving the mapping | `display_touchable_rect()` prints the same globals `SCREEN_SAFE_*` resolves to, so the number on screen cannot disagree with what layouts actually got. It used to re-run the arithmetic from a `TouchInput *`, which is a second copy that can drift; it now takes no `TouchInput *` and returns nothing. |
| No affine / rotation / skew term | Solves a problem the hardware does not have; the extra freedom lets one bad tap rotate the whole mapping. Piecewise-linear *per axis* is fine and is what ships — each axis stays an independent monotone 1-D curve, which is the shape the hardware actually has. |
| No bilinear / 4-corner offsets | Same, and the file format persists four raw values per axis and nothing else, so they would be silently discarded. |
| Knots live at panel dim/4 and 3\*dim/4, and nowhere else | They are implicit in the file format (`TOUCH_KNOT_LO/HI`). Moving them silently reinterprets every stored calibration. |

`touch_enable_calibration()` is a **no-op** — the flag is written but never read, so calibration cannot be
turned off. **ScummVM and vnc_client each link their own copy of `touch_input.o`**, so redeploy **both**
after changing touch code and especially after changing the calibration file format; the silent-misparse
mechanism is in root `../CLAUDE.md` and the forensics, with the `(piecewise)` discriminator that identifies
a stale binary, in [`../SYSTEM_ANALYSIS.md#33-touch`](../SYSTEM_ANALYSIS.md#33-touch).

## control_panel — a static page registry

**`control_panel` is the one place for settings and tests; a page is a module, not a binary.** Home is a paged
icon grid (`common/icon_grid.c`; 3x2 landscape, 2x3 portrait); each tile opens a `CpPage`
(`control_panel/cp_page.h`): `load`, `layout` (rects plus the `control_panel: <page> stack fits` receipt),
`enter`, `leave`, `draw`, `input` (idle, redraw or fullscreen), `run_fullscreen`, `reset_defaults`, and an
optional `busy()` that holds the active frame rate (the Audio page, only while a chime plays). A page file exports one `const CpPage`; adding a page is
one file plus one row of `home_pages[]`, and `control_panel.c` holds no per-page code. Home tiles come from `tile_set_add_table()` over `home_pages[]` (`cp_home_tiles()`), so the hidden list, order and view in `/opt/games/cp_tiles/` apply; the keep tile is `cp_cpset_page` (CONTROL PANEL SETTINGS, tile label "CP Settings", `apps_page.c` in a second mode); a held tile opens the launcher's menu (`cp_choice`); hidden pages stay reachable by `mark_page` and `control_panel <page>`. Shared drawing is `cp_ui.h`;
icons come from `gen_cp_icons.py`. Settings "apps" never become launcher tiles; heavy tools (Mix Bus Test,
`touch_raw`) stay child processes launched from their page, and Tap-a-Theremin stays an app with its own tile.

- **The Screen Mirror page (`mirror_page.c`, pure rules in `mirror_logic.c`, test `tests/mirror_logic_test.c`)** switches the screen mirror: the `screen_mirror=on|off` key, then `/etc/init.d/screen-mirror start|stop` through `cp_exec` (a nonzero exit posts SCREEN MIRROR FAILED and the switch follows `status`); a second switch, REMOTE CONTROL (`screen_mirror_control`, enabled only while the mirror is on), persists its key and runs `restart` (a failure posts REMOTE CONTROL FAILED, sets the key back to off and restarts again so viewing continues; the note line comes from `mirror_note`); the address `HTTP://<ip>:5800` from `cp_local_ipv4()` (`ssh_page.c`, the one IPv4 reader), a PASSWORD row that shows only SET, NOT SET or UNREADABLE (the file is root-only, so the state is the `mirror=set|none|bad` field of the helper's open `users-status` verb, which parses it with `mirror_pw_parse`; an older helper without the field makes the page read the file itself; the text is never displayed) with a SET/CHANGE button that runs the masked keyboard twice (`run_fullscreen`, up to `MIRROR_PW_MAX` = 8 characters, the limit in the keyboard title), writes `/opt/screen_mirror/password` through the helper's `mirror-password` verb (mode 0600, root) and restarts the service when it runs; the SCREEN MIRROR switch cannot be switched on while the state is not SET (the note line says so; a running mirror can still be switched off).
- **Every change saves at once; there is no SAVE.** RESET DEFAULTS (Information page) asks through `cp_confirm()`
  first, backs the config up to `<path>.bak-YYYYmmdd-HHMMSS` (`O_EXCL`; on failure nothing is reset), then runs
  `config_clear` and every page's `reset_defaults`; touch calibration is untouched. The dialog's wording
  ("(TOUCH CALIBRATION IS KEPT)" in brackets) is the operator's and stays although `config_clear` wipes every key.
- **Exit and navigation: back arrows only, no exit X (operator, 2026-12-12).** The launcher home bar's right-hand button is a POWER button (`TB_POWER`, `has_power`; Shutdown / Reboot live in `app_launcher`'s power dialog); every other bar (a folder, a page) shows BACK `<` there (`ICON_GRID_BAR_BACK`, `ICON_GRID_BAR_NOPOWER`; `icon_grid_bar_resolve()` maps a stop that has gone). Back = up one level, and on an app's top page it leaves, saving state quietly;
  a page with a sub-view (Backup picker, Wine Cellar bottle picker, Bluetooth pairing overlay) closes it first through the optional `CpPage.back` hook (`control_panel/cp_page.h`), then `page_back()` goes home (`control_panel/cp_back.h` is the shared decision, pinned by `cp_subview_back_test.c`).
  **A page that holds a download it must not abandon sets the optional `CpPage.locked` hook** (asked every frame; live state, never a constant `true`): while it returns true `set_view` refuses, the bar takes no input, focus is confined to the page's `focusables`, and Esc/Start/Select/B call `back()` (which the page makes its cancel; with no `back` they do nothing). The page draws its own modal (`update_page.c`, `winlab_page.c`; the Wine Cellar bottle jobs stay leavable). Pages post a status message with
  `cp_status()` (6 s) that takes the page title's place in the bar while it shows (green or orange, cut with ".." if too wide), and reach the wizard or `touch_raw` through `cp_run_touch_tool()`, which reloads geometry
  and calls `rebuild_ui` itself — `main()` does not rebuild after a page's `run_fullscreen`. **Keyboard and pad:** a page lists its widgets in the optional `CpPage.focusables`, from the same `button_rect()` / `toggle_hit_rect()` its hit-test uses; arrows move a focus ring, Enter/Space activate it as a synthetic tap, so **no page's `input()` changes**; Esc/Backspace cancel a dialog or go back, and do nothing on home. `focus_drain_keys()` runs after every full-screen run so an Esc typed there is not BACK here; the Input testers repaint only their hold-to-exit band with `fb_swap_rect()`.
- **`enter()` only marks work pending**, so the page paints first. The USB page's opening scan of an empty port
  (or one whose musb `mode` reads `b_*`, `usb_port_dead()`; RW20 only, see `../boards/rw20/SYSTEM.md#usb`) queues one port re-probe (`once`, one rebind attempt, measured 6.0 s on .188): ~6 s on every open while the socket
  is empty, kept by operator decision; RESCAN keeps `USB_RECOVER_TRIES` (3). Disabled controls refuse input in the widget (`Widget.disabled`).
- **Rejected:** one executable per page (init respawns the launcher, so the return path breaks, and every tap re-inits fb, touch and config). `dlopen`'d pages are deferred — an ABI version field refused on mismatch,
  exported helpers and `check-arm-safe.sh` over the `.so` would all be required.
- **`control_panel <page>` opens one page directly, so a page can be captured over SSH** (`cp_page_find()` in `control_panel/cp_page_name.c`, host test `tests/cp_page_name_test.c`). Names are the page-table names in lowercase (`audio display led usb bluetooth input network monitor information system`), case-insensitive, a unique prefix accepted; arguments starting with `/` (the launcher's fb/touch paths) are skipped; `--list-pages` and `--help` exist; an unknown name exits 2; BACK returns to the home grid. Capture: `/etc/init.d/arca-app stop`, then `/opt/games/control_panel /dev/fb0 /dev/input/event0 monitor &`, then `cat /dev/fb0` (measured on `.188`, 2026-10-06). It reaches the page only, not a state inside it.

**The Log page and the terminal.** The Log page (`control_panel/log_page.c`) is read-only by design: no export, no delete, no login; longer reading stays with SSH. **Its extension point is `control_panel/log_sources.h`**: a component installs `/opt/arca/logs.d/<name>.item` (`name=` source name, `path=` absolute log file; `native_apps/logs.d/*.item` ship with `native_apps`) and the Control Panel is not edited, so no hard-coded log in `log_page.c`; host test `tests/log_sources_test.c`. The terminal (`native_apps/terminal/`, its own launcher tile) runs `/bin/login` in a pty, not a shell, and carries no security logic: a user gets what the account grants (the session rules are in *Who runs what, and `arca_priv`*). **Operator-verified at the panel 2026-10-12:** the Log page's tabs and ERRORS ONLY filter; terminal login with the on-screen keyboard and with a USB keyboard, and exit. **Not verified:** the terminal's toolbar keys, the pad route, `vi`/`top`, the `xterm` terminfo entry on our root `[inferred]`, and a launch from the Control Panel (not implemented).

**`arcamond` is the Monitor page's history source** (`native_apps/sysmon/arcamond.c`, `/opt/games/arcamond`, in `GAMES_BINARIES`): at nice 19 it samples CPU, memory and SoC temperature once a second and publishes a 120-sample ring at `/var/run/arcamond.ring` (tmpfs; text, atomic rename; format in `sysmon/mon_ring.h`). The page seeds its graph from the ring when it is at most 3 s old. `arca-app stop` kills it with `/opt/games`, and `native_apps/build-and-deploy.sh` restarts it. The Monitor graphs' pure scaling lives in `control_panel/mon_graph.c` (host test `tests/mon_graph_test.c`); the layout receipt reads "N graphs WxH beside|under". `arcamond` also raises the USB-overload warning (`common/usbfault.h`: 3 `VBUS_ERROR in a_host` in 30 s on, 30 s quiet off; warning only, it never touches the port) and owns the over-temperature flag (latch 85/80 °C, `common/overtemp.h`, `red_led`) and links `common/hardware.c` and `config.c`; `fb_swap()`/`fb_swap_rect()` paint the red square via `fb_overtemp_poll()`, so **a loop that can idle without presenting must call `fb_overtemp_poll()` itself** (launcher and control_panel do). Test: `touch /var/run/arcamond.force_overtemp`. Measured on `.188`: 0.27 % CPU, VmRSS 1.1 MB. The RAM text row is total-free-buffers-cached while the graph is MemTotal-MemAvailable, so the two differ.

## Who runs what, and `arca_priv`

**The launcher and every app run as the default user (`arca`); Wine runs as the `wine` account; root runs only the init scripts, `arca-app`'s respawn loop and what `arca_priv` starts.** Buildroot makes the accounts from `rootfs/board/arca/users.table`, the one home of names, numbers, homes and groups. **No code or script names a user, uid or home of its own**: C asks `getpwuid()` / `$HOME`, shell sources `device-files/arca-user.sh` (`ARCA_USER`, `ARCA_HOME`, `ARCA_WINE_USER`, `ARCA_WINE_HOME`, `ARCA_MEDIA_GROUP`, read from `/etc/passwd`), and the one C constant is `ARCA_WINE_USER` in `arca_priv/arca_priv_verbs.h`. A literal `arca`, `1000` or `/home/arca` anywhere else breaks a second user later. Root is locked (`*` in the shadow file); `/home/root` stays root's home and the Wine lab's (`ARCA_WINE_LAB`).

**A root operation is a verb of `/opt/games/arca_priv`, never a command of your own.** The helper is setuid root, mode 4750 `root:arcapriv` (set by `build-and-deploy.sh`; the group is in `users.table`), linked static, runs no shell, scrubs its environment and descriptors, and logs one audit line per call to `/var/log/arca/priv.log`. Callers use `common/priv_client.h` (`priv_run`) or `cp_priv()` in the Control Panel; no caller runs a root command another way, there is no `sudo`, and a manifest is never trusted for a path. **The whole whitelist is the table in `arca_priv/arca_priv_verbs.c`** (`arca_priv_verbs.h` states each kind of verb): a verb maps to a class, a fixed absolute path or an in-process action, and a pattern for every caller word. Do not copy it into prose; read it, and `tests/arca_priv_test.c` feeds it hostile argv. **To add a verb, add a table row (or a `PrivKind` for an in-process action) and a refusal case to that test; never add a path to the caller.** Classes: **open** (no password), **admin** (system changes: update revert, SSH, backup restore, Wine Cellar install), **debug** (screen mirror, remote tap, the root shell), **launch** (the Wine entries), and root-only callers (`wine-exec`). Admin and debug verbs need the admin (root) password **on fd 3** as `current\n` (`users-passwd`: `[current\n]new\nnew\n`), never in argv or the environment; five wrong guesses lock authentication for 60 s of boot time (`/run/arca-priv/fail`, `authenticate()`). **Exit codes: 0 ok, 1 refused or invalid, 2 password needed or wrong, 3 action failed**; `common/priv_ui.h` (`priv_call`) turns them into the shared password prompt.

**First boot and admin mode (operator ruling).** One predicate, `auth_not_needed()`, decides when admin and debug verbs run without a password: `/etc/arca/admin-mode` exists, **or** the unit is undecided (root locked, no admin mode, no `/etc/arca/first-boot-done`). Undecided behaves as "the user is admin": one documented state, not an error. `first_boot_check()` in `app_launcher.c` reads the open verb `users-status` and opens the Control Panel's two-button dialog (`--first-boot`: "Make this user admin (not secure)" or "Set admin password") **at every launcher start until a choice is made**. Only `users-passwd root` and `admin-mode-set on` write the marker; nothing locks root again, and `admin-mode-set off` refuses while root is locked. The Users page shows "Security: off" and a set-password button while no admin password exists. Open verbs run without a password even when one is set: `bt-session`, `power`, `reboot`, `time-set`, Wi-Fi, USB, touch calibration and the rest of the open class in the table; `update revert` is admin. **Host-tested only; none of this has run on a device `[unverified]`.**

**SSH and the terminal.** sshd ships with `PermitRootLogin prohibit-password` and `PasswordAuthentication no` (`rootfs/board/arca/overlay/etc/ssh/sshd_config`, checked by `rootfs/check-rootfs.sh`). The SSH page allows KEY ONLY only when someone can still log in: **(root login on AND root has a key) OR the default user has a key** (`sys_ssh_keyonly_allowed()` in `control_panel/sys_settings.c`; the key state comes from `users-status`). Passwords are set on the Users page, not the SSH page. The terminal (`terminal/terminal.c`, `common/term_mode.h`) asks a classic `login:` and **the name typed decides the session**: the default user gets the user shell (`terminal-login <name>` runs BusyBox `/bin/login`, which checks the password in the terminal's pty), `root` gets the root shell (`terminal-root`, debug class: the admin password, or none in admin mode).

**Redeploy:** `arca_priv` is a `native_apps` binary, so `native_apps` deploys it with its mode and owner; `users.table` and `arca-user.sh` reach a unit only through a new image or `provision.sh`. Windows programs run as `wine`: `windows_apps/README.md`.

## Input

Use `gamepad.c` for everything; don't scan evdev per-app. Abstract buttons are `BTN_ID_UP..BTN_ID_BACK`,
configurable via `/etc/input_config.conf`. `.pressed` is a rising edge, `.held` is level. Prefer `.pressed`
for menu navigation and discrete actions, `.held` for continuous movement. **Canonical pad codes are `xpad`'s:**
`input_scan.c` decides a layout per pad at open (SEQUENTIAL = has `BTN_TL` and `BTN_TR2` but neither `BTN_SELECT` nor
`BTN_START`, i.e. the 8BitDo in BT X mode) and every pad reader (`gamepad.c`, ScummVM `pollGamepad`, the pad tester)
translates with `input_pad_key()` at read time; `EVIOCGKEY` levels are looked up by raw code, then translated;
defaults and `/etc/input_config.conf` stay in `xpad` codes. `KEY_MENU`→`BTN_MODE` is deliberately untranslated (no
consumer). The default `btn_action` is `BTN_WEST` (`0x134`), commented "X" but physical Y under `xpad`.

⚠️ **Any evdev reader that tracks a level (button, key, axis, touch contact) must handle `SYN_DROPPED`.** When the
kernel buffer overflows, `evdev.c` `__pass_event` drops the unread events and leaves `SYN_DROPPED` plus the newest one
[measured from source]; a lost release then reads as held until the next click. On `SYN_DROPPED` skip to the
end of that packet with `input_syn_drop_skip()` (`common/input_scan.h`) and re-read the level (`EVIOCGKEY` keys, `EVIOCGABS` axes, `EVIOCGMTSLOTS` MT slots).
Every evdev reader in the tree does; a new one must too. Checks: `tests/evdev_resync_test.c`, `vnc_pad_test.c` group 11. Keyboard, pad and MT paths: inferred from code, not observed on device.

**All three fields are pure outputs of `gamepad_poll()`** — it recomputes them from scratch every call, so
writing them from an app has no effect past the next poll. `held` is the OR of two kinds of source, and
that split is what stops a virtual D-pad latching:

| Source | Reports | Level lives in |
|---|---|---|
| gamepad buttons, D-pad hat, keyboard | press/release **events** | `GamepadManager.held_latched[slot][]` (per player slot) — must survive quiet frames, because a key-up may be hundreds of frames away |
| touch regions, analog stick | an absolute **position** | a per-frame array inside `gamepad_poll()`, rebuilt every call |

Both kinds used to write `.held` on the caller's `InputState` with only the first ever cleared, so **a
virtual D-pad latched on permanently**. If you add a source, decide which column it is in first: the naive
"clear `held` at the top of the poll" is what breaks the event-driven half. Two smaller holes closed with
it, both worth not reopening: `poll_gamepads()` **zeroes a slot's axes while no pad of it is open** (a stick unplugged
while deflected otherwise asserts its direction forever), and `gamepad_rescan()` clears `held_latched[]` (a
key held at unplug time never gets its key-up).

**A `TouchRegion` virtual D-pad is safe again, but still usually the wrong design.** Snake's four regions
*overlapped* — UP/DOWN the full-width top/bottom halves of the grid, LEFT/RIGHT the full-height left/right
halves, so every in-grid tap asserted two directions — and they duplicated the head-relative input path it
already had. So **no *app* calls `gamepad_set_touch_regions()`**; the only caller is
`tests/gamepad_latch_test.c`, and `gamepad_draw_touch_controls()` has **no** caller at all. Both are kept
as library surface; the latter's boxes never matched the regions they claimed to draw.

Prefer a **tap relative to the object being controlled** over a virtual pad — frogger hops the frog
towards wherever you tap in the playfield, which needs no regions, cannot latch, and makes the whole
playfield one target. Where that does not map (platformer needs simultaneous run + jump), say so on the
start menu with `start_menu_set_warning()` rather than shipping controls that do not work.

**Scripting touch.** `arca_tap` (`arca_tap/arca_tap.c`, header has the usage) drives the panel through a
uinput virtual touchscreen: `arca_tap start` creates it, re-points `/dev/input/touchscreen0` at it and
restarts the app; **`arca_tap key CHORD[:MS][,CHORD...]`** needs no daemon: names are the kernel's (`linux/input-event-codes.h`, any case: `KEY_*` makes a throwaway uinput keyboard, `BTN_*` a pad, its `BTN_DPAD_*` sent as the hat axis `gamepad.c` reads, e.g. `KEY_DOWN`, `BTN_SOUTH`; the old short names are gone), `+` is a chord (`KEY_LEFTCTRL+KEY_C`: pressed in order, released in reverse, one `:MS` for the chord), and **`arca_tap type "TEXT" [MS]`** types text through the same devices (Shift held for shifted glyphs, a newline character is Enter (`$'a\n'` in bash; a typed `\n` is two keys), the char-to-key inverse reads `term_keymap.h`, an unmapped char is refused); pure half `arca_tap/tap_keys.h`, test `arca_tap_keys_test.c`; it waits 2.5 s for the app's 1 s device check, presses each key (120 ms down or `:MS`, e.g. `KEY_ESC:3500` for a hold; 350 ms gap), destroys them; same `remote_tap` gate (measured on `.188`: `right` moved the launcher ring); `tap X Y`, `hold X Y MS` and `swipe X1 Y1 X2 Y2 [MS]` and `drag X1 Y1 X2 Y2 HOLD [MS]` (press, stay still HOLD ms, then travel: a long-press-then-drag; `drag` and `mdrag` take an optional `VX VY DWELL` via point) take **logical** pixels (a
screenshot's); `stop` restores the link and restarts the app. Test-only: gated by the `remote_tap` key
(Control Panel > Input > REMOTE TAP, or a `remote_tap=1` line in `/opt/games/arca_config.conf`),
started on demand, never left running, no boot service. It needs the uinput device (`uinput.ko` ships
with the `bluetooth` component). Only apps that read `/dev/input/touchscreen0` follow it, the real
panel is not read while it runs, and it refuses portrait. A plain evdev write reports success, delivers nothing.
`brick_breaker --level N` starts a new game at level N (indestructible bricks from level 5; `--test` is the other flag): test-only, reachable over SSH, never from the launcher, which passes no arguments; a non-numeric value is ignored with a stderr line.

**Host tests.** `gamepad.c`'s state machine is testable on the host (`tests/gamepad_latch_test.c`):
`gamepad_poll()` takes the touch coordinate as a plain argument and its evdev sources are `read(2)` on
an fd — so a temp file of `struct input_event` assigned to `gm.gamepad_fd` drives the real
`poll_gamepad()`, returning each event and then 0 at EOF as a quiet non-blocking evdev fd does. Run it after touching input logic.

**Ask a touch button with `button_check_tap()`, every frame.** `button_check_press()` derives the press
edge from `btn->was_pressed` and clears that latch on exactly one kind of call — one where
`currently_pressed` is **false**. So this shape, which shipped in `platformer.c` and `frogger.c`, fires
**once per process** and is dead afterwards:

```c
if (ts.pressed) {                                          /* WRONG */
    if (button_is_touched(&menu_button, ts.x, ts.y) &&
        button_check_press(&menu_button, true, now)) { … }  /* never called with false */
}
if (button_check_tap(&menu_button, &ts, now)) { … }         /* right — every frame */
```

Office Runner's hamburger menu died after its first use and the report came off the panel. Three things
make this class hard to see, and all three are why it needs a helper rather than care:

- **EXIT hides it.** An exit button only ever needs to fire once, because it ends the process — same
  defect, no symptom. In the report EXIT worked and MENU didn't, in the same HUD row.
- **Touch gameplay hides it.** Passing the *value* survives if players tap elsewhere constantly, because
  that is what produces the false call. A controller-only game has nothing to clear the latch.
- **The obvious fix keeps it.** Testing `button_is_touched()` alone on quiet frames does not clear it
  either: `touch_input.c` leaves `state.x/y` at the last touched point after release, so the coordinates
  stay inside the rect with no finger on the panel. The level signal has to come from `ts.pressed ||
  ts.held`, which is what `button_check_tap()` does.

`tests/button_latch_test.c` is the regression, and **group A drives the old idiom** so a green run cannot
mean the harness is blind. `grep -rn 'button_is_touched(&[a-z_]*, *[a-z.]*x, *[a-z.]*y) *&&' --include=*.c`
is the tree-wide check.

**Every app with a game loop calls `gamepad_tick(&mgr, now_ms)` once per frame, after `gamepad_poll()`.** Every `INPUT_SIG_CHECK_MS` (1 s) it compares the `/dev/input` fingerprint (`input_node_sig()`, opens nothing) and, only on a change or at once after a read returned ENODEV/EBADF, asks the `input_nodes.c` helper thread to scan (held nodes are kept, only new ones opened), adopting the result on a later tick; an app that omits it never re-detects a device. The read loop
is `while (read(fd, &ev, sizeof(ev)) == sizeof(ev))` — a pad that leaves the bus (unplugged, or a wireless
one idling out) leaves a stale fd that fails forever, which is why that error arms the scan. **Neither the scan nor the `close()` of a vanished node may run on the frame loop** (the forced `gamepad_rescan()` is the exception): on a Pi 400 closing an evdev fd costs 60–90 ms and a scan 80–154 ms (measured), which froze a game and drained its audio ring; a platformer with a fake pad appearing and disappearing five times in 60 s had a maximum frame gap of 1289 ms with both on the loop and 34 ms on the helper (`tests/gamepad_hotplug_test.c`). The forced rescan
clears `held_latched[]` (a direction held at unplug is not stuck on) then `seed_latched_levels()` re-reads the held levels, so a key held across the rescan keeps its level.

⚠️ **`scan_devices()` announces a CHANGE, never a poll, and a new print in it must keep that shape.**
Because the rescan closes every device first, the `fd < 0` that guards each announcement is always true by
the time the scan runs, so an unconditional `printf` there is one line per device per rescan — measured on
`.188` as 1720 identical `found gamepad` lines in one session, in the log that a no-microphone audio
verification has to read. `announce_found()` / `announce_lost()` in `common/gamepad.c` compare against a
remembered `"<name> at <path>"` per slot, which is why those three fields are the ones `gamepad_close()`
must **not** clear. `tests/gamepad_announce_test.c` is the regression; it needs a real evdev node, so read
[`../tests/CLAUDE.md`](../tests/CLAUDE.md) before assuming a green run measured anything.

⚠️ **The rescan fixes a stale fd, not a dead port — and the two are complementary.** It re-`open()`s
`/dev/input/event0..31` from scratch, so it finds a *new* node but cannot create one, and a unit booted with
an empty port has no node for this poll to find for the rest of that boot. A recovery needs **both** halves:
something to make the device enumerate, and this poll to pick it up without a relaunch. Do not read the 5 s
poll as "unplug/replug recovers", and read
[`../SYSTEM_ANALYSIS.md#36-usb`](../SYSTEM_ANALYSIS.md#36-usb) — for what the other half is and which sysfs
writes are no-ops — before building anything on it.

Every app should handle `BTN_ID_BACK` as "exit / back" — `fb_fade_out()` then `running = false`, as
`frogger.c` does. A game that doesn't can leave its game-over screen with no way out at all.

## 32-bit target

`sizeof(long) == 4` — root `../CLAUDE.md` for the rule. A duration times a sample rate is the same trap:
`(long)44100 * 49000` leaves 32 bits, which is why `audio_frames_for_ms()` computes in `long long` and
clamps.

⚠️ **A host regression cannot *observe* any of this — this host's `long` is 64 bits.** The overflow has
to be **modelled**, by truncating the 64-bit product to `int32_t` the way armhf does; a test that simply
writes the shipped expression passes on the host and says nothing about the target. `tests/audio_gen_test.c`
group A does it that way and labels it.

## Audio: the generator is separate from the device

(`tests/audio_gen_test.c`). The device half — ALSA via libasound, the device resolver — is
`common/audio_out.c`, the continuous stream and **the only playback path**: `audio_init()` opens it, and
if it fails returns -1 and the app is silent, with no fallback. `audio.c` keeps the config gate and the
client API and **consumes `audio_gen` for everything else**. It includes no device header, so it links on
host gcc as it stands (`tests/audio_tone_test.c`), where `audio_out.c` builds its refusing ALSA stub.
Four rules live there:

- **The channel count is an argument, never a literal.** `hw:0,0` is stereo-only and the speaker sums L + R
  (both measured, [`../SYSTEM_ANALYSIS.md#34-audio`](../SYSTEM_ANALYSIS.md#34-audio)), so the generator is
  mono and single-sample and `audio_interleave()` the one conversion point; a `frames * 4` with the 4 spelled
  out is only accidentally right. The open reads the GRANTED count back and uses it.
- **ALSA (`plughw:N,0` for `/dev/dspN`) is the only backend, compiled only under `-DAUDIO_OUT_HAVE_ALSA`, which
  both device build paths set — never `__has_include`** (reason and the period request's: comments in
  `audio_out.c`). An ARM build without the define stops at an `#error` rather than shipping silent. `/etc/audio_pcm.conf` (`onboard_pcm`, `usb_pcm`, `onboard_cards`) overrides the PCM choice; the rpi4 default is `onboard_cards=HDMI,Headphones`. On KMS the HDMI card is the vc4 card of the display's port (the Display page OUTPUT, through `kms_probe()`), opened as `default:CARD=<id>`, and only when that port read an EDID: vc4 plays HDMI audio only to a display that reports it (`audio_out_pcm_select()` in `audio_out.h`, `tests/audio_pcm_test.c`).
- ⚠️ **A write must never stop mid-frame.** Half a frame handed to the kernel swaps L and R for the rest of the
  stream, permanently, and a stereo-only interface has no mono path underneath to absorb it.
  `audio_write_frames()` is the only code that decides when to stop: on frame boundaries, or it reports
  `misaligned`. Its mid-frame retry is bounded by `AUDIO_ALIGN_TRIES` whatever the caller's policy — an
  unlimited policy against a full sink hangs the render loop, which is worse than the swap. Every write
  goes through it under a **named `AudioWritePolicy`** (`audio_out.c`). Add a policy, never a loop.
- **`audio_out` routes to a Bluetooth A2DP sink (choice `bluetooth`).** Presence is gated on the `/sys/class/bluetooth`
  `hciN:H` link set, with the `plug:bluealsa` probe at most once a second for 10 s after that set changes (ENODEV and the
  buffer trap: [`../SYSTEM_ANALYSIS.md#36-usb`](../SYSTEM_ANALYSIS.md#36-usb)). A newly connected sink takes the stream
  after two sightings, a lost link reopens down the order, a grant ring
  over 2 s is refused. **ScummVM's BT path is not verified**. **A pin:** config key `audio_bt_addr`,
  written only by `cp_audio_set_output`, opens `bluealsa:DEV=<addr>,PROFILE=a2dp` (not `plug:bluealsa:DEV=` — `20-bluealsa.conf` already
  defines `pcm.bluealsa` as type plug and alsa-lib's parser rejects the nesting, inferred from source). Tier order under
  BLUETOOTH and AUTO: pinned headset (`bluealsa-pin`) > any BT sink (`plug:bluealsa`) > USB DAC > onboard, from the pure
  `audio_out_device_for_bt()` (`audio_out_device_for` wraps it); the open fails fast. The probe
  opens `plug:bluealsa` only while the pin is absent; with the stream on another sink, `audio_out_reprobe_due_pin()`
  keeps re-probing and the two-sighting move returns it. A Bluetooth PCM never opens mono (`audio_out_channels_for_pcm()`, applied in `alsa_open()`): 1 ch broke up on a VT360, 2 ch was clean. OUT cycling keeps the pin; only USE FOR AUDIO on another headset or REMOVE of the pinned one changes it.
- **The fade-out is a MODE of the one oscillator, not a second copy.** `AUDIO_OSC_FADE_OUT` holds frequency and
  amplitude still, so deleting it while collapsing the duplicated generators deletes the fade.
  `AUDIO_OSC_GLIDE` reproduces the old stream generator byte for byte, and split calls equal one long call —
  which lets a caller write whatever the ring will take without a seam.

### Sound assets: sourced, gated, and two ways they fail without saying so

`sounds/fx_*.wav` are **sourced files**, not generated — `sounds/fx_gen.c` and `gen-sounds.sh` are
superseded and ⚠️ **running `gen-sounds.sh` overwrites them.** `sounds/prompts.md` is the authoring record.
⚠️ **They are also the one thing in this repo that is not free for any use** — `../LICENSE.md` is the home
for that, and it is a release concern, not an authoring one.

**`./check-sound-assets.sh` is the gate, and `build-and-deploy.sh` runs it** — format plus in-band energy,
with two opposed sine controls it validates itself against before judging a file. Run it after touching any
asset rather than reasoning about the numbers; it blocks on an unusable file and warns on a weak one.
⚠️ **It cannot hear whether an effect sounds like its name** — in-band energy is audibility, not identity,
and the retired generated set would have PASSED it. That half stays ear-only, on the panel.

- ⚠️ **A wrong sample rate is refused in SILENCE.** `clip_load()` in `common/audio.c` rejects any clip whose
  rate is not the granted 44100, logs one line, and the convenience sound falls back to its note table — so
  the game sounds **unchanged** and reads as "the new asset did not work" rather than as a format error.
  Measured: a sourced effect arrived 48000 Hz / stereo and would have changed nothing on the panel. Every
  asset is **mono / 44100 / 16-bit PCM**.
- ⚠️ **Nothing under ~90 ms.** The mixer puts a 10 ms attack and 20 ms release on every sample voice, each
  clamped to half the clip (`clamp_edge_frames()` in `common/audio_gen.c`), so a 28 ms effect is almost
  entirely envelope and its transient is gone.
- **The content rule is IN-BAND ENERGY, not spectral shape.** This speaker rolls off sharply below its knee
  ([`../SYSTEM_ANALYSIS.md#34-audio`](../SYSTEM_ANALYSIS.md#34-audio)), so an effect whose energy sits under
  it is not quiet, it is absent. ⚠️ **Broadband is not the requirement**: chasing flatness instead cost a
  whole set that measured correct and sounded like noise.
- ⚠️ **The MUSIC / EFFECTS toggles are enforced in the LIBRARY, so never re-check them in a game.**
  `music_enabled` / `effects_enabled` (one writer: `control_panel`'s Audio page, under `audio_enabled`) are
  read once by `audio_init()` and gate `audio_tone()`, `audio_fx_play()`, `audio_sfx_play()` and
  `audio_music_start()` — a second check in a call site is a second place the rule drifts.
  `audio_music_enabled()` / `audio_effects_enabled()` exist to explain a silence in a log line, not to
  decide whether to make a sound. ⚠️ **Both read TRUE on a struct from `audio_init_unchecked()`**,
  deliberately: that bypass is what lets a hardware speaker test make a noise on a silenced device.

- ⚠️ **Every effect's path is already overridable per name — do NOT build a second mechanism for it.**
  `fx_config_apply()` in `common/audio.c` reads one `fx_<name>=` key per `AudioFxId` from
  `/opt/games/arca_config.conf` over `FX_DEFAULT_PATH`: an absent key keeps the stock clip, a **present but
  empty** one selects the note table. A per-GAME variant was declined.

### Mixing: the per-frame pump

Two sounds at once needs userspace to hold the audio and hand the device small pieces of it — you cannot mix
into a buffer the kernel already has. `audio_pump()` does that **from the render loop, never a thread**:
static ARM plus pthread is the `clock_gettime64` SIGSEGV-before-`main()` scar (`../CLAUDE.md`). Two lines:

```c
audio_init(&audio);                           /* opens the stream — the only playback path */
while (running) {
    /* ... */
    audio_pump(&audio);                       /* once per frame, beside fb_swap() */
    usleep((drew || audio_pump_active(&audio)) ? FRAME_DELAY_ACTIVE_US
                                               : FRAME_DELAY_IDLE_US);
}
```

These rules, each of which is a way to get this wrong:

- ⚠️ **The lead is measured in DEVICE PERIODS, never in milliseconds alone.** `audio_pump_lead_frames()` takes
  the period off the device, floors the lead at `AUDIO_PUMP_LEAD_PERIODS` (3) of them and rounds **up** (why
  three, and what a shorter lead sounds like: [gotcha 5](../boards/rw20/STOCK_SYSTEM.md#the-oss-shim-is-buggy-in-six-distinct-ways)). ⚠️ **The lead
  is also the latency ceiling** — ~139 ms on the shim's 46 ms period; a client asking 23 ms buys that back. **A deeper lead is the app's choice, never the default:** `audio_out_set_lead_ms(ms)` is a process-wide request (Ludfin asks 350 ms and gets 16384 frames, ~372 ms, the ring/2 cap on ALSA 2048x16); the cost is that pause/seek/volume/EQ are heard that much later. ScummVM and the games keep the 139 ms default. `common/audio_tap.h` + `audio_out_tap_enable()`/`audio_out_tap_read()` give an app an optional 512-sample mono tap of the post-EQ, post-volume PCM (taken in `audio_out_service()` right after `attenuate()`, off by default, reset by `audio_out_open()`); it runs one lead AHEAD of what is audible, so a visual that must sync delays by the lead (`tests/audio_tap_test.c`).
- ⚠️ **The level is `Audio::MixerImpl`'s, and its TWO knobs do different jobs.** A voice's loudness is a
  *fraction* of full scale — `audio_voice_peak(vol)`, ScummVM's `out = (in * vol) / 256` — and
  `AUDIO_PEAK` is derived from `AUDIO_VOICE_VOL`, not a second place to set it. **`vol` is HEADROOM**:
  `n` voices reach the int16 clamp when `n * vol > AUDIO_VOL_UNITY`. **`AUDIO_MASTER_SHIFT` is this
  SPEAKER'S ceiling**, spent once per device in `audio_out` — the same `>>1` ScummVM applies before
  `write()`, and `audio_attenuate()` is the one implementation. ⚠️ **They are not interchangeable
  even though they cancel acoustically**: the shift divides after the clamp has decided what survives,
  so at a fixed acoustic level a lower `vol` with a smaller shift has strictly more headroom. Set them
  with `audio_set_volume()` / `audio_set_master_shift()`; a lone sine's clean peak on this speaker is
  measured, and 18000 is a near-square ([§3.4](../SYSTEM_ANALYSIS.md#34-audio)).
- ⚠️ **`AUDIO_MIX_HARD` is `clampedAdd`, what `audio_mix_init()` sets, and — since 2026-08-20 — what every
  app actually runs** (`level_defaults()`; `tests/audio_tone_test.c` group F). At the shipped `vol` it adds
  no nonlinearity to the ≤ 2 voices a game sums, where `AUDIO_MIX_SOFT` — this repo's own knee, still on
  the panel's `LIM` pad — bends every two-voice sum. ⚠️ **A knee is only correct while it tracks the voice
  amplitude**: one voice must pass byte-identical, so every volume change re-derives it
  (`audio_mix_set_knee()`), and a stale knee *below* the amplitude bends a lone tone. ⚠️ **And
  `clip == 0` is NOT evidence of a clean mix** — it proves int16 did not overflow, which a bounded
  limiter guarantees by construction, and a gate read PASS while the sound was destroyed.
- ⚠️ **The pump targets a LEAD; it never writes into the free space** — an empty ring would accept
  its whole 743 ms (`ALSA_PERIOD_REQ` × `ALSA_PERIODS_REQ` at 44100) and put the next sound that late.
- ⚠️ **The counters are the diagnosis, and each means ONE thing.** `clip` (int16 could not hold it), `lim`
  (the knee bent it — expected under SOFT, not a fault), `starve` (the ring was dry with audio still owed:
  **one audible gap each, pacing not mixing**), `lost` (refused after render), `drop` (full bus). Read them.
- ⚠️ **`audio_pump_active()` must be in the frame-pacing decision.** A loop dropping to
  `FRAME_DELAY_IDLE_US` (100 ms) mid-sound starves the lead and you hear a gap, which reads as a mixing
  defect rather than a pacing one. Ask the library for the ceiling with
  `audio_cont_service_interval_us()`, and ask the component whether it needs frames, exactly as with
  `gameover_needs_redraw(gos, in)`.
- **A voice carries a `delay`, and `audio_success()` depends on it**: simultaneous voices are a *chord*, and
  the canned sounds are note tables plus one sequencer. `audio_interrupt()` resets no ring — a tail survives it.
- ⚠️ **`audio_tone()` chains onto the preceding tone only while that tone is RECENT** —
  `AUDIO_TONE_CHAIN_MS`, half a frame. Unbounded, a tap inherited a 3 s drone's tail and taps stacked
  behind each *other* (last of four at 3800 ms, `tests/audio_tone_test.c` group C); at 0, tetris' and
  snake's two-note motifs collapse into dyads. The tail is ONE voice's, by (slot, generation) — the bus's
  (`audio_mix_pending()`) made the same queue. The ~23 interrupt-then-tone sites are unaffected: tail 0.
- **A full bus refuses and counts (`audio_pump_dropped()`); it never steals a voice.** The longest voice
  is the one a dropped blip must not cut — a streaming music bed, tens of seconds long.
- ⚠️ **A voice is a tone OR a SAMPLE, and the sample PULLS rather than reads.** `audio_mix_add_sample()`
  takes an `AudioVoiceFill` plus a caller-owned buffer, so `audio_gen.c` keeps its no-fd property and
  `audio_wav.c` owns the file — never put a `read()` in the mixer. Pass the **real** `data`-chunk length:
  `audio_mix_render()` skips a bus whose `audio_mix_pending()` is 0, so an under-reporting voice is never
  rendered, and `loop` is therefore a large FINITE total. Stop it with `audio_mix_release_voice()`, which
  shortens `frames` so the envelope fades it — clearing `active` cuts mid-cycle, which is a click.
  `audio.c` owns the fd: `audio_music_start(path, loop)`/`_stop()`/`_pause()`/`_resume()`/`_active()` and
  `audio_sfx_play(path)`, one mechanism used twice, refusing LOUDLY off the bus and on a rate mismatch.
  `tests/audio_sample_test.c`; `tests/audio_mix_test.c` row 5.
- **`audio_cont_fill_mix()` is exported for tests — drive it, never re-implement it.** `tests/audio_path_dump.c`
  renders the production fill through a file-backed `AudioOutDev` to a WAV — the bytes exonerated with no mic.
- ⚠️ **The theremin and the bus cannot both own the stream** — `audio_stream_start()` swaps the fill, so it
  refuses loudly while the bus still owes frames.
- ⚠️ **Every app is on the never-reset stream**, which is what drops the minimum audible tone from ~60 ms
  to 5 ms — `brick_breaker`'s 20–40 ms during-play tones were inaudible under per-sound ring resets.
  ⚠️ **`audio_pump()` goes OUTSIDE the `if (needs_redraw)` block** — a stream
  serviced only on frames that drew is a stream with gaps in it. ⚠️ **`snake` is the exception to the
  two-line shape**: its play sleep IS its step interval (`game.speed`, 150 ms falling to 50), so
  shortening it to feed the stream would make the snake faster — the wait is split into pieces of **half**
  `audio_cont_service_interval_us()` (a ceiling already carrying half a period of margin), and off the bus
  that returns 0, collapsing to one `usleep()`.
- ⚠️ **Never `audio_interrupt()` before an effect on the bus — it means "stop ALL voices".** The idiom cost
  nothing when the kernel ring held exactly one sound; on the bus a 20 ms effect throws away a 600 ms
  fanfare that is still playing, and `samegame`'s removal blip against a level-clear fanfare is the
  constructible case. ⚠️ **The measurement that first motivated the rule is REFUTED and the rule is not**.
  It is gone from all seven games, and **no counter sees it** — a
  voice stopped early is not `lost`, `drop` or `clip`.
- ⚠️ **The four canned sounds play a recorded CLIP when one is configured and their note table when not**,
  which is the audibility fix: every one of those tables is a sustained tone at or below the speaker's knee
  ([§3.4](../SYSTEM_ANALYSIS.md#34-audio)). A clip is loaded WHOLE into RAM and each trigger gets its own
  cursor, so unlike `audio_sfx_play()` it can retrigger — `AUDIO_CLIP_VOICES` of them, then it falls back to
  notes; *Sound assets*' envelope rule above applies to a clip unchanged. ⚠️ **`build-and-deploy.sh` must
  upload `sounds/fx_*.wav` to `/opt/sound` or the fix is inert.** ⚠️ **The same clip fired twice in ONE frame
  sums COHERENTLY — 2× amplitude**, where two tones partially cancel. `tests/audio_tone_test.c` group I,
  controls in `tests/measure_audio_tone_sabotage.sh`.
- ⚠️ **A blocking sub-loop IS a render loop and owes the same per-frame services** — the mixer advances by
  frames RENDERED, so a loop that draws its own screen and services nothing DEFERS the queued sound rather
  than dropping it, which is worse to diagnose. `ui_frame_service()` (`common/common.h`) is the call it
  owes; `audio_open()` registers `audio_pump()` on it. ⚠️ **A new loop that owns the screen must call it.**
  ⚠️ **The CALLER owes the mirror of that: a per-frame service the sub-loop's own screen change should
  trigger must run BEFORE the block that opens it.** `gameover_update()`'s NAME phase sits inside the redraw
  block, so a bed serviced after it never sees `SCREEN_GAME_OVER` and plays for the whole keyboard session —
  servicing the pump does not save it. Hence `audio_bed_service()` sits above that block in every game.
- ⚠️ **A bed is a state machine over `audio_music_active()`, never a flag of the game's own** — and it
  lives ONCE, in `common/audio_bed.{c,h}`, whose header carries the four states and the hold/resume rules:
  level-complete leaves `want_play` (so the bed releases and the next playlist track starts), a **death**
  is `want_hold` (so the fail effect plays over near-silence and a respawn continues the same track), and
  only game over stops it. A game supplies a **tag** and those two predicates, ⚠️ **never its own copy of
  the machine**. ⚠️ **The pump must keep running while a bed is held**, or no resume is accepted. ⚠️ **The
  paths are the SET FILE's and C derives none of them** — `/opt/arca/soundsets/<tag>.sound`, whose
  one generator is `sound-sets.sh`; no file means no music, and `./check-bed-files.sh` gates both
  directions plus that the C and shell install paths agree. ⚠️ **A missing bed is NORMAL**: a refusal is
  permanent **per track** (`tests/audio_tone_test.c` G, H; resolution in `tests/audio_bed_test.c`).
- **`audio_close()` prints the counters — one line, from the library, for every app that ran a bus**, and
  it is what lets an operator’s own play session be measured with no mic — from the launcher it lands in
  `/var/log/arca/app_stdout.log`. ⚠️ **Validate before believing a zero**: `kill -STOP` the game
  for a second, three times, and `starve` reads exactly 3. A dry queue is counted even while the bus is
  SILENT, so a small `starve` is not automatically audible.
- **`check-audio-pacing.sh` is the gate, and it runs from `build-and-deploy.sh`.** It enforces every
  per-frame obligation a converted game owes — the pump, the pacing, the bed serviced above the redraw block,
  and `audio_gameover()` in any game that has a game-over screen. ⚠️ **It reads text, not control flow**, and
  its own header is the authority on both what it checks and what it cannot see; `--self-test` carries a
  fixture control per check, and `starve` catches what the text cannot.
The clamp is a single one after the whole `int32` sum, so slot order cannot change the mix, and it
**counts** — `audio_pump_clipped()`. `tests/audio_mix_test.c` is the interactive tool for the panel
questions: its top row is **LIM | LVL | STOP | DRAW | VOL− | VOL+** (DRAW turns the per-press full redraw off; the tap line logs `redraw=`; VOL± move the system volume, not the ladder), so the rejected limiter (`SOFT`) and every level rung sit on
the same screen as the shipped shape and "the click is gone" can be A/B'd rather than believed; the stream
itself has no off switch to compare against any more. ⚠️ Its level ladder starts
on the QUIETEST rung and wraps — a loud-to-quiet walk biases adaptation.
⚠️ **An app lives in its own directory, never under `tests/`** — a file there gets read as a test
tool. `theremin/` (`Tap-a-Theremin`) is an **app**, not a diagnostic (it also measured the speaker's usable band, [§3.4](../SYSTEM_ANALYSIS.md#34-audio)).
`tests/audio_mix_test.c` (`Mix Bus Test`) still ships — no tile, launched from `control_panel`'s Audio
page — so nothing under `tests/` is automatically expendable: read `GAMES_BINARIES` before calling a file there a tool.
⚠️ **Never write prose saying 60 ms is a minimum tone length** — nothing clamps it; the floor was the
start-of-stream pop ([gotcha 6](../boards/rw20/STOCK_SYSTEM.md#the-oss-shim-is-buggy-in-six-distinct-ways)).

⚠️ **An `Audio` must be filled by `audio_init()` or `audio_init_unchecked()`, never by hand.** Two tabs used
to `memset` one and set three fields; when the struct gained `channels` that idiom left it at **0**, and a
0-channel byte count is 0 — **silently mute**, measured (`audio_bytes_for_frames(8820, 0)` = 0 against
35280 for 2 channels). `audio_init_unchecked()` bypasses the **`audio_enabled` gate and NOTHING else** — it
resolves `audio_device` itself, both callers having forgotten to and both speaker tests having played on the panel whatever the setting said. One grep, and its expected count in `common/` is
now a hard **zero** — the device path is no longer spelled at any opener:

```bash
grep -rn 'open(DSP_DEVICE\|open("/dev/dsp"' --include=*.c native_apps/ | grep -v arm-deps
```

⚠️ **`audio_out_device_path()` is the ONE home for which `/dev/dsp*` to open**, and
`common/audio_out.c`'s opener — the only one `common/` has — resolves through it, as does ScummVM's mixer — a
USB DAC is selectable, so a second spelling would be a seam only some apps could see. On the RW20 the panel speaker amp (GPIO12, see `../boards/rw20/SYSTEM.md#audio`) is
not driven from C: a gpio-hog in `kernel/dts/rw20.dts` holds it on from boot. The
remaining hits are `tests/ch_test.c`, `tests/oss_diag.c`, `tests/oss_geom.c`, `tests/oss_keepalive.c`
and `tests/oss_play.c` — standalone OSS probes with no `Audio` at all, not in `build-and-deploy.sh`,
build lines in their own headers, and each pinned to the onboard device on purpose.

### Hold the bus for the screen, not for one press

**A screen that makes sound owns the bus for as long as it is up.** Open it before the loop (or on
entering the tab), queue sounds as voices — `audio_test_chime()` returns at once and `audio_pump()`
delivers it — and `audio_close()` on the exit paths only: `control_panel`'s Audio page is the example. The
wrong shape — `audio_init*` → tones → `audio_close()` inside one button handler — costs a stream open
**and** a stream stop per press, and freezes the UI while the handler holds the tones.

**Measured on `.188` 2026-09-05**, on that wrong shape, from `/var/log/arca/app_stdout.log`: one
`control_panel` process logged fifteen `bus closed` lines — six at `services=28` and nine at
`services=80` — against one line per whole game session (`services=123` Tap-a-Theremin, `services=142` SameGame, the latter the only
`starve=1` seen). Every diagnostic line read `starve=0 lost=0 drop=0 lim=0 clip=0`, so the cost is the
transitions and not the mixing.

Both transitions are audible ([`../SYSTEM_ANALYSIS.md#34-audio`](../SYSTEM_ANALYSIS.md#34-audio)), which
is why a click is heard on the first press after a gap and again ~5 s after the last. §3.4 records the
stop-click with the power-down held *off* (Cortex-A8 / RW20 codec; see `../boards/rw20/SYSTEM.md#audio`), whereas repeat presses at the default `pmdown_time` were
reported inaudible. Those two have never been listened to
together; do that before promising any screen is click-free.
