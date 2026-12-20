/*
 * frame — the picture frame.  A library of panel-sized JPEG copies in ~/data/pictures/ (the user's home),
 * filled from a USB stick or from a Jellyfin photo library (the originals are not kept), shown as a
 * slideshow.
 *
 *   frame                    start menu: START SLIDESHOW, INTERVAL, ORDER, IMPORT FROM USB, FROM JELLYFIN, EXIT
 *   frame --import <dir>     import <dir> without the stick lookup or the notice, then the menu
 *   frame --show <file>      show that one picture fitted to the screen; a tap, Esc, B or Enter exits
 *   frame --session <conf>   read the saved Jellyfin sign-in from <conf> (default: the user's .config/arca/ludfin/ludfin.conf, else the old /opt/ludfin/ludfin.conf);
 *                            the file is only read, this app never signs in
 *
 * The decode and the stored format are frame_core.c; the file key and the walk order are
 * frame_logic.c; the Jellyfin wire strings and reply parsers are frame_jf.c (host tests for all three).
 * Each import or download runs in a forked child so this process keeps polling input and redrawing; the
 * child never touches the framebuffer.  The server listings (libraries, albums, photos) run in this process,
 * polled between frames, and Back cancels them.
 */

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/hardware.h"
#include "../common/common.h"
#include "../common/focus_ring.h"
#include "../common/gamepad.h"
#include "../common/pointer.h"
#include "../common/start_menu.h"
#include "../common/config.h"
#include "../common/arca_user.h"
#include "frame_core.h"
#include "frame_logic.h"
#include "frame_grid.h"
#include "frame_jf.h"
#include "../common/http.h"
#include "../common/list_view.h"
#include "../common/tile_grid.h"
#include "../jf_shared/jf_login.h"
#include "../jf_shared/jf_url.h"

#define LIB_DIR        arca_data_path("pictures")
#define CONF_PATH      arca_data_path("frame.conf")
#define STORAGE_TOOL   "/usr/sbin/arca-storage mount 2>/dev/null"
#define MAX_FILES      5000
#define MAX_DEPTH      4
#define MAX_MOUNTS     4
#define HINT_MS        3000u
#define SESSION_PATH   arca_pconfig_path("ludfin/ludfin.conf")
#define SESSION_OLD_PATH "/opt/ludfin/ludfin.conf"   /* read-only fallback: the login saved before the user model */
#define JF_CLIENT      "Ludfin"       /* the name the saved token was issued to (the server keys it on the device id) */
#define JF_PAGE        100
#define JF_MAX_ALBUMS  1000
#define JF_MAX_PHOTOS  2000
#define JF_MAX_DEPTH   6
#define JF_IMG_MAX     (3u * 1024u * 1024u)
#define JF_LIST_MAX    (512u * 1024u)

static volatile sig_atomic_t g_running = 1;
static volatile pid_t        g_child;

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
    if (g_child > 0) kill(g_child, SIGKILL);
}

typedef struct { Framebuffer fb; TouchInput touch; GamepadManager gp; Pointer ptr; } Dev;

static Dev    g_dev;
static Config g_cfg;
static const char *g_fb_dev = "/dev/fb0", *g_touch_dev = "/dev/input/touchscreen0";

static const char *const INTERVAL_NAMES[] = { "5 SEC", "10 SEC", "20 SEC", "30 SEC", "60 SEC" };
static const int         INTERVAL_S[]     = { 5, 10, 20, 30, 60 };
#define N_INTERVALS 5
static const char *const ORDER_NAMES[] = { "SEQUENTIAL", "SHUFFLE" };
static const char *const FILL_NAMES[]  = { "OFF", "LANDSCAPE", "ALL" };

/* ── input and screens ──────────────────────────────────────────────────── */

static InputState g_in;
static TouchState g_ts;

static void poll_input(uint32_t now)
{
    touch_poll(&g_dev.touch);
    g_ts = touch_get_state(&g_dev.touch);
    gamepad_poll(&g_dev.gp, &g_in, 0, 0, false);
    gamepad_tick(&g_dev.gp, now);
    const ButtonState *bt = g_in.buttons;
    bool nav = bt[BTN_ID_UP].pressed   || bt[BTN_ID_DOWN].pressed  ||
               bt[BTN_ID_LEFT].pressed || bt[BTN_ID_RIGHT].pressed ||
               bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed ||
               bt[BTN_ID_BACK].pressed || bt[BTN_ID_PAUSE].pressed;
    pointer_update(&g_dev.ptr, &g_in, g_ts.pressed, nav, &g_ts);
}

static bool back_pressed(void)
{
    const ButtonState *bt = g_in.buttons;
    return bt[BTN_ID_BACK].pressed || bt[BTN_ID_PAUSE].pressed || bt[BTN_ID_CANCEL].pressed;
}

static void present(void)
{
    fb_swap(&g_dev.fb);
    pointer_invalidate(&g_dev.ptr);      /* the frame lacks the arrow */
}

typedef void (*MenuHook)(StartMenu *m);

/* Run one StartMenu until an entry is activated (its index) or Back (SM_EXIT). */
static int menu_run(StartMenu *m, MenuHook each)
{
    bool redraw = true;
    while (g_running) {
        uint32_t now = get_time_ms();
        poll_input(now);
        bool ping = false;
        int r = start_menu_step(m, &g_in, g_ts.x, g_ts.y, g_ts.held || g_ts.pressed,
                                gamepad_player_mask(&g_dev.gp), now, &ping);
        if (each) each(m);
        if (r != SM_NONE) return r;
        if (start_menu_needs_redraw(m) || g_ts.pressed || g_ts.released) redraw = true;
        if (redraw) {
            start_menu_draw(m, &g_dev.fb);
            present();
            redraw = false;
        }
        bool moved = pointer_paint(&g_dev.ptr, &g_dev.fb);
        usleep(moved ? 8000 : 16000);
    }
    return SM_EXIT;
}

/* A one-button message screen. */
static void message_screen(const char *title, const char *text)
{
    StartMenu m;
    start_menu_init(&m, title, text, get_time_ms());
    start_menu_add_action(&m, "OK");
    menu_run(&m, NULL);
}

/* Chrome keeps its physical size: fixed pixel constants and text scales grow with the screen (100 at 800x480, so the RW20 is unchanged). */
static int US(int px) { return px * fb_ui_scale_pct() / 100; }
static int TS(int s)  { int v = (s * fb_ui_scale_pct() + 50) / 100; return v < 1 ? 1 : v; }

static void draw_centered(const char *text, int y, int scale, uint32_t color)
{
    int w = text_measure_width(text, TS(scale));
    fb_draw_text(&g_dev.fb, SCREEN_VISIBLE_LEFT + (SCREEN_VISIBLE_WIDTH - w) / 2, y, text, color, TS(scale));
}

/* ── library ────────────────────────────────────────────────────────────── */

static void make_lib_dir(void)
{
    arca_mkdirs(LIB_DIR);   /* the user's data dir and the picture library under it */
}

typedef struct { char src[300]; char key[100]; char id[33]; } Item;   /* id: the server item of a download (src is then its name) */

static Item *g_items;
static int   g_nitems, g_nskipped, g_ncandidates;

static void scan_dir(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && g_ncandidates < MAX_FILES && g_running) {
        if (e->d_name[0] == '.') continue;
        char path[300];
        if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < MAX_DEPTH) scan_dir(path, depth + 1);
            continue;
        }
        if (!S_ISREG(st.st_mode) || !frame_is_image_name(e->d_name)) continue;
        g_ncandidates++;
        char key[100], dst[220];
        if (frame_key(path, (long)st.st_size, key, sizeof key) < 0) continue;
        snprintf(dst, sizeof dst, "%s/%s", LIB_DIR, key);
        struct stat ds;
        if (stat(dst, &ds) == 0) { g_nskipped++; continue; }
        snprintf(g_items[g_nitems].src, sizeof g_items[g_nitems].src, "%s", path);
        snprintf(g_items[g_nitems].key, sizeof g_items[g_nitems].key, "%s", key);
        g_nitems++;
    }
    closedir(d);
}

/* ── Jellyfin: session and requests ─────────────────────────────────────── */

static char        g_session_buf[256];          /* SESSION_PATH or its fallback, picked at start (main) */
static const char *g_session = g_session_buf;
static bool        g_job_jf;                  /* import_items runs the Jellyfin fetch, not frame_import */
static JfLogin     g_jl;
static char        g_host[JF_HOST_MAX + 1], g_auth[512];
static int         g_port;
static bool        g_tls;

