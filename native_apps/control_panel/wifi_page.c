/* wifi_page.c — control_panel's Wi-Fi page: the on/off switch, SCAN, the network
 * list, CONNECT / DISCONNECT / FORGET, and the password prompt.
 *
 * Everything about wpa_supplicant goes through wifi_ctl.h (its control socket,
 * polled from input(), which the panel calls once per main-loop iteration) and
 * everything parsed or decided without I/O is in wifi_logic.c.  The switch is
 * the config key wifi=on|off, which /etc/init.d/wifi reads at boot; the page
 * starts and stops the service by running that script, so no start logic lives
 * here.  A unit with no wireless interface still shows the page: the switch is
 * drawn off and disabled and the status line says so.
 *
 * The list is common/list_view.h (the cursor row IS the selection); the
 * password prompt is keyboard_enter_masked() with its SHOW/HIDE key, run from
 * run_fullscreen().  Only a change repaints.  Exposed as cp_wifi_page.
 */
#include "cp_page.h"
#include "cp_ui.h"
#include "../common/priv_client.h"
#include "wifi_ctl.h"
#include "wifi_logic.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/keyboard.h"
#include "../common/topbar_cfg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/types.h>

#define WIFI_CTRL_DIR   "/var/run/wpa_supplicant"
#define WIFI_DHCP_PID   "/var/run/udhcpc-%s.pid"   /* written by the wifi init script */
#define WIFI_SYS_NET    "/sys/class/net"
#define WIFI_NETS_MAX   24
#define WIFI_SCAN_MS    15000
#define WIFI_CONNECT_MS 30000
#define WIFI_POLL_MS    2000
#define WIFI_RETRY_MS   2000

#define ROW_H     30
#define BTN_H     36
#define BT_GAP    10
#define TRACK_W   60
#define TRACK_H   28

/* ── State ─────────────────────────────────────────────────────────────── */

static char       iface[32];
static bool       have_iface;
static bool       wifi_on;
static WifiCtl    ctl;
static bool       ctl_up;
static uint32_t   retry_ms, poll_ms;

static WifiNet    nets[WIFI_NETS_MAX];
static char       details[WIFI_NETS_MAX][40];
static int        nnets;
static WifiSaved  saved[WIFI_SAVED_MAX];
static int        nsaved;
static WifiStatus st;

static bool       scanning, connecting, new_net;
static uint32_t   scan_t0, conn_t0;
static int        conn_id;
static int        pending_sw;               /* 0 none, 1 start, 2 stop */
static char       sel_ssid[WIFI_SSID_MAX + 1];
static char       pw_ssid[WIFI_SSID_MAX + 1];  /* the network the prompt is for */
static WifiSec    pw_sec;
static char       forget_ssid[WIFI_SSID_MAX + 1];
static bool       prev_touch;
static bool       dirty;

static ToggleSwitch sw_tg;
static ToggleSwitch mark_tg;   /* ICON: show the network mark in the top bar (topbar_net); live when Wi-Fi is off */
static bool mark_on = true;
static Button scan_btn, conn_btn, disc_btn, forget_btn;
static UiRect list_rect;
static ListView lv;
static bool lv_ready;
static int  status_y, list_y;

/* ── Layout ─────────────────────────────────────────────────────────────── */

/* ⚠️ button_draw() centres and neither pads nor clips: size a box from the
 * widest label it can carry, plus 8 px a side. */
static int label_box(const char *a, const char *b, int scale) {
    int w = text_measure_width(a, scale);
    if (b && text_measure_width(b, scale) > w) w = text_measure_width(b, scale);
    return w + 16;
}

static void btn(Button *b, int x, int y, int w, int h, const char *t, uint32_t bg, int scale) {
    button_init_full(b, x, y, w, h, t, bg, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, scale);
}

/* list_view has no lock glyph, so a secured row carries a 12x12 padlock as its
 * icon.  X is ink; every other pixel is 0xFFFFFFFF, the sprite's colour key. */
