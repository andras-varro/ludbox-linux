/*
 * Coffee Run - native C maze-chase game.
 *
 * An office courier collects coffee beans in a floor of cubicle walls while
 * four meeting invitations chase them.  Maze logic (generator, reachability,
 * chaser targets) is in cr_maze.h and is host-tested by tests/cr_maze_test.c.
 *
 * Rendering: the maze is drawn once into a cached pixel buffer (walls, floor,
 * beans); an eaten bean redraws only its own tile in that cache.  Each frame
 * blits the cache, then draws the espresso pellets and the moving sprites.
 * Input through the shared gamepad module (pad, keyboard, touch swipe).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <stdbool.h>
#include "../common/framebuffer.h"
#include "../common/touch_input.h"
#include "../common/common.h"
#include "../common/hardware.h"
#include "../common/highscore.h"
#include "../common/audio.h"
#include "../common/gamepad.h"
#include "../common/start_menu.h"
#include "cr_maze.h"

typedef enum { SCREEN_MENU, SCREEN_PLAYING, SCREEN_PAUSED, SCREEN_GAME_OVER } GameScreen;
typedef enum { PH_READY, PH_RUN, PH_DYING, PH_CLEARED } Phase;
enum { M_PEN, M_OUT, M_RUN, M_EYES };

typedef struct { int x, y, dir, prog; } Ent;       /* prog: 0..255 toward the next tile */
typedef struct { Ent e; int kind, mode; bool fright; uint32_t release_ms; } Chaser;

#define SUB 256
#define COL_FLOOR   RGB(22, 20, 30)
#define COL_WALL    RGB(72, 88, 118)
#define COL_WALL_HI RGB(120, 140, 175)
#define COL_PEN     RGB(46, 30, 58)
#define COL_BEAN    RGB(150, 100, 60)

static Framebuffer fb;
static TouchInput touch;
static GamepadManager gamepad;
static InputState input;
static Audio audio;
static StartMenu menu;
static int menu_start_idx, menu_exit_idx;
static ModalDialog pause_dialog;
static HighScoreTable hs_table;
static GameOverScreen gos;
static volatile bool running = true;
static GameScreen current_screen = SCREEN_MENU;
static Phase phase = PH_READY;

static CrMaze maze;
static uint8_t beans[CR_H][CR_W];                  /* 0 none, 1 bean, 2 espresso */
static int beans_left;
static int16_t dist_pen[CR_H][CR_W];               /* BFS to the pen centre */
static int16_t dist_out[CR_H][CR_W];               /* BFS to the tile outside the door */
static uint32_t *cache;                            /* maze pixels */
static int ts, ox, oy, cache_w, cache_h, hud_y;
static Ent player;
static int want = -1, facing = 1;
static Chaser chaser[CR_CH_COUNT];
static int level = 1, start_level = 1, lives = 3, score = 0, high_score = 0;
static int next_life_score = 10000, eat_chain = 0, bean_toggle = 0;
static uint32_t game_ms, phase_ms, fright_until, play_start_ms, last_ms;
static int swipe_x, swipe_y;
static bool swipe_on = false;

static void signal_handler(int sig) { (void)sig; running = false; }

/* ---- cache drawing -------------------------------------------------------- */

static void cfill(int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h; j++) {
        if (j < 0 || j >= cache_h) continue;
        for (int i = x; i < x + w; i++)
            if (i >= 0 && i < cache_w) cache[j * cache_w + i] = c;
    }
}

static void ccircle(int cx, int cy, int r, uint32_t c) {
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r) cfill(cx + i, cy + j, 1, 1, c);
}