/* Read the saved sign-in (never written here).  False when there is none usable. */
static bool jf_session_load(void)
{
    memset(&g_jl, 0, sizeof g_jl);
    if (jf_login_load(&g_jl, g_session, "") != 0 || !g_jl.server[0] || !g_jl.user_id[0] || !g_jl.token[0]) return false;
    if (jf_parse_server(g_jl.server, g_host, sizeof g_host, &g_port, &g_tls) != JF_SERVER_OK) return false;
    return jf_auth_header(g_auth, sizeof g_auth, JF_CLIENT, JF_CLIENT, g_jl.device_id, g_jl.token) > 0;
}

enum { JG_OK = 0, JG_FAIL, JG_CANCEL };

/* One GET into buf.  ui: poll input and repaint the pointer, and cancel on Back.  *status = the HTTP status. */
static int jf_http(const char *path, const char *accept, char *buf, size_t cap, size_t *len,
                   int idle_ms, int total_ms, bool ui, int *status)
{
    char hdr[600];
    snprintf(hdr, sizeof hdr, "%s%s", g_auth, accept);
    HttpReq r;
    http_init(&r);
    *status = 0;
    *len = 0;
    http_begin(&r, g_host, g_port, g_tls, "GET", path, hdr, NULL, 0, HTTP_BUFFER, buf, cap);
    r.timeout_ms = idle_ms;
    r.total_timeout_ms = total_ms;
    int res = JG_FAIL;
    for (;;) {
        HttpPoll p = http_poll(&r);
        if (p == HTTP_DONE) { *status = http_status(&r); *len = http_body_len(&r); res = JG_OK; break; }
        if (p == HTTP_ERROR) break;
        if (ui) {
            poll_input(get_time_ms());
            if (!g_running || back_pressed()) { res = JG_CANCEL; break; }
            pointer_paint(&g_dev.ptr, &g_dev.fb);
        }
        usleep(ui ? 20000 : 5000);
    }
    http_end(&r);
    memset(hdr, 0, sizeof hdr);
    return res;
}

/* A listing GET in the parent: LOADING screen once, outcomes mapped to a message.  True = body in buf. */
static bool jf_get(const char *path, char *buf, size_t cap, size_t *len)
{
    fb_clear(&g_dev.fb, COLOR_BLACK);
    draw_centered("LOADING...", SCREEN_VISIBLE_TOP + SCREEN_VISIBLE_HEIGHT / 2 - US(10), 3, COLOR_WHITE);
    present();
    int st = 0;
    int r = jf_http(path, "Accept: application/json\r\n", buf, cap - 1, len, 8000, 30000, true, &st);
    if (r == JG_CANCEL) return false;
    if (r != JG_OK) message_screen("CANNOT REACH THE JELLYFIN SERVER", "CHECK THE SERVER AND THE NETWORK.");
    else if (st == 401 || st == 403) message_screen("JELLYFIN REFUSED THE SIGN-IN", "SIGN IN AGAIN WITH THE JELLYFIN APP");
    else if (st != 200) { char t[48]; snprintf(t, sizeof t, "JELLYFIN ANSWERED %d", st); message_screen(t, "THE SERVER DID NOT LIST IT."); }
    else { buf[*len] = 0; return true; }
    return false;
}

/* Child: fetch one photo (server-resized to the panel) into dst.  0 = stored. */
static int jf_fetch_one(const char *id, const char *key, const char *dst)
{
    char *buf = malloc(JF_IMG_MAX + 1);
    if (!buf) return 1;
    char path[300], dl[240];
    snprintf(dl, sizeof dl, "%s.dl", dst);
    int rc = 1;
    for (int attempt = 0; attempt < 2 && rc != 0; attempt++) {
        int n = attempt == 0 ? fj_path_image(path, sizeof path, id, SCREEN_VISIBLE_WIDTH, SCREEN_VISIBLE_HEIGHT)
                             : fj_path_original(path, sizeof path, id);
        if (n < 0) break;
        uint32_t t0 = get_time_ms();
        size_t len = 0;
        int st = 0;
        if (jf_http(path, "Accept: image/jpeg\r\n", buf, JF_IMG_MAX, &len, 8000, 60000, false, &st) != JG_OK) break;
        if (st != 200 || len == 0) continue;           /* 404 or not an image: once more with the original */
        FILE *f = fopen(dl, "wb");
        if (!f) break;
        bool ok = fwrite(buf, 1, len, f) == len;
        ok = (fclose(f) == 0) && ok;
        frame_info_t info;
        memset(&info, 0, sizeof info);
        if (ok && frame_store(dl, dst, SCREEN_VISIBLE_WIDTH, SCREEN_VISIBLE_HEIGHT, 0, &info) == 0) {
            printf("frame: jf: %s recv %dx%d %lu bytes %lu ms%s\n", key, info.src_w, info.src_h, (unsigned long)len,
                   (unsigned long)(get_time_ms() - t0), attempt ? " (original)" : "");
            rc = 0;
        }
        unlink(dl);
    }
    unlink(dl);
    free(buf);
    fflush(stdout);
    return rc;
}

static void draw_progress(const char *verb, int n, int m, const char *src, uint32_t now)
{
    Framebuffer *fb = &g_dev.fb;
    char line[64];
    fb_clear(fb, COLOR_BLACK);
    snprintf(line, sizeof line, "%s %d OF %d", verb, n, m);
    int cy = SCREEN_VISIBLE_TOP + SCREEN_VISIBLE_HEIGHT / 2;
    draw_centered(line, cy - US(70), 3, COLOR_WHITE);
    int bw = SCREEN_VISIBLE_WIDTH * 3 / 5, bh = US(24);
    int bx = SCREEN_VISIBLE_LEFT + (SCREEN_VISIBLE_WIDTH - bw) / 2;
    fb_draw_rect(fb, bx, cy - US(12), bw, bh, COLOR_WHITE);
    int done = m > 0 ? (int)((long)(bw - 4) * (n - 1) / m) : 0;
    if (done > 0) fb_fill_rect(fb, bx + 2, cy - US(12) + 2, done, bh - 4, RGB(60, 160, 255));
    /* file name, cut to fit */
    const char *base = strrchr(src, '/');
    base = base ? base + 1 : src;
    char nm[300];
    snprintf(nm, sizeof nm, "%s", base);
    while (nm[0] && text_measure_width(nm, TS(2)) > SCREEN_VISIBLE_WIDTH - US(40)) nm[strlen(nm) - 1] = 0;
    draw_centered(nm, cy + US(30), 2, COLOR_GRAY);
    draw_centered("TOUCH OR ESC TO CANCEL", SCREEN_VISIBLE_BOTTOM - US(50), 2, COLOR_GRAY);
    (void)now;
    present();
}

/* Import (USB) or download (g_job_jf) everything pending in g_items.  Returns the done/failed counts. */
static bool make_thumb(const char *name);
static void import_items(int *imported, int *failed, bool *cancelled)
{
    *imported = *failed = 0;
    *cancelled = false;
    make_lib_dir();
    uint32_t t0 = get_time_ms();
    for (int i = 0; i < g_nitems && !*cancelled && g_running; i++) {
        char dst[220], tmp[230];
        snprintf(dst, sizeof dst, "%s/%s", LIB_DIR, g_items[i].key);
        snprintf(tmp, sizeof tmp, "%s.tmp", dst);
        draw_progress(g_job_jf ? "DOWNLOADING" : "IMPORTING", i + 1, g_nitems, g_items[i].src, get_time_ms());
        fflush(NULL);
        pid_t pid = fork();
        if (pid < 0) { (*failed)++; continue; }
        if (pid == 0) {
            signal(SIGTERM, SIG_DFL);
            signal(SIGINT, SIG_DFL);
            int rc = g_job_jf ? jf_fetch_one(g_items[i].id, g_items[i].key, dst)
                             : frame_import_cover(g_items[i].src, dst, SCREEN_VISIBLE_WIDTH, SCREEN_VISIBLE_HEIGHT, 0, NULL);
            if (rc == 0) make_thumb(g_items[i].key);
            _exit(rc == 0 ? 0 : 1);
        }
        g_child = pid;
        int st = 0;
        bool reaped = false;
        while (!reaped) {
            uint32_t now = get_time_ms();
            poll_input(now);
            if (g_running == 0 || back_pressed() || (g_ts.pressed && now - t0 > 400)) {
                kill(pid, SIGKILL);
                waitpid(pid, &st, 0);
                unlink(tmp);
                if (g_job_jf) { char dl[240]; snprintf(dl, sizeof dl, "%s.dl", dst); unlink(dl); }
                *cancelled = true;
                reaped = true;
                g_child = 0;
                break;
            }
            pid_t w = waitpid(pid, &st, WNOHANG);
            if (w == pid) {
                reaped = true;
                g_child = 0;
                if (WIFEXITED(st) && WEXITSTATUS(st) == 0) (*imported)++;
                else { (*failed)++; unlink(tmp); if (g_job_jf) { char dl[240]; snprintf(dl, sizeof dl, "%s.dl", dst); unlink(dl); } }
            } else if (w < 0 && errno != EINTR) {
                reaped = true;
                g_child = 0;
                (*failed)++;
            } else {
                pointer_paint(&g_dev.ptr, &g_dev.fb);
                usleep(30000);
            }
        }
    }
}

