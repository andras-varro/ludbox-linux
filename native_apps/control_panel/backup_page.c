/* backup_page.c — control_panel's Backup page: export the unit's settings and
 * scores to a USB stick, and import them back, choosing WHICH in the UI.
 *
 * Exposed only as cp_backup_page (cp_page.h).  What is state is not decided
 * here: /usr/sbin/arca-backup reads the item files in /opt/arca/backup.d and
 * this page lists what `arca-backup items` prints as a marked list_view (the
 * first Control Panel user of common/list_view).  Secret items start unmarked and ticking one asks for the root password (pin_gate_admin_check_keep, once per visit: the export and import reuse that password), and so
 * do default=no items (the pictures library) in the export view.
 *   HOME      the unit's items; EXPORT TO USB, IMPORT FROM USB
 *   ARCHIVES  the stick's archives, newest first; a tap opens one
 *   IMPORT    that archive's items (secret ones, and unit-bound ones from
 *             another unit, start unmarked, with a warning); IMPORT SELECTED
 *   DONE      "IMPORTED n ITEMS"; REBOOT NOW only if the engine said so
 * Large items (files=yes: games, pictures) go to the stick as plain files, not into the archive; a file the
 * engine could not copy (a name FAT refuses, a link) is counted in the status line.
 * IMPORT also carries a SELECT ALL / SELECT NONE strip under its list (one list row less).
 *
 * The stick is found the way file_manager does: `arca-storage mount`, parsed by
 * fm_parse_storage_line().  file_manager asks once per visit (and on RESCAN);
 * this page also watches /dev once a second on HOME (usb_disk_sig) and mounts again
 * only when a disk node appears; a vanished one just clears the stick.  Backups
 * live in <mount>/ludbox-backup.  Every
 * program runs through cp_exec() (no shell, argv built from ids that passed
 * bk_name_ok()).  A slow run is queued: the status line ("EXPORTING...") is
 * painted first, the run happens on the next input() call (the first load of
 * the items too).  Keyboard and pad
 * reach every visible row and button through focusables(); a row tap toggles
 * its mark (ARCHIVES: opens it).  Ids the importing unit does not know are left
 * out of the list and counted in a note.  The line parsing is backup_parse.c
 * (host test tests/backup_parse_test.c).
 */
#define _LARGEFILE64_SOURCE   /* O_LARGEFILE, see sys_fetch_ids */
#include "cp_page.h"
#include "cp_ui.h"
#include "cp_exec.h"
#include "../common/priv_client.h"
#include "backup_parse.h"
#include "../common/common.h"
#include "../common/list_view.h"
#include "../common/usb_watch.h"
#include "../common/usb_roots.h"
#include "../common/pin_gate.h"
#include "users_logic.h"
#include "../file_manager/fm_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

#define ENGINE        "/usr/sbin/arca-backup"
#define STORAGE       "/usr/sbin/arca-storage"
#define BACKUP_SUBDIR "ludbox-backup"
#define MAX_ITEMS     48
#define MAX_ARCH      32
#define OUT_BYTES     16384

typedef enum { V_HOME, V_ARCHIVES, V_IMPORT, V_DONE } View;
typedef enum { OP_NONE, OP_FIND, OP_STICK, OP_EXPORT, OP_ARCHIVES, OP_CONTENTS, OP_IMPORT } Op;

/* ── State ──────────────────────────────────────────────────────────────── */

static View   view;
static Op     pending;
static CpProc  items_proc;            /* the running "arca-backup items": the listing takes seconds on a slow unit, so it never blocks the page */
static char   items_buf[OUT_BYTES];
static bool   loading;                /* items_proc is running */
static bool   have_engine;

static BkItem home_items[MAX_ITEMS];  static int n_home;
static BkItem imp_items[MAX_ITEMS];   static int n_imp;
static int    n_skipped;              /* ids in the archive this unit does not know */
static char   arch[MAX_ARCH][BK_FILE_MAX];  static int n_arch;
static int    arch_sel;
static char   my_host[BK_HOST_MAX];
static char   imp_host[BK_HOST_MAX], imp_ver[BK_HOST_MAX], imp_date[BK_HOST_MAX];
static bool   imp_foreign;
static bool   imp_reboot_wanted;      /* the engine's "done reboot=" */
static int    done_n;
static int    sys_skipped_n;            /* system ids an import left unwritten */
static char   sys_why[48];              /* short text of the last helper refusal */

static bool   stick_ok;
static char   stick_mp[128];
static char   stick_note[64];         /* shown when there is no stick */
static unsigned stick_sig;            /* usb_disk_sig() when the stick was last looked for */
static uint32_t next_poll_ms;         /* HOME: when to look at /dev again */

static char   out_buf[OUT_BYTES];

static ListView lv;
static bool     lv_ready;
static char     detail_buf[8][24];
static int      row_i;

static Button btn_a, btn_b, btn_sel;
static bool   btn_b_shown;
static int    hdr_y, info_y, list_y, btn_y, list_full_h;
static UiRect list_rect;
static bool   prev_touch;

#define ROW_H      30
#define BTN_H      44
#define INFO_PITCH 18
#define SEL_H      36   /* the SELECT ALL strip under the IMPORT list */

/* Ticking a secret item asks for the root password (bk_tick_auth): once per visit, forgotten on leave.  The
 * tap only queues it (auth_row, or AUTH_ALL for SELECT ALL); the ask is a full-screen run (run_fullscreen). */
#define AUTH_ALL (-2)
static bool root_authed;
static char root_frame[72];          /* the proven password as a helper frame, for the system part; wiped by root_forget */
static void root_forget(void) { root_authed = false; explicit_bzero(root_frame, sizeof root_frame); }
static int  auth_row = -1;

/* ── The list source ────────────────────────────────────────────────────── */

static const BkItem *cur_items(int *n) {
    if (view == V_IMPORT) { *n = n_imp; return imp_items; }
    *n = n_home;
    return home_items;
}

