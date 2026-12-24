/* profiles_page.c - the Profiles page: who has their own games, saves and settings on this unit.
 *
 * The list shows every profile (avatar, name, kind, a marker on the active one); tapping a row selects it and the
 * buttons below act on it: rename, avatar, kind, delete; ADD PROFILE creates one.  Two views share the page: the
 * list, and the avatar picker (a grid of the twelve icons).  Name entry is the plain on-screen keyboard and runs
 * full screen.
 *
 * Who may do what: a person may rename themselves and change their own avatar freely.  The kind, and anything done
 * to another profile, needs authorization (profiles_authorize); ADD and DELETE always need the root password,
 * checked by the helper's auth-check verb whatever the admin mode says.  The registry lives under the user's home,
 * so this page reads and writes it directly; only the password check goes through the helper.  Password buffers
 * are wiped after use. */
#include "cp_page.h"
#include "cp_ui.h"
#include "allowed_logic.h"
#include "cp_caps.h"
#include "profiles_logic.h"
#include "users_logic.h"
#include "../common/arca_user.h"
#include "../common/common.h"
#include "../common/lock_decide.h"
#include "../common/keyboard.h"
#include "../common/list_view.h"
#include "../common/ppm.h"
#include "../common/pin_gate.h"
#include "../common/pin_hash.h"
#include "../common/priv_client.h"
#include "../common/priv_ui.h"
#include "../common/profiles.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PW_MAX     64
#define BTN_H      44
#define BTN_GAP    8
#define ROW_H      40
#define ROW_ICON   32
#define WARN_H     28
#define NBTN       11
#define AVATARS    12
#define AV_COLS    4
#define ICON_SRC   96
#define ICON_PATH  "/opt/arca/icons/profile_%02d.ppm"

typedef enum { V_LIST, V_AVATAR, V_ALLOWED } View;
typedef enum { ACT_NONE, ACT_ADD, ACT_RENAME, ACT_KIND, ACT_DELETE, ACT_AVATAR, ACT_PIN, ACT_PIN_CLEAR, ACT_PARENT_PIN,
               ACT_PARENT_RESET, ACT_ALLOWED, ACT_LOCK } Action;

static ProfileRegistry reg;
static int have_reg;                   /* profiles_load() == 0 */
static UsersStatus st;
static int sel = -1;                   /* selected row, -1 none */
static View view = V_LIST;
static Action queued;                  /* set by input() or a dialog callback, run by run_fullscreen */
static bool queued_fs;                 /* a dialog's OK asked for a full-screen run: input() reports it next frame */
static int queued_avatar;
static char queued_id[8];              /* the profile an action was confirmed for */
static uint32_t *icons[AVATARS + 1];   /* [1..12], ICON_SRC square ARGB, NULL when the file is missing */

static Button rows[PROFILES_MAX];
static Button rename_btn, avatar_btn, kind_btn, delete_btn, add_btn, allowed_btn, allowed_done;
static Button pin_btn, pinclr_btn, ppin_btn, pprst_btn, warn_btn;
static Button av_btn[AVATARS], av_cancel;
static int sec_y, msg_y, list_y, list_bottom, rows_vis, cols, col_w, warn_y;
static bool pin_set[PROFILES_MAX];     /* reg.p[i] has a PIN */
static int lock_val[PROFILES_MAX];     /* reg.p[i]'s lock delay (lock_decide.h) */
static Button lock_btn;
static bool parent_pin_set;
static int warn_idx[PROFILES_MAX], warn_n;   /* normal profiles without a PIN while a restricted one exists */
static bool notice_warn;               /* a profile was just made restricted: input() posts the warning next frame */

/* The ALLOWED checklist of a restricted profile (allowed_logic.h): a shared ListView whose rows show a tick box. */
#define ALLOWED_DIR "/opt/arca/apps"
#define PIN_DIR_REL ".config/arca/launcher/apps"
static ListView allowed_lv;
static bool allowed_lv_ready, allowed_prev_touch;
static bool allowed_row_armed;   /* the user has chosen the cursor row (lv_reset leaves it on row 0 unchosen), as the Apps page */
static UiRect allowed_rect;
static AllowedItem allowed_items[ALLOWED_ITEMS_MAX];
static int allowed_n;
static char allowed_id[8], allowed_name[PROFILE_NAME_MAX + 1];   /* the profile being edited */
static char allowed_sys[64], allowed_mgr_pins[512], allowed_tgt_pins[512], allowed_mgr_root[512], allowed_tgt_root[512];
static AllowedCtx allowed_ctx;

static int allowed_count(void *ctx) { (void)ctx; return allowed_n; }
static void allowed_row(void *ctx, int i, LvRow *out) {
    (void)ctx;
    if (i < 0 || i >= allowed_n) return;
    out->title = allowed_items[i].name;
    out->detail = allowed_items[i].pin ? "PIN" : "";
    out->glyph = allowed_items[i].on ? LV_GLYPH_CHECKED : LV_GLYPH_UNCHECKED;
}