/* Scan `dirs`, import, show the result.  Used by the USB path and by --import. */
static void import_dirs(const char *const *dirs, int ndirs)
{
    Framebuffer *fb = &g_dev.fb;
    fb_clear(fb, COLOR_BLACK);
    draw_centered("LOOKING FOR PICTURES", SCREEN_VISIBLE_TOP + SCREEN_VISIBLE_HEIGHT / 2 - US(10), 3, COLOR_WHITE);
    present();
    g_items = malloc(sizeof(Item) * MAX_FILES);
    if (!g_items) { message_screen("IMPORT", "OUT OF MEMORY"); return; }
    g_nitems = g_nskipped = g_ncandidates = 0;
    for (int i = 0; i < ndirs; i++) scan_dir(dirs[i], 0);
    int imported = 0, failed = 0;
    bool cancelled = false;
    if (g_nitems > 0) import_items(&imported, &failed, &cancelled);
    char text[160];
    snprintf(text, sizeof text, "%sIMPORTED %d\nSKIPPED %d (ALREADY IN THE LIBRARY)\nFAILED %d",
             cancelled ? "CANCELLED\n" : "", imported, g_nskipped, failed);
    printf("frame: import: imported %d skipped %d failed %d%s\n", imported, g_nskipped, failed,
           cancelled ? " (cancelled)" : "");
    free(g_items);
    g_items = NULL;
    if (g_running) message_screen("IMPORT DONE", text);
}

static void save_conf(void) { config_save(&g_cfg); }

/* The one-time quality notice.  False when the operator cancels. */
static bool quality_notice(void)
{
    if (config_get_int(&g_cfg, "notice_ack", 0) != 0) return true;
    StartMenu m;
    start_menu_init(&m, "BEFORE YOU IMPORT",
                    "PICTURES ARE STORED AT SCREEN RESOLUTION\n"
                    "WITH SOME QUALITY LOSS.\n"
                    "THE ORIGINALS ARE NOT KEPT.", get_time_ms());
    start_menu_add_action(&m, "CONTINUE");
    start_menu_add_action(&m, "CANCEL");
    if (menu_run(&m, NULL) != 0) return false;
    config_set_int(&g_cfg, "notice_ack", 1);
    save_conf();
    return true;
}

static void import_from_usb(void)
{
    if (!quality_notice()) return;
    static char mp[MAX_MOUNTS][64];
    const char *dirs[MAX_MOUNTS];
    int nd = 0;
    FILE *p = popen(STORAGE_TOOL, "r");
    if (p) {
        char line[200];
        while (fgets(line, sizeof line, p) && nd < MAX_MOUNTS) {
            char kind[16], dir[64];
            if (sscanf(line, "%15s %63s", kind, dir) == 2 &&
                (strcmp(kind, "MOUNTED") == 0 || strcmp(kind, "ALREADY") == 0)) {
                snprintf(mp[nd], sizeof mp[nd], "%s", dir);
                dirs[nd] = mp[nd];
                nd++;
            }
        }
        pclose(p);
    }
    if (nd == 0) {
        message_screen("NO USB STICK FOUND", "INSERT A USB STICK WITH PICTURES\nAND TRY AGAIN.");
        return;
    }
    import_dirs(dirs, nd);
}

/* ── Jellyfin: albums and download ──────────────────────────────────────── */

/* List a parent's children (photos == false: albums only) or its photos, paged.  Returns the count kept
 * (-1 = failed or cancelled, message shown); *others = rows of the other kind seen. */
/* kind: 0 sub-albums (others counts the photos), 1 every photo below parent, 2 only the photos directly in parent. */
static int jf_list(const char *parent, int kind, FjItem *out, int cap, int *others)
{
    char *buf = malloc(JF_LIST_MAX);
    FjItem *page = malloc(sizeof(FjItem) * JF_PAGE);
    int kept = 0, total = 0;
    *others = 0;
    if (!buf || !page) { free(buf); free(page); message_screen("JELLYFIN", "OUT OF MEMORY"); return -1; }
    for (int start = 0; start == 0 || (start < total && kept < cap); start += JF_PAGE) {
        char path[400];
        size_t len;
        int pl = kind == 2 ? fj_path_loose(path, sizeof path, g_jl.user_id, parent, start, JF_PAGE)
               : kind == 1 ? fj_path_photos(path, sizeof path, g_jl.user_id, parent, start, JF_PAGE)
                        : fj_path_children(path, sizeof path, g_jl.user_id, parent, start, JF_PAGE);
        if (pl < 0) { message_screen("JELLYFIN", "BAD ITEM ID"); kept = -1; break; }
        if (!jf_get(path, buf, JF_LIST_MAX, &len)) { kept = -1; break; }
        int n = fj_parse_items(buf, len, page, JF_PAGE, &total);
        if (n < 0) { message_screen("UNEXPECTED ANSWER FROM THE SERVER", "TRY AGAIN LATER."); kept = -1; break; }
        for (int i = 0; i < n && kept < cap; i++) {
            if (page[i].kind == (kind ? FJ_PHOTO : FJ_ALBUM)) out[kept++] = page[i];
            else (*others)++;
        }
        if (n == 0) break;
    }
    free(buf);
    free(page);
    return kept;
}

typedef struct { const FjItem *it; int n; } AlbumSrc;
static int  album_count(void *c) { return ((AlbumSrc *)c)->n; }
static void album_row(void *c, int i, LvRow *o) { o->title = ((AlbumSrc *)c)->it[i].name; o->glyph = LV_GLYPH_FOLDER; }

/* The album list: touch, pad, keyboard and mouse.  Returns the row, or -1 for Back. */
static int album_list(const char *title, const FjItem *it, int n)
{
    Framebuffer *fb = &g_dev.fb;
    AlbumSrc as = { it, n };
    ListView lv;
    int top = SCREEN_VISIBLE_TOP + US(44), bh = US(44);
    UiRect back = { SCREEN_SAFE_LEFT + US(10), SCREEN_SAFE_BOTTOM - bh - US(4), US(140), bh };
    lv_init(&lv, (LvSource){ album_count, album_row, &as },
            (UiRect){ SCREEN_SAFE_LEFT, top, SCREEN_SAFE_WIDTH, back.y - US(8) - top }, US(40));
    lv.scale = TS(2);
    lv.active = true;
    lv.jump_activates = true;   /* the pad's bottom face button selects everywhere else, so it picks here too */
    int result = -1;
    bool redraw = true;
    while (g_running) {
        uint32_t now = get_time_ms();
        poll_input(now);
        lv_sync(&lv);
        LvEvent ev = lv_input(&lv, &g_ts, &g_in, now);
        if (back_pressed()) break;
        if (g_ts.released && g_ts.x >= back.x && g_ts.x < back.x + back.w && g_ts.y >= back.y && g_ts.y < back.y + back.h) break;
        if (ev == LV_EV_ACTIVATE && lv.cursor >= 0) { result = lv.cursor; break; }
        if (ev != LV_EV_NONE || g_ts.pressed || g_ts.released) redraw = true;
        if (redraw) {
            char t[64];
            fb_clear(fb, COLOR_BLACK);
            lv_fit(t, sizeof t, title, SCREEN_VISIBLE_WIDTH - US(40), TS(3));
            fb_draw_text(fb, SCREEN_VISIBLE_LEFT + US(20), SCREEN_VISIBLE_TOP + US(10), t, COLOR_WHITE, TS(3));
            lv_draw(fb, &lv, "NO ALBUMS");
            fb_draw_rect(fb, back.x, back.y, back.w, back.h, COLOR_WHITE);
            fb_draw_text(fb, back.x + US(30), back.y + US(14), "BACK", COLOR_WHITE, TS(2));
            present();
            redraw = false;
        }
        bool moved = pointer_paint(&g_dev.ptr, fb);
        usleep(moved ? 8000 : 16000);
    }
    lv_free(&lv);
    return result;
}