static int src_count(void *ctx) {
    (void)ctx;
    if (view == V_ARCHIVES) return n_arch;
    if (view == V_DONE) return 0;
    int n;
    cur_items(&n);
    return n;
}

static void src_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    int slot = row_i++ & 7;
    if (view == V_ARCHIVES) {
        if (i >= 0 && i < n_arch) { out->title = arch[i]; out->glyph = LV_GLYPH_FILE; }
        return;
    }
    int n;
    const BkItem *it = cur_items(&n);
    if (i < 0 || i >= n) return;
    /* Marked = list_view's bar and yellow text; the cursor is its own blue row
     * with an edge, so the name carries no prefix.  BLANK: no placeholder box. */
    out->title = it[i].name;
    out->glyph = LV_GLYPH_BLANK;
    snprintf(detail_buf[slot], sizeof detail_buf[slot], "%s%s%s",
             it[i].secret ? "SECRET " : "", it[i].unit ? "UNIT " : "",
             it[i].reboot ? "REBOOT" : "");
    out->detail = detail_buf[slot];
}

/* New data behind the list: counts re-read, cursor/scroll/marks cleared; then
 * the marks every item starts with (foreign = the archive is from another unit). */
static void list_reload(bool foreign) {
    if (!lv_ready) return;
    lv_reset(&lv);
    if (view == V_HOME || view == V_IMPORT) {
        int n;
        const BkItem *it = cur_items(&n);
        for (int i = 0; i < n; i++)
            if (bk_start_marked(&it[i], foreign, view == V_HOME)) lv_mark_set(&lv, i, true);
    }
}

/* ── Engine and stick ───────────────────────────────────────────────────── */

/* Calls fn for each line of buf (which it cuts up). */
static void each_line(char *buf, void (*fn)(const char *line)) {
    for (char *l = buf; l && *l; ) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = '\0';
        fn(l);
        l = nl ? nl + 1 : NULL;
    }
}

/* Runs the engine (argv[0] = ENGINE, NULL-ended); stdout into out_buf.  0 on
 * success; otherwise why holds the failure text, upper case. */