/* The ctx for profile `id` managed by the active profile; the path helpers return ring buffers, so each is copied. */
static void allowed_make_ctx(const char *id) {
    const char *mgr = arca_profile_id();
    snprintf(allowed_sys, sizeof allowed_sys, "%s", ALLOWED_DIR);
    snprintf(allowed_tgt_pins, sizeof allowed_tgt_pins, "%s", profiles_id_path(id, PIN_DIR_REL));
    snprintf(allowed_tgt_root, sizeof allowed_tgt_root, "%s", profiles_id_path(id, ""));
    allowed_mgr_pins[0] = allowed_mgr_root[0] = '\0';
    if (mgr) {   /* no active profile: no pins to offer */
        snprintf(allowed_mgr_pins, sizeof allowed_mgr_pins, "%s", profiles_id_path(mgr, PIN_DIR_REL));
        snprintf(allowed_mgr_root, sizeof allowed_mgr_root, "%s", profiles_id_path(mgr, ""));
    }
    allowed_ctx = (AllowedCtx){ allowed_id, allowed_sys, allowed_mgr_pins, allowed_tgt_pins, allowed_mgr_root, allowed_tgt_root, cp_caps().touch };
}

static void allowed_rebuild(void) {
    allowed_n = allowed_build(&allowed_ctx, allowed_items, ALLOWED_ITEMS_MAX);
    if (allowed_lv_ready) lv_sync(&allowed_lv);
}