/* Download every photo under `folder`; what the library already holds is skipped. */
static void jf_download(const FjItem *folder)
{
    FjItem *ph = malloc(sizeof(FjItem) * JF_MAX_PHOTOS);
    g_items = malloc(sizeof(Item) * JF_MAX_PHOTOS);
    if (!ph || !g_items) { message_screen("DOWNLOAD", "OUT OF MEMORY"); goto out; }
    int others, np = jf_list(folder->id, folder->loose ? 2 : 1, ph, JF_MAX_PHOTOS, &others);
    if (np < 0) goto out;
    if (np == 0) { message_screen("THIS ALBUM HAS NO PHOTOS", ""); goto out; }
    make_lib_dir();
    g_nitems = g_nskipped = 0;
    for (int i = 0; i < np; i++) {
        char key[48], dst[220];
        struct stat st;
        if (fj_key_from_id(key, sizeof key, ph[i].id) < 0) continue;
        snprintf(dst, sizeof dst, "%s/%s", LIB_DIR, key);
        if (stat(dst, &st) == 0) { g_nskipped++; continue; }
        snprintf(g_items[g_nitems].src, sizeof g_items[g_nitems].src, "%s", ph[i].name);
        snprintf(g_items[g_nitems].key, sizeof g_items[g_nitems].key, "%s", key);
        snprintf(g_items[g_nitems].id, sizeof g_items[g_nitems].id, "%s", ph[i].id);
        g_nitems++;
    }
    int done = 0, failed = 0;
    bool cancelled = false;
    g_job_jf = true;
    if (g_nitems > 0) import_items(&done, &failed, &cancelled);
    g_job_jf = false;
    char text[160];
    snprintf(text, sizeof text, "%sDOWNLOADED %d\nSKIPPED %d (ALREADY IN THE LIBRARY)\nFAILED %d",
             cancelled ? "CANCELLED\n" : "", done, g_nskipped, failed);
    printf("frame: jellyfin: downloaded %d skipped %d failed %d%s\n", done, g_nskipped, failed, cancelled ? " (cancelled)" : "");
    if (g_running) message_screen("DOWNLOAD DONE", text);
out:
    free(ph);
    free(g_items);
    g_items = NULL;
}

static void jf_browse(const FjItem *it, int n, const char *title, int depth);

/* Open one folder: its sub-albums as a list, or, with none, the offer to download its photos. */
static void jf_open(const FjItem *folder, int depth)
{
    FjItem *al = malloc(sizeof(FjItem) * JF_MAX_ALBUMS);
    if (!al) { message_screen("JELLYFIN", "OUT OF MEMORY"); return; }
    int others, n = jf_list(folder->id, 0, al, JF_MAX_ALBUMS, &others);
    if (n > 0) {
        n = fj_add_loose(al, n, JF_MAX_ALBUMS, folder, others);   /* photos lying loose in this folder become an album of their own */
        jf_browse(al, n, folder->name, depth);
    }
    else if (n == 0) {
        StartMenu m;
        start_menu_init(&m, folder->name, others > 0 ? "THIS ALBUM HOLDS PHOTOS." : "THIS ALBUM IS EMPTY.", get_time_ms());
        start_menu_add_action(&m, "DOWNLOAD ALL PHOTOS");
        start_menu_add_action(&m, "BACK");
        if (menu_run(&m, NULL) == 0) jf_download(folder);
    }
    free(al);
}

static void jf_browse(const FjItem *it, int n, const char *title, int depth)
{
    for (;;) {
        int row = album_list(title, it, n);
        if (row < 0 || !g_running) return;
        StartMenu m;
        start_menu_init(&m, it[row].name, NULL, get_time_ms());
        start_menu_add_action(&m, "DOWNLOAD ALL PHOTOS");
        int e_open = depth < JF_MAX_DEPTH && !it[row].loose ? start_menu_add_action(&m, "OPEN") : -1;
        start_menu_add_action(&m, "BACK");
        int r = menu_run(&m, NULL);
        if (r == 0) jf_download(&it[row]);
        else if (e_open >= 0 && r == e_open) jf_open(&it[row], depth + 1);
        memset(&g_in, 0, sizeof g_in);
        pointer_drain(&g_dev.ptr);
    }
}

static void from_jellyfin(void)
{
    if (!quality_notice()) return;
    if (!jf_session_load()) {
        message_screen("NOT SIGNED IN TO JELLYFIN", "SIGN IN WITH THE JELLYFIN APP FIRST.");
        return;
    }
    char path[200], *buf = malloc(JF_LIST_MAX);
    FjItem libs[16];
    size_t len;
    if (!buf) return;
    int n = -1;
    if (fj_path_views(path, sizeof path, g_jl.user_id) > 0 && jf_get(path, buf, JF_LIST_MAX, &len)) {
        n = fj_parse_libraries(buf, len, libs, 16);
        if (n < 0) message_screen("UNEXPECTED ANSWER FROM THE SERVER", "TRY AGAIN LATER.");
    }
    if (n > 0) {                       /* a library not typed "photos" counts only when it holds a Photo */
        int kept = 0;
        for (int i = 0; i < n; i++) {
            if (libs[i].probe) {
                FjItem one[1];
                int total = 0, pn = -1;
                if (fj_path_photos(path, sizeof path, g_jl.user_id, libs[i].id, 0, 1) > 0 && jf_get(path, buf, JF_LIST_MAX, &len))
                    pn = fj_parse_items(buf, len, one, 1, &total);
                printf("frame: jellyfin: library \"%s\" probe: %d photo(s)\n", libs[i].name, pn < 0 ? -1 : total);
                if (pn < 1) continue;
            }
            libs[kept++] = libs[i];
        }
        n = kept;
    }
    free(buf);
    if (n == 0) message_screen("NO PHOTO LIBRARY ON THE SERVER", "");
    else if (n == 1) jf_open(&libs[0], 1);
    else if (n > 1) jf_browse(libs, n, "PHOTO LIBRARIES", 1);
    memset(g_auth, 0, sizeof g_auth);
    memset(&g_jl, 0, sizeof g_jl);
}

/* ── slideshow ──────────────────────────────────────────────────────────── */

typedef struct { char **name; int n; } Lib;

static int cmp_names(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void lib_load(Lib *l)
{
    l->name = NULL;
    l->n = 0;
    DIR *d = opendir(LIB_DIR);
    if (!d) return;
    int cap = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);
        if (len < 5 || e->d_name[0] == '.' || strcasecmp(e->d_name + len - 4, ".jpg") != 0) continue;
        if (l->n == cap) {
            cap = cap ? cap * 2 : 64;
            char **nn = realloc(l->name, sizeof(char *) * cap);
            if (!nn) break;
            l->name = nn;
        }
        l->name[l->n] = strdup(e->d_name);
        if (l->name[l->n]) l->n++;
    }
    closedir(d);
    if (l->n > 1) qsort(l->name, l->n, sizeof(char *), cmp_names);
}

static void lib_free(Lib *l)
{
    for (int i = 0; i < l->n; i++) free(l->name[i]);
    free(l->name);
    l->name = NULL;
    l->n = 0;
}

static int lib_count(void)
{
    Lib l;
    lib_load(&l);
    int n = l.n;
    lib_free(&l);
    return n;
}

static int g_fill;                        /* FRAME_FILL_*: the start menu's FILL choice, read by slot_load */

typedef struct { uint32_t *px; int pic; } Slot;

static bool slot_load(const Lib *l, Slot *s, int pic)
{
    char path[300];
    s->pic = -1;
    snprintf(path, sizeof path, "%s/%s", LIB_DIR, l->name[pic]);
    Framebuffer *fb = &g_dev.fb;
    memset(s->px, 0, (size_t)fb->width * fb->height * 4);
    uint32_t t0 = get_time_ms();
    frame_info_t fi;
    if (frame_load_mode(path, s->px, fb->width, fb->height, fb->width, g_fill, &fi) != 0) return false;
    printf("frame: slide %s %dx%d %s %lu ms\n", l->name[pic], fi.out_w, fi.out_h,
           frame_fill_wanted(g_fill, fi.out_w, fi.out_h, fb->width, fb->height) ? "fill" : "fit", (unsigned long)(get_time_ms() - t0));
    s->pic = pic;
    return true;
}

