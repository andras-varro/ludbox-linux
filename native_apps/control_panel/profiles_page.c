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
#include "profiles_logic.h"
#include "users_logic.h"
#include "../common/arca_user.h"
#include "../common/common.h"
#include "../common/keyboard.h"
#include "../common/list_view.h"
#include "../common/ppm.h"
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
#define AVATARS    12
#define AV_COLS    4
#define ICON_SRC   96
#define ICON_PATH  "/opt/arca/icons/profile_%02d.ppm"

typedef enum { AUTH_ROOT, AUTH_PARENT } AuthScope;
typedef enum { V_LIST, V_AVATAR } View;
typedef enum { ACT_NONE, ACT_ADD, ACT_RENAME, ACT_KIND, ACT_DELETE, ACT_AVATAR } Action;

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
static Button rename_btn, avatar_btn, kind_btn, delete_btn, add_btn;
static Button av_btn[AVATARS], av_cancel;
static int sec_y, msg_y, list_y, list_bottom, rows_vis, cols, col_w;

static void wipe(void *p, size_t n) { volatile char *v = p; for (size_t i = 0; i < n; i++) v[i] = 0; }

static void refresh_status(void) {
    char out[160] = "";
    const char *const av[] = { "users-status", NULL };
    if (priv_run(av, NULL, 0, NULL, out, sizeof out) != 0 || !users_parse_status(out, &st)) memset(&st, 0, sizeof st);
}

static void refresh_reg(void) {
    memset(&reg, 0, sizeof reg);
    have_reg = profiles_load(&reg) == 0;
    if (!have_reg) reg.count = 0;
    if (sel >= reg.count) sel = reg.count - 1;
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
        fb_blit_sprite_scaled(fb, icons[avatar], ICON_SRC, 0, 0, ICON_SRC, ICON_SRC, x, y, px, px, 0xFFFFFFFF);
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
    int nrows = (5 + per_row - 1) / per_row;
    int y0 = CONTENT_Y + CONTENT_H - nrows * (BTN_H + BTN_GAP);
    Button *b[5] = { &rename_btn, &avatar_btn, &kind_btn, &delete_btn, &add_btn };
    const char *t[5] = { "RENAME", "AVATAR", "KIND", "DELETE", "ADD PROFILE" };
    char kt[24];
    if (p) snprintf(kt, sizeof kt, "%s", p->kind == PROFILE_RESTRICTED ? "SET NORMAL" : "SET LIMITED");
    else snprintf(kt, sizeof kt, "KIND");
    t[2] = kt;
    uint32_t col[5] = { RGB(0, 90, 160), RGB(0, 90, 160), RGB(0, 90, 160), RGB(160, 40, 40), RGB(0, 120, 60) };
    for (int i = 0; i < 5; i++)
        button_init_full(b[i], CONTENT_LEFT + 5 + (i % per_row) * (bw + BTN_GAP), y0 + (i / per_row) * (BTN_H + BTN_GAP),
                         bw, BTN_H, t[i], col[i], COLOR_WHITE, BTN_COLOR_HIGHLIGHT, 2);
    bool ops = st.valid && profiles_admin_ops_enabled(st.root_set);
    rename_btn.disabled = avatar_btn.disabled = kind_btn.disabled = !p;
    delete_btn.disabled = !p || !ops;
    add_btn.disabled = !ops;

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
    list_y = msg_y + 26;
    int per_row = CONTENT_WIDTH >= 600 ? 5 : 3;
    int nrows = (5 + per_row - 1) / per_row;
    list_bottom = CONTENT_Y + CONTENT_H - nrows * (BTN_H + BTN_GAP) - BTN_GAP;
    rows_vis = (list_bottom - list_y) / ROW_H;
    if (rows_vis < 1) rows_vis = 1;
    cols = (PROFILES_MAX + rows_vis - 1) / rows_vis;
    col_w = CONTENT_WIDTH / cols;
    build_buttons();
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
        }
    }
    button_draw(fb, &rename_btn);
    button_draw(fb, &avatar_btn);
    button_draw(fb, &kind_btn);
    button_draw(fb, &delete_btn);
    button_draw(fb, &add_btn);
}

/* --- dialog callbacks: they only queue, the blocking work runs in run_fullscreen --- */
static void ok_add(Config *cfg) { (void)cfg; queued = ACT_ADD; queued_fs = true; }
static void ok_delete(Config *cfg) { (void)cfg; queued = ACT_DELETE; queued_fs = true; }