#define LOCK_PX 12
static const char *const lock_art[LOCK_PX] = {
    "....XXXX....",
    "...X....X...",
    "...X....X...",
    "...X....X...",
    "..XXXXXXXX..",
    "..XXXXXXXX..",
    "..XXXXXXXX..",
    "..XXX..XXX..",
    "..XXX..XXX..",
    "..XXXXXXXX..",
    "..XXXXXXXX..",
    "..XXXXXXXX..",
};
static uint32_t lock_px[LOCK_PX * LOCK_PX];
static LvIcon lock_icon = { lock_px, LOCK_PX, LOCK_PX };
static bool lock_ready;

static void lock_icon_init(void) {
    if (lock_ready) return;
    for (int y = 0; y < LOCK_PX; y++)
        for (int x = 0; x < LOCK_PX; x++)
            lock_px[y * LOCK_PX + x] = lock_art[y][x] == 'X' ? RGB(200, 200, 210) : 0xFFFFFFFF;
    lock_ready = true;
}

static int src_count(void *ctx) { (void)ctx; return nnets; }
static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    out->title  = nets[i].ssid;
    out->detail = details[i];
    out->glyph  = LV_GLYPH_BLANK;
    if (nets[i].sec != WIFI_SEC_OPEN) { lock_icon_init(); out->icon = &lock_icon; }
    if (!wifi_sec_supported(nets[i].sec)) out->flags = LV_ROW_DIM;
}

static void wifi_layout(void) {
    int top_y = CONTENT_Y + 8;
    toggle_init(&sw_tg, CONTENT_LEFT + 5, top_y + 2, TRACK_W, TRACK_H, "WI-FI", false);
    UiRect tr = toggle_hit_rect(&sw_tg);
    btn(&scan_btn, tr.x + tr.w + 20, top_y, label_box("SCAN", "SCANNING", 2), 32, "SCAN",
        BTN_COLOR_INFO, 2);

    toggle_init(&mark_tg, scan_btn.x + scan_btn.width + 25, top_y + 2, TRACK_W, TRACK_H, "ICON", mark_on);

    status_y = top_y + 44;
    list_y   = status_y + 38;
    int btn_y = CONTENT_Y + CONTENT_H - BTN_H - 4;
    int cw = label_box("CONNECT", NULL, 2), dw = label_box("DISCONNECT", NULL, 2),
        fw = label_box("FORGET", NULL, 2);
    int x = CONTENT_LEFT + 5;
    btn(&conn_btn, x, btn_y, cw, BTN_H, "CONNECT", BTN_COLOR_PRIMARY, 2);
    x += cw + BT_GAP;
    btn(&disc_btn, x, btn_y, dw, BTN_H, "DISCONNECT", BTN_COLOR_INFO, 2);
    x += dw + BT_GAP;
    btn(&forget_btn, x, btn_y, fw, BTN_H, "FORGET", BTN_COLOR_DANGER, 2);
    int right = x + fw;

    int list_h = btn_y - 8 - list_y;
    list_rect = (UiRect){ CONTENT_LEFT, list_y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), list_h };
    if (lv_ready) lv.rect = list_rect;
    else { lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H); lv.jump_activates = true; lv.page_arrows = true; lv_ready = true; }

    /* ⚠️ THE RECEIPT: everything hangs off CONTENT_Y, which comes from a per-unit
     * touch inset; the widest row is the three bottom buttons. */
    int bottom = btn_y + BTN_H - CONTENT_Y;
    UiRect mr = toggle_hit_rect(&mark_tg);
    bool top_clash = mr.x + mr.w > CONTENT_RIGHT;
    const char *verdict = bottom > CONTENT_H            ? "⚠ PAST CONTENT BOTTOM"
                        : right > CONTENT_RIGHT         ? "⚠ PAST CONTENT RIGHT"
                        : top_clash                     ? "⚠ ICON SWITCH PAST CONTENT RIGHT"
                        : lv_visible_rows(&lv) < 3      ? "⚠ LIST UNDER 3 ROWS"
                        : "fits";
    printf("control_panel: wifi stack %s — list %dx%d = %d rows of %d px, bottom +%d of "
           "CONTENT_H %d, right %d of CONTENT_RIGHT %d (safe %dx%d, %s)\n",
           verdict, list_rect.w, list_rect.h, lv_visible_rows(&lv), ROW_H, bottom, CONTENT_H,
           right, CONTENT_RIGHT, SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
           CONTENT_WIDTH < 600 ? "portrait" : "landscape");
}

