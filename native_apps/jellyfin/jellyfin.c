/*
 * jellyfin.c — Ludfin music client (Jellyfin server): wiring only.
 * Input -> JfEvent -> jf_step -> execute JfCmds (jf_api / audio / jf_login) -> draw.
 * All policy is in jf_core.c, all screens in jf_ui.c.  Leaving the app stops the music.
 */
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"
#include "framebuffer.h"
#include "touch_input.h"
#include "gamepad.h"
#include "hardware.h"
#include "pointer.h"
#include "audio.h"
#include "audio_out.h"
#include "logger.h"
#include "jf_app.h"
#include "jf_art.h"
#include "jf_ui.h"
#include "jf_visu.h"
#include "jf_queue_store.h"
#include "avrcp_player.h"

#define EVQ_MAX 8

static volatile sig_atomic_t running = 1;
static void signal_handler(int sig) { (void)sig; running = 0; }

/* Stereo for a USB or Bluetooth sink; the panel speaker is permanently mono, so asking the
 * server for two channels there only doubles the bytes and the CPU. */
static int sink_channels(void) { return audio_out_device_is_onboard() ? 1 : 2; }
static JfApp app;          /* static: see jf_core.h for the store sizes */
static JfApi api;
static Logger logger;      /* jf_api logs each request: kind, status, error, ms */
static JfUi  ui;
static Audio audio;
static bool  audio_ok;
static JfVisu visu;        /* the visualiser engine, alive only while the mode is open */
static bool  visu_on;      /* visu holds an initialised engine */
static int   visu_n = 2;   /* the integer upscale factor of the open visualiser */
static uint32_t visu_t0;   /* when it opened, for the exit hint */
static JfVisuPace visu_pace;   /* the detail decision of the open visualiser (pure; this file only measures) */
static unsigned visu_frames;   /* frames drawn this session, and the summed step + present ms, for the exit receipt */
static unsigned long visu_ms_sum;

/* The receipt of one visualiser session: the setting, where it ended, and the measured mean cost of one frame. */
static void visu_receipt(int setting)
{
    fprintf(stderr, JF_APP_BIN ": visualiser detail %s final n %d internal %dx%d mean frame %lu.%02lu ms (step+present) over %u frames\n",
            jf_visu_detail_name(setting), visu_n, jf_visu_w(&visu), jf_visu_h(&visu),
            visu_frames ? visu_ms_sum / visu_frames : 0UL, visu_frames ? (visu_ms_sum * 100UL / visu_frames) % 100UL : 0UL, visu_frames);
}
static bool  track_live;   /* a stream was started and its end is still to be reported */
static const AudioFdIo stream_io = { http_stream_read, http_stream_close };
static uint32_t track_t0;

/* The gains the equaliser panel opens with: the live stream's when it is open, else the saved setting. */
static void eq_now(int g[EQ_BANDS])
{
    if (audio_ok && audio_out_is_open(&audio.out)) audio_get_eq(&audio, g);
    else eq_config_read(CONFIG_FILE_PATH, g);
}

/* The enhancer settings the panel opens with: the live stream's when it is open, else the saved setting. */
static void enh_now(AudioEnh *e)
{
    if (audio_ok && audio_out_is_open(&audio.out)) audio_get_enh(&audio, e);
    else enh_config_read(CONFIG_FILE_PATH, e);
}

static JfEvent evq[EVQ_MAX];
static int evq_n;

/* The saved queue: written whenever the queue's content, order or current entry changes (a hash tells), and once more at
 * exit with the position.  A change is a user action or a track ending, never a frame. */