static void draw_tile_cache(int x, int y) {
    int px = x * ts, py = y * ts;
    uint8_t t = maze.t[y][x];
    if (t == CR_WALL) {
        cfill(px, py, ts, ts, COL_WALL);
        if (y > 0 && maze.t[y - 1][x] != CR_WALL) cfill(px, py, ts, 2, COL_WALL_HI);
        if (x > 0 && maze.t[y][x - 1] != CR_WALL) cfill(px, py, 2, ts, COL_WALL_HI);
        return;
    }
    cfill(px, py, ts, ts, t == CR_PATH ? COL_FLOOR : COL_PEN);
    if (t == CR_DOOR) cfill(px, py + ts / 2 - 1, ts, 3, RGB(230, 120, 170));
    if (t == CR_PATH && beans[y][x] == 1) {
        int r = ts / 8 < 2 ? 2 : ts / 8;
        ccircle(px + ts / 2, py + ts / 2, r, COL_BEAN);
        cfill(px + ts / 2 - r / 2, py + ts / 2 - r / 2, r / 2 + 1, r / 2 + 1, RGB(200, 150, 100));
    }
}

static void build_cache(void) {
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++) draw_tile_cache(x, y);
}

static void layout(void) {
    hud_y = SCREEN_VISIBLE_TOP + 6;
    int top = hud_y + 24;
    int aw = fb.width - 8, ah = SCREEN_VISIBLE_BOTTOM - top - 4;
    int a = aw / CR_W, b = ah / CR_H;
    ts = a < b ? a : b;
    if (ts < 8) ts = 8;
    cache_w = ts * CR_W;
    cache_h = ts * CR_H;
    ox = (fb.width - cache_w) / 2;
    oy = top + (ah - cache_h) / 2;
    if (oy < top) oy = top;
    free(cache);
    cache = (uint32_t *)malloc((size_t)cache_w * (size_t)cache_h * sizeof(uint32_t));
}

/* ---- maze / level setup ---------------------------------------------------- */

static void bfs_field(int16_t f[CR_H][CR_W], int sx, int sy) {
    int q[CR_W * CR_H][2], qh = 0, qt = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++) f[y][x] = -1;
    f[sy][sx] = 0;
    q[qt][0] = sx; q[qt][1] = sy; qt++;
    while (qh < qt) {
        int x = q[qh][0], y = q[qh][1]; qh++;
        for (int d = 0; d < 4; d++) {
            int nx = x + CR_DX[d], ny = y + CR_DY[d];
            if (!cr_passable_chaser(&maze, nx, ny) || f[ny][nx] >= 0) continue;
            f[ny][nx] = (int16_t)(f[y][x] + 1);
            q[qt][0] = nx; q[qt][1] = ny; qt++;
        }
    }
}

/* Easing: the first levels are a warm-up. Espresso lasts longer, chasers move slower and
 * leave the pen later; from level 4 the original tuning applies. */
static int fright_ms(void) {
    int v = 9000 - (level - 1) * 800;
    return v < 3000 ? 3000 : v;
}

/* chaser tiles/s x1000 at 100 % speed; the courier runs at 1536 */
static int chaser_tps(void) {
    static const int t[4] = { 1150, 1250, 1350, 1400 };
    return t[(level > 4 ? 4 : level) - 1];
}

/* pen release delay scale in percent */
static uint32_t release_scale(void) {
    return level == 1 ? 200 : level == 2 ? 150 : 100;
}

static int speed_pct(void) {
    int l = level > 4 ? 4 : level;
    return 100 + (l - 1) * 5;
}

static void reset_positions(void) {
    player.x = CR_START_X; player.y = CR_START_Y; player.dir = -1; player.prog = 0;
    want = -1; facing = 1;
    static const int sx[CR_CH_COUNT] = { 10, 9, 10, 11 };
    static const int sy[CR_CH_COUNT] = { 7, 10, 10, 10 };
    static const uint32_t rel[CR_CH_COUNT] = { 0, 2500, 5000, 8000 };
    for (int i = 0; i < CR_CH_COUNT; i++) {
        chaser[i].kind = i;
        chaser[i].e.x = sx[i]; chaser[i].e.y = sy[i];
        chaser[i].e.dir = i == 0 ? 3 : 0;
        chaser[i].e.prog = 0;
        chaser[i].mode = i == 0 ? M_RUN : M_PEN;
        chaser[i].fright = false;
        chaser[i].release_ms = rel[i] * release_scale() / 100;
    }
    game_ms = 0;
    fright_until = 0;
    eat_chain = 0;
    phase = PH_READY;
    phase_ms = 0;
}