static void blit(const Slot *s, bool hint)
{
    Framebuffer *fb = &g_dev.fb;
    memcpy(fb->back_buffer, s->px, (size_t)fb->width * fb->height * 4);
    if (hint) {
        /* Name only an input this unit has: a touch panel, or the keyboard / mouse / pad. */
        const char *t = touch_present(&g_dev.touch) ? "TAP CENTRE FOR THE MENU, ESC TO EXIT"
                                                    : "ENTER OR RIGHT CLICK FOR THE MENU, ESC TO EXIT";
        int w = text_measure_width(t, TS(2));
        int x = SCREEN_VISIBLE_LEFT + (SCREEN_VISIBLE_WIDTH - w) / 2;
        int y = SCREEN_VISIBLE_BOTTOM - US(34);
        fb_fill_rect(fb, x - US(8), y - US(6), w + US(16), US(28), COLOR_BLACK);
        fb_draw_text(fb, x, y, t, COLOR_WHITE, TS(2));
    }
    present();
}

enum { SL_RESUME = 0, SL_DELETE, SL_LEAVE };

/* The slideshow's menu (centre tap, Tab / RB / Home, Enter / pad A, right click): resume, delete the picture on screen (after a confirm), or
 * leave.  Esc resumes; in the confirm it goes back to the menu. */
static int slide_menu(void)
{
    for (;;) {
        StartMenu m;
        start_menu_init(&m, "PICTURE", NULL, get_time_ms());
        start_menu_add_action(&m, "RESUME");
        start_menu_add_action(&m, "DELETE THIS PICTURE");
        start_menu_add_action(&m, "EXIT SLIDESHOW");
        int r = menu_run(&m, NULL);
        if (r == 2) return SL_LEAVE;
        if (r != 1) return SL_RESUME;
        StartMenu c;
        start_menu_init(&c, "DELETE THIS PICTURE?", "IT CANNOT BE UNDONE.", get_time_ms());
        start_menu_add_action(&c, "CANCEL");
        start_menu_add_action(&c, "DELETE");
        if (menu_run(&c, NULL) == 1) return SL_DELETE;
    }
}

static bool lib_remove(const char *name);
static void slideshow(int interval_s, bool shuffle, const char *start_name)
{
    Lib lib;
    lib_load(&lib);
    if (lib.n == 0) { lib_free(&lib); return; }
    Framebuffer *fb = &g_dev.fb;
    size_t bytes = (size_t)fb->width * fb->height * 4;
    Slot slot[2];
    slot[0].px = malloc(bytes);
    slot[1].px = malloc(bytes);
    int *order = malloc(sizeof(int) * lib.n);
    if (!slot[0].px || !slot[1].px || !order) {
        free(slot[0].px); free(slot[1].px); free(order);
        lib_free(&lib);
        message_screen("PICTURES", "OUT OF MEMORY");
        return;
    }
    slot[0].pic = slot[1].pic = -1;
    FrameOrder ord;
    frame_order_init(&ord, order, lib.n, shuffle, get_time_ms());
    if (start_name) {                      /* the grid opened a picture: begin there */
        for (int k = 0; k < lib.n; k++) if (strcmp(lib.name[order[k]], start_name) == 0) { ord.pos = k; break; }
    }

    hw_blank_set_enabled(false);
    int cur = 0;                    /* slot on screen */
    int dir = 1;                    /* the way the last step went, for skipping bad files */
    bool need_show = true, need_preload = false, touch_down = false, show_hint = true, hint_on = false;
    uint32_t shown_at = 0, start = get_time_ms();
    uint32_t interval_ms = (uint32_t)interval_s * 1000u;
    int lastx = 0, fails = 0;
    bool leave = false, open_menu = false;

    while (g_running && !leave) {
        uint32_t now = get_time_ms();
        poll_input(now);
        const ButtonState *bt = g_in.buttons;
        int step = 0;
        if (back_pressed()) leave = true;
        if (bt[BTN_ID_RIGHT].pressed || bt[BTN_ID_DOWN].pressed || bt[BTN_ID_PGDN].pressed) step = 1;
        if (bt[BTN_ID_LEFT].pressed || bt[BTN_ID_UP].pressed || bt[BTN_ID_PGUP].pressed) step = -1;
        if (bt[BTN_ID_NEXT].pressed || bt[BTN_ID_HOME].pressed || bt[BTN_ID_ACTION].pressed ||
            bt[BTN_ID_JUMP].pressed || g_in.mouse_right_pressed) open_menu = true;
        if (g_ts.pressed || g_ts.held) { lastx = g_ts.x; if (g_ts.pressed) touch_down = true; }
        if (g_ts.released && touch_down) {
            touch_down = false;
            int w40 = SCREEN_SAFE_WIDTH * 2 / 5;
            if (lastx < SCREEN_SAFE_LEFT + w40) step = -1;
            else if (lastx >= SCREEN_SAFE_RIGHT - w40) step = 1;
            else open_menu = true;
        }
        if (leave) break;
        if (open_menu) {
            open_menu = false;
            int act = slide_menu();
            memset(&g_in, 0, sizeof g_in);
            pointer_drain(&g_dev.ptr);
            touch_down = false;
            if (act == SL_LEAVE) break;
            if (act == SL_DELETE) {
                int p = frame_order_cur(&ord);
                printf("frame: delete %s: %s\n", lib.name[p], lib_remove(lib.name[p]) ? "ok" : "failed");
                lib_free(&lib);
                lib_load(&lib);
                if (lib.n == 0) break;
                frame_order_init(&ord, order, lib.n, shuffle, get_time_ms());
                if (!shuffle) ord.pos = p < lib.n ? p : 0;       /* the next picture moved into this place */
                slot[0].pic = slot[1].pic = -1;
                fails = 0;
            }
            need_show = true;
            continue;
        }
        if (!need_show && step == 0 && now - shown_at >= interval_ms) step = 1;
        if (step != 0) {
            if (step > 0) frame_order_next(&ord); else frame_order_prev(&ord);
            dir = step;
            need_show = true;
        }

        if (need_show) {
            int p = frame_order_cur(&ord);
            bool ok = true;
            if (slot[cur].pic != p) {
                if (slot[1 - cur].pic == p) cur = 1 - cur;
                else ok = slot_load(&lib, &slot[cur], p);
            }
            if (!ok) {
                printf("frame: cannot load %s\n", lib.name[p]);
                if (++fails >= lib.n) { message_screen("PICTURES", "NO PICTURE COULD BE LOADED"); break; }
                if (dir > 0) frame_order_next(&ord); else frame_order_prev(&ord);
                continue;
            }
            fails = 0;
            hint_on = show_hint && now - start < HINT_MS;
            blit(&slot[cur], hint_on);
            shown_at = get_time_ms();
            need_show = false;
            need_preload = true;
        } else if (hint_on && now - start >= HINT_MS) {
            hint_on = false;
            show_hint = false;
            blit(&slot[cur], false);
        } else if (need_preload) {
            need_preload = false;
            int q = frame_order_peek_next(&ord);
            if (q >= 0 && slot[1 - cur].pic != q) slot_load(&lib, &slot[1 - cur], q);
            continue;
        }
        bool moved = pointer_paint(&g_dev.ptr, &g_dev.fb);
        usleep(moved ? 8000 : 16000);
    }
    hw_blank_set_enabled(true);
    free(slot[0].px);
    free(slot[1].px);
    free(order);
    lib_free(&lib);
}

/* ── thumbnails and the picture grid ───────────────────────────────────── */

static void thumb_dir(void)
{
    char d[300];
    snprintf(d, sizeof d, "%s/%s", LIB_DIR, FRAME_THUMB_DIR);
    mkdir(d, 0755);
}

/* The grid tile: 160x120 at the RW20, the same physical size (scaled) on a bigger screen.  The sidecar thumbnail is made at
 * this size, so a grid page decodes only small files on every board. */
static int tile_w(void) { return US(FRAME_THUMB_W); }
static int tile_h(void) { return US(FRAME_THUMB_H); }

/* Make the sidecar thumbnail of library picture `name`: its cover of the tile, never enlarged.  Best effort: a picture
 * without one, or with one made for a smaller tile, is backfilled when the grid opens. */