static int run_engine(char *const argv[], char *why, size_t why_n) {
    char err[256];
    out_buf[0] = err[0] = '\0';
    int rc = cp_exec(argv, NULL, out_buf, sizeof out_buf, err, sizeof err);
    if (rc == 0) return 0;
    if (!bk_last_error(out_buf, why, why_n) && !bk_last_error(err, why, why_n))
        snprintf(why, why_n, rc == 127 ? "NO ENGINE" : "ENGINE FAILED");
    for (char *p = why; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    return rc > 0 ? rc : 1;
}

static void line_item_home(const char *l) {
    char id[BK_ID_MAX], nt[BK_NOTE_MAX];
    if (n_home < MAX_ITEMS && bk_parse_item(l, &home_items[n_home])) n_home++;
    else if (bk_parse_note(l, id, sizeof id, nt, sizeof nt))   /* the line after its item */
        for (int i = 0; i < n_home; i++)
            if (!strcmp(home_items[i].id, id)) snprintf(home_items[i].note, sizeof home_items[i].note, "%s", nt);
}


/* The item listing runs in a child (it takes seconds on a slow unit: the engine forks several
 * processes per item), polled from backup_input(), so the page draws and BACK answers at once. */
static int start_items(void) {
    n_home = 0;
    have_engine = access(ENGINE, X_OK) == 0;
    if (!have_engine) return -1;
    char *const argv[] = { (char *)ENGINE, "items", NULL };
    return cp_proc_start(&items_proc, argv, items_buf, sizeof items_buf);
}

/* items_proc ended with rc: parse it, or say why not. */
static void finish_items(int rc) {
    loading = false;
    if (rc == 0) {
        each_line(items_buf, line_item_home);
        return;
    }
    char why[64];
    if (!bk_last_error(items_buf, why, sizeof why))
        snprintf(why, sizeof why, rc == 127 ? "NO ENGINE" : "ENGINE FAILED");
    for (char *p = why; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
    cp_status(why, false);
}

/* Mounts (if needed) and finds the first stick: stick_ok / stick_mp / stick_note. */
static void find_stick(void) {
    stick_sig = usb_disk_sig();
    stick_ok = false;
    stick_mp[0] = '\0';
    snprintf(stick_note, sizeof stick_note, "NO USB STICK");
    if (access(STORAGE, X_OK) != 0) {
        snprintf(stick_note, sizeof stick_note, "NO USB SUPPORT ON THIS SYSTEM");
        return;
    }
    UsbRoot ur[USB_ROOTS_MAX];
    bool helper;
    out_buf[0] = '\0';
    int nu = usb_roots_scan(ur, USB_ROOTS_MAX, out_buf, sizeof out_buf, &helper);
    if (!helper) return;
    if (nu > 0) {                                      /* the first stick, from /proc/mounts: the same list every app shows */
        snprintf(stick_mp, sizeof stick_mp, "%s", ur[0].path);
        stick_ok = true;
    }
    for (char *l = out_buf; l && *l; ) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = '\0';
        FmStLine s = fm_parse_storage_line(l);
        if (!stick_ok && (s.kind == FM_ST_MOUNTED || s.kind == FM_ST_ALREADY)) {
            snprintf(stick_mp, sizeof stick_mp, "%s", s.mp);
            stick_ok = true;
        } else if (!stick_ok && s.kind == FM_ST_UNSUPPORTED) {
            snprintf(stick_note, sizeof stick_note, "STICK NOT SUPPORTED: USE FAT32");
        } else if (!stick_ok && s.kind == FM_ST_FAILED) {
            snprintf(stick_note, sizeof stick_note, "STICK CANNOT BE READ");
        }
        l = nl ? nl + 1 : NULL;
    }
}

static void backup_dir(char *out, size_t n) {
    snprintf(out, n, "%s/%s", stick_mp, BACKUP_SUBDIR);
}

/* ── Buttons and views ──────────────────────────────────────────────────── */

static void set_buttons(const char *a, uint32_t ca, const char *b, uint32_t cb) {
    btn_b_shown = b != NULL;
    int w = btn_b_shown ? (CONTENT_WIDTH - 8) / 2 : CONTENT_WIDTH;
    button_init_full(&btn_a, CONTENT_LEFT, btn_y, w, BTN_H, a, ca, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    if (b) button_init_full(&btn_b, CONTENT_RIGHT - w, btn_y, w, BTN_H, b, cb, COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
}

/* The list's rect, the scroll buttons and (IMPORT only) the SELECT ALL strip, from list_y and
 * list_full_h.  IMPORT gives the strip its height and one list row less; every other view keeps the
 * full height.  lv.rect and list_rect move together: the first sets the rows drawn, the second is
 * the hit-test. */
static void apply_list_geometry(void) {
    int list_h = list_full_h - (view == V_IMPORT ? SEL_H + 4 : 0);
    list_rect = (UiRect){ CONTENT_LEFT, list_y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), list_h };
    if (lv_ready) lv.rect = list_rect;
    button_init_full(&btn_sel, CONTENT_LEFT, list_y + list_h + 4, CONTENT_WIDTH, SEL_H,
                     lv_ready && lv.count > 0 && lv_mark_count(&lv) == lv.count ? "SELECT NONE" : "SELECT ALL",
                     RGB(60, 60, 90), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
}

/* SELECT ALL / SELECT NONE: every row in scope marked -> clear them all, else mark the rest.  The scope is
 * every row once the root password was given this visit (secrets), else the rows that are not secret.  A row
 * the unit does not know never reached the list (do_contents counts it in n_skipped), so nothing here can
 * mark one. */
static bool row_secret(int i) {
    int n;
    const BkItem *it = cur_items(&n);
    return i < n && it[i].secret;
}

static void select_all_toggle(void) {
    bool all = lv.count > 0;
    for (int i = 0; i < lv.count; i++)
        if ((root_authed || !row_secret(i)) && !lv_is_marked(&lv, i)) all = false;
    for (int i = 0; i < lv.count; i++) {
        if (all) lv_mark_set(&lv, i, false);
        else if (root_authed || !row_secret(i)) lv_mark_set(&lv, i, true);
    }
}

/* Would SELECT ALL mark a secret row the root password has not yet been given for? */
static bool select_all_needs_auth(void) {
    if (root_authed) return false;
    bool all = lv.count > 0;
    for (int i = 0; i < lv.count; i++)
        if (!row_secret(i) && !lv_is_marked(&lv, i)) all = false;
    if (all) return false;                      /* this tap clears, it never asks */
    for (int i = 0; i < lv.count; i++)
        if (row_secret(i) && !lv_is_marked(&lv, i)) return true;
    return false;
}

static void apply_view_buttons(void) {
    apply_list_geometry();   /* also refreshes the SELECT ALL / SELECT NONE label */
    const uint32_t green = RGB(0, 110, 60), grey = RGB(80, 80, 80);
    switch (view) {
    case V_HOME:     set_buttons("EXPORT TO USB", green, "IMPORT FROM USB", RGB(0, 90, 150)); break;
    case V_ARCHIVES: set_buttons("CANCEL", grey, NULL, 0); break;
    case V_IMPORT:   set_buttons("IMPORT SELECTED", green, "CANCEL", grey); break;
    case V_DONE:
        if (imp_reboot_wanted) set_buttons("REBOOT NOW", RGB(170, 90, 0), "DONE", grey);
        else                   set_buttons("DONE", grey, NULL, 0);
        break;
    }
    if (view == V_HOME) {
        btn_a.disabled = !have_engine || n_home == 0;
        btn_b.disabled = !have_engine;
    } else if (view == V_IMPORT) {
        btn_a.disabled = lv_ready && lv_mark_count(&lv) == 0;
    }
}

static void go_view(View v) {
    view = v;
    apply_list_geometry();
    list_reload(v == V_IMPORT ? imp_foreign : false);
    apply_view_buttons();
}

/* ── Page contract ──────────────────────────────────────────────────────── */

static void backup_load(const Config *cfg) {
    (void)cfg;
    if (gethostname(my_host, sizeof my_host) == 0) my_host[sizeof my_host - 1] = '\0';
    else my_host[0] = '\0';
}

static void backup_layout(void) {
    /* The marks survive a re-layout (the logical screen changed size). */
    bool keep[MAX_ITEMS] = { false };
    int nk = 0;
    if (lv_ready) {
        nk = lv.count < MAX_ITEMS ? lv.count : MAX_ITEMS;
        for (int i = 0; i < nk; i++) keep[i] = lv_is_marked(&lv, i);
        lv_free(&lv);
    }
    int y = CONTENT_Y + CONTENT_TOP_GAP;
    hdr_y = y;   y += 26;
    info_y = y;  y += 3 * INFO_PITCH + 4;
    list_y = y;
    btn_y = SCREEN_SAFE_BOTTOM - BTN_H - 2;
    list_full_h = btn_y - 6 - list_y;
    lv_ready = false;        /* lv was just freed: geometry must not touch it */
    apply_list_geometry();   /* list_rect for this view; lv_init below takes it */
    lv_init(&lv, (LvSource){ src_count, src_row, NULL }, list_rect, ROW_H);
    lv.jump_activates = true;   /* pad A activates a row, like X / Enter */
    lv.page_arrows = true;
    lv.active = true;
    lv_ready = true;
    if (nk > 0) {
        lv_reset(&lv);
        for (int i = 0; i < lv.count && i < nk; i++)
            if (keep[i]) lv_mark_set(&lv, i, true);
    } else {
        list_reload(view == V_IMPORT ? imp_foreign : false);
    }

    apply_view_buttons();

    /* ⚠️ THE RECEIPT: everything hangs off CONTENT_Y, which comes from a
     * per-unit touch inset, so what lies below the touchable edge looks fine in
     * a screenshot and is dead to a finger. */
    {
        int bottom = btn_y + BTN_H - CONTENT_Y;
        int imp_rows = lv_vis_rows(list_full_h - SEL_H - 4, ROW_H);   /* IMPORT: the SELECT ALL strip costs rows */
        const char *verdict = bottom > CONTENT_H ? "⚠ PAST CONTENT BOTTOM"
                            : lv_visible_rows(&lv) < 3 || imp_rows < 3 ? "⚠ LIST UNDER 3 ROWS"
                            : "fits";
        printf("control_panel: backup stack %s — bottom +%d of CONTENT_H %d, list %dx%d = %d rows (import %d) "
               "(safe %dx%d, %s)\n", verdict, bottom, CONTENT_H, list_rect.w, list_rect.h,
               lv_visible_rows(&lv), imp_rows, SCREEN_SAFE_WIDTH, SCREEN_SAFE_HEIGHT,
               CONTENT_WIDTH < 600 ? "portrait" : "landscape");
    }
}

static void backup_enter(void) {
    /* The item listing runs in a child (polled by input()); the stick is looked for on the
     * frame after it ends, behind a "READING USB..." frame.  BACK answers throughout. */
    cp_proc_cancel(&items_proc);
    loading = false;
    root_forget();
    auth_row = -1;
    go_view(V_HOME);
    prev_touch = false;
    if (start_items() == 0) {
        loading = true;
        cp_status("READING...", true);
    } else {
        pending = OP_FIND;               /* no engine: only the stick */
        cp_status("READING USB...", true);
    }
}

static void backup_leave(void) {
    cp_proc_cancel(&items_proc);
    loading = false;
    root_forget();
    auth_row = -1;
    pending = OP_NONE;
    view = V_HOME;
}

static bool backup_busy(void) { return pending != OP_NONE || loading; }

/* ── Draw ───────────────────────────────────────────────────────────────── */

static void info_line(Framebuffer *fb, int row, const char *text, uint32_t color) {
    char t[96];
    fit_value(text, CONTENT_LEFT, 2, t, sizeof t);
    fb_draw_text(fb, CONTENT_LEFT, info_y + row * INFO_PITCH, t, color, 2);
}

static void backup_draw(Framebuffer *fb) {
    char s[128];
    switch (view) {
    case V_HOME:
        draw_section_header(fb, hdr_y, "BACK UP THIS UNIT");
        if (loading) {
            info_line(fb, 0, "READING...", COLOR_LABEL);
            break;
        }
        if (!have_engine) info_line(fb, 0, "NO BACKUP SUPPORT ON THIS SYSTEM", COLOR_YELLOW);
        else if (n_home == 0) info_line(fb, 0, "NOTHING TO BACK UP", COLOR_YELLOW);
        else {
            snprintf(s, sizeof s, "%d OF %d MARKED", lv_mark_count(&lv), n_home);
            info_line(fb, 0, s, COLOR_WHITE);
        }
        if (stick_ok) {
            snprintf(s, sizeof s, "STICK: %s", fm_base(stick_mp));
            info_line(fb, 1, s, COLOR_GREEN);
        } else {
            info_line(fb, 1, stick_note, COLOR_YELLOW);
        }
        info_line(fb, 2, "SECRET ITEMS NEED ADMIN PASSWORD", COLOR_LABEL);
        break;
    case V_ARCHIVES:
        draw_section_header(fb, hdr_y, "CHOOSE A BACKUP");
        snprintf(s, sizeof s, "%d BACKUP%s ON THE STICK", n_arch, n_arch == 1 ? "" : "S");
        info_line(fb, 0, s, COLOR_WHITE);
        info_line(fb, 1, "TAP ONE TO SEE WHAT IT HOLDS", COLOR_LABEL);
        break;
    case V_IMPORT:
        draw_section_header(fb, hdr_y, "CHOOSE WHAT TO IMPORT");
        snprintf(s, sizeof s, "FROM %s  %s", imp_host, imp_date);
        info_line(fb, 0, s, COLOR_WHITE);
        snprintf(s, sizeof s, "%d OF %d MARKED", lv_mark_count(&lv), n_imp);
        info_line(fb, 1, s, COLOR_WHITE);
        if (imp_foreign) {
            info_line(fb, 2, "OTHER UNIT: UNIT ITEMS UNMARKED", COLOR_YELLOW);
        } else if (n_skipped) {
            snprintf(s, sizeof s, "%d UNKNOWN ITEM%s LEFT OUT", n_skipped, n_skipped == 1 ? "" : "S");
            info_line(fb, 2, s, COLOR_YELLOW);
        }
        break;
    case V_DONE:
        draw_section_header(fb, hdr_y, "IMPORT DONE");
        if (sys_skipped_n > 0) {   /* a failed system part must not read as success */
            snprintf(s, sizeof s, "SYSTEM PART NOT IMPORTED");
            text_draw_centered(fb, (CONTENT_LEFT + CONTENT_RIGHT) / 2, list_y + 30, s, COLOR_RED, 3);
            snprintf(s, sizeof s, "%d ITEM%s SKIPPED: %.28s", sys_skipped_n, sys_skipped_n == 1 ? "" : "S", sys_why[0] ? sys_why : "NO ACCESS");
            text_draw_centered(fb, (CONTENT_LEFT + CONTENT_RIGHT) / 2, list_y + 60, s, COLOR_YELLOW, 2);
        } else {
            snprintf(s, sizeof s, "IMPORTED %d ITEM%s", done_n, done_n == 1 ? "" : "S");
            text_draw_centered(fb, (CONTENT_LEFT + CONTENT_RIGHT) / 2, list_y + 30, s, COLOR_GREEN, 3);
        }
        if (imp_reboot_wanted)
            text_draw_centered(fb, (CONTENT_LEFT + CONTENT_RIGHT) / 2, list_y + 80,
                               "SOME TAKE EFFECT AFTER A REBOOT", COLOR_YELLOW, 2);
        break;
    }
    if (view != V_DONE) {
        lv_sync(&lv);
        lv_draw(fb, &lv, loading ? "READING..."
                       : view == V_ARCHIVES ? "NO BACKUPS ON THE STICK"
                       : have_engine ? "NOTHING TO LIST" : "NO BACKUP SUPPORT");
    }
    if (view == V_IMPORT) button_draw(fb, &btn_sel);
    button_draw(fb, &btn_a);
    if (btn_b_shown) button_draw(fb, &btn_b);
}

/* ── Operations (run from input(), after the status was painted) ────────── */

static void line_archive(const char *l) {
    if (n_arch < MAX_ARCH && bk_parse_archive(l, arch[n_arch], sizeof arch[n_arch])) n_arch++;
}

/* One pass over `contents`: the info line, the items this unit knows, a count
 * of the ids it does not. */
static void line_contents(const char *l) {
    char h[BK_HOST_MAX], v[BK_HOST_MAX], d[BK_HOST_MAX], id[BK_ID_MAX];
    if (bk_parse_info(l, h, sizeof h, v, sizeof v, d, sizeof d)) {
        snprintf(imp_host, sizeof imp_host, "%s", h);
        snprintf(imp_ver, sizeof imp_ver, "%s", v);
        snprintf(imp_date, sizeof imp_date, "%s", d);
    } else if (bk_parse_unknown(l, id, sizeof id)) {
        n_skipped++;
    } else if (n_imp < MAX_ITEMS && bk_parse_item(l, &imp_items[n_imp])) {
        n_imp++;
    }
}

/* The system tars an import handed back ("systemtar <file> <id>..."), and how many system ids stayed unwritten. */
typedef struct { char file[256]; char ids[BK_SYS_IDS][BK_ID_MAX]; int n; } SysTar;
static SysTar tars[MAX_ITEMS];
static int    n_tars;
static int imported_seen;
static int files_skipped;   /* from the engine's "files" line: plain files it could not copy */
static void line_imported(const char *l) {
    char id[BK_ID_MAX];
    bool rb;
    int copied;
    if (bk_parse_imported(l, id, sizeof id)) imported_seen++;
    else if (bk_parse_done(l, &rb)) imp_reboot_wanted = rb;
    else if (n_tars < MAX_ITEMS && (tars[n_tars].n = bk_parse_systemtar(l, tars[n_tars].file, sizeof tars[n_tars].file,
                                                                        tars[n_tars].ids)) > 0) n_tars++;
    else if ((copied = bk_parse_system_skipped(l)) > 0) sys_skipped_n += copied;
    else bk_parse_files(l, &copied, &files_skipped);
}

/* argv = engine, verb, [opt, optdir,] target, then the marked ids of it[]; returns the id count. */
static int marked_argv(char *argv[], int cap, const char *verb, const char *opt, const char *optdir,
                       const char *target, const BkItem *it) {
    int k = 0;
    argv[k++] = (char *)ENGINE;
    argv[k++] = (char *)verb;
    if (opt) { argv[k++] = (char *)opt; argv[k++] = (char *)optdir; }
    int first = k + 1;
    argv[k++] = (char *)target;
    for (int i = lv_marked_next(&lv, 0); i >= 0 && k < cap - 1; i = lv_marked_next(&lv, i + 1))
        if (bk_name_ok(it[i].id)) argv[k++] = (char *)it[i].id;
    argv[k] = NULL;
    return k - first;
}

/* ── The system part, through the privilege helper ──────────────────────── */

/* The engine cannot give the helper the admin password, so the page carries the system part: tars in a
 * private folder (0700, under the user's home, removed afterwards), at most BK_SYS_IDS items per helper call. */
#define ARGV_MAX (MAX_ITEMS + 8)

static char sys_dir[192];

static void sys_why_set(PrivState s) {
    snprintf(sys_why, sizeof sys_why, "%s", priv_state_text(s));
}

static bool sys_dir_make(void) {
    const char *home = getenv("HOME");
    if (!home || !*home) return false;
    snprintf(sys_dir, sizeof sys_dir, "%s/.ludbox-bk-XXXXXX", home);
    if (!mkdtemp(sys_dir)) { sys_dir[0] = '\0'; return false; }
    return true;
}

static void sys_dir_remove(void) {
    if (!sys_dir[0]) return;
    DIR *d = opendir(sys_dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char p[sizeof sys_dir + 300];
            snprintf(p, sizeof p, "%s/%s", sys_dir, e->d_name);
            unlink(p);
        }
        closedir(d);
    }
    rmdir(sys_dir);
    sys_dir[0] = '\0';
}

static char sys_ids[MAX_ITEMS][BK_ID_MAX];
static int  n_sys_ids;
static char sysf_ids[MAX_ITEMS][BK_ID_MAX];   /* files=yes items: their part is copied beside the archive */
static int  n_sysf_ids;
static void line_system(const char *l) {
    char id[BK_ID_MAX];
    if (!bk_parse_system(l, id, sizeof id)) return;
    if (bk_parse_system_files(l)) { if (n_sysf_ids < MAX_ITEMS) strcpy(sysf_ids[n_sysf_ids++], id); }
    else if (n_sys_ids < MAX_ITEMS) strcpy(sys_ids[n_sys_ids++], id);
}

/* Runs `verb <ids>` (backup-system / restore-system) through the helper with in/out the given files. */
static PrivState helper_chunk(const char *verb, char ids[][BK_ID_MAX], int n, int in_fd, int out_fd) {
    const char *argv[BK_SYS_IDS + 2];
    int k = 0;
    argv[k++] = verb;
    for (int i = 0; i < n && k < BK_SYS_IDS + 1; i++) argv[k++] = ids[i];
    argv[k] = NULL;
    return cp_priv_fds(argv, in_fd, out_fd, root_frame);
}

/* Fetches the system part of the n ids into sys_dir/<prefix>N.tar ("sys-" for the archive, "sys-f" for files=yes items).
 * true = every chunk came; false = refused or failed (sys_why says why), the folder may hold partial files. */
static bool sys_fetch_ids(char ids[][BK_ID_MAX], int total, const char *prefix) {
    int chunk = 0;
    for (int i = 0; i < total; i += BK_SYS_IDS, chunk++) {
        int n = total - i < BK_SYS_IDS ? total - i : BK_SYS_IDS;
        char path[sizeof sys_dir + 32];
        snprintf(path, sizeof path, "%s/%s%d.tar", sys_dir, prefix, chunk);
        /* O_LARGEFILE: this is a 32-bit build without _FILE_OFFSET_BITS, and the helper inherits this open file
         * description: without the flag its write fails with EFBIG at 2 GiB (a Wine bottles stream is ~3 GB). */
        int fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_LARGEFILE, 0600);
        if (fd < 0) { snprintf(sys_why, sizeof sys_why, "NO TEMP SPACE"); return false; }
        PrivState s = helper_chunk("backup-system", &ids[i], n, -1, fd);
        close(fd);
        if (s != PRIV_OK) { sys_why_set(s); return false; }
    }
    return true;
}

static bool sys_fetch(void) {
    return sys_fetch_ids(sys_ids, n_sys_ids, "sys-") && sys_fetch_ids(sysf_ids, n_sysf_ids, "sys-f");
}

static void fail_status(const char *what, const char *why) {
    char msg[64];
    snprintf(msg, sizeof msg, "%s: %.*s", what, (int)(sizeof msg - strlen(what) - 3), why);
    cp_status_keep(msg, false);
}

static char exported_path[160];
static void line_exported(const char *l) {
    int copied;
    if (!strncmp(l, "exported ", 9)) snprintf(exported_path, sizeof exported_path, "%s", l + 9);
    else bk_parse_files(l, &copied, &files_skipped);
}

static void do_export(void) {
    find_stick();
    if (!stick_ok) { cp_status_keep(stick_note, false); return; }
    char dir[200], why[64];
    char *argv[ARGV_MAX], *iargv[ARGV_MAX];
    backup_dir(dir, sizeof dir);
    if (marked_argv(argv, ARGV_MAX, "export", NULL, NULL, dir, home_items) == 0) {
        cp_status_keep("NOTHING MARKED", false);
        return;
    }
    /* Which marked items have a system part?  Fetch it through the helper first; if that is refused the
     * export still happens without it. */
    bool sys_skipped = false;
    n_sys_ids = 0;
    n_sysf_ids = 0;
    sys_why[0] = '\0';
    iargv[0] = (char *)ENGINE;
    iargv[1] = (char *)"export-system-ids";
    int ni = 2;
    for (int k = 3; argv[k]; k++) iargv[ni++] = argv[k];
    iargv[ni] = NULL;
    if (run_engine(iargv, why, sizeof why) == 0) each_line(out_buf, line_system);
    if (n_sys_ids + n_sysf_ids > 0) {
        if (sys_dir_make() && sys_fetch()) {
            marked_argv(argv, ARGV_MAX, "export", "--system-tars", sys_dir, dir, home_items);
        } else {
            if (!sys_why[0]) snprintf(sys_why, sizeof sys_why, "NO TEMP FOLDER");
            sys_skipped = true;
        }
    }
    int rc = run_engine(argv, why, sizeof why);
    sys_dir_remove();
    if (rc != 0) { fail_status("EXPORT FAILED", why); return; }
    exported_path[0] = '\0';
    files_skipped = 0;
    each_line(out_buf, line_exported);
    if (!exported_path[0]) { cp_status_keep("EXPORT GAVE NO FILE NAME", false); return; }
    char msg[64];
    if (sys_skipped)
        snprintf(msg, sizeof msg, "EXPORTED, SYSTEM ITEMS SKIPPED: %.24s", sys_why);
    else if (files_skipped > 0)
        snprintf(msg, sizeof msg, "EXPORTED, BUT %d FILE%s NOT COPIED", files_skipped,
                 files_skipped == 1 ? " WAS" : "S WERE");
    else
        snprintf(msg, sizeof msg, "EXPORTED %.52s", fm_base(exported_path));
    cp_status_keep(msg, files_skipped == 0 && !sys_skipped);
}

static void do_archives(void) {
    find_stick();
    if (!stick_ok) { cp_status(stick_note, false); return; }
    char dir[200], why[64];
    backup_dir(dir, sizeof dir);
    char *const argv[] = { (char *)ENGINE, "archives", dir, NULL };
    n_arch = 0;
    if (run_engine(argv, why, sizeof why) != 0) { fail_status("CANNOT LIST", why); return; }
    each_line(out_buf, line_archive);
    go_view(V_ARCHIVES);
    cp_status(n_arch ? "CHOOSE A BACKUP" : "NO BACKUPS ON THE STICK", n_arch > 0);
}

static void do_contents(void) {
    char dir[200], path[320], why[64];
    backup_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, arch[arch_sel]);
    char *const argv[] = { (char *)ENGINE, "contents", path, NULL };
    if (run_engine(argv, why, sizeof why) != 0) { fail_status("CANNOT READ IT", why); return; }
    n_imp = 0;
    n_skipped = 0;
    imp_host[0] = imp_ver[0] = imp_date[0] = '\0';
    each_line(out_buf, line_contents);
    imp_foreign = imp_host[0] && my_host[0] && strcmp(imp_host, my_host) != 0;
    if (n_imp == 0) { cp_status("NOTHING IN IT THIS UNIT KNOWS", false); return; }
    go_view(V_IMPORT);
    cp_status(imp_foreign ? "FROM ANOTHER UNIT" : "CHOOSE WHAT TO IMPORT", !imp_foreign);
}