static void wipe(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

static void refresh_status(void) {
    char out[160] = "";
    const char *const av[] = { "users-status", NULL };
    if (priv_run(av, NULL, 0, NULL, out, sizeof out) != 0 || !users_parse_status(out, &st)) memset(&st, 0, sizeof st);
}

/* The admin-mode warning: two scale-1 lines (profiles_hints says when). */
#define ADMIN_WARN_H 22
static bool admin_warn_shown(void) { return profiles_hints(st.valid, st.root_set, st.admin).admin_warn; }

static void refresh_reg(void) {
    memset(&reg, 0, sizeof reg);
    have_reg = profiles_load(&reg) == 0;
    if (!have_reg) reg.count = 0;
    if (sel >= reg.count) sel = reg.count - 1;
    char hash[PROFILE_PIN_MAX];
    parent_pin_set = profiles_parent_pin_get(hash, sizeof hash) == 0;
    wipe(hash, sizeof hash);
    for (int i = 0; i < PROFILES_MAX; i++) {
        ProfileConf c;
        bool ok = i < reg.count && profiles_conf_load(reg.p[i].id, &c) == 0;
        pin_set[i] = ok && c.pin[0] != 0;
        lock_val[i] = ok ? c.lock_min : LOCK_MIN_DEFAULT;
    }
    warn_n = profiles_unprotected(&reg, pin_set, warn_idx, PROFILES_MAX);
}

static const Profile *selected(void) { return (have_reg && sel >= 0 && sel < reg.count) ? &reg.p[sel] : NULL; }
static bool is_own(const Profile *p) { const char *a = arca_profile_id(); return p && a && strcmp(p->id, a) == 0; }

static void load_icons(void) {
    for (int i = 1; i <= AVATARS; i++) {
        char path[64];
        int w, h;
        snprintf(path, sizeof path, ICON_PATH, i);
        icons[i] = ppm_load(path, &w, &h);
        if (icons[i] && (w != ICON_SRC || h != ICON_SRC)) { free(icons[i]); icons[i] = NULL; }
    }
}

static void draw_icon(Framebuffer *fb, int avatar, int x, int y, int px) {
    if (avatar >= 1 && avatar <= AVATARS && icons[avatar])
        fb_blit_sprite_scaled(fb, icons[avatar], ICON_SRC, 0, 0, ICON_SRC, ICON_SRC, x, y, px, px, PROFILES_AVATAR_COLOR_KEY);
    else
        fb_fill_rect(fb, x, y, px, px, RGB(70, 70, 90));
}

static void build_buttons(void) {
    const Profile *p = selected();
    int n = have_reg ? reg.count : 0;
    for (int i = 0; i < PROFILES_MAX; i++) {
        int c = i / rows_vis, r = i % rows_vis;
        button_init_full(&rows[i], CONTENT_LEFT + 5 + c * col_w, list_y + r * ROW_H, col_w - 10, ROW_H - 4, "",
                         i == sel ? RGB(0, 90, 160) : RGB(45, 45, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
        rows[i].disabled = i >= n;
    }
    int per_row = CONTENT_WIDTH >= 600 ? 5 : 3;
    int bw = (CONTENT_WIDTH - 10 - (per_row - 1) * BTN_GAP) / per_row;
    int nrows = (NBTN + per_row - 1) / per_row;
    int y0 = CONTENT_Y + CONTENT_H - nrows * (BTN_H + BTN_GAP);
    Button *b[NBTN] = { &rename_btn, &avatar_btn, &kind_btn, &allowed_btn, &pin_btn, &pinclr_btn, &ppin_btn, &pprst_btn, &lock_btn, &delete_btn, &add_btn };
    const char *t[NBTN] = { "RENAME", "AVATAR", "KIND", "ALLOWED", "SET PIN", "CLEAR PIN", "SET PARENT PIN", "RESET PARENT PIN", "LOCK", "DELETE",
                            "ADD PROFILE" };
    if (p) t[2] = p->kind == PROFILE_RESTRICTED ? "SET NORMAL" : "SET RESTRICTED";
    if (p && sel >= 0 && pin_set[sel]) t[4] = "CHANGE PIN";
    if (parent_pin_set) t[6] = "CHANGE PARENT PIN";
    char lock_label[32] = "LOCK";
    if (p && sel >= 0) { snprintf(lock_label, sizeof lock_label, "LOCK: %s", lock_min_label(lock_val[sel])); t[8] = lock_label; }
    uint32_t col[NBTN] = { RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160),
                           RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160), RGB(160, 40, 40), RGB(0, 120, 60) };
    for (int i = 0; i < NBTN; i++) {
        /* scale 2 when the label fits the button, else 1 (the long ones: SET RESTRICTED, CHANGE PARENT PIN) */
        int scale = (int)strlen(t[i]) * 6 * 2 <= bw - 8 ? 2 : 1;
        button_init_full(b[i], CONTENT_LEFT + 5 + (i % per_row) * (bw + BTN_GAP), y0 + (i / per_row) * (BTN_H + BTN_GAP),
                         bw, BTN_H, t[i], col[i], COLOR_WHITE, BTN_COLOR_HIGHLIGHT, scale);
    }
    bool ops = st.valid && profiles_admin_ops_enabled(st.root_set);
    rename_btn.disabled = avatar_btn.disabled = kind_btn.disabled = pin_btn.disabled = lock_btn.disabled = !p;
    allowed_btn.disabled = !p || p->kind != PROFILE_RESTRICTED;   /* a normal profile starts everything: nothing to allow */
    pinclr_btn.disabled = !p || !pin_set[sel];
    ppin_btn.disabled = !have_reg;
    pprst_btn.disabled = !parent_pin_set;
    delete_btn.disabled = !p || !ops;
    add_btn.disabled = !ops;
    button_init_full(&warn_btn, CONTENT_LEFT + 5, warn_y, CONTENT_WIDTH - 10, WARN_H - 2, "", RGB(70, 45, 10), COLOR_WHITE,
                     BTN_COLOR_HIGHLIGHT, 1);
    warn_btn.disabled = warn_n == 0;

    int cell = 72, gap = 8;
    int gx = CONTENT_LEFT + (CONTENT_WIDTH - (AV_COLS * cell + (AV_COLS - 1) * gap)) / 2;
    for (int i = 0; i < AVATARS; i++)
        button_init_full(&av_btn[i], gx + (i % AV_COLS) * (cell + gap), list_y + (i / AV_COLS) * (cell + gap), cell, cell, "",
                         RGB(45, 45, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    button_init_full(&av_cancel, gx, list_y + 3 * (cell + gap), AV_COLS * cell + (AV_COLS - 1) * gap, BTN_H, "CANCEL",
                     RGB(80, 80, 80), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
}

static void profiles_load_page(const Config *cfg) { (void)cfg; load_icons(); }

static void profiles_layout(void) {
    sec_y = CONTENT_Y + CONTENT_TOP_GAP;
    msg_y = sec_y + 28;
    refresh_status();   /* the admin warning decides how far down the list starts */
    list_y = msg_y + 26 + (admin_warn_shown() ? ADMIN_WARN_H : 0);
    int per_row = CONTENT_WIDTH >= 600 ? 5 : 3;
    int nrows = (NBTN + per_row - 1) / per_row;
    warn_y = CONTENT_Y + CONTENT_H - nrows * (BTN_H + BTN_GAP) - BTN_GAP - WARN_H + 2;
    list_bottom = warn_y;
    rows_vis = (list_bottom - list_y) / ROW_H;
    if (rows_vis < 1) rows_vis = 1;
    cols = (PROFILES_MAX + rows_vis - 1) / rows_vis;
    col_w = CONTENT_WIDTH / cols;
    build_buttons();
    int dy = CONTENT_Y + CONTENT_H - BTN_H;
    button_init_full(&allowed_done, CONTENT_LEFT + 5, dy, CONTENT_WIDTH - 10, BTN_H, "DONE", RGB(0, 120, 60), COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    if (allowed_lv_ready) { lv_free(&allowed_lv); allowed_lv_ready = false; }
    allowed_rect = (UiRect){ CONTENT_LEFT, msg_y, CONTENT_WIDTH - fb_ui_pc(LV_ARROW_COL), dy - BTN_GAP - msg_y };
    lv_init(&allowed_lv, (LvSource){ allowed_count, allowed_row, NULL }, allowed_rect, ROW_H);
    allowed_lv.jump_activates = true;   /* pad A toggles a row, like X / Enter */
    allowed_lv.page_arrows = true;
    allowed_lv.active = true;           /* until the panel says otherwise */
    allowed_lv_ready = true;
}

static void profiles_enter(void) {
    view = V_LIST;
    queued = ACT_NONE;
    queued_fs = false;
    refresh_status();
    refresh_reg();
    build_buttons();
}

static void profiles_draw(Framebuffer *fb) {
    char l[96], fit[40];
    if (view == V_ALLOWED) {
        char hd[48];
        snprintf(hd, sizeof hd, "ALLOWED APPS: %.24s", allowed_name);
        draw_section_header(fb, sec_y, hd);
        if (allowed_lv_ready) { lv_sync(&allowed_lv); lv_draw(fb, &allowed_lv, "NO APPS"); }
        button_draw(fb, &allowed_done);
        return;
    }
    if (view == V_AVATAR) {
        draw_section_header(fb, sec_y, "CHOOSE AN AVATAR");
        for (int i = 0; i < AVATARS; i++) {
            button_draw(fb, &av_btn[i]);
            draw_icon(fb, i + 1, av_btn[i].x + 4, av_btn[i].y + 4, av_btn[i].width - 8);
        }
        button_draw(fb, &av_cancel);
        return;
    }
    draw_section_header(fb, sec_y, "PROFILES");
    if (!st.valid) fb_draw_text(fb, CONTENT_LEFT + 5, msg_y, "PRIVILEGE HELPER MISSING", COLOR_ORANGE, 2);
    else if (!st.root_set) fb_draw_text(fb, CONTENT_LEFT + 5, msg_y, "SET AN ADMIN PASSWORD ON THE USERS PAGE FIRST.", COLOR_ORANGE, 2);
    else fb_draw_text(fb, CONTENT_LEFT + 5, msg_y, "ADD AND DELETE ASK FOR THE ADMIN PASSWORD.", COLOR_LABEL, 2);
    if (admin_warn_shown()) {
        /* Scale 1, two lines under the hint: the list starts below them (profiles_layout). */
        fb_draw_text(fb, CONTENT_LEFT + 5, msg_y + 20, "ADMIN MODE IS ON: PROFILES WITH FULL ACCESS CAN", COLOR_ORANGE, 1);
        fb_draw_text(fb, CONTENT_LEFT + 5, msg_y + 30, "CHANGE SYSTEM SETTINGS WITHOUT A PASSWORD.", COLOR_ORANGE, 1);
    }
    if (!have_reg) {
        int y = list_y;
        fb_draw_text(fb, CONTENT_LEFT + 5, y, "PROFILES GIVE EACH PERSON THEIR OWN", COLOR_LABEL, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 24, "GAMES, SAVES AND SETTINGS.", COLOR_LABEL, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 56, "NO PROFILES YET: THE UNIT HAS ONE SHARED", COLOR_LABEL, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 80, "SET. THE FIRST ADD MOVES THEM INTO PROFILE", COLOR_LABEL, 2);
        fb_draw_text(fb, CONTENT_LEFT + 5, y + 104, "1 AND CREATES PROFILE 2.", COLOR_LABEL, 2);
    } else {
        for (int i = 0; i < reg.count; i++) {
            const Profile *p = &reg.p[i];
            Button *b = &rows[i];
            button_draw(fb, b);
            draw_icon(fb, p->avatar, b->x + 4, b->y + (b->height - ROW_ICON) / 2, ROW_ICON);
            bool act = is_own(p);
            const char *kind = p->kind == PROFILE_RESTRICTED ? "RESTRICTED" : "NORMAL";
            int name_w = b->width - ROW_ICON - 16 - 6 * 10 - 4;
            lv_fit(fit, sizeof fit, p->name, name_w > 40 ? name_w : 40, 2);
            fb_draw_text(fb, b->x + ROW_ICON + 12, b->y + 4, fit, COLOR_WHITE, 2);
            snprintf(l, sizeof l, "%s%s", kind, act ? "  ACTIVE" : "");
            fb_draw_text(fb, b->x + ROW_ICON + 12, b->y + 22, l, act ? RGB(120, 230, 120) : COLOR_LABEL, 1);
            if (pin_set[i]) fb_draw_text(fb, b->x + ROW_ICON + 12 + ((int)strlen(l) + 1) * 6, b->y + 22, "PIN", RGB(230, 200, 90), 1);
        }
    }
    button_draw(fb, &rename_btn);
    button_draw(fb, &avatar_btn);
    button_draw(fb, &kind_btn);
    button_draw(fb, &allowed_btn);
    button_draw(fb, &delete_btn);
    button_draw(fb, &add_btn);
    button_draw(fb, &pin_btn);
    button_draw(fb, &pinclr_btn);
    button_draw(fb, &ppin_btn);
    button_draw(fb, &pprst_btn);
    button_draw(fb, &lock_btn);
    if (warn_n > 0) {
        /* a restricted profile exists and these normal ones have no PIN: anyone can pick them at the picker */
        char wt[96];
        button_draw(fb, &warn_btn);
        profiles_unprotected_text(&reg, warn_idx, warn_n, (warn_btn.width - 16 - 14 * 6) / 6, wt, sizeof wt);
        fb_draw_text(fb, warn_btn.x + 8, warn_btn.y + (warn_btn.height - 7) / 2, wt, COLOR_ORANGE, 1);
        fb_draw_text(fb, warn_btn.x + warn_btn.width - 8 - 14 * 6, warn_btn.y + (warn_btn.height - 7) / 2, "TAP: SET A PIN", COLOR_WHITE, 1);
    }
}

/* --- dialog callbacks: they only queue, the blocking work runs in run_fullscreen --- */
static void ok_add(Config *cfg) { (void)cfg; queued = ACT_ADD; queued_fs = true; }
static void ok_delete(Config *cfg) { (void)cfg; queued = ACT_DELETE; queued_fs = true; }

static CpPageResult press_add(void) {
    int c = profiles_add_check(have_reg ? reg.count : 0);
    if (c == PROFILES_E_FULL) { cp_notice("PROFILES FULL", "THE MAXIMUM NUMBER OF PROFILES IS REACHED. DELETE ONE FIRST."); return CP_PAGE_IDLE; }
    /* Before the admin password, so a cancel costs nothing.  The dialog buffer holds 127 characters. */
    if (profiles_add_note_needed(have_reg ? reg.count : 0))
        cp_confirm("ADD PROFILE", "GAMES, SAVES AND SETTINGS MOVE\nINTO PROFILE 1. PROFILE 2 IS NEW.\nNO GOING BACK: THE UNIT ALWAYS\nKEEPS AT LEAST ONE PROFILE.", "CONTINUE", ok_add);
    else { queued = ACT_ADD; return CP_PAGE_FULLSCREEN; }
    return CP_PAGE_IDLE;
}

static CpPageResult press_delete(const Profile *p) {
    int c = profiles_delete_check(reg.count, p->id, arca_profile_id());
    if (c == PROFILES_E_ACTIVE) { cp_notice("CANNOT DELETE", "THIS IS THE ACTIVE PROFILE. SWITCH TO ANOTHER PROFILE FIRST."); return CP_PAGE_IDLE; }
    if (c == PROFILES_E_LAST) { cp_notice("CANNOT DELETE", "THIS IS THE LAST PROFILE."); return CP_PAGE_IDLE; }
    if (c) { cp_status("CANNOT DELETE", false); return CP_PAGE_IDLE; }
    char title[32];
    snprintf(title, sizeof title, "DELETE %.14s?", p->name);
    snprintf(queued_id, sizeof queued_id, "%s", p->id);
    cp_confirm(title, "ITS GAMES, SAVES AND SETTINGS\nARE REMOVED.", "DELETE", ok_delete);
    return CP_PAGE_IDLE;
}

static CpPageResult profiles_input(Config *cfg, int tx, int ty, bool touching, uint32_t now) {
    (void)cfg;
    if (queued_fs) { queued_fs = false; return CP_PAGE_FULLSCREEN; }
    if (notice_warn) {
        notice_warn = false;
        if (warn_n > 0) {
            char names[96], msg[192];
            profiles_unprotected_text(&reg, warn_idx, warn_n, 55, names, sizeof names);
            snprintf(msg, sizeof msg, "THESE PROFILES HAVE NO PIN, SO ANYONE CAN PICK THEM AT THE PICKER. %s", names);
            cp_notice("SET PINS", msg);
            return CP_PAGE_IDLE;
        }
    }
    if (view == V_ALLOWED) {
        TouchState ts = { tx, ty, touching && !allowed_prev_touch, !touching && allowed_prev_touch, touching };
        allowed_prev_touch = touching;
        if (button_update(&allowed_done, tx, ty, touching, now)) { view = V_LIST; return CP_PAGE_REDRAW; }
        CpPageResult r = CP_PAGE_IDLE;
        LvEvent e = lv_input(&allowed_lv, &ts, cp_list_keys(), now);
        if (e != LV_EV_NONE) r = CP_PAGE_REDRAW;
        /* The Apps page's rule (apps_page.c): a tap only selects; the toggle is ACTIVATE (second tap on the cursor row,
         * Enter, pad A).  A fresh list has its cursor on row 0 unchosen, so a first touch tap there reads as ACTIVATE:
         * it selects instead. */
        bool touch_act = ts.released && e == LV_EV_ACTIVATE && !allowed_row_armed;
        if (e != LV_EV_NONE) allowed_row_armed = true;
        if (e == LV_EV_ACTIVATE && !touch_act && allowed_lv.cursor >= 0 && allowed_lv.cursor < allowed_n) {
            const AllowedItem *it = &allowed_items[allowed_lv.cursor];
            if (allowed_apply(&allowed_ctx, it, !it->on) != 0) cp_status("COULD NOT CHANGE", false);
            allowed_rebuild();
            r = CP_PAGE_REDRAW;
        }
        return r;
    }
    if (view == V_AVATAR) {
        for (int i = 0; i < AVATARS; i++)
            if (button_update(&av_btn[i], tx, ty, touching, now)) { queued = ACT_AVATAR; queued_avatar = i + 1; return CP_PAGE_FULLSCREEN; }
        if (button_update(&av_cancel, tx, ty, touching, now)) { view = V_LIST; return CP_PAGE_REDRAW; }
        return CP_PAGE_IDLE;
    }
    CpPageResult act = CP_PAGE_IDLE;
    int n = have_reg ? reg.count : 0;
    for (int i = 0; i < n; i++)
        if (button_update(&rows[i], tx, ty, touching, now)) { sel = i; build_buttons(); act = CP_PAGE_REDRAW; }
    const Profile *p = selected();
    if (button_update(&rename_btn, tx, ty, touching, now) && p) { queued = ACT_RENAME; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&avatar_btn, tx, ty, touching, now) && p) { view = V_AVATAR; act = CP_PAGE_REDRAW; }
    if (button_update(&kind_btn, tx, ty, touching, now) && p) { queued = ACT_KIND; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&allowed_btn, tx, ty, touching, now) && p) { queued = ACT_ALLOWED; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&pin_btn, tx, ty, touching, now) && p) { queued = ACT_PIN; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&pinclr_btn, tx, ty, touching, now) && p) { queued = ACT_PIN_CLEAR; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&ppin_btn, tx, ty, touching, now)) { queued = ACT_PARENT_PIN; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&pprst_btn, tx, ty, touching, now)) { queued = ACT_PARENT_RESET; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&lock_btn, tx, ty, touching, now) && p) { queued = ACT_LOCK; act = CP_PAGE_FULLSCREEN; }
    if (button_update(&warn_btn, tx, ty, touching, now) && warn_n > 0) {
        sel = warn_idx[0];   /* the first named profile: SET PIN acts on the selection */
        queued = ACT_PIN;
        act = CP_PAGE_FULLSCREEN;
    }
    if (button_update(&delete_btn, tx, ty, touching, now) && p) act = press_delete(p) == CP_PAGE_IDLE ? act : CP_PAGE_REDRAW;
    if (button_update(&add_btn, tx, ty, touching, now)) {
        CpPageResult r = press_add();
        if (r != CP_PAGE_IDLE) act = r;
    }
    return act;
}