static bool make_thumb(const char *name)
{
    char rel[160], src[300], dst[300];
    if (frame_thumb_name(name, rel, sizeof rel) < 0) return false;
    thumb_dir();
    snprintf(src, sizeof src, "%s/%s", LIB_DIR, name);
    snprintf(dst, sizeof dst, "%s/%s", LIB_DIR, rel);
    return frame_import(src, dst, tile_w(), tile_h(), 80, NULL) == FRAME_OK;
}

/* Whether library picture `name` needs its thumbnail (re)made for this screen's tile: header reads only; the picture's own
 * header is read only when the thumbnail misses the tile. */
static bool thumb_stale(const char *name)
{
    char rel[160], path[300];
    int tw = 0, th = 0, pw = 0, ph = 0;
    if (frame_thumb_name(name, rel, sizeof rel) < 0) return false;
    snprintf(path, sizeof path, "%s/%s", LIB_DIR, rel);
    if (frame_image_size(path, &tw, &th) != FRAME_OK) tw = th = 0;
    if (tw >= tile_w() && th >= tile_h()) return false;
    snprintf(path, sizeof path, "%s/%s", LIB_DIR, name);
    if (frame_image_size(path, &pw, &ph) != FRAME_OK) pw = ph = 0;
    return frame_thumb_stale(tw, th, pw, ph, tile_w(), tile_h());
}

/* Remove a library picture and its thumbnail.  True when the picture itself is gone. */
static bool lib_remove(const char *name)
{
    char rel[160], path[300];
    if (frame_thumb_name(name, rel, sizeof rel) > 0) {
        snprintf(path, sizeof path, "%s/%s", LIB_DIR, rel);
        unlink(path);
        snprintf(path, sizeof path, "%s/%s.tmp", LIB_DIR, rel);
        unlink(path);
    }
    snprintf(path, sizeof path, "%s/%s", LIB_DIR, name);
    return unlink(path) == 0;
}

/* Give every library picture a thumbnail for this screen's tile, with progress: a missing one, or one made for a smaller
 * tile (the 160x120 thumbnails a library got before they followed the screen).  False when the operator cancelled. */
static bool backfill_thumbs(const Lib *l)
{
    if (l->n <= 0) return true;
    uint8_t *stale = calloc((size_t)l->n, 1);
    if (!stale) return true;
    int missing = 0, done = 0;
    for (int i = 0; i < l->n; i++)
        if (thumb_stale(l->name[i])) { stale[i] = 1; missing++; }
    bool ok = true;
    for (int i = 0; i < l->n && missing && g_running; i++) {
        if (!stale[i]) continue;
        poll_input(get_time_ms());
        if (back_pressed() || g_ts.pressed) { ok = false; break; }
        draw_progress("THUMBNAILS", done + 1, missing, l->name[i], 0);
        make_thumb(l->name[i]);
        done++;
    }
    free(stale);
    return ok;
}

#define GRID_COLS 4
/* Grid metrics in screen pixels, set by grid_metrics(): the tile (tile_w x tile_h, the stored thumbnail's size) and the
 * chrome around it, scaled like the rest of the UI. */
static int g_tw = FRAME_THUMB_W, g_th = FRAME_THUMB_H, g_gap = 8, g_bar = 40;
static void grid_metrics(void)
{
    g_tw = tile_w(); g_th = tile_h(); g_gap = US(8); g_bar = US(40);
}

typedef struct { int x, y, w, h; } GRect;

static bool in_rect(const GRect *r, int x, int y) { return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h; }

static void grid_button(const GRect *r, const char *t, bool on)
{
    Framebuffer *fb = &g_dev.fb;
    fb_fill_rect(fb, r->x, r->y, r->w, r->h, on ? RGB(40, 110, 200) : RGB(50, 50, 50));
    fb_draw_rect(fb, r->x, r->y, r->w, r->h, COLOR_GRAY);
    fb_draw_text(fb, r->x + (r->w - text_measure_width(t, TS(2))) / 2, r->y + (r->h - 7 * TS(2)) / 2, t, COLOR_WHITE, TS(2));
}

/* The thumbnails the library grid is showing: a bounded LRU of decoded tile-size thumbnails (a TileGrid asks for one per
 * cell it draws).  Capacity is (whole rows that fit + 2) * columns, so one frame's cells always fit and an entry used
 * this frame is never the victim.  At most THUMB_DECODES_PER_FRAME are decoded per frame (a fling over a big library
 * would otherwise stall on the decodes); a cell over the budget shows its placeholder and `pending` asks for another frame. */
#define THUMB_DECODES_PER_FRAME 4

typedef struct { int idx; uint32_t stamp; uint32_t *px; } ThumbEnt;

typedef struct {
    const Lib *lib;
    const uint8_t *marks;
    ThumbEnt *ent;
    int cap;
    uint32_t clock;     /* bumped once per frame; an entry's stamp is the frame it was last drawn */
    int decoded;        /* decodes so far this frame */
    bool pending;       /* a cell was left without its image this frame */
} ThumbCache;

static void thumb_cache_frame(ThumbCache *c) { c->clock++; c->decoded = 0; c->pending = false; }

static void thumb_cache_flush(ThumbCache *c)
{
    for (int k = 0; k < c->cap; k++) c->ent[k].idx = -1;
}

static int tgs_count(void *ctx) { return ((ThumbCache *)ctx)->lib->n; }

static void tgs_cell(void *ctx, int i, TgCell *out)
{
    ThumbCache *c = ctx;
    if (i >= 0 && i < c->lib->n && c->marks[i]) out->flags |= TG_CELL_MARKED;
}

static const LvIcon *tgs_image(void *ctx, int i)
{
    static LvIcon ic;       /* the grid blits it before asking again */
    ThumbCache *c = ctx;
    if (i < 0 || i >= c->lib->n) return NULL;
    ThumbEnt *e = NULL, *victim = &c->ent[0];
    for (int k = 0; k < c->cap && !e; k++) {
        ThumbEnt *t = &c->ent[k];
        if (t->idx == i) e = t;
        else if (victim->idx >= 0 && (t->idx < 0 || t->stamp < victim->stamp)) victim = t;
    }
    if (!e) {
        if (c->decoded >= THUMB_DECODES_PER_FRAME) { c->pending = true; return NULL; }
        char rel[160], path[300];
        e = victim;
        c->decoded++;
        e->idx = -1;
        memset(e->px, 0, (size_t)g_tw * g_th * 4);
        if (frame_thumb_name(c->lib->name[i], rel, sizeof rel) < 0) return NULL;
        snprintf(path, sizeof path, "%s/%s", LIB_DIR, rel);
        /* The tile-size thumbnail (backfill_thumbs made it for this tile).  Fit mode scales the WHOLE thumbnail into the tile
         * (letterboxed); frame_load does not scale, so it showed a tile-sized piece of the middle of the picture. */
        frame_load_mode(path, e->px, g_tw, g_th, g_tw, 0, NULL);   /* a failed decode leaves the tile black: kept, not retried */
        e->idx = i;
    }
    e->stamp = c->clock;
    ic.pixels = e->px; ic.w = g_tw; ic.h = g_th;
    return &ic;
}

/* VIEW ALL PICTURES: a scrolling grid of thumbnails (a TileGrid: drag and fling, a swipe never opens one).  Tap selects,
 * a second tap / Enter opens the picture in the slideshow; SELECT marks pictures for DELETE (n) (a tap or Enter then
 * toggles the tile's mark). */