static void do_import(void) {
    char dir[200], path[320], why[64];
    char *argv[ARGV_MAX];
    backup_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, arch[arch_sel]);
    bool have_dir = sys_dir_make();
    if (marked_argv(argv, ARGV_MAX, "import", have_dir ? "--system-out" : NULL, sys_dir, path, imp_items) == 0) {
        sys_dir_remove();
        cp_status_keep("NOTHING MARKED", false);
        return;
    }
    imported_seen = 0;
    files_skipped = 0;
    imp_reboot_wanted = false;
    n_tars = 0;
    sys_skipped_n = 0;
    sys_why[0] = '\0';
    if (!have_dir) snprintf(sys_why, sizeof sys_why, "NO TEMP FOLDER");
    if (run_engine(argv, why, sizeof why) != 0) { sys_dir_remove(); fail_status("IMPORT FAILED", why); return; }
    each_line(out_buf, line_imported);
    /* The user part is written; each system tar goes to the helper (which asks for the admin password only if the tick did not already prove it
     * and keeps nothing).  After a refusal the rest are not tried. */
    size_t dl = strlen(sys_dir);
    bool stop = false;
    for (int t = 0; t < n_tars; t++) {
        if (stop) { sys_skipped_n += tars[t].n; continue; }
        int fd = -1;
        if (dl && !strncmp(tars[t].file, sys_dir, dl) && tars[t].file[dl] == '/')
            fd = open(tars[t].file, O_RDONLY | O_LARGEFILE);   /* the helper reads past 2 GiB (a bottle tar) */
        if (fd < 0) { snprintf(sys_why, sizeof sys_why, "NO TEMP FILE"); sys_skipped_n += tars[t].n; continue; }
        PrivState s = helper_chunk("restore-system", tars[t].ids, tars[t].n, fd, -1);
        close(fd);
        if (s != PRIV_OK) { sys_why_set(s); sys_skipped_n += tars[t].n; stop = true; }
    }
    sys_dir_remove();
    done_n = imported_seen;
    char msg[64];
    if (sys_skipped_n > 0)
        snprintf(msg, sizeof msg, "IMPORTED %d, SYSTEM SKIPPED: %.28s", done_n, sys_why[0] ? sys_why : "NO ACCESS");
    else if (files_skipped > 0)
        snprintf(msg, sizeof msg, "IMPORTED %d ITEM%s, %d FILE%s NOT COPIED", done_n,
                 done_n == 1 ? "" : "S", files_skipped, files_skipped == 1 ? "" : "S");
    else
        snprintf(msg, sizeof msg, "IMPORTED %d ITEM%s", done_n, done_n == 1 ? "" : "S");
    go_view(V_DONE);
    cp_status_keep(msg, sys_skipped_n == 0);
}