static void start_level_setup(int lv) {
    level = lv;
    cr_maze_build(&maze, lv);
    memset(beans, 0, sizeof beans);
    beans_left = 0;
    for (int y = 0; y < CR_H; y++)
        for (int x = 0; x < CR_W; x++)
            if (cr_open(&maze, x, y) && !(x == CR_START_X && y == CR_START_Y)) {
                beans[y][x] = 1;
                beans_left++;
            }
    /* espresso in the four corner cells (always open) */
    static const int px[4] = { 1, CR_W - 2, 1, CR_W - 2 };
    static const int py[4] = { 1, 1, CR_H - 2, CR_H - 2 };
    for (int i = 0; i < 4; i++)
        if (beans[py[i]][px[i]] == 1) beans[py[i]][px[i]] = 2;
    bfs_field(dist_pen, CR_PEN_X, CR_PEN_Y);
    bfs_field(dist_out, CR_DOOR_X, CR_DOOR_Y - 1);
    build_cache();
    reset_positions();
}

static void new_game(void) {
    lives = 3; score = 0; next_life_score = 10000;
    start_level_setup(start_level);
    play_start_ms = get_time_ms();
    last_ms = play_start_ms;
}

/* ---- movement ---------------------------------------------------------------- */

static void ent_pos256(const Ent *e, int *px, int *py) {
    int dx = e->dir >= 0 ? CR_DX[e->dir] : 0, dy = e->dir >= 0 ? CR_DY[e->dir] : 0;
    *px = e->x * SUB + dx * e->prog;
    *py = e->y * SUB + dy * e->prog;
}

static void ent_reverse(Ent *e) {
    if (e->dir < 0 || e->prog == 0) return;
    e->x += CR_DX[e->dir]; e->y += CR_DY[e->dir];
    e->prog = SUB - e->prog;
    e->dir = (e->dir + 2) & 3;
}

static int player_choose(Ent *e) {
    if (want >= 0 && cr_open(&maze, e->x + CR_DX[want], e->y + CR_DY[want])) return want;
    if (e->dir >= 0 && cr_open(&maze, e->x + CR_DX[e->dir], e->y + CR_DY[e->dir])) return e->dir;
    return -1;
}

static int phase_scatter(void) {
    /* scatter 7 s, chase 20 s, scatter 7, chase 20, scatter 5, chase for good */
    static const uint32_t edge[5] = { 7000, 27000, 34000, 54000, 59000 };
    for (int i = 0; i < 5; i++)
        if (game_ms < edge[i]) return (i & 1) == 0;
    return 0;
}