static void library_grid(int interval_s, bool shuffle)
{
    Lib lib;
    lib_load(&lib);
    if (lib.n == 0) { lib_free(&lib); message_screen("NO PICTURES", ""); return; }
    if (!backfill_thumbs(&lib)) { lib_free(&lib); return; }
    grid_metrics();
    UiRect area = { SCREEN_SAFE_LEFT, SCREEN_SAFE_TOP + g_bar + g_gap, SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT - g_bar - g_gap };
    int vis = (area.h + g_gap) / (g_th + g_gap);
    if (vis < 1) vis = 1;
    uint8_t *marks = calloc((size_t)lib.n + 1, 1);
    ThumbCache tc = { .lib = &lib, .marks = marks, .cap = (vis + 2) * GRID_COLS };
    tc.ent = calloc((size_t)tc.cap, sizeof *tc.ent);
    uint32_t *pool = malloc((size_t)tc.cap * g_tw * g_th * 4);
    if (!marks || !tc.ent || !pool) { free(marks); free(tc.ent); free(pool); lib_free(&lib); message_screen("PICTURES", "OUT OF MEMORY"); return; }
    for (int k = 0; k < tc.cap; k++) tc.ent[k].px = pool + (size_t)k * g_tw * g_th;
    thumb_cache_flush(&tc);
    FrameGrid g;
    frame_grid_init(&g, lib.n, GRID_COLS, 1, marks);   /* the marks' store; the TileGrid owns the cursor and the scrolling */
    TgSource src = { tgs_count, tgs_cell, tgs_image, NULL, &tc };
    TileGrid tg;
    tg_init(&tg, src, TG_SCROLL, area, GRID_COLS, g_tw, g_th, g_th, g_gap);
    tg.active = true;
    GRect b_back = { SCREEN_SAFE_LEFT + US(4), SCREEN_SAFE_TOP + US(2), US(96), g_bar - US(4) };
    GRect b_sel  = { b_back.x + US(104), b_back.y, US(120), b_back.h };
    GRect b_del  = { b_sel.x + US(128), b_back.y, US(200), b_back.h };
    bool select = false, dirty = true, bar_down = false;
    /* Delete and X are not latched buttons: text-entry mode queues them.  It also stops W/A/S/D/Space latching, so the
     * queue loop below gives those back; it is off around the slideshow and the confirm, which read them as buttons. */
    gamepad_text_entry(&g_dev.gp, true);

    while (g_running) {
        uint32_t now = get_time_ms();
        poll_input(now);
        const ButtonState *bt = g_in.buttons;
        int act = -1;                                   /* picture to open */
        bool do_delete = false, leave = false;
        /* Select / Backspace with pictures marked deletes them (a confirm follows); B, Esc and Start leave the marking. */
        if (select && frame_grid_marked(&g) > 0 && bt[BTN_ID_BACK].pressed) do_delete = true;
        else if (back_pressed()) { if (select) { select = false; frame_grid_clear_marks(&g); dirty = true; } else leave = true; }
        if (bt[BTN_ID_NEXT].pressed || bt[BTN_ID_HOME].pressed) {
            select = !select;
            frame_grid_clear_marks(&g);
            dirty = true;
        }
        /* The grid reads the arrows, Enter (ACTION), PgUp / PgDn, Home / End and the wheel from `kin`: the buttons as polled,
         * plus what text-entry mode takes off the latches (W/A/S/D, Space) given back as the same buttons. */
        InputState kin = g_in;
        kin.buttons[BTN_ID_HOME].pressed = false;      /* Home toggles SELECT above */
        if (bt[BTN_ID_JUMP].pressed || bt[BTN_ID_ACTION].pressed) kin.buttons[BTN_ID_ACTION].pressed = true;
        GamepadKeyEv ke[8];
        int nk = gamepad_take_keys(&g_dev.gp, ke, 8);
        for (int k = 0; k < nk; k++) {
            int id = -1;
            switch (ke[k].code) {
            case KEY_W: id = BTN_ID_UP; break;
            case KEY_S: id = BTN_ID_DOWN; break;
            case KEY_A: id = BTN_ID_LEFT; break;
            case KEY_D: id = BTN_ID_RIGHT; break;
            case KEY_SPACE: if (!ke[k].repeat) kin.buttons[BTN_ID_ACTION].pressed = true; break;
            case KEY_DELETE:
            case KEY_X:
                if (!ke[k].repeat && select && frame_grid_marked(&g) > 0) do_delete = true;
                break;
            default: break;
            }
            if (id >= 0) { if (ke[k].repeat) kin.buttons[id].repeat = true; else kin.buttons[id].pressed = true; }
        }
        /* The bar's buttons: act where the finger lifts, if it also went down on the bar (the grid below takes its own touch). */
        if (g_ts.pressed) bar_down = in_rect(&b_back, g_ts.x, g_ts.y) || in_rect(&b_sel, g_ts.x, g_ts.y) ||
                                     (select && in_rect(&b_del, g_ts.x, g_ts.y));
        if (g_ts.released && bar_down) {
            bar_down = false;
            int tx = g_ts.x, ty = g_ts.y;
            if (in_rect(&b_back, tx, ty)) { if (select) { select = false; frame_grid_clear_marks(&g); } else leave = true; dirty = true; }
            else if (in_rect(&b_sel, tx, ty)) { select = !select; frame_grid_clear_marks(&g); dirty = true; }
            else if (select && frame_grid_marked(&g) > 0 && in_rect(&b_del, tx, ty)) do_delete = true;
        }
        tg_sync(&tg);
        TgEvent ev = tg_input(&tg, bar_down ? NULL : &g_ts, &kin, now);
        if (ev != TG_EV_NONE) dirty = true;
        if (tg.cursor >= 0) {
            if (ev == TG_EV_ACTIVATE) { if (select) frame_grid_toggle(&g, tg.cursor); else act = tg.cursor; }
            else if (ev == TG_EV_TAP && select) frame_grid_toggle(&g, tg.cursor);
        }
        if (leave) break;
        if (do_delete) {
            int n = frame_grid_marked(&g);
            char text[48];
            snprintf(text, sizeof text, "DELETE %d PICTURE%s?", n, n == 1 ? "" : "S");
            StartMenu c;
            start_menu_init(&c, text, "THEY CANNOT BE GOT BACK.", get_time_ms());
            start_menu_add_action(&c, "CANCEL");
            start_menu_add_action(&c, "DELETE");
            gamepad_text_entry(&g_dev.gp, false);
            int pick = menu_run(&c, NULL);
            gamepad_text_entry(&g_dev.gp, true);
            if (pick == 1) {
                int gone = 0;
                for (int i = 0; i < lib.n; i++) if (marks[i] && lib_remove(lib.name[i])) gone++;
                printf("frame: deleted %d of %d marked pictures\n", gone, n);
                lib_free(&lib);
                lib_load(&lib);
                if (lib.n == 0) break;
                frame_grid_resize(&g, lib.n);
                select = false;
            }
            memset(&g_in, 0, sizeof g_in);
            pointer_drain(&g_dev.ptr);
            bar_down = false;
            thumb_cache_flush(&tc);
            dirty = true;
            continue;
        }
        if (act >= 0) {
            int top = tg_top_index(&tg), cur = tg.cursor;
            gamepad_text_entry(&g_dev.gp, false);
            slideshow(interval_s, shuffle, lib.name[act]);
            gamepad_text_entry(&g_dev.gp, true);
            memset(&g_in, 0, sizeof g_in);
            pointer_drain(&g_dev.ptr);
            bar_down = false;
            lib_free(&lib);
            lib_load(&lib);
            if (lib.n == 0) break;
            frame_grid_resize(&g, lib.n);
            select = false;
            thumb_cache_flush(&tc);
            tg_sync(&tg);
            tg_set_view(&tg, top < lib.n ? top : 0, cur);   /* back where it was; clamps the cursor */
            dirty = true;
            continue;
        }
        if (dirty || tg_needs_frames(&tg) || tc.pending) {
            Framebuffer *fb = &g_dev.fb;
            fb_clear(fb, COLOR_BLACK);
            grid_button(&b_back, select ? "CANCEL" : "BACK", false);
            grid_button(&b_sel, "SELECT", select);
            if (select) {
                char t[32];
                snprintf(t, sizeof t, "DELETE (%d)", frame_grid_marked(&g));
                grid_button(&b_del, t, frame_grid_marked(&g) > 0);
            }
            thumb_cache_frame(&tc);
            tg_sync(&tg);
            tg_draw(fb, &tg, "NO PICTURES");
            present();
            dirty = tc.pending;
        }
        bool moved = pointer_paint(&g_dev.ptr, &g_dev.fb);
        usleep(moved ? 8000 : 16000);
    }
    gamepad_text_entry(&g_dev.gp, false);
    free(marks);
    free(tc.ent);
    free(pool);
    lib_free(&lib);
}

/* ── menus ──────────────────────────────────────────────────────────────── */

static int g_iv_idx, g_ord_idx, g_fill_idx, g_saved_iv = -1, g_saved_ord = -1, g_saved_fill = -1;

static void persist_hook(StartMenu *m)
{
    int iv = start_menu_value(m, g_iv_idx), od = start_menu_value(m, g_ord_idx), fl = start_menu_value(m, g_fill_idx);
    if (iv != g_saved_iv || od != g_saved_ord || fl != g_saved_fill) {
        g_saved_iv = iv;
        g_saved_ord = od;
        g_saved_fill = fl;
        config_set_int(&g_cfg, "fill", fl);
        config_set_int(&g_cfg, "interval_s", INTERVAL_S[iv]);
        config_set_int(&g_cfg, "shuffle", od);
        save_conf();
    }
}