static void run_pending(void) {
    Op op = pending;
    pending = OP_NONE;
    switch (op) {
    case OP_FIND:
        find_stick();
        go_view(V_HOME);
        next_poll_ms = 0;
        break;
    case OP_STICK:
        find_stick();
        cp_status(stick_ok ? "USB STICK READY" : stick_note, stick_ok);
        break;
    case OP_EXPORT:   do_export();   break;
    case OP_ARCHIVES: do_archives(); break;
    case OP_CONTENTS: do_contents(); break;
    case OP_IMPORT:   do_import();   break;
    case OP_NONE:     break;
    }
}

static void queue(Op op, const char *status) {
    pending = op;
    cp_status(status, true);
}

static void confirmed_import(Config *cfg) { (void)cfg; queue(OP_IMPORT, "IMPORTING..."); }

static void confirmed_reboot(Config *cfg) {
    (void)cfg;
    const char *const argv[] = { "power", "reboot", NULL };
    (void)cp_priv(argv, NULL, 0, NULL, 0);
}

/* ── Input ──────────────────────────────────────────────────────────────── */

/* Marks (or unmarks) a row and tells the user what a noted item means; the shared end of a tap and of the
 * authorised retry. */
static void row_toggle(int row) {
    lv_move_to(&lv, row);
    lv_key(&lv, LV_KEY_MARK);
    apply_view_buttons();
    /* Export view only: ticking an item that carries a note tells the user what it means. A
     * tap, Enter and the pad all arrive here; the automatic marks at list build do not. */
    if (view == V_HOME && row < n_home && home_items[row].note[0] && lv_is_marked(&lv, row))
        cp_notice("NOTE", home_items[row].note);
}