/* ── Daemon side ────────────────────────────────────────────────────────── */

static int find_saved(const char *ssid) {
    for (int i = 0; i < nsaved; i++)
        if (!strcmp(saved[i].ssid, ssid)) return saved[i].id;
    return -1;
}

static bool is_connected(const WifiNet *n) {
    return st.state == WIFI_ST_COMPLETED && !strcmp(st.ssid, n->ssid);
}

static void rebuild_details(void) {
    for (int i = 0; i < nnets; i++)
        wifi_row_detail(&nets[i], is_connected(&nets[i]), find_saved(nets[i].ssid) >= 0,
                        details[i], sizeof details[i]);
}

static void refresh_status(void) {
    char r[WIFI_CTL_REPLY_MAX];
    WifiStatus old = st;
    if (wifi_ctl_status(&ctl, r, sizeof r) < 0) {
        wifi_ctl_close(&ctl);
        ctl_up = false;
        memset(&st, 0, sizeof st);
        dirty = true;
        return;
    }
    wifi_parse_status(r, &st);
    if (st.state != old.state || strcmp(st.ssid, old.ssid) || strcmp(st.ip, old.ip)) dirty = true;
    rebuild_details();
}

static void refresh_saved(void) {
    char r[WIFI_CTL_REPLY_MAX];
    nsaved = 0;
    if (wifi_ctl_list_networks(&ctl, r, sizeof r) >= 0)
        nsaved = wifi_parse_networks(r, saved, WIFI_SAVED_MAX);
    rebuild_details();
}

static void load_scan(void) {
    char r[WIFI_CTL_REPLY_MAX];
    if (wifi_ctl_scan_results(&ctl, r, sizeof r) < 0) return;
    nnets = wifi_parse_scan(r, nets, WIFI_NETS_MAX);
    rebuild_details();
    lv_sync(&lv);
    for (int i = 0; i < nnets; i++)
        if (!strcmp(nets[i].ssid, sel_ssid)) { lv_move_to(&lv, i); break; }
    dirty = true;
}

static void close_ctl(void) {
    wifi_ctl_close(&ctl);
    ctl_up = false;
    nnets = nsaved = 0;
    scanning = connecting = false;
    memset(&st, 0, sizeof st);
    lv_sync(&lv);
}

static void try_open(uint32_t now) {
    retry_ms = now + WIFI_RETRY_MS;
    if (wifi_ctl_open(&ctl, WIFI_CTRL_DIR, iface, NULL) != 0) return;
    wifi_ctl_attach(&ctl);
    ctl_up = true;
    refresh_status();
    refresh_saved();
    load_scan();                              /* the daemon keeps its last scan */
    /* A freshly started daemon with no saved network never scans on its own, so the
     * cached list is empty: ask for a scan now; its SCAN-RESULTS event reloads the list. */
    if (wifi_ctl_scan(&ctl) == 0) { scanning = true; scan_t0 = now; }
    poll_ms = now + WIFI_POLL_MS;
    dirty = true;
}

static void connect_done(bool ok, const char *msg) {
    if (!ok && new_net) wifi_ctl_remove_network(&ctl, conn_id);   /* a bad password is not saved */
    if (ok) {
        char r[64];
        wifi_ctl_request(&ctl, "ENABLE_NETWORK all", r, sizeof r, WIFI_CTL_TIMEOUT_MS);
        wifi_ctl_save_config(&ctl);
    }
    connecting = false;
    cp_status(msg, ok);
    refresh_saved();
    refresh_status();
    dirty = true;
}

/* After a connect started here, the DHCP client may hold the previous network's lease
 * (24 h on a home router) or be in its retry pause: release it (SIGUSR2) now and ask
 * again (SIGUSR1) on the next frame, which BusyBox udhcpc answers with a fresh discover.
 * Two signals pending together arrive lowest number first, i.e. renew before release. */
static long dhcp_renew_pid;