static int chaser_choose(Chaser *c) {
    Ent *e = &c->e;
    int cur = e->dir < 0 ? 0 : e->dir;
    if (c->mode == M_PEN) {
        if (game_ms >= c->release_ms) c->mode = M_OUT;
        else {
            int ok[4], n = 0;
            for (int d = 0; d < 4; d++) {
                int nx = e->x + CR_DX[d], ny = e->y + CR_DY[d];
                if (maze.t[ny][nx] == CR_PEN && d != ((cur + 2) & 3)) ok[n++] = d;
            }
            if (n == 0) return (cur + 2) & 3;
            return ok[(unsigned)rand() % (unsigned)n];
        }
    }
    if (c->mode == M_OUT || c->mode == M_EYES) {
        int16_t (*f)[CR_W] = c->mode == M_OUT ? dist_out : dist_pen;
        if (c->mode == M_OUT && maze.t[e->y][e->x] == CR_PATH) c->mode = M_RUN;
        else if (c->mode == M_EYES && e->x == CR_PEN_X && e->y == CR_PEN_Y) {
            c->mode = M_PEN; c->fright = false; c->release_ms = game_ms + 1000;
            return e->dir;
        } else {
            int best = -1, bv = 0x7fff;
            for (int d = 0; d < 4; d++) {
                int nx = e->x + CR_DX[d], ny = e->y + CR_DY[d];
                if (!cr_passable_chaser(&maze, nx, ny) || f[ny][nx] < 0) continue;
                if (f[ny][nx] < bv) { bv = f[ny][nx]; best = d; }
            }
            return best < 0 ? cur : best;
        }
    }
    /* M_RUN */
    int tx, ty, wander = 0;
    if (c->fright) wander = 1;
    else if (c->kind == CR_CH_WANDER && (rand() & 3)) wander = 1;
    if (phase_scatter() || (c->kind == CR_CH_PATROL && game_ms < 12000))
        cr_scatter_corner(c->kind, &tx, &ty);
    else cr_chase_target(c->kind, player.x, player.y, facing, &tx, &ty);
    return cr_pick_dir(&maze, e->x, e->y, cur, tx, ty, wander, (uint32_t)rand(), 0);
}

/* Moves e by dist (1/256 tiles); chooser is called at every tile centre. */
static void ent_move(Ent *e, int dist, Chaser *c) {
    while (dist > 0) {
        if (e->prog == 0) {
            int d = c ? chaser_choose(c) : player_choose(e);
            if (d < 0) { e->dir = -1; return; }
            e->dir = d;
        }
        int room = SUB - e->prog;
        if (dist >= room) {
            e->x += CR_DX[e->dir]; e->y += CR_DY[e->dir];
            e->prog = 0;
            dist -= room;
        } else { e->prog += dist; dist = 0; }
    }
}

/* ---- game events ------------------------------------------------------------- */

static void add_score(int pts) {
    score += pts;
    if (score >= next_life_score) { lives++; next_life_score += 10000; audio_success(&audio); }
    if (score > high_score) high_score = score;
}

static void begin_death(void) {
    phase = PH_DYING; phase_ms = game_ms;
    audio_fail(&audio);
}

static void finish_death(void) {
    lives--;
    if (lives <= 0) {
        current_screen = SCREEN_GAME_OVER;
        gameover_init(&gos, &fb, score, NULL, NULL, "COFFEE RUN", &hs_table, &touch, &gamepad);
        audio_gameover(&audio);
    } else reset_positions();
}

static void eat_at_player(void) {
    int px, py;
    ent_pos256(&player, &px, &py);
    int tx = (px + SUB / 2) / SUB, ty = (py + SUB / 2) / SUB;
    if (tx < 0 || ty < 0 || tx >= CR_W || ty >= CR_H || !beans[ty][tx]) return;
    int v = beans[ty][tx];
    beans[ty][tx] = 0;
    beans_left--;
    draw_tile_cache(tx, ty);
    if (v == 2) {
        add_score(50);
        audio_blip(&audio);
        fright_until = game_ms + (uint32_t)fright_ms();
        eat_chain = 0;
        for (int i = 0; i < CR_CH_COUNT; i++)
            if (chaser[i].mode != M_EYES) {
                chaser[i].fright = true;
                if (chaser[i].mode == M_RUN) ent_reverse(&chaser[i].e);
            }
    } else {
        add_score(10);
        audio_tone(&audio, (bean_toggle ^= 1) ? 900 : 1150, 30);
    }
    if (beans_left <= 0) { phase = PH_CLEARED; phase_ms = game_ms; audio_success(&audio); }
}