/* A row was tapped (or focused and activated).  Ticking a secret row first needs the root password
 * (bk_tick_auth); that ask is a full-screen run, queued here. */
static CpPageResult row_tapped(int row) {
    if (view == V_ARCHIVES) {
        arch_sel = row;
        queue(OP_CONTENTS, "READING...");
        return CP_PAGE_REDRAW;
    }
    int n;
    const BkItem *it = cur_items(&n);
    if (row < n && bk_tick_auth(&it[row], !lv_is_marked(&lv, row), root_authed, true) == BK_TICK_ASK) {
        auth_row = row;
        return CP_PAGE_FULLSCREEN;
    }
    row_toggle(row);
    return CP_PAGE_REDRAW;
}

/* The queued ask (CpPage.run_fullscreen): is a root password set at all, then the shared admin-password
 * screen (masked keyboard; pad, keyboard and touch; the helper's wrong-try lock).  Cancel or a wrong
 * password leaves the row unticked. */
static void backup_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    int row = auth_row;
    auth_row = -1;
    prev_touch = false;
    if (row == -1) return;
    UsersStatus st;
    char out[160] = "";
    const char *const av[] = { "users-status", NULL };
    bool root_set = priv_run(av, NULL, 0, NULL, out, sizeof out) == 0 && users_parse_status(out, &st) && st.root_set;
    if (!root_set) {
        cp_status("NO ADMIN PASSWORD SET - SEE USERS PAGE", false);
    } else if (pin_gate_admin_check_keep(fb, touch, cp_gamepad(), root_frame, sizeof root_frame)) {
        root_authed = true;
    }
    if (row == AUTH_ALL) { select_all_toggle(); apply_view_buttons(); }
    else if (root_authed) row_toggle(row);
}