static void dhcp_restart(void) {
    char path[64];
    snprintf(path, sizeof path, WIFI_DHCP_PID, iface);
    FILE *f = fopen(path, "r");
    if (!f) return;
    long pid = 0;
    if (fscanf(f, "%ld", &pid) == 1 && pid > 1 && kill((pid_t)pid, SIGUSR2) == 0)
        dhcp_renew_pid = pid;
    fclose(f);
}

static void dhcp_renew_step(void) {
    if (dhcp_renew_pid > 1) kill((pid_t)dhcp_renew_pid, SIGUSR1);
    dhcp_renew_pid = 0;
}

static void handle_event(const char *ev) {
    switch (wifi_event_kind(ev)) {
    case WIFI_EV_SCAN_RESULTS:
        scanning = false;
        load_scan();
        break;
    case WIFI_EV_CONNECTED:
        if (connecting) { dhcp_restart(); connect_done(true, "CONNECTED"); }
        else refresh_status();
        dirty = true;
        break;
    case WIFI_EV_WRONG_KEY:
        if (connecting) connect_done(false, "WRONG PASSWORD");
        break;
    case WIFI_EV_DISCONNECTED:
        refresh_status();
        dirty = true;
        break;
    default:
        break;
    }
}

/* ADD_NETWORK + SET_NETWORK ssid / key_mgmt / psk, then SELECT_NETWORK.  pw is
 * NULL for an open network. */
static void start_new(const char *ssid, WifiSec sec, const char *pw) {
    char hex[2 * WIFI_SSID_MAX + 1], num[8];
    int id = wifi_ctl_add_network(&ctl);
    bool ok = id >= 0 && !wifi_ssid_hex(ssid, strlen(ssid), hex, sizeof hex) &&
              !wifi_ctl_set_network(&ctl, id, "ssid", hex) &&
              !wifi_ctl_set_network(&ctl, id, "key_mgmt", wifi_key_mgmt(sec));
    if (ok && pw) {
        snprintf(num, sizeof num, "%d", wifi_ieee80211w(sec));
        ok = !wifi_ctl_set_psk(&ctl, id, pw) && !wifi_ctl_set_network(&ctl, id, "ieee80211w", num);
    }
    ok = ok && !wifi_ctl_select_network(&ctl, id);
    if (!ok) {
        if (id >= 0) wifi_ctl_remove_network(&ctl, id);
        cp_status("CONNECT FAILED", false);
        return;
    }
    conn_id = id;
    new_net = true;
    connecting = true;
    conn_t0 = get_time_ms();
    cp_status("CONNECTING...", true);
}

static void start_saved(int id) {
    if (wifi_ctl_select_network(&ctl, id)) { cp_status("CONNECT FAILED", false); return; }
    conn_id = id;
    new_net = false;
    connecting = true;
    conn_t0 = get_time_ms();
    cp_status("CONNECTING...", true);
}

static void on_forget_ok(Config *cfg) {
    (void)cfg;
    int id = find_saved(forget_ssid);
    if (!ctl_up || id < 0) return;
    wifi_ctl_remove_network(&ctl, id);
    wifi_ctl_save_config(&ctl);
    refresh_saved();
    refresh_status();
    cp_status("NETWORK FORGOTTEN", true);
}

/* ── Lifecycle ──────────────────────────────────────────────────────────── */

static void wifi_load(const Config *cfg) {
    wifi_on = !strcmp(config_get(cfg, "wifi", "off"), "on");
    mark_on = topbar_net_enabled(cfg);
    mark_tg.state = mark_on;
}

static void wifi_enter(void) {
    have_iface = wifi_find_iface(WIFI_SYS_NET, iface, sizeof iface) == 1;
    scanning = connecting = false;
    pending_sw = 0;
    prev_touch = false;
    sel_ssid[0] = '\0';
    nnets = nsaved = 0;
    memset(&st, 0, sizeof st);
    if (lv_ready) lv_reset(&lv);
    retry_ms = 0;                             /* input() opens the socket on its first tick */
    dirty = true;
}

static void wifi_leave(void) { close_ctl(); }