static CpPageResult press_add(void) {
    int c = profiles_add_check(have_reg ? reg.count : 0);
    if (c == PROFILES_E_FULL) { cp_notice("PROFILES FULL", "THE MAXIMUM NUMBER OF PROFILES IS REACHED. DELETE ONE FIRST."); return CP_PAGE_IDLE; }
    if (!have_reg)
        cp_confirm("ADD PROFILE", "THE CURRENT PERSON'S GAMES,\nSAVES AND SETTINGS MOVE INTO\nPROFILE 1. PROFILE 2 IS NEW.", "CONTINUE", ok_add);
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
    if (button_update(&delete_btn, tx, ty, touching, now) && p) act = press_delete(p) == CP_PAGE_IDLE ? act : CP_PAGE_REDRAW;
    if (button_update(&add_btn, tx, ty, touching, now)) {
        CpPageResult r = press_add();
        if (r != CP_PAGE_IDLE) act = r;
    }
    return act;
}

/* The one authorization gate.  AUTH_ROOT: the root password, checked by the helper's auth-check (which asks for it
 * even in admin mode).  AUTH_PARENT: today the same root password check, because the parent PIN does not exist
 * yet. */
static bool profiles_authorize(Framebuffer *fb, TouchInput *touch, AuthScope scope) {
    char pw[PW_MAX + 2] = "", buf[PW_MAX + 4], out[64];
    const char *const av[] = { "auth-check", NULL };
    bool ok = false;
    if (scope == AUTH_PARENT) {
        /* SEAM: when the parent PIN exists, check it here (profiles_parent_pin_get) and return, falling back to the
         * root password only when no PIN is set. */
    }
    if (keyboard_enter_masked(fb, touch, cp_gamepad(), "ADMIN PASSWORD", pw, PW_MAX, KB_LAYOUT_FULL) == KB_RESULT_OK) {
        snprintf(buf, sizeof buf, "%s\n", pw);
        PrivState s = priv_state(priv_run(av, NULL, 0, buf, out, sizeof out), priv_client_last_error());
        if (s == PRIV_OK) ok = true;
        else if (s == PRIV_AUTH || s == PRIV_BAD_PASSWORD) cp_status("WRONG PASSWORD", false);
        else cp_status(priv_state_text(s), false);
    }
    wipe(pw, sizeof pw); wipe(buf, sizeof buf);
    return ok;
}

/* A name on the plain keyboard; false = cancelled or invalid (posted). */
static bool ask_name(Framebuffer *fb, TouchInput *touch, const char *title, char *name) {
    if (keyboard_enter(fb, touch, cp_gamepad(), title, name, PROFILE_NAME_MAX, KB_LAYOUT_FULL) != KB_RESULT_OK) return false;
    if (!profiles_name_valid(name)) { cp_status("NAME NOT ALLOWED", false); return false; }
    return true;
}

static bool authorize_edit(Framebuffer *fb, TouchInput *touch, ProfEdit what, const Profile *p) {
    ProfAuth need = profiles_edit_auth(what, is_own(p));
    if (need == PROF_AUTH_NONE) return true;
    return profiles_authorize(fb, touch, need == PROF_AUTH_ROOT ? AUTH_ROOT : AUTH_PARENT);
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
    if (!profiles_authorize(fb, touch, AUTH_ROOT)) return;
    if (!have_reg && !ask_name(fb, touch, "NAME OF PROFILE 1", first)) return;
    if (!ask_name(fb, touch, "NAME OF NEW PROFILE", name)) return;
    int avatar = (have_reg ? reg.count : 1) % AVATARS + 1;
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
    report(profiles_set_kind(id, to), "KIND CHANGED");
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
    if (!profiles_authorize(fb, touch, AUTH_ROOT)) return;
    report(profiles_delete(queued_id, arca_profile_id()), "PROFILE DELETED");
}

static void profiles_run_fullscreen(Framebuffer *fb, TouchInput *touch) {
    Action a = queued;
    queued = ACT_NONE;
    if (a == ACT_ADD) do_add(fb, touch);
    else if (a == ACT_RENAME) do_rename(fb, touch);
    else if (a == ACT_KIND) do_kind(fb, touch);
    else if (a == ACT_DELETE) do_delete(fb, touch);
    else if (a == ACT_AVATAR) { do_avatar(fb, touch); view = V_LIST; }
    refresh_status();
    refresh_reg();
    build_buttons();
}

static int profiles_focusables(UiRect *out, int max) {
    int n = 0;
    if (view == V_AVATAR) {
        for (int i = 0; i < AVATARS; i++) n = focus_add_button(out, n, max, &av_btn[i]);
        return focus_add_button(out, n, max, &av_cancel);
    }
    for (int i = 0; i < (have_reg ? reg.count : 0); i++) n = focus_add_button(out, n, max, &rows[i]);
    n = focus_add_button(out, n, max, &rename_btn);
    n = focus_add_button(out, n, max, &avatar_btn);
    n = focus_add_button(out, n, max, &kind_btn);
    n = focus_add_button(out, n, max, &delete_btn);
    return focus_add_button(out, n, max, &add_btn);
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
};