/* BACK (cp_page.h CpPage.back): one level up, the way the sub-view's own button goes.
 * IMPORT's CANCEL is back to the archive list, ARCHIVES' CANCEL and DONE are HOME;
 * none starts anything (IMPORT SELECTED and REBOOT NOW stay buttons). */
static bool backup_back(void) {
    if (view == V_HOME) return false;
    if (pending != OP_NONE) return true;     /* the slow step runs on the next frame; not interrupted */
    go_view(view == V_IMPORT ? V_ARCHIVES : V_HOME);
    return true;
}

static CpPageResult backup_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    if (loading) {
        int rc = cp_proc_poll(&items_proc);
        if (rc != -2) {                /* the listing ended: parse it, stick on the next frame */
            finish_items(rc);
            pending = OP_FIND;
            if (rc == 0) cp_status("READING USB...", true);
            prev_touch = false;
            return CP_PAGE_REDRAW;
        }
    }
    if (pending != OP_NONE) {          /* the status line is on screen: do the slow part */
        run_pending();
        prev_touch = false;
        return CP_PAGE_REDRAW;
    }
    CpPageResult act = CP_PAGE_IDLE;
    /* HOME shows the stick: look at /dev once a second.  A new disk node is
     * mounted on the next call (status first); a vanished one clears the stick
     * at once.  The list, cursor and marks are not touched. */
    if (view == V_HOME && !loading && (int32_t)(now - next_poll_ms) >= 0) {
        next_poll_ms = now + 1000;
        unsigned sig = usb_disk_sig();
        if (sig != stick_sig) {
            if (sig == 0) {
                stick_sig = 0;
                stick_ok = false;
                snprintf(stick_note, sizeof stick_note, "NO USB STICK");
                act = CP_PAGE_REDRAW;
            } else {
                queue(OP_STICK, "READING USB...");
                return CP_PAGE_REDRAW;
            }
        }
    }

    if (view != V_DONE) {
        /* The list owns its cursor, scroll, drag, fling and the pad's keys
         * (cp_list_keys()); a tap or Enter on a row is row_tapped. */
        TouchState ts = { tx, ty, touching && !prev_touch, !touching && prev_touch, touching };
        prev_touch = touching;
        LvEvent e = lv_input(&lv, &ts, cp_list_keys(), now);
        if (e != LV_EV_NONE) act = CP_PAGE_REDRAW;
        if ((e == LV_EV_TAP || e == LV_EV_ACTIVATE) && lv.cursor >= 0) return row_tapped(lv.cursor);
    }
    prev_touch = touching;

    bool a = button_update(&btn_a, tx, ty, touching, now);
    bool b = btn_b_shown && button_update(&btn_b, tx, ty, touching, now);
    switch (view) {
    case V_HOME:
        if (a) { queue(OP_EXPORT, "EXPORTING..."); act = CP_PAGE_REDRAW; }
        if (b) { queue(OP_ARCHIVES, "LOOKING FOR BACKUPS..."); act = CP_PAGE_REDRAW; }
        break;
    case V_ARCHIVES:
        if (a) { go_view(V_HOME); act = CP_PAGE_REDRAW; }
        break;
    case V_IMPORT:
        if (button_update(&btn_sel, tx, ty, touching, now)) {
            if (select_all_needs_auth()) { auth_row = AUTH_ALL; return CP_PAGE_FULLSCREEN; }
            select_all_toggle();
            apply_view_buttons();
            act = CP_PAGE_REDRAW;
        }
        if (a) {
            char msg[80];
            int n = lv_mark_count(&lv);
            snprintf(msg, sizeof msg, "%d ITEM%s WILL BE REPLACED\nON THIS UNIT", n, n == 1 ? "" : "S");
            cp_confirm("IMPORT", msg, "IMPORT", confirmed_import);
            return CP_PAGE_IDLE;
        }
        if (b) { go_view(V_ARCHIVES); act = CP_PAGE_REDRAW; }
        break;
    case V_DONE:
        if (a && imp_reboot_wanted) {
            cp_confirm("REBOOT NOW", "THE UNIT RESTARTS", "REBOOT", confirmed_reboot);
            return CP_PAGE_IDLE;
        }
        if (a || b) { go_view(V_HOME); act = CP_PAGE_REDRAW; }
        break;
    }
    return act;
}