static void check_collisions(void) {
    int px, py;
    ent_pos256(&player, &px, &py);
    for (int i = 0; i < CR_CH_COUNT; i++) {
        Chaser *c = &chaser[i];
        if (c->mode == M_EYES || c->mode == M_PEN) continue;
        int cx, cy;
        ent_pos256(&c->e, &cx, &cy);
        if (abs(cx - px) > 150 || abs(cy - py) > 150) continue;
        if (c->fright) {
            eat_chain++;
            add_score(100 << (eat_chain > 4 ? 4 : eat_chain));
            c->mode = M_EYES; c->fright = false;
            audio_tone(&audio, 600 + 200 * eat_chain, 80);
        } else { begin_death(); return; }
    }
}

static void update_game(uint32_t dt) {
    if (current_screen != SCREEN_PLAYING) return;
    if (phase == PH_READY) {
        phase_ms += dt;                 /* READY counts its own time; game_ms waits */
        if (phase_ms > 1500) phase = PH_RUN;
        return;
    }
    game_ms += dt;
    if (phase == PH_DYING) { if (game_ms - phase_ms > 1200) finish_death(); return; }
    if (phase == PH_CLEARED) {
        if (game_ms - phase_ms > 1400) start_level_setup(level + 1);
        return;
    }
    if (fright_until && game_ms >= fright_until) {
        fright_until = 0;
        for (int i = 0; i < CR_CH_COUNT; i++) chaser[i].fright = false;
    }
    int pct = speed_pct();
    int pspd = 1536 * pct / 100;
    uint32_t left = dt;
    while (left > 0 && phase == PH_RUN) {
        uint32_t step = left > 16 ? 16 : left;
        left -= step;
        if (want >= 0 && player.dir >= 0 && want == ((player.dir + 2) & 3)) ent_reverse(&player);
        ent_move(&player, (int)(step * (uint32_t)pspd / 1000), NULL);
        if (player.dir >= 0) facing = player.dir;
        eat_at_player();
        for (int i = 0; i < CR_CH_COUNT; i++) {
            Chaser *c = &chaser[i];
            int tps = c->mode == M_EYES ? 3200 : c->fright ? 900 : (c->mode == M_PEN ? 700 : chaser_tps() * pct / 100);
            if (c->mode == M_OUT) tps = 1000;
            ent_move(&c->e, (int)(step * (uint32_t)tps / 1000), c);
        }
        if (phase == PH_RUN) check_collisions();
    }
}

/* ---- drawing ------------------------------------------------------------------ */

static void centre_px(const Ent *e, int *x, int *y) {
    int px, py;
    ent_pos256(e, &px, &py);
    *x = ox + (px * ts) / SUB + ts / 2;
    *y = oy + (py * ts) / SUB + ts / 2;
}

static void draw_player(void) {
    int x, y;
    centre_px(&player, &x, &y);
    int r = ts * 2 / 5;
    if (phase == PH_DYING) {
        int k = (int)((game_ms - phase_ms) * 100 / 1200);
        r = r * (100 - (k > 100 ? 100 : k)) / 100;
        if (r < 1) return;
    }
    fb_fill_circle(&fb, x, y + r / 4, r, RGB(0, 160, 165));              /* jacket */
    fb_fill_circle(&fb, x, y - r / 2, r * 2 / 3, RGB(235, 190, 150));    /* head */
    fb_fill_rect(&fb, x - r / 2, y - r - r / 6, r, r / 3, RGB(70, 45, 30)); /* hair */
    int cx = x + CR_DX[facing] * r, cy = y + r / 3 + CR_DY[facing] * r / 2;
    int cw = ts / 4 < 3 ? 3 : ts / 4;
    fb_fill_rect(&fb, cx - cw / 2, cy - cw / 2, cw, cw + 1, RGB(240, 240, 235));   /* cup */
    fb_fill_rect(&fb, cx - cw / 2, cy - cw / 2, cw, 2, RGB(120, 70, 30));          /* coffee */
}