static uint32_t queue_sig;
static uint32_t queue_signature(void)
{
    uint32_t h = 2166136261u ^ (uint32_t)app.queue_n;
    h = (h ^ (uint32_t)app.queue_cur) * 16777619u;
    for (int i = 0; i < app.queue_n; i++)
        for (const char *p = app.queue[i].id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    return h;
}

/* The saved queue and the art cache belong to one server and user: delete both files (the decoded tiles in memory
 * are keyed by album id and age out on their own). */
static void purge_local(void)
{
    unlink(JF_QUEUE_PATH);
    DIR *d = opendir(JF_ART_CACHE_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        char p[256];
        if (e->d_name[0] == '.') continue;
        if (snprintf(p, sizeof p, "%s/%s", JF_ART_CACHE_DIR, e->d_name) < (int)sizeof p) unlink(p);
    }
    closedir(d);
}

static void queue_persist(int pos_ms)
{
    jf_queue_save(JF_QUEUE_PATH, app.queue, app.queue_n, app.queue_cur, pos_ms);
    queue_sig = queue_signature();
}

static void push(const JfEvent *e)
{
    if (evq_n < EVQ_MAX) evq[evq_n++] = *e;
}

static void push_type(JfEventType t, int played_ms)
{
    JfEvent e;
    memset(&e, 0, sizeof e);
    e.type = t;
    e.played_ms = played_ms;
    push(&e);
}

static char art_host[JF_HOST_MAX + 1];     /* the server the cover art is fetched from (set with the API) */
static int art_port;

static void execute(const JfCmds *cmds, uint32_t now)
{
    for (int i = 0; i < cmds->n; i++) {
        const JfCmd *c = &cmds->c[i];
        switch (c->type) {
        case JF_CMD_SET_SERVER:
            jf_api_set_server(&api, c->host, c->port);
            jf_api_set_tls(&api, c->tls);
            snprintf(art_host, sizeof art_host, "%s", c->host);
            art_port = c->port;
            jf_art_set_tls(c->tls);
            break;
        case JF_CMD_SET_AUTH:
            jf_api_set_auth(&api, JF_APP_NAME, JF_APP_NAME, app.login.device_id, app.login.token);
            jf_art_set_server(art_host, art_port, JF_APP_NAME, JF_APP_NAME, app.login.device_id, app.login.token);
            break;
        case JF_CMD_REQUEST:
            if (c->kind == JF_KIND_AUTH) {
                if (jf_api_enqueue_auth(&api, c->tag, c->user, c->password) < 0) {
                    JfEvent e;
                    memset(&e, 0, sizeof e);
                    e.type = JF_EV_RESULT;
                    e.res.kind = JF_KIND_AUTH; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY; e.res.fd = -1;
                    push(&e);
                }
                jf_wipe((void *)c->password, sizeof c->password);
            } else if (c->kind == JF_KIND_WRITE || c->kind == JF_KIND_USER || c->kind == JF_KIND_FORMAT) {
                int rc = c->kind == JF_KIND_WRITE ? jf_api_enqueue_write(&api, c->tag, c->method, c->path)
                                                  : c->kind == JF_KIND_FORMAT ? jf_api_enqueue_format(&api, c->tag, c->path)
                                                  : jf_api_enqueue_user(&api, c->tag, c->path);
                if (rc < 0) {
                    JfEvent e;
                    memset(&e, 0, sizeof e);
                    e.type = JF_EV_RESULT;
                    e.res.kind = c->kind; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY; e.res.fd = -1;
                    push(&e);
                }
            } else if (c->kind == JF_KIND_TAGS) {
                if (jf_api_enqueue_tags(&api, c->tag, c->path, c->range) < 0) {
                    JfEvent e;
                    memset(&e, 0, sizeof e);
                    e.type = JF_EV_RESULT;
                    e.res.kind = JF_KIND_TAGS; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY; e.res.fd = -1;
                    push(&e);
                }
            } else if (c->kind == JF_KIND_SAVE) {
                /* the ids are the queue's first c->n, or the picked ids; the core does not change either until this step ends */
                const char *ids[JF_SAVE_IDS_MAX];
                int n = c->n < JF_SAVE_IDS_MAX ? c->n : JF_SAVE_IDS_MAX;
                for (int k = 0; k < n; k++)
                    ids[k] = c->ids_src == JF_IDS_PICK ? app.pick_ids[k] : app.queue[k].id;
                if (jf_api_enqueue_save(&api, c->tag, c->name, app.login.user_id, ids, n) < 0) {
                    JfEvent e;
                    memset(&e, 0, sizeof e);
                    e.type = JF_EV_RESULT;
                    e.res.kind = JF_KIND_SAVE; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY; e.res.fd = -1;
                    push(&e);
                }
            } else if (jf_api_enqueue_list(&api, c->tag, c->path, c->list) < 0) {
                JfEvent e;
                memset(&e, 0, sizeof e);
                e.type = JF_EV_RESULT;
                e.res.kind = JF_KIND_LIST; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY;
                e.res.list = c->list; e.res.fd = -1;
                push(&e);
            }
            break;
        case JF_CMD_CANCEL:
            jf_api_cancel_kind(&api, c->kind);
            break;
        case JF_CMD_PLAY_STREAM:
            if (jf_api_enqueue_stream(&api, c->tag, c->path) < 0) {
                JfEvent e;
                memset(&e, 0, sizeof e);
                e.type = JF_EV_RESULT;
                e.res.kind = JF_KIND_STREAM; e.res.tag = c->tag; e.res.err = JF_ERR_BADREPLY; e.res.fd = -1;
                push(&e);
            }
            break;
        case JF_CMD_START_AUDIO:
            if (audio_ok && audio_music_start_fd(&audio, c->fd, c->channels == 2 ? 2 : 1)) {
                audio_music_set_gain(&audio, c->norm_mdb, 0);
                track_live = true;
                track_t0 = now;
                push_type(JF_EV_STREAM_STARTED, 0);
            } else {
                http_stream_close(c->fd);
                push_type(JF_EV_TRACK_ENDED, 0);
            }
            break;
        case JF_CMD_CLOSE_FD:
            http_stream_close(c->fd);
            break;
        case JF_CMD_STOP:
            track_live = false;
            if (audio_ok) audio_music_stop(&audio);
            break;
        case JF_CMD_SET_VOLUME:
            app.volume_step = audio_system_volume_set(audio_ok ? &audio : NULL, c->n);
            break;
        case JF_CMD_SAVE_LOGIN:
            jf_login_save(&app.login, JF_CONF_PATH);
            jf_settings_save(&app.login, JF_SETTINGS_PATH);
            break;
        case JF_CMD_CLEAR_LOGIN:
            jf_login_clear(&app.login, JF_CONF_PATH);
            break;
        case JF_CMD_PURGE_LOCAL:
            purge_local();
            break;
        case JF_CMD_EXIT:
            running = 0;
            break;
        default:
            break;
        }
    }
}

static void step_event(const JfEvent *ev, uint32_t now)
{
    static JfCmds cmds;
    JfEvent e2 = *ev;
    if (e2.type == JF_EV_PAUSE || e2.type == JF_EV_PREV) e2.played_ms = jf_position_ms(&app, track_live ? (int)(now - track_t0) : 0);
    jf_step(&app, &e2, &cmds);
    execute(&cmds, now);
    if (queue_signature() != queue_sig) queue_persist(0);
    jf_ui_mark_dirty(&ui);
}

int main(int argc, char *argv[])
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *fb_device = (argc > 1) ? argv[1] : "/dev/fb0";
    const char *touch_device = (argc > 2) ? argv[2] : "/dev/input/touchscreen0";

    int lock_fd = acquire_instance_lock(JF_APP_BIN);
    if (lock_fd < 0) {
        fprintf(stderr, JF_APP_BIN ": another instance is already running\n");
        return 1;
    }
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    hw_init();
    hw_set_backlight(100);

    fb_set_bpp(fb_device, 32);
    Framebuffer fb;
    if (fb_init(&fb, fb_device) < 0) {
        fprintf(stderr, JF_APP_BIN ": cannot open framebuffer %s\n", fb_device);
        return 1;
    }
    fb_clear(&fb, COLOR_BLACK);
    text_draw_centered(&fb, fb.width / 2, fb.height / 2, "LOADING...", COLOR_WHITE, 3);
    fb_swap(&fb);
    TouchInput touch;
    if (touch_init(&touch, touch_device) < 0) {
        fprintf(stderr, "no touch input, continuing from the gamepad and keyboard\n");
    }
    touch_set_screen_size(&touch, fb.width, fb.height);

    GamepadManager gp;
    gamepad_init(&gp);
    AvrcpPlayer *avrcp = avrcp_player_open();   /* the speaker's AVRCP buttons: BlueZ needs a registered player to know the state (NULL: no bus, carry on) */
    Pointer ptr;
    pointer_init(&ptr);

    /* A deeper cushion than the games' ~139 ms against UI frames that stall the
     * loop: 350 ms asks for 8 periods of 2048, which the ring cap (half of 16
     * periods) grants exactly at 44100 Hz (~372 ms).  The price is that pause,
     * seek, volume and EQ are heard that much later: queued audio plays out. */
    audio_out_set_lead_ms(350);
    audio_ok = audio_init(&audio) == 0;
    audio_set_fd_io(&audio, &stream_io);   /* https streams read through the TLS layer */
    if (!audio_ok) fprintf(stderr, JF_APP_BIN ": no audio output\n");

    jf_app_init(&app);
    app.volume_step = audio_system_volume_get(&audio);
    jf_seed(&app, (uint32_t)time(NULL) * 2654435761u);
    {   /* the saved queue comes back paused at its track: nothing plays until PLAY.  The list-length setting is read first, so a
         * queue saved under a longer setting is cut to the one now in force (the START event loads the same file again). */
        static JfLogin early;
        jf_settings_load(&early, JF_SETTINGS_PATH);
        app.login.list_len = early.list_len;
        jf_list_len_apply(&app);
        static JfItem saved[JF_QUEUE_MAX];
        int cur = 0, pos = 0;
        int n = jf_queue_load(JF_QUEUE_PATH, saved, JF_QUEUE_MAX, &cur, &pos);
        if (n > 0) jf_queue_restore(&app, saved, n, cur, pos);
        queue_sig = queue_signature();
    }
    app.sink_channels_fn = sink_channels;
    if (jf_api_init(&api) != 0) {
        fprintf(stderr, JF_APP_BIN ": out of memory\n");
        fb_close(&fb);
        return 1;
    }
    logger_init(&logger, JF_APP_BIN, LOG_LEVEL_INFO, false);
    arca_mkdirs(JF_DATA_DIR);   /* the user's data and config dirs: created before the first write */
    arca_mkdirs(JF_CONF_DIR);
    api.log = &logger;
    jf_ui_init(&ui, &fb, &touch, &gp, &app);
    ui.eq_gains_fn = eq_now;
    ui.enh_now_fn = enh_now;
    jf_art_init(JF_ART_CACHE_DIR, JF_UI_ART);

    {
        JfEvent *e = &evq[0];
        memset(e, 0, sizeof *e);
        e->type = JF_EV_START;
        char login_path[256];
        arca_pick_readable(login_path, sizeof login_path, JF_CONF_PATH, JF_CONF_OLD_PATH);
        jf_login_load(&e->login, login_path, "");
        jf_settings_load(&e->login, JF_SETTINGS_PATH);
        evq_n = 1;
    }

    unsigned art_gen = jf_art_generation();
    InputState in;
    memset(&in, 0, sizeof in);
    bool first = true;
    bool keep_awake = false;   /* hw_blank_set_enabled(false) is in force */

    while (running) {
        uint32_t now = get_time_ms();

        if (audio_ok) audio_pump(&audio);

        touch_poll(&touch);
        TouchState ts = touch_get_state(&touch);
        gamepad_poll(&gp, &in, 0, 0, false);
        gamepad_tick(&gp, now);
        bool navkey = false;
        for (int i = 0; i < BTN_ID_COUNT; i++) if (btn_step(&in.buttons[i])) navkey = true;
        pointer_update(&ptr, &in, ts.pressed, navkey, &ts);

        {   /* the visualiser's gestures: the hold latch is taken every frame so it never goes stale */
            bool hold = touch_take_two_finger_hold(&touch);
            jf_ui_visu_touch(&ui, touch.mt_hiding, hold && jf_ui_visu_active(&ui));
        }
        static JfEvent uev[4];
        int un = first ? 0 : jf_ui_input(&ui, &ts, &in, &ptr, now, uev, 4);
        first = false;
        {   /* the list view as the finger left it, before this frame's events can open something */
            int vt, vc;
            if (jf_ui_view(&ui, &vt, &vc)) jf_note_view(&app, vt, vc);
        }
        for (int i = 0; i < un; i++) push(&uev[i]);
        {   /* Bluetooth media keys (an Echo's "pause" / "resume" / "next"), on every screen, through the buttons' own events */
            InputMedia mk;
            while ((mk = gamepad_take_media(&gp)) != INPUT_MEDIA_NONE) {
                JfEvent me;
                if (jf_media_event(&app, mk, jf_position_ms(&app, track_live ? (int)(now - track_t0) : 0), &me)) push(&me);
            }
            while ((mk = avrcp_player_poll(avrcp, now)) != INPUT_MEDIA_NONE) {   /* the same actions, from the speaker's registered-player method calls */
                JfEvent me;
                if (jf_media_event(&app, mk, jf_position_ms(&app, track_live ? (int)(now - track_t0) : 0), &me)) push(&me);
            }
        }
        {   /* the equaliser panel: every edit is heard at once, DONE also saves */
            int eg[EQ_BANDS];
            bool esave;
            if (jf_ui_eq_take(&ui, eg, &esave)) {
                if (audio_ok) audio_set_eq(&audio, eg);
                if (audio_ok) audio_set_enh(&audio, jf_ui_enh_out(&ui));
                if (esave) eq_panel_store_file_both(CONFIG_FILE_PATH, eg, jf_ui_enh_out(&ui));
            }
        }

        static JfResult res;
        jf_art_poll(now);
        if (jf_art_generation() != art_gen) { art_gen = jf_art_generation(); jf_ui_mark_dirty(&ui); }
        while (jf_api_poll(&api, &res)) {
            JfEvent e;
            memset(&e, 0, sizeof e);
            e.type = JF_EV_RESULT;
            e.res = res;
            push(&e);
            memset(&res, 0, sizeof res);
        }

        if (track_live && audio_ok && !audio_music_active(&audio)) {
            track_live = false;
            push_type(JF_EV_TRACK_ENDED, (int)(now - track_t0));
        }
        jf_ui_set_played(&ui, jf_position_ms(&app, track_live ? (int)(now - track_t0) : 0));

        for (int i = 0; i < evq_n; i++) {
            JfEvent *e = &evq[i];
            JfEvent copy = *e;
            step_event(&copy, now);      /* may push more; evq_n grows */
            jf_wipe(&copy.password, sizeof copy.password);
            jf_wipe(&e->password, sizeof e->password);
        }
        evq_n = 0;
        /* the state BlueZ tells the speaker, derived from the core each frame (the call dedupes) */
        avrcp_player_set_status(avrcp, (app.play_state == JF_PLAY_PLAYING || app.play_state == JF_PLAY_FETCHING) ? AVRCP_PLAYING
                                       : app.play_state == JF_PLAY_PAUSED ? AVRCP_PAUSED : AVRCP_STOPPED);

        /* The full-screen visualiser (jf_ui_visu_active): the loop, not jf_ui_draw, feeds and presents it.  The engine and the
         * audio tap live between the opening and the closing edge; the panel stays awake only while music PLAYS. */
        bool vis = jf_ui_visu_active(&ui);
        if (vis && !visu_on) {
            /* The engine runs on the display's own surface where there is one (a Pi on HDMI; the RW20 call is a no-op),
             * at a modest internal size scaled up by an integer factor.  The surface change is a few ms of remap and does
             * not touch the audio pump, which keeps running below. */
            fb_set_native(&fb, true);
            touch_set_screen_size(&touch, fb.width, fb.height);
            jf_visu_pace_init(&visu_pace, app.login.visu_detail, (int)fb.width);
            visu_n = visu_pace.n; visu_frames = 0; visu_ms_sum = 0;
            visu_on = jf_visu_init(&visu, jf_visu_side((int)fb.width, visu_n), jf_visu_side((int)fb.height, visu_n));
            if (visu_on) { jf_visu_seed(&visu, (uint32_t)time(NULL) * 2654435761u ^ (uint32_t)now ^ ((uint32_t)getpid() << 16)); visu_t0 = now; touch_set_hide_multi(&touch, true); jf_visu_set_flash(&visu, app.login.visu_flash != 0); }
            if (!visu_on) {
                fprintf(stderr, JF_APP_BIN ": visualiser out of memory\n"); ui.visu_up = false; ui.dirty = true; vis = false;
                fb_set_native(&fb, false);
                touch_set_screen_size(&touch, fb.width, fb.height);
                pointer_invalidate(&ptr);
            }
        } else if (!vis && visu_on) {
            visu_receipt(app.login.visu_detail);
            jf_visu_free(&visu);
            touch_set_hide_multi(&touch, false);   /* the setting is restored with the mode */
            visu_on = false;
            if (audio_ok) audio_out_tap_enable(&audio.out, false);
            fb_set_native(&fb, false);             /* back to the UI's own 800x480; the full repaint below owns the new surface */
            touch_set_screen_size(&touch, fb.width, fb.height);
            ui.dirty = true;
            pointer_invalidate(&ptr);
        }
        {
            bool keep = jf_visu_keeps_awake(vis, app.play_state);
            if (keep != keep_awake) {
                if (!keep) hw_blank_keepalive();   /* restart the idle clock, or the first poll would blank at once */
                hw_blank_set_enabled(!keep);
                keep_awake = keep;
            }
        }
        if (vis) {
            int16_t smp[512];
            int sn = 0;
            if (audio_ok && audio_out_is_open(&audio.out)) {
                audio_out_tap_enable(&audio.out, true);   /* every iteration: a reopen resets the tap */
                sn = audio_out_tap_read(&audio.out, smp, 512);
            }
            jf_visu_set_flash(&visu, app.login.visu_flash != 0);
            if (jf_ui_visu_take_next(&ui)) jf_visu_next_scene(&visu, now);
            uint32_t f0 = get_time_ms();
            jf_visu_step(&visu, smp, sn, now);
            fb_present_indexed(&fb, jf_visu_image(&visu), jf_visu_w(&visu), jf_visu_h(&visu), jf_visu_palette(&visu), visu_n);
            int fms = (int)(get_time_ms() - f0);   /* step + present, monotonic */
            visu_frames++; visu_ms_sum += (unsigned long)(fms < 0 ? 0 : fms);
            int nn = jf_visu_pace(&visu_pace, fms);
            if (nn != visu_n) {   /* less detail: rebuild the engine at the new size, keeping the scene on screen */
                int sf, sw, sp;
                jf_visu_scene(&visu, &sf, &sw, &sp);
                jf_visu_free(&visu);
                visu_n = nn;
                visu_on = jf_visu_init(&visu, jf_visu_side((int)fb.width, nn), jf_visu_side((int)fb.height, nn));
                if (visu_on) { jf_visu_seed(&visu, (uint32_t)time(NULL) * 2654435761u ^ (uint32_t)now); jf_visu_set_scene(&visu, sf, sw, sp); jf_visu_set_flash(&visu, app.login.visu_flash != 0); }
                else { fprintf(stderr, JF_APP_BIN ": visualiser out of memory\n"); ui.visu_up = false; ui.dirty = true; touch_set_hide_multi(&touch, false); fb_set_native(&fb, false); touch_set_screen_size(&touch, fb.width, fb.height); pointer_invalidate(&ptr); continue; }
            }
            if (now - visu_t0 < TWO_FINGER_HINT_MS) {   /* the exit hint: drawn into the back buffer, then copied over the front one (the present above bypasses it) */
                const char *hint = touch_present(&touch) ? "HOLD TWO FINGERS TO EXIT" : "PRESS B OR ESC TO EXIT";
                int hs = 2 * fb_ui_scale_pct() / 100;   /* physical size on a native surface */
                if (hs < 2) hs = 2;
                int hw = text_measure_width(hint, hs) + fb_ui_px_x(32), hh = text_measure_height(hs) + fb_ui_px_y(24);
                int hx = (int)fb.width / 2 - hw / 2, hy = SCREEN_SAFE_BOTTOM - hh - fb_ui_px_y(16);
                fb_fill_rect(&fb, hx, hy, hw, hh, COLOR_BLACK);
                text_draw_centered(&fb, (int)fb.width / 2, hy + hh / 2, hint, COLOR_WHITE, hs);
                fb_swap_rect(&fb, hx, hy, hw, hh);
            }
            pointer_invalidate(&ptr);   /* the present overwrote the cursor; none is painted while this is up */
            {   /* the rest of the frame period after what this iteration already spent (floor 2 ms so the loop still yields) */
                int spent_us = (int)(get_time_ms() - now) * 1000, left = FRAME_DELAY_ACTIVE_US - spent_us;
                usleep(left < 2000 ? 2000 : left);
            }
            continue;
        }

        bool redraw = jf_ui_take_dirty(&ui);
        if (redraw) {
            jf_ui_draw(&ui);
            fb_swap(&fb);
            pointer_invalidate(&ptr);
            pointer_paint(&ptr, &fb);
        }
        UiRect info_r;
        bool info_up = !redraw && jf_ui_take_info(&ui, &info_r);
        if (info_up) {   /* the bar's text alone, already presented: put the cursor back over it */
            pointer_repaint(&ptr);
            pointer_paint(&ptr, &fb);
        }
        bool ptr_moved = !redraw && !info_up && pointer_paint(&ptr, &fb);
        fb_overtemp_poll(&fb);
        bool active = redraw || ptr_moved || app.busy || jf_art_busy() || lv_needs_frames(&ui.lv) || (audio_ok && audio_pump_active(&audio));
        usleep(active ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US);
    }

    if (app.queue_n > 0)   /* the position the track was left at, so a restart resumes there */
        queue_persist(jf_position_ms(&app, track_live ? (int)(get_time_ms() - track_t0) : 0));
    if (audio_ok) {
        audio_music_stop(&audio);
        for (int i = 0; i < 20; i++) { audio_pump(&audio); usleep(16667); }
        audio_close(&audio);
    }
    if (visu_on) { visu_receipt(app.login.visu_detail); jf_visu_free(&visu); visu_on = false; }
    if (keep_awake) hw_blank_set_enabled(true);
    jf_art_shutdown();
    jf_api_free(&api);
    logger_close(&logger);
    jf_ui_free(&ui);
    jf_login_wipe(&app.login);
    hw_leds_off();
    avrcp_player_close(avrcp);
    gamepad_close(&gp);
    touch_close(&touch);
    fb_close(&fb);
    return 0;
}