static bool restricted_exists(void) {
    for (int i = 0; have_reg && i < reg.count; i++) if (reg.p[i].kind == PROFILE_RESTRICTED) return true;
    return false;
}

/* The one authorization gate: asks what `need` (already resolved, see profiles_resolve_auth) names, through the
 * shared PIN screen.  Root: the admin password, checked by the helper's auth-check (which asks for it even in admin
 * mode).  Parent PIN, or the profile's own PIN (profile_id): the PIN with its lockout, or the admin password instead. */
static bool profiles_authorize(Framebuffer *fb, TouchInput *touch, ProfAuth need, const char *profile_id) {
    if (need == PROF_AUTH_NONE) return true;
    if (need == PROF_AUTH_ROOT) return pin_gate_admin_check(fb, touch, cp_gamepad());
    bool parent = need != PROF_AUTH_PROFILE_PIN;
    PinGateResult r = pin_gate_ask(fb, touch, cp_gamepad(), parent ? "PARENT PIN" : "PROFILE PIN", parent ? PIN_WHO_PARENT : PIN_WHO_PROFILE,
                                   parent ? NULL : profile_id);
    if (r == PIN_GATE_FAILED) cp_status(parent ? "PARENT PIN UNREADABLE" : "PROFILE PIN UNREADABLE", false);
    return r == PIN_GATE_OK;
}

