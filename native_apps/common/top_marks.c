/* top_marks.c — the mark table, see top_marks.h.  One bar per process: the net and Bluetooth
 * samplers are file-static. */
#include "top_marks.h"
#include "net_mark.h"
#include "bt_mark.h"
#include "audio_mark.h"
#include <string.h>

static NetMark g_net;
static BtMark  g_bt;
static AudioMark g_audio;
static bool    g_on[TB_MARKS_MAX];

/* ---- network ---- */
static bool net_shown(const TopBar *t) { return t->net != TB_NET_NONE; }
static void net_open(TopBar *t) { (void)t; net_mark_init(&g_net); }
static bool net_tick(TopBar *t, uint32_t now) {
    if (!net_mark_tick(&g_net, now)) return false;
    t->net = g_net.kind;
    t->net_lit = g_net.lit;
    return true;
}
static void net_close(TopBar *t) { net_mark_close(&g_net); t->net = TB_NET_NONE; }
/* Wi-Fi for the fan, Network for the wired glyph. */
static const char *net_page(const TopBar *t) { return net_mark_is_wifi(t->net) ? "wi-fi" : "network"; }
static int net_w(void) { return TOP_BAR_NET_W; }

/* ---- Bluetooth ---- */
static bool bt_shown(const TopBar *t) { return t->bt != TB_BT_NONE; }
static void bt_open(TopBar *t) { (void)t; bt_mark_init(&g_bt); }
static bool bt_tick(TopBar *t, uint32_t now) {
    if (!bt_mark_tick(&g_bt, now)) return false;
    t->bt = g_bt.kind;
    return true;
}
static void bt_close(TopBar *t) { bt_mark_close(&g_bt); t->bt = TB_BT_NONE; }
static const char *bt_page(const TopBar *t) { (void)t; return "bluetooth"; }
static int bt_w(void) { return TOP_BAR_BT_W; }

/* ---- CPU chip: rides the clock's once-a-second sample (top_bar_info_sample), no tick of its own ---- */
static bool cpu_shown(const TopBar *t) { return t->cpu_on; }
static void cpu_open(TopBar *t) { t->cpu_on = true; top_bar_info_invalidate(t); /* sample at once */ }
static void cpu_close(TopBar *t) { t->cpu_on = false; }
static const char *cpu_page(const TopBar *t) { (void)t; return "monitor"; }

/* ---- speaker ---- */
static bool spk_shown(const TopBar *t) { return t->audio != TB_AUDIO_NONE; }
static void spk_open(TopBar *t) { (void)t; audio_mark_init(&g_audio); }
static bool spk_tick(TopBar *t, uint32_t now) {
    if (!audio_mark_tick(&g_audio, now)) return false;
    t->audio = g_audio.kind;
    t->audio_bt = g_audio.bt;
    return true;
}
static void spk_close(TopBar *t) { t->audio = TB_AUDIO_NONE; t->audio_bt = false; }
static const char *spk_page(const TopBar *t) { (void)t; return "audio"; }
static int spk_w(void) { return TOP_BAR_AUDIO_W; }

/* Order fixes the hit ids TB_NET, TB_BT, TB_CPU.  A NULL page makes a mark display-only. */
const TbMark top_marks[] = {
    { false, net_w, net_shown, top_bar_draw_net, "topbar_net", true,  net_open, net_tick, net_close, net_page },
    { false, bt_w,  bt_shown,  top_bar_draw_bt,  "topbar_bt",  true,  bt_open,  bt_tick,  bt_close,  bt_page },
    { true,  top_bar_cpu_chip_w, cpu_shown, top_bar_draw_cpu, "topbar_cpu", false, cpu_open, NULL, cpu_close, cpu_page },
    { false, spk_w, spk_shown, audio_mark_draw, "topbar_audio", true, spk_open, spk_tick, spk_close, spk_page },
};
const int top_marks_n = (int)(sizeof(top_marks) / sizeof(top_marks[0]));

void top_marks_attach(TopBar *t) {
    t->marks = top_marks;
    t->n_marks = top_marks_n;
}

void top_marks_sync(TopBar *t, const Config *cfg) {
    for (int i = 0; i < top_marks_n && i < TB_MARKS_MAX; i++) {
        bool want = config_get_bool(cfg, top_marks[i].key, top_marks[i].def);
        if (want && !g_on[i]) {
            if (top_marks[i].open) top_marks[i].open(t);
        } else if (!want && g_on[i]) {
            if (top_marks[i].close) top_marks[i].close(t);
        }
        g_on[i] = want;
    }
}

unsigned top_marks_tick(TopBar *t, uint32_t now_ms) {
    unsigned changed = 0;
    for (int i = 0; i < top_marks_n && i < TB_MARKS_MAX; i++)
        if (g_on[i] && top_marks[i].tick && top_marks[i].tick(t, now_ms)) changed |= 1u << i;
    return changed;
}

void top_marks_close(TopBar *t) {
    for (int i = 0; i < top_marks_n && i < TB_MARKS_MAX; i++)
        if (g_on[i]) {
            if (top_marks[i].close) top_marks[i].close(t);
            g_on[i] = false;
        }
}

unsigned top_marks_stops(const TopBar *t) {
    unsigned bar = 0;
    for (int i = 0; i < top_marks_n && i < TB_MARKS_MAX; i++)
        if (top_marks[i].page && top_marks[i].shown(t)) bar |= ICON_GRID_BAR_MARK(i);
    return bar;
}