static void wifi_reset_defaults(Config *cfg) {
    /* config_clear() has dropped the keys; saved networks stay. */
    mark_on = topbar_net_enabled(cfg);
    mark_tg.state = mark_on;
    if (wifi_on) {
        const char *const argv[] = { "wifi-down", NULL };
        (void)priv_run(argv, NULL, 0, NULL, NULL, 0);
    }
    wifi_on = false;
    close_ctl();
}

static bool wifi_busy(void) {
    return scanning || connecting || pending_sw || (lv_ready && lv_needs_frames(&lv));
}

/* ── Draw ───────────────────────────────────────────────────────────────── */

static int sel_index(void) {
    return (lv_ready && nnets > 0 && lv.cursor >= 0 && lv.cursor < nnets) ? lv.cursor : -1;
}

/* Widget state from the data, every frame, never cached. */
static void sync_widgets(void) {
    bool usable = have_iface && wifi_on && ctl_up;
    int s = sel_index();
    sw_tg.state    = have_iface && wifi_on;
    sw_tg.disabled = !have_iface || pending_sw != 0;
    scan_btn.disabled = !usable || scanning;
    button_set_text(&scan_btn, scanning ? "SCANNING" : "SCAN");
    conn_btn.disabled = !usable || s < 0 || connecting || !wifi_sec_supported(nets[s].sec) ||
                        is_connected(&nets[s]);
    disc_btn.disabled = !usable || st.state < WIFI_ST_ASSOCIATING;
    forget_btn.disabled = !usable || s < 0 || find_saved(nets[s].ssid) < 0;
}

static void status_lines(char *l1, size_t n1, uint32_t *col, char *l2, size_t n2) {
    l2[0] = '\0';
    *col = COLOR_LABEL;
    if (!have_iface)  { snprintf(l1, n1, "NO WI-FI ADAPTER"); *col = COLOR_ORANGE; }
    else if (!wifi_on) snprintf(l1, n1, "WI-FI IS OFF");
    else if (!ctl_up)  snprintf(l1, n1, "STARTING WI-FI...");
    else if (connecting) { snprintf(l1, n1, "CONNECTING..."); *col = COLOR_YELLOW; }
    else if (st.state == WIFI_ST_COMPLETED) {
        snprintf(l1, n1, "CONNECTED: %s", st.ssid);
        *col = RGB(0, 200, 80);
        if (st.ip[0]) snprintf(l2, n2, "IP %s", st.ip);
        else snprintf(l2, n2, "WAITING FOR AN ADDRESS");
    } else if (st.state >= WIFI_ST_ASSOCIATING) { snprintf(l1, n1, "CONNECTING..."); *col = COLOR_YELLOW; }
    else if (scanning) snprintf(l1, n1, "SCANNING...");
    else snprintf(l1, n1, "NOT CONNECTED");
}

static void wifi_draw(Framebuffer *fb) {
    dirty = false;
    sync_widgets();
    toggle_draw(fb, &sw_tg);
    button_draw(fb, &scan_btn);
    toggle_draw(fb, &mark_tg);

    char l1[96], l2[40], cut[96];
    uint32_t col;
    status_lines(l1, sizeof l1, &col, l2, sizeof l2);
    fit_value(l1, CONTENT_LEFT + 5, 2, cut, sizeof cut);
    fb_draw_text(fb, CONTENT_LEFT + 5, status_y, cut, col, 2);
    if (l2[0]) fb_draw_text(fb, CONTENT_LEFT + 5, status_y + 20, l2, COLOR_LABEL, 1);

    if (lv_ready) {
        lv_sync(&lv);
        lv_draw(fb, &lv, !wifi_on || !ctl_up ? "" : scanning ? "SCANNING..." : "NO NETWORKS - TAP SCAN");
    }
    button_draw(fb, &conn_btn);
    button_draw(fb, &disc_btn);
    button_draw(fb, &forget_btn);
}

/* ── Input ──────────────────────────────────────────────────────────────── */
/* CONNECT on network s: a saved one starts, an open one joins, a secured new
 * one needs its password, which is a full-screen prompt.  True = that prompt
 * is wanted (the page returns CP_PAGE_FULLSCREEN).  Shared by the CONNECT
 * button and Enter on the list. */