/* A name on the plain keyboard; false = cancelled or invalid (posted). */
static bool ask_name(Framebuffer *fb, TouchInput *touch, const char *title, char *name) {
    if (keyboard_enter(fb, touch, cp_gamepad(), title, name, PROFILE_NAME_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return false;
    if (!profiles_name_valid(name)) { cp_status("NAME NOT ALLOWED", false); return false; }
    return true;
}

static bool authorize_edit(Framebuffer *fb, TouchInput *touch, ProfEdit what, const Profile *p) {
    char pin[PROFILE_PIN_MAX];
    bool have_ppin = profiles_parent_pin_get(pin, sizeof pin) == 0;
    wipe(pin, sizeof pin);
    ProfAuth need = profiles_resolve_auth(profiles_edit_auth(what, is_own(p)), have_ppin, restricted_exists());
    return profiles_authorize(fb, touch, need, p->id);
}

static void report(int rc, const char *ok_msg) {
    if (rc == PROFILES_OK) cp_status(ok_msg, true);
    else if (rc == PROFILES_E_FULL) cp_status("PROFILES FULL", false);
    else if (rc == PROFILES_E_ACTIVE) cp_status("THAT IS THE ACTIVE PROFILE", false);
    else if (rc == PROFILES_E_LAST) cp_status("THAT IS THE LAST PROFILE", false);
    else if (rc == PROFILES_E_BAD_NAME) cp_status("NAME NOT ALLOWED", false);
    else cp_status("PROFILE ERROR", false);
}

static void do_add(Framebuffer *fb, TouchInput *touch) {
    char first[PROFILE_NAME_MAX + 2] = "", name[PROFILE_NAME_MAX + 2] = "", id[8];
    if (profiles_add_check(have_reg ? reg.count : 0)) { cp_status("PROFILES FULL", false); return; }
    if (!profiles_authorize(fb, touch, PROF_AUTH_ROOT, NULL)) return;
    if (!have_reg && !ask_name(fb, touch, "NAME OF PROFILE 1", first)) return;
    if (!ask_name(fb, touch, "NAME OF NEW PROFILE", name)) return;
    int avatar = have_reg ? profiles_lowest_free_avatar(&reg) : 2;   /* the first profile (just migrated) takes 1 */
    report(profiles_add(name, avatar, PROFILE_NORMAL, first, id, sizeof id), "PROFILE ADDED");
}

static void do_rename(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char name[PROFILE_NAME_MAX + 2], id[8];
    snprintf(id, sizeof id, "%s", p->id);
    snprintf(name, sizeof name, "%s", p->name);
    if (!authorize_edit(fb, touch, PROF_EDIT_NAME, p)) return;
    if (!ask_name(fb, touch, "NEW NAME", name)) return;
    report(profiles_set_name(id, name), "NAME CHANGED");
}

static void do_kind(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char id[8];
    snprintf(id, sizeof id, "%s", p->id);
    ProfileKind to = p->kind == PROFILE_RESTRICTED ? PROFILE_NORMAL : PROFILE_RESTRICTED;
    if (!authorize_edit(fb, touch, PROF_EDIT_KIND, p)) return;
    int rc = profiles_set_kind(id, to);
    report(rc, "KIND CHANGED");
    if (rc == PROFILES_OK && to == PROFILE_RESTRICTED) notice_warn = true;
}

static void do_avatar(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char id[8];
    snprintf(id, sizeof id, "%s", p->id);
    if (!authorize_edit(fb, touch, PROF_EDIT_AVATAR, p)) return;
    report(profiles_set_avatar(id, queued_avatar), "AVATAR CHANGED");
}

static void do_delete(Framebuffer *fb, TouchInput *touch) {
    /* Re-check: the registry may have changed since the confirmation was asked. */
    int c = profiles_delete_check(have_reg ? reg.count : 0, queued_id, arca_profile_id());
    if (c) { report(c, ""); return; }
    if (!profiles_authorize(fb, touch, PROF_AUTH_ROOT, NULL)) return;
    report(profiles_delete(queued_id, arca_profile_id()), "PROFILE DELETED");
}

/* A new PIN asked twice on the masked digit keyboard; true with its hash in `hash` only when both entries are valid and
 * equal.  A mismatch is posted; a cancel is silent. */
static bool ask_new_pin(Framebuffer *fb, TouchInput *touch, const char *title, char *hash, size_t cap) {
    char a[KB_PIN_MAX + 2] = "", b[KB_PIN_MAX + 2] = "";
    bool ok = false;
    if (keyboard_enter_masked(fb, touch, cp_gamepad(), title, a, KB_PIN_MAX, KB_LAYOUT_PIN) == KB_RESULT_OK && pin_valid(a)) {
        if (keyboard_enter_masked(fb, touch, cp_gamepad(), "ENTER THE PIN AGAIN", b, KB_PIN_MAX, KB_LAYOUT_PIN) == KB_RESULT_OK) {
            if (strcmp(a, b) != 0) cp_status("PINS DO NOT MATCH", false);
            else if (pin_hash(a, hash, cap) != 0) cp_status("PIN NOT SAVED", false);
            else ok = true;
        }
    }
    wipe(a, sizeof a);
    wipe(b, sizeof b);
    return ok;
}

/* Who must agree before the PIN of profile index i is set, changed or cleared (pin_set[] is the registry's state). */
/* LOCK: each press steps the selected profile's lock delay (OFF, IMMEDIATELY, 5, 15, 30 min).  One's own is free;
 * another person's needs the parent, like their name and avatar. */
static void do_lock(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char id[8];
    int next = lock_min_cycle(lock_val[sel], 1);
    snprintf(id, sizeof id, "%s", p->id);
    if (!authorize_edit(fb, touch, PROF_EDIT_LOCK, p)) return;
    report(profiles_set_lock(id, next), "LOCK DELAY CHANGED");
}

static bool authorize_pin_edit(Framebuffer *fb, TouchInput *touch, int i) {
    ProfAuth need = profiles_resolve_auth(profiles_pin_edit_auth(is_own(&reg.p[i]), pin_set[i]), parent_pin_set, restricted_exists());
    return profiles_authorize(fb, touch, need, reg.p[i].id);
}

static void do_pin(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char id[8], title[40], hash[PROFILE_PIN_MAX];
    int i = sel;
    snprintf(id, sizeof id, "%s", p->id);
    snprintf(title, sizeof title, "NEW PIN FOR %.14s", p->name);
    if (!authorize_pin_edit(fb, touch, i)) return;
    if (!ask_new_pin(fb, touch, title, hash, sizeof hash)) return;
    report(profiles_set_pin(id, hash), "PIN SET");
    wipe(hash, sizeof hash);
}

static void do_pin_clear(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p) return;
    char id[8];
    snprintf(id, sizeof id, "%s", p->id);
    if (!pin_set[sel]) return;
    if (!authorize_pin_edit(fb, touch, sel)) return;
    report(profiles_set_pin(id, ""), "PIN REMOVED");
}

static void do_parent_pin(Framebuffer *fb, TouchInput *touch) {
    char hash[PROFILE_PIN_MAX];
    if (!profiles_authorize(fb, touch, profiles_parent_pin_change_auth(parent_pin_set), NULL)) return;
    if (!ask_new_pin(fb, touch, "NEW PARENT PIN", hash, sizeof hash)) return;
    report(profiles_parent_pin_set(hash) == 0 ? PROFILES_OK : PROFILES_E_IO, "PARENT PIN SET");
    wipe(hash, sizeof hash);
}

static void do_parent_reset(Framebuffer *fb, TouchInput *touch) {
    if (!parent_pin_set) return;
    if (!profiles_authorize(fb, touch, profiles_parent_pin_reset_auth(), NULL)) return;
    report(profiles_parent_pin_set("") == 0 ? PROFILES_OK : PROFILES_E_IO, "PARENT PIN REMOVED");
}

/* ALLOWED: the parent agrees (as for the kind), then the checklist of the selected restricted profile opens. */
static void do_allowed(Framebuffer *fb, TouchInput *touch) {
    const Profile *p = selected();
    if (!p || p->kind != PROFILE_RESTRICTED) return;
    char pin[PROFILE_PIN_MAX];
    bool have_ppin = profiles_parent_pin_get(pin, sizeof pin) == 0;
    wipe(pin, sizeof pin);
    if (!profiles_authorize(fb, touch, profiles_resolve_auth(PROF_AUTH_PARENT, have_ppin, restricted_exists()), p->id)) return;
    snprintf(allowed_id, sizeof allowed_id, "%s", p->id);
    snprintf(allowed_name, sizeof allowed_name, "%s", p->name);
    allowed_make_ctx(allowed_id);
    allowed_rebuild();
    if (allowed_lv_ready) lv_reset(&allowed_lv);
    allowed_prev_touch = false;
    allowed_row_armed = false;
    view = V_ALLOWED;
}

static void profiles_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    Action a = queued;
    queued = ACT_NONE;
    if (a == ACT_ADD) do_add(fb, touch);
    else if (a == ACT_RENAME) do_rename(fb, touch);
    else if (a == ACT_KIND) do_kind(fb, touch);
    else if (a == ACT_DELETE) do_delete(fb, touch);
    else if (a == ACT_PIN) do_pin(fb, touch);
    else if (a == ACT_PIN_CLEAR) do_pin_clear(fb, touch);
    else if (a == ACT_PARENT_PIN) do_parent_pin(fb, touch);
    else if (a == ACT_PARENT_RESET) do_parent_reset(fb, touch);
    else if (a == ACT_AVATAR) { do_avatar(fb, touch); view = V_LIST; }
    else if (a == ACT_ALLOWED) do_allowed(fb, touch);
    else if (a == ACT_LOCK) do_lock(fb, touch);
    refresh_status();
    refresh_reg();
    build_buttons();
}