static void draw_chaser(const Chaser *c, bool flash) {
    static const uint32_t col[CR_CH_COUNT] = {
        RGB(160, 90, 230), RGB(140, 210, 60), RGB(210, 160, 100), RGB(110, 150, 220) };
    int x, y;
    centre_px(&c->e, &x, &y);
    int w = ts * 4 / 5, h = ts * 3 / 5;
    uint32_t body = c->fright ? (flash ? RGB(235, 235, 240) : RGB(120, 120, 135)) : col[c->kind];
    int d = c->e.dir < 0 ? 0 : c->e.dir;
    if (c->mode != M_EYES) {
        fb_fill_rect(&fb, x - w / 2, y - h / 2, w, h, body);
        uint32_t flap = c->fright ? RGB(90, 90, 100) : RGB(250, 250, 245);
        fb_draw_line(&fb, x - w / 2, y - h / 2, x, y + 1, flap);
        fb_draw_line(&fb, x + w / 2 - 1, y - h / 2, x, y + 1, flap);
        fb_draw_rect(&fb, x - w / 2, y - h / 2, w, h, RGB(40, 40, 50));
    }
    int er = ts / 8 < 2 ? 2 : ts / 8;
    int ey = y + er / 2;
    for (int s = -1; s <= 1; s += 2) {
        int ex = x + s * w / 5;
        fb_fill_circle(&fb, ex, ey, er, COLOR_WHITE);
        fb_fill_circle(&fb, ex + CR_DX[d] * er / 2, ey + CR_DY[d] * er / 2, er / 2 + (er > 3), RGB(20, 20, 30));
    }
}

static void draw_play_field(void) {
    char t[48];
    snprintf(t, sizeof t, "SCORE %d", score);
    fb_draw_text(&fb, 8, hud_y, t, COLOR_WHITE, 2);
    snprintf(t, sizeof t, "LVL %d", level);
    text_draw_centered(&fb, fb.width / 2, hud_y + 8, t, COLOR_CYAN, 2);
    snprintf(t, sizeof t, "HI %d", high_score);
    fb_draw_text(&fb, fb.width - 8 - (int)strlen(t) * 12, hud_y, t, COLOR_YELLOW, 2);
    for (int i = 0; i < lives - 1 && i < 6; i++) {
        int lx = 8 + i * 16, ly = hud_y + 26;
        fb_fill_circle(&fb, lx + 6, ly, 5, RGB(0, 160, 165));
    }

    fb_blit_sprite(&fb, cache, cache_w, 0, 0, ox, oy, cache_w, cache_h, 0xFFFFFFFFu);
    if (((game_ms / 250) & 1) == 0 || phase != PH_RUN)
        for (int y = 0; y < CR_H; y++)
            for (int x = 0; x < CR_W; x++)
                if (beans[y][x] == 2) {
                    int cx = ox + x * ts + ts / 2, cy = oy + y * ts + ts / 2;
                    fb_fill_circle(&fb, cx, cy, ts * 2 / 5, RGB(200, 120, 40));
                    fb_fill_circle(&fb, cx, cy, ts / 4, RGB(90, 50, 20));
                }
    bool flash = fright_until && fright_until - game_ms < 1500 && ((game_ms / 150) & 1);
    for (int i = 0; i < CR_CH_COUNT; i++) draw_chaser(&chaser[i], flash);
    draw_player();
    if (phase == PH_READY)
        text_draw_centered(&fb, fb.width / 2, oy + CR_PEN_Y * ts + ts / 2 + 3 * ts, "READY", COLOR_YELLOW, 2);
    if (phase == PH_CLEARED && ((game_ms / 200) & 1))
        text_draw_centered(&fb, fb.width / 2, oy + CR_PEN_Y * ts + ts / 2 + 3 * ts, "FLOOR CLEARED", COLOR_GREEN, 2);
}