static bool do_connect(int s) {
    snprintf(sel_ssid, sizeof sel_ssid, "%s", nets[s].ssid);
    int id = find_saved(nets[s].ssid);
    if (id >= 0) start_saved(id);
    else if (nets[s].sec == WIFI_SEC_OPEN) start_new(nets[s].ssid, WIFI_SEC_OPEN, NULL);
    else {
        snprintf(pw_ssid, sizeof pw_ssid, "%s", nets[s].ssid);
        pw_sec = nets[s].sec;
        return true;
    }
    dirty = true;
    return false;
}


static CpPageResult wifi_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    bool press = touching && !prev_touch, release = !touching && prev_touch;
    prev_touch = touching;

    if (pending_sw) {                         /* the status line was painted: do the slow part */
        bool on = pending_sw == 1;
        pending_sw = 0;
        config_set(cfg, "wifi", on ? "on" : "off");
        if (!cp_config_save(cfg)) {           /* wifi-up reads the key: with it unsaved the verb would do nothing */
            config_set(cfg, "wifi", on ? "off" : "on");
            wifi_on = !on;
            return CP_PAGE_REDRAW;
        }
        const char *const argv[] = { on ? "wifi-up" : "wifi-down", NULL };
        if (!on) close_ctl();
        (void)cp_priv(argv, NULL, 0, NULL, 0);
        retry_ms = now + WIFI_RETRY_MS;
        return CP_PAGE_REDRAW;
    }

    if (have_iface && wifi_on && !ctl_up && (int32_t)(now - retry_ms) >= 0) try_open(now);

    dhcp_renew_step();                      /* the SIGUSR1 half, one frame after SIGUSR2 */
    if (ctl_up) {
        char ev[WIFI_CTL_EVENT_LEN];
        for (int i = 0; i < 8 && ctl_up && wifi_ctl_poll_event(&ctl, ev, sizeof ev); i++)
            handle_event(ev);
        if (ctl_up && (int32_t)(now - poll_ms) >= 0) {
            poll_ms = now + WIFI_POLL_MS;
            refresh_status();
        }
        if (scanning && now - scan_t0 > WIFI_SCAN_MS) { scanning = false; dirty = true; }
        if (connecting && now - conn_t0 > WIFI_CONNECT_MS) {
            connect_done(false, "NO RESPONSE");
        }
    }

    sync_widgets();
    if (toggle_check_press(&sw_tg, tx, ty, touching, now)) {
        pending_sw = sw_tg.state ? 1 : 2;
        wifi_on = sw_tg.state;
        cp_status(sw_tg.state ? "STARTING WI-FI..." : "STOPPING WI-FI...", true);
        return CP_PAGE_REDRAW;
    }

    if (toggle_check_press(&mark_tg, tx, ty, touching, now)) {
        Config disk;
        mark_on = mark_tg.state;
        config_set_bool(cfg, TOPBAR_KEY_NET, mark_on);
        config_init(&disk);
        config_load(&disk);                 /* a missing file just starts empty */
        config_set_bool(&disk, TOPBAR_KEY_NET, mark_on);
        if (config_save(&disk) != 0) cp_status("SAVE FAILED (NEEDS ROOT)", false);
        cp_topbar_sync(cfg);
        return CP_PAGE_REDRAW;
    }

    if (button_update(&scan_btn, tx, ty, touching, now)) {
        if (wifi_ctl_scan(&ctl) == 0) { scanning = true; scan_t0 = now; }
        else cp_status("SCAN REFUSED", false);
        dirty = true;
    }

    if (lv_ready) {
        TouchState ts = { tx, ty, press, release, touching };
        const InputState *keys = cp_list_keys();
        LvEvent e = lv_input(&lv, &ts, keys, now);
        if (e != LV_EV_NONE) dirty = true;
        if (e != LV_EV_NONE) {            /* a tap, a key move and a fling all change the selection */
            int s = sel_index();
            if (s >= 0) snprintf(sel_ssid, sizeof sel_ssid, "%s", nets[s].ssid);
            /* Enter on the focused list is CONNECT.  A second finger tap on the
             * cursor row is also LV_EV_ACTIVATE (the list is lit for a touch-only
             * user), but a tap only selects, so only a key connects. */
            if (e == LV_EV_ACTIVATE && keys && s >= 0 && do_connect(s))
                return CP_PAGE_FULLSCREEN;
        }
    }

    sync_widgets();
    int s = sel_index();
    if (button_update(&conn_btn, tx, ty, touching, now) && s >= 0) {
        if (do_connect(s)) return CP_PAGE_FULLSCREEN;
    }
    if (button_update(&disc_btn, tx, ty, touching, now)) {
        wifi_ctl_disconnect(&ctl);
        refresh_status();
        dirty = true;
    }
    if (button_update(&forget_btn, tx, ty, touching, now) && s >= 0) {
        char msg[80];
        snprintf(forget_ssid, sizeof forget_ssid, "%s", nets[s].ssid);
        snprintf(msg, sizeof msg, "FORGET %.22s?\nITS PASSWORD IS DELETED.", forget_ssid);
        cp_confirm("FORGET NETWORK", msg, "FORGET", on_forget_ok);
        return CP_PAGE_IDLE;                  /* the dialog appearing repaints */
    }
    return dirty ? CP_PAGE_REDRAW : CP_PAGE_IDLE;
}