/* The list as ONE target (a tap or Enter on a row toggles its mark; the
 * ListView owns the cursor, cp_page.h CpPage.list), then the action buttons,
 * each at the rect the hit-test uses.  The UP/DN buttons are touch-only. */
static int backup_focusables(UiRect *out, int max) {
    int n = 0;
    if (view != V_DONE && pending == OP_NONE && lv.count > 0 && max > 0)
        out[n++] = list_rect;
    if (view == V_IMPORT && pending == OP_NONE) n = focus_add_button(out, n, max, &btn_sel);
    n = focus_add_button(out, n, max, &btn_a);
    if (btn_b_shown) n = focus_add_button(out, n, max, &btn_b);
    return n;
}

/* The list leads focusables() while it is shown and not empty. */
static ListView *backup_list(int *idx) {
    if (view == V_DONE || pending != OP_NONE || lv.count <= 0) return NULL;
    *idx = 0;
    return &lv;
}

/* Tab / RB panes: the list, then the action buttons (cp_pane.h). */
static int backup_pane_split(void) {
    int idx;
    return backup_list(&idx) ? 1 : 0;
}

const CpPage cp_backup_page = {
    .list       = backup_list,
    .pane_split = backup_pane_split,
    .name       = "Backup",
    .icon       = "cp_backup",
    .load       = backup_load,
    .layout     = backup_layout,
    .run_fullscreen = backup_run_fullscreen,
    .enter      = backup_enter,
    .leave      = backup_leave,
    .draw       = backup_draw,
    .input      = backup_input,
    .busy       = backup_busy,
    .focusables = backup_focusables,
    .back       = backup_back,
};