static void draw_game(void) {
    if (current_screen == SCREEN_MENU) { start_menu_draw(&menu, &fb); return; }
    fb_clear(&fb, COLOR_BLACK);
    draw_play_field();
    if (current_screen == SCREEN_PAUSED) { modal_dialog_draw(&pause_dialog, &fb); return; }
    if (current_screen == SCREEN_GAME_OVER) {
        TouchState st = touch_get_state(&touch);
        if (gameover_update(&gos, &fb, st.x, st.y, st.pressed, &input) == GAMEOVER_ACTION_MENU) {
            high_score = hs_table.count > 0 ? hs_table.entries[0].score : 0;
            start_menu_reopen(&menu, get_time_ms());
            current_screen = SCREEN_MENU;
        }
        return;
    }
    two_finger_hint_draw(&fb, get_time_ms() - play_start_ms, touch_present(&touch));
}

/* ---- input ---------------------------------------------------------------------- */

static void enter_pause(void) {
    current_screen = SCREEN_PAUSED;
    modal_dialog_set_focus(&pause_dialog, 0);
    modal_dialog_show(&pause_dialog);
}

static void handle_input(void) {
    touch_poll(&touch);
    bool two_finger = touch_take_two_finger_hold(&touch);
    TouchState st = touch_get_state(&touch);
    uint32_t now = get_time_ms();
    gamepad_poll(&gamepad, &input, st.x, st.y, st.pressed);
    gamepad_tick(&gamepad, now);

    if (current_screen == SCREEN_MENU) {
        int r = start_menu_update(&menu, &input, st.x, st.y, st.pressed || st.held,
                                  &gamepad, &audio, now);
        if (r == SM_EXIT || r == menu_exit_idx) { fb_fade_out(&fb); running = false; }
        else if (r == menu_start_idx) {
            new_game();
            current_screen = SCREEN_PLAYING;
        }
        return;
    }
    if (current_screen == SCREEN_GAME_OVER) return;
    if (input.buttons[BTN_ID_BACK].pressed && current_screen == SCREEN_PLAYING) { enter_pause(); return; }
    if (current_screen == SCREEN_PAUSED) {
        ModalDialogAction a = modal_dialog_input(&pause_dialog, &input, 0);
        if (a == MODAL_ACTION_NONE)
            a = modal_dialog_update(&pause_dialog, st.x, st.y, st.pressed, now);
        if (a == MODAL_ACTION_BTN0) { current_screen = SCREEN_PLAYING; last_ms = now; }
        else if (a == MODAL_ACTION_BTN1) {
            start_menu_reopen(&menu, now);
            current_screen = SCREEN_MENU;
        }
        return;
    }
    if (input.buttons[BTN_ID_PAUSE].pressed || two_finger) { enter_pause(); return; }

    /* keys and pad: the latest press is the wish; a held direction fills in */
    static const int ids[4] = { BTN_ID_UP, BTN_ID_RIGHT, BTN_ID_DOWN, BTN_ID_LEFT };
    int pressed_dir = -1, held_dir = -1;
    for (int d = 0; d < 4; d++) {
        if (input.buttons[ids[d]].pressed) pressed_dir = d;
        if (input.buttons[ids[d]].held && d != (player.dir < 0 ? -1 : player.dir)) held_dir = d;
    }
    if (pressed_dir >= 0) want = pressed_dir;
    else if (held_dir >= 0) want = held_dir;

    /* touch: a swipe turns; the origin follows the finger so a long drag can turn again */
    if (st.pressed) { swipe_on = true; swipe_x = st.x; swipe_y = st.y; }
    else if (st.held && swipe_on) {
        int dx = st.x - swipe_x, dy = st.y - swipe_y;
        int thr = ts > 20 ? ts : 20;
        if (abs(dx) > thr || abs(dy) > thr) {
            if (abs(dx) > abs(dy)) want = dx > 0 ? 1 : 3;
            else want = dy > 0 ? 2 : 0;
            swipe_x = st.x; swipe_y = st.y;
        }
    } else swipe_on = false;
}