/* The password prompt, then the connect.  The text never leaves buf, which is
 * wiped before return. */
static void wifi_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    char pw[WIFI_PSK_MAX + 1] = "";
    int rc = keyboard_enter_masked(fb, touch, cp_gamepad(), "PASSWORD", pw, WIFI_PSK_MAX,
                                   KB_LAYOUT_FULL);
    if (rc == KB_RESULT_OK && ctl_up) {
        if (!wifi_psk_valid(pw)) cp_status("PASSWORD: 8 TO 63 CHARACTERS", false);
        else start_new(pw_ssid, pw_sec, pw);
    }
    memset(pw, 0, sizeof pw);
    dirty = true;
}

/* Keyboard/pad focus: what wifi_input() would hit-test this frame — the switch
 * (when an adapter exists), SCAN, the list (one target; the UP/DN buttons are
 * touch-only), then CONNECT, DISCONNECT, FORGET.  A disabled widget is skipped
 * by its focus_add_* helper. */
static int wifi_focusables(UiRect *out, int max) {
    int n = focus_add_toggle(out, 0, max, &sw_tg);
    n = focus_add_button(out, n, max, &scan_btn);
    n = focus_add_toggle(out, n, max, &mark_tg);
    if (lv_ready && lv.count > 0 && n < max) out[n++] = list_rect;   /* ONE target: the list owns its cursor */
    n = focus_add_button(out, n, max, &conn_btn);
    n = focus_add_button(out, n, max, &disc_btn);
    n = focus_add_button(out, n, max, &forget_btn);
    return n;
}

/* The list follows the switch and SCAN in focusables(): count what those two
 * wrote this frame (cp_page.h CpPage.list). */
static ListView *wifi_list(int *idx) {
    if (!lv_ready || lv.count <= 0) return NULL;
    UiRect scratch[3];
    int n = focus_add_toggle(scratch, 0, 3, &sw_tg);
    n = focus_add_button(scratch, n, 3, &scan_btn);
    n = focus_add_toggle(scratch, n, 3, &mark_tg);
    *idx = n;
    return &lv;
}

/* Tab / RB panes: the switch, SCAN and the list, then CONNECT, DISCONNECT, FORGET (cp_pane.h). */
static int wifi_pane_split(void) {
    int idx;
    if (!wifi_list(&idx)) return 0;
    return idx + 1;     /* the widgets before the list, and the list */
}

const CpPage cp_wifi_page = {
    .list   = wifi_list,
    .pane_split = wifi_pane_split,
    .name   = "Wi-Fi",
    .icon   = "cp_wifi",
    .load   = wifi_load,
    .layout = wifi_layout,
    .enter  = wifi_enter,
    .leave  = wifi_leave,
    .draw   = wifi_draw,
    .input  = wifi_input,
    .run_fullscreen = wifi_run_fullscreen,
    .reset_defaults = wifi_reset_defaults,
    .busy   = wifi_busy,
    .focusables = wifi_focusables,
};