static int interval_index(int s)
{
    for (int i = 0; i < N_INTERVALS; i++) if (INTERVAL_S[i] == s) return i;
    return 1;
}

static void empty_library(void)
{
    StartMenu m;
    start_menu_init(&m, "NO PICTURES YET", "IMPORT PICTURES FROM A USB STICK\nOR DOWNLOAD THEM FROM JELLYFIN.", get_time_ms());
    start_menu_add_action(&m, "IMPORT FROM USB");
    start_menu_add_action(&m, "FROM JELLYFIN");
    start_menu_add_action(&m, "BACK");
    int r = menu_run(&m, NULL);
    if (r == 0) import_from_usb();
    else if (r == 1) from_jellyfin();
}

/* DELETE ALL PICTURES: a confirm that shows the count, then every library picture is removed. */
static void delete_all(void)
{
    Lib l;
    lib_load(&l);
    int n = l.n;
    if (n == 0) { lib_free(&l); message_screen("NO PICTURES TO DELETE", ""); return; }
    char text[64];
    snprintf(text, sizeof text, "DELETE ALL %d PICTURES?", n);
    StartMenu c;
    start_menu_init(&c, text, "THEY CANNOT BE GOT BACK.", get_time_ms());
    start_menu_add_action(&c, "CANCEL");
    start_menu_add_action(&c, "DELETE ALL");
    int gone = 0;
    if (menu_run(&c, NULL) == 1) {
        for (int i = 0; i < n; i++) if (lib_remove(l.name[i])) gone++;
        printf("frame: deleted %d of %d pictures\n", gone, n);
    }
    lib_free(&l);
}

/* LIBRARY: the grid of all pictures, the two ways in, and the way to empty it.  Five entries; a StartMenu holds six. */
static void library_menu(int interval_s, bool shuffle)
{
    StartMenu m;
    start_menu_init(&m, "LIBRARY", NULL, get_time_ms());
    int e_view = start_menu_add_action(&m, "VIEW ALL PICTURES");
    int e_imp  = start_menu_add_action(&m, "IMPORT FROM USB");
    int e_jf   = start_menu_add_action(&m, "FROM JELLYFIN");
    int e_del  = start_menu_add_action(&m, "DELETE ALL PICTURES");
    start_menu_add_action(&m, "BACK");
    int r = menu_run(&m, NULL);
    if (r == e_view) library_grid(interval_s, shuffle);
    else if (r == e_imp) import_from_usb();
    else if (r == e_jf) from_jellyfin();
    else if (r == e_del) delete_all();
}

/* --show <file>: the one picture, fitted to the screen, until a tap, Esc, B, Enter or Space.  The library, the
 * saved settings and the slideshow are not touched.  Exit status 1 when the file cannot be decoded. */
static int show_one(const char *path)
{
    Framebuffer *fb = &g_dev.fb;
    uint32_t *px = malloc((size_t)fb->width * fb->height * 4);
    if (!px) return 1;
    memset(px, 0, (size_t)fb->width * fb->height * 4);
    frame_info_t fi;
    if (frame_load_mode(path, px, fb->width, fb->height, fb->width, 0, &fi) != 0) {
        fprintf(stderr, "frame: cannot show %s\n", path);
        free(px);
        return 1;
    }
    memcpy(fb->back_buffer, px, (size_t)fb->width * fb->height * 4);
    present();
    free(px);
    uint32_t t0 = get_time_ms();
    while (g_running) {
        uint32_t now = get_time_ms();
        poll_input(now);
        const ButtonState *bt = g_in.buttons;
        bool key = back_pressed() || bt[BTN_ID_ACTION].pressed || bt[BTN_ID_JUMP].pressed;
        if (key || (g_ts.pressed && now - t0 > 300)) break;      /* the tap that started it is not an exit */
        usleep(FRAME_DELAY_IDLE_US / 2);
    }
    return 0;
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    arca_pick_readable(g_session_buf, sizeof g_session_buf, SESSION_PATH, SESSION_OLD_PATH);
    const char *import_dir = NULL, *show_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--import") == 0 && i + 1 < argc) import_dir = argv[++i];
        else if (strcmp(argv[i], "--session") == 0 && i + 1 < argc) g_session = argv[++i];
        else if (strcmp(argv[i], "--show") == 0 && i + 1 < argc) show_path = argv[++i];
        else if (strcmp(argv[i], "--fb") == 0 && i + 1 < argc) g_fb_dev = argv[++i];
        else if (strcmp(argv[i], "--touch") == 0 && i + 1 < argc) g_touch_dev = argv[++i];
    }
    int lock_fd = acquire_instance_lock("frame");
    if (lock_fd < 0) return 1;
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    hw_init();
    hw_set_backlight(100);
    memset(&g_dev, 0, sizeof g_dev);
    fb_set_bpp(g_fb_dev, 32);
    fb_request_native_mode();           /* Pi: the monitor's own size; no-op on the RW20 */
    if (fb_init(&g_dev.fb, g_fb_dev) < 0) { fprintf(stderr, "frame: cannot open framebuffer %s\n", g_fb_dev); return 1; }
    if (touch_init(&g_dev.touch, g_touch_dev) == 0) {
        touch_set_screen_size(&g_dev.touch, g_dev.fb.width, g_dev.fb.height);
        touch_drain_events(&g_dev.touch);
    }
    gamepad_init(&g_dev.gp);
    pointer_init(&g_dev.ptr);           /* after touch_init: SCREEN_SAFE_* */
    memset(&g_in, 0, sizeof g_in);

    if (show_path) {
        int rc = show_one(show_path);
        hw_leds_off();
        fb_clear(&g_dev.fb, COLOR_BLACK);
        fb_swap(&g_dev.fb);
        gamepad_close(&g_dev.gp);
        touch_close(&g_dev.touch);
        fb_close(&g_dev.fb);
        return rc;
    }

    config_init_path(&g_cfg, CONF_PATH);
    config_load(&g_cfg);
    int iv = interval_index(config_get_int(&g_cfg, "interval_s", 10));
    int od = config_get_int(&g_cfg, "shuffle", 0) ? 1 : 0;
    g_saved_iv = iv;
    g_saved_ord = od;
    int fl = config_get_int(&g_cfg, "fill", 0);
    if (fl < 0 || fl >= FRAME_FILL_N) fl = 0;
    g_saved_fill = fl;

    if (import_dir) {
        const char *d[1] = { import_dir };
        import_dirs(d, 1);
    }

    StartMenu m;
    start_menu_init(&m, "PICTURES", NULL, get_time_ms());
    int e_start = start_menu_add_action(&m, "START SLIDESHOW");
    g_iv_idx    = start_menu_add_choice(&m, "INTERVAL", INTERVAL_NAMES, N_INTERVALS, iv);
    g_ord_idx   = start_menu_add_choice(&m, "ORDER", ORDER_NAMES, 2, od);
    g_fill_idx  = start_menu_add_choice(&m, "FILL", FILL_NAMES, FRAME_FILL_N, fl);
    int e_lib   = start_menu_add_action(&m, "LIBRARY");
    int e_exit  = start_menu_add_action(&m, "EXIT");
    start_menu_select(&m, e_start, get_time_ms());

    while (g_running) {
        int r = menu_run(&m, persist_hook);
        if (r == SM_EXIT || r == e_exit) break;
        if (r == e_start) {
            if (lib_count() == 0) empty_library();
            else { g_fill = start_menu_value(&m, g_fill_idx); slideshow(INTERVAL_S[start_menu_value(&m, g_iv_idx)], start_menu_value(&m, g_ord_idx) == 1, NULL); if (lib_count() == 0) empty_library(); }
        } else if (r == e_lib) {
            g_fill = start_menu_value(&m, g_fill_idx);
            library_menu(INTERVAL_S[start_menu_value(&m, g_iv_idx)], start_menu_value(&m, g_ord_idx) == 1);
        }
        memset(&g_in, 0, sizeof g_in);
        pointer_drain(&g_dev.ptr);
        start_menu_reopen(&m, get_time_ms());
    }

    hw_blank_set_enabled(true);
    hw_leds_off();
    hw_set_backlight(100);
    gamepad_close(&g_dev.gp);
    touch_close(&g_dev.touch);
    fb_close(&g_dev.fb);
    return 0;
}