static int profiles_focusables(UiRect *out, int max) {
    int n = 0;
    if (view == V_ALLOWED) {
        int n0 = 0;
        if (allowed_n > 0 && max >= 1) out[n0++] = allowed_rect;
        return focus_add_button(out, n0, max, &allowed_done);
    }
    if (view == V_AVATAR) {
        for (int i = 0; i < AVATARS; i++) n = focus_add_button(out, n, max, &av_btn[i]);
        return focus_add_button(out, n, max, &av_cancel);
    }
    for (int i = 0; i < (have_reg ? reg.count : 0); i++) n = focus_add_button(out, n, max, &rows[i]);
    if (warn_n > 0) n = focus_add_button(out, n, max, &warn_btn);
    n = focus_add_button(out, n, max, &rename_btn);
    n = focus_add_button(out, n, max, &avatar_btn);
    n = focus_add_button(out, n, max, &kind_btn);
    n = focus_add_button(out, n, max, &allowed_btn);
    n = focus_add_button(out, n, max, &pin_btn);
    n = focus_add_button(out, n, max, &pinclr_btn);
    n = focus_add_button(out, n, max, &ppin_btn);
    n = focus_add_button(out, n, max, &pprst_btn);
    n = focus_add_button(out, n, max, &lock_btn);
    n = focus_add_button(out, n, max, &delete_btn);
    return focus_add_button(out, n, max, &add_btn);
}

/* The checklist is the page's one scrolling list (cp_page.h CpPage.list); BACK closes it (CpPage.back). */
static ListView *profiles_list(int *idx) {
    if (view != V_ALLOWED || !allowed_lv_ready || allowed_n <= 0) return NULL;
    *idx = 0;
    return &allowed_lv;
}

static bool profiles_back(void) {
    if (view != V_ALLOWED) return false;
    view = V_LIST;
    return true;
}

const CpPage cp_profiles_page = {
    .name           = "Profiles",
    .icon           = "cp_profiles",
    .load           = profiles_load_page,
    .layout         = profiles_layout,
    .enter          = profiles_enter,
    .draw           = profiles_draw,
    .input          = profiles_input,
    .run_fullscreen = profiles_run_fullscreen,
    .focusables     = profiles_focusables,
    .list           = profiles_list,
    .back           = profiles_back,
};