/* ---- lifecycle -------------------------------------------------------------------- */

int main(int argc, char *argv[]) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *fb_device = "/dev/fb0";
    const char *touch_device = "/dev/input/touchscreen0";
    int npos = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            start_level = v < 1 ? 1 : v > 999 ? 999 : v;
        } else if (npos == 0) { fb_device = argv[i]; npos++; }
        else if (npos == 1) { touch_device = argv[i]; npos++; }
    }

    int lock_fd = acquire_instance_lock("coffee_run");
    if (lock_fd < 0) { fprintf(stderr, "coffee_run: another instance is already running\n"); return 1; }
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    hw_init();
    hw_set_backlight(100);
    hw_leds_off();
    audio_init(&audio);

    fb_set_bpp(fb_device, 32);
    if (fb_init(&fb, fb_device) < 0) { fprintf(stderr, "Failed to initialize framebuffer\n"); return 1; }
    if (touch_init(&touch, touch_device) < 0)
        fprintf(stderr, "no touch input, continuing from the gamepad and keyboard\n");
    touch_set_screen_size(&touch, fb.width, fb.height);
    touch_set_hide_multi(&touch, true);
    srand((unsigned)time(NULL));
    gamepad_init(&gamepad);

    layout();
    if (!cache) { fprintf(stderr, "out of memory\n"); return 1; }

    start_menu_init(&menu, "COFFEE RUN",
                    "D-PAD/ARROWS/SWIPE: MOVE\n"
                    "COLLECT BEANS, DODGE INVITES", get_time_ms());
    menu_start_idx = start_menu_add_action(&menu, "START");
    menu_exit_idx  = start_menu_add_action(&menu, "EXIT");
    start_menu_select(&menu, menu_start_idx, get_time_ms());
    modal_dialog_init(&pause_dialog, "PAUSED", NULL, 2);
    modal_dialog_set_button(&pause_dialog, 0, "RESUME", BTN_COLOR_PRIMARY, COLOR_WHITE);
    modal_dialog_set_button(&pause_dialog, 1, "EXIT", BTN_COLOR_DANGER, COLOR_WHITE);
    hs_init(&hs_table, "coffee_run");
    hs_load(&hs_table);
    high_score = hs_table.count > 0 ? hs_table.entries[0].score : 0;
    start_level_setup(start_level);
    last_ms = get_time_ms();

    bool needs_redraw = true;
    while (running) {
        GameScreen prev = current_screen;
        uint32_t now = get_time_ms();
        uint32_t dt = now - last_ms;
        last_ms = now;
        if (dt > 100) dt = 100;
        handle_input();
        update_game(dt);

        if (current_screen == SCREEN_PLAYING) needs_redraw = true;
        else if (current_screen != prev) needs_redraw = true;
        else {
            TouchState ts_ = touch_get_state(&touch);
            if (ts_.pressed || ts_.held) needs_redraw = true;
            for (int i = 0; i < BTN_ID_COUNT; i++)
                if (input.buttons[i].pressed) { needs_redraw = true; break; }
        }
        if (current_screen == SCREEN_GAME_OVER && gameover_needs_redraw(&gos, &input)) needs_redraw = true;
        if (current_screen == SCREEN_MENU && start_menu_needs_redraw(&menu)) needs_redraw = true;

        if (needs_redraw) { draw_game(); fb_swap(&fb); }
        audio_pump(&audio);
        usleep((needs_redraw || audio_pump_active(&audio)) ? FRAME_DELAY_ACTIVE_US : FRAME_DELAY_IDLE_US);
        needs_redraw = false;
    }

    hw_leds_off();
    hw_set_backlight(100);
    audio_close(&audio);
    gamepad_close(&gamepad);
    touch_close(&touch);
    fb_close(&fb);
    free(cache);
    return 0;
}
