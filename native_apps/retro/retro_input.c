/* retro input: USB keyboards and pads through input_scan, read as raw evdev.
 * Pads -> RETRO_DEVICE_JOYPAD/ANALOG ports 0..1 (SNES layout: Xbox A = B,
 * B = A, X = Y, Y = X).  Keyboard -> RETRO_DEVICE_KEYBOARD and the keyboard
 * callback; for a core that never asks for the keyboard it doubles as pad 0.
 * Mice (and a BT keyboard's touchpad) -> RETRO_DEVICE_MOUSE port 0: summed deltas, L/R/M, wheel.
 * Pause menu: pad Select+Start, or F12 (Esc too, unless the core is a computer with a keyboard);
 * while it is up, keys and pad edges become menu events (in_menu_ev) and the core sees nothing. */
#include "retro.h"
#include "input_scan.h"
#include "hardware.h"
#include "blank_decide.h"
#include "gamepad.h"
#include "retro_slots.h"
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MAXN 32   /* every /dev/input node input_scan visits (INPUT_SCAN_MAX_NODES) */
static InputNode nodes[MAXN]; static int nn;
static int pad_of[MAXN];                 /* node -> pad port; keyboards -1, mice -3, a pad past the served ports -2 */
static int kport[MAXN];                  /* keyboard node -> the port its keys-as-pad bits go to, -1 none */
static InputSlotTable slots;             /* the Input page's P1..P4 (slot_p1..p4), the port numbers; loaded at open */
static bool slots_on, assigned_computer; /* pins loaded; the in_computer the ports were assigned under */
static uint16_t joy[2]; static int16_t ana[2][2][2];
static int16_t trig[2][2];                 /* L2, R2 travel 0..32767 (analog triggers), per port */
static bool core_reads_stick;             /* the core asked for the left stick: no stick-to-d-pad fold */
static int amin[MAXN][8], amax[MAXN][8];
static uint8_t key[512];                  /* by RETROK */
static int kjoy[2];                       /* keyboard-as-pad bits, per port */
static bool menu_req, menu_on;
static uint8_t mq[16]; static int mq_n;     /* menu event queue */
static uint16_t pm[2];                      /* pad bits (incl. left stick) last poll, for edges */
static void mq_push(int e) { if (mq_n < 16) mq[mq_n++] = (uint8_t)e; }
/* Rescan only when the set of /dev/input nodes changes (input_scan.h): a blind 2 s rescan reopened
 * every unwanted node (a USB keyboard's media-key interface) each time, and one open of a USB HID
 * node costs ~55 ms on a Pi 400 (measured): 3+ frames late, dropped with their audio every 2 s. */
static InputSigGate node_gate;
static int mrx, mry, mx, my;              /* mouse: deltas gathering since the last poll, and the poll's */
static uint8_t mbtn, mwh, mwhp;           /* buttons L|R<<1|M<<2; wheel up|down<<1 gathering, and the poll's */
static int macy;                          /* menu: vertical mouse motion not yet turned into a step */
#define MENU_STEP 24                      /* mouse counts per menu step */
bool in_computer;
void (*in_kbd_cb)(bool, unsigned, uint32_t, uint16_t);

/* evdev KEY_* -> RETROK_* */
static uint16_t kmap[256];
static void kmap_init(void)
{
    static const char row1[] = "1234567890-=", rowq[] = "qwertyuiop[]", rowa[] = "asdfghjkl;'`",
                      rowz[] = "\\zxcvbnm,./";
    for (int i = 0; row1[i]; i++) kmap[2 + i] = (uint16_t)row1[i];
    for (int i = 0; rowq[i]; i++) kmap[16 + i] = (uint16_t)rowq[i];
    for (int i = 0; rowa[i]; i++) kmap[30 + i] = (uint16_t)rowa[i];
    for (int i = 0; rowz[i]; i++) kmap[43 + i] = (uint16_t)rowz[i];
    kmap[1] = 27; kmap[14] = 8; kmap[15] = 9; kmap[28] = 13; kmap[57] = 32; kmap[111] = 127;
    kmap[29] = 306; kmap[97] = 305; kmap[42] = 304; kmap[54] = 303; kmap[56] = 308; kmap[100] = 307;
    kmap[125] = 311; kmap[126] = 312; kmap[127] = 319; kmap[58] = 301; kmap[69] = 300; kmap[70] = 302;
    for (int i = 0; i < 10; i++) kmap[59 + i] = (uint16_t)(282 + i);       /* F1..F10 */
    kmap[87] = 292; kmap[88] = 293;                                         /* F11 F12 */
    kmap[103] = 273; kmap[108] = 274; kmap[106] = 275; kmap[105] = 276;
    kmap[110] = 277; kmap[102] = 278; kmap[107] = 279; kmap[104] = 280; kmap[109] = 281;
    static const uint8_t kp[10] = { 82, 79, 80, 81, 75, 76, 77, 71, 72, 73 };
    for (int i = 0; i < 10; i++) kmap[kp[i]] = (uint16_t)(256 + i);
    kmap[83] = 266; kmap[98] = 267; kmap[55] = 268; kmap[74] = 269; kmap[78] = 270; kmap[96] = 271;
    kmap[99] = 316; kmap[119] = 19;
}

static uint16_t mods(void)
{
    return (uint16_t)((key[303] || key[304] ? 1 : 0) | (key[305] || key[306] ? 2 : 0) |
                      (key[307] || key[308] ? 4 : 0) | (key[311] || key[312] ? 8 : 0));
}

static uint32_t ch_of(unsigned rk)
{
    if (rk >= 32 && rk < 127) {
        if (!(mods() & 1)) return rk;
        if (rk >= 'a' && rk <= 'z') return rk - 32;
        static const char a[] = "1234567890-=[];'`\\,./", b[] = "!@#$%^&*()_+{}:\"~|<>?";
        const char *p = strchr(a, (int)rk); return p ? (uint32_t)b[p - a] : rk;
    }
    return rk == 13 ? 13 : rk == 8 ? 8 : rk == 9 ? 9 : rk == 27 ? 27 : 0;
}

/* The ports of every pad and keyboard, from the Input page's player slots (retro_slots.h).  Redone
 * whenever the node set or in_computer changes; held bits are dropped, since a port may have moved. */
static void assign_ports(void)
{
    RetroDev d[MAXN]; int idx[MAXN], port[MAXN], n = 0;
    for (int i = 0; i < nn; i++) {
        bool pad = nodes[i].kind == INPUT_KIND_PAD;
        if (!pad && pad_of[i] != -1) continue;
        d[n].kbd = !pad;
        gamepad_ident_of_fd(nodes[i].fd, nodes[i].path, &d[n].id);
        idx[n++] = i;
    }
    if (!slots_on) { input_slots_clear(&slots); gamepad_pins_load(&slots, CONFIG_FILE_PATH); slots_on = true; }
    retro_assign_ports(&slots, d, n, in_computer, port);
    for (int k = 0; k < n; k++) {
        if (d[k].kbd) kport[idx[k]] = port[k]; else pad_of[idx[k]] = port[k] >= 0 ? port[k] : -2;
    }
    assigned_computer = in_computer;
    memset(joy, 0, sizeof joy); memset(ana, 0, sizeof ana); memset(trig, 0, sizeof trig); memset(kjoy, 0, sizeof kjoy);
}

/* Per-node setup of the nodes [old, nn) that a scan just added: kind, ports, axis ranges, the log line. */
static void scan_adopt(int old)
{
    for (int i = old; i < nn; i++) {
        pad_of[i] = nodes[i].kind == INPUT_KIND_MOUSE && !nodes[i].keys ? -3 : -1;
        kport[i] = -1;
        if (nodes[i].kind == INPUT_KIND_PAD) {
            for (int a = 0; a < 8; a++) {
                struct input_absinfo ai;
                amin[i][a] = -32768; amax[i][a] = 32767;
                if (ioctl(nodes[i].fd, EVIOCGABS(a), &ai) == 0 && ai.maximum > ai.minimum)
                    { amin[i][a] = ai.minimum; amax[i][a] = ai.maximum; }
            }
        }
    }
    assign_ports();
    for (int i = old; i < nn; i++) {
        bool pad = nodes[i].kind == INPUT_KIND_PAD;
        int port = pad ? pad_of[i] : pad_of[i] == -1 ? kport[i] : -1;
        char where[40] = "";
        if (pad_of[i] == -2) snprintf(where, sizeof where, " -> ignored (slot past port %d)", RETRO_PORTS - 1);
        else if (port >= 0) snprintf(where, sizeof where, " -> port %d (P%d)", port, port + 1);
        else if (!pad && pad_of[i] == -1) snprintf(where, sizeof where, in_computer ? " -> core keyboard" : " -> ignored (no pad port)");
        fprintf(stderr, "retro: input %s %s \"%s\"%s\n", nodes[i].path,
                pad ? "pad" : pad_of[i] == -3 ? "mouse" : "keyboard", nodes[i].name, where);
    }
}

/* The scan opens every node it does not keep and closes it again, and closing an evdev node waits for an
 * RCU grace period: ~60-90 ms a scan on a Pi 400, and the same for the close of a node that vanished (both
 * measured).  On the main loop that is 4-5 frames late and a drained audio ring (the ring then refills
 * only by the slow rate trim: sound breaking up for seconds).  So the scan and every close of a dropped
 * node run on one helper thread; the main loop only copies the list out and adopts what comes back.
 * Startup (in_open) scans synchronously: nothing is playing yet. */
/* No cap on keyboards or mice: a Unifying receiver behind a KVM brings five nodes, the screen mirror three,
 * and a cap of 4 mice skipped the mouse in use (measured on a Pi 400, 2026-12-11).  Pads: one per port. */
static const int scan_cap[INPUT_KIND_COUNT] = { 0, MAXN, MAXN, 2 };
static pthread_t helper; static bool helper_on;
static pthread_mutex_t hmu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hcv = PTHREAD_COND_INITIALIZER;
static bool h_quit, h_req, h_done, h_busy;     /* quit; scan requested; result waiting; main waits for a result */
static InputNode h_list[MAXN]; static int h_in, h_out;   /* request: the list at request time; result: that list plus new nodes */
static int h_close[MAXN], h_close_n;           /* fds of dropped nodes, closed by the helper */
static bool h_again;                           /* the node set changed while a scan was running */

static void *helper_main(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&hmu);
    for (;;) {
        while (!h_quit && !h_req && !h_close_n) pthread_cond_wait(&hcv, &hmu);
        while (h_close_n) { int fd = h_close[--h_close_n]; pthread_mutex_unlock(&hmu); close(fd); pthread_mutex_lock(&hmu); }
        if (h_req && h_quit) h_req = false;     /* quitting: a requested scan is skipped, pending closes still run */
        if (h_req) {
            InputNode l[MAXN]; int n = h_in;
            memcpy(l, h_list, sizeof l); h_req = false;
            pthread_mutex_unlock(&hmu);
            n = input_scan(l, n, MAXN, scan_cap);
            pthread_mutex_lock(&hmu);
            memcpy(h_list, l, sizeof l); h_out = n; h_done = true;
        }
        if (h_quit && !h_req && !h_close_n) break;
    }
    pthread_mutex_unlock(&hmu);
    return NULL;
}

static void scan(void)
{
    /* A BT keyboard with a pointer interface (the 5.1 combos) is one node classified MOUSE and is read
     * as a keyboard; its pointer events reach the mouse like a plain mouse's (pad_of -3). */
    int old = nn;
    nn = input_scan(nodes, nn, MAXN, scan_cap);
    scan_adopt(old);
}

/* Main loop, a changed node set: hand the scan to the helper (or do it here if there is none). */
static void scan_request(unsigned long sig)
{
    input_sig_gate_baseline(&node_gate, sig);       /* so the gate fires again only on a further change */
    if (!helper_on) { scan(); return; }
    pthread_mutex_lock(&hmu);
    if (h_busy) h_again = true;
    else {
        memcpy(h_list, nodes, sizeof nodes); h_in = nn;
        h_req = h_busy = true; h_done = false; h_again = false;
        pthread_cond_signal(&hcv);
    }
    pthread_mutex_unlock(&hmu);
}

/* Main loop: take a finished scan's new nodes (the ones past the list it was given). */
static void scan_collect(void)
{
    if (!helper_on) return;
    pthread_mutex_lock(&hmu);
    if (!h_done) { pthread_mutex_unlock(&hmu); return; }
    int old = nn;
    for (int k = h_in; k < h_out; k++) {
        if (nn < MAXN) nodes[nn++] = h_list[k];
        else close(h_list[k].fd);              /* cannot happen: the list never exceeds MAXN */
    }
    bool again = h_again;
    h_done = h_busy = h_again = false;
    pthread_mutex_unlock(&hmu);
    scan_adopt(old);
    if (again) scan_request(input_node_sig());
}

/* A node that vanished: forget it now, let the helper close the fd. */
static void node_drop(int i)
{
    if (helper_on) {
        pthread_mutex_lock(&hmu);
        if (h_close_n < MAXN) h_close[h_close_n++] = nodes[i].fd;
        else close(nodes[i].fd);               /* cannot happen: at most MAXN fds are open */
        pthread_cond_signal(&hcv);
        pthread_mutex_unlock(&hmu);
        nodes[i].fd = -1;
    }
    nn = input_scan_drop(nodes, nn, i);
}

void in_open(void)
{
    kmap_init(); scan(); input_sig_gate_baseline(&node_gate, input_node_sig());
    /* The helper starts with every signal masked, so SIGINT/SIGTERM/SIGHUP reach the main thread only. */
    sigset_t all, old;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &old);
    helper_on = pthread_create(&helper, NULL, helper_main, NULL) == 0;   /* on failure the scan stays on the main loop */
    pthread_sigmask(SIG_SETMASK, &old, NULL);
}

static int jbit_of(int code)
{
    switch (code) {
    case BTN_SOUTH: return 0;  case BTN_EAST: return 8;  case BTN_WEST: return 1;  case BTN_NORTH: return 9;
    case BTN_TL: return 10;    case BTN_TR: return 11;   case BTN_TL2: return 12;  case BTN_TR2: return 13;
    case BTN_SELECT: return 2; case BTN_START: return 3; case BTN_THUMBL: return 14; case BTN_THUMBR: return 15;
    case BTN_DPAD_UP: return 4; case BTN_DPAD_DOWN: return 5; case BTN_DPAD_LEFT: return 6; case BTN_DPAD_RIGHT: return 7;
    }
    return -1;
}

static int16_t norm(int i, int a, int v)
{
    long long r = amax[i][a] - amin[i][a];   /* 64-bit: long is 32 here and (v - min) * 65535 overflows past centre */
    long long n = ((long long)(v - amin[i][a]) * 65535) / (r ? r : 1) - 32768;   /* soft divide, rare */
    return (int16_t)(n < -32768 ? -32768 : n > 32767 ? 32767 : n);
}

static void kbd_joy(unsigned rk, bool down, int port)
{
    int b = -1;
    switch (rk) {
    case 273: b = 4; break; case 274: b = 5; break; case 276: b = 6; break; case 275: b = 7; break;
    case 'z': b = 0; break; case 'x': b = 8; break; case 'a': b = 1; break; case 's': b = 9; break;
    case 'q': b = 10; break; case 'w': b = 11; break; case 13: b = 3; break; case 303: case 8: b = 2; break;
    }
    if (b >= 0) { if (down) kjoy[port] |= 1 << b; else kjoy[port] &= ~(1 << b); }
}

void in_poll(void)
{
    double t = now_s();
    if (in_computer != assigned_computer) assign_ports();   /* the core asked for the keyboard: it leaves its pad slot */
    scan_collect();
    if (input_sig_gate_poll(&node_gate, (uint32_t)(t * 1000.0))) scan_request(input_node_sig());
    for (int i = 0; i < nn; i++) {
        struct input_event ev[32];
        ssize_t r;
        while ((r = read(nodes[i].fd, ev, sizeof ev)) > 0) {
            for (int e = 0; e < (int)(r / (ssize_t)sizeof ev[0]); e++) {
                struct input_event *x = &ev[e];
                int p = pad_of[i];
                /* Blanking (the common library's rules, as gamepad.c): a press, any motion, a hat press or a stick
                 * past its dead zone is activity; the event that wakes a dark panel is swallowed.  Releases and
                 * key repeats only restart the idle clock. */
                if (x->type == EV_KEY) {
                    if (x->value == 1) { if (hw_blank_note_activity()) continue; }
                    else hw_blank_keepalive();
                } else if (x->type == EV_REL) {
                    if (hw_blank_note_activity()) continue;
                } else if (x->type == EV_ABS && p >= 0 && x->code < 8) {
                    int a = x->code, lo = amin[i][a], hi = amax[i][a];
                    bool real = a == ABS_HAT0X || a == ABS_HAT0Y ? blank_abs_is_input(x->value, -1, 1, 0, 0)
                              : a == ABS_Z || a == ABS_RZ ? blank_abs_is_input(x->value, lo, hi, lo, 25)   /* triggers rest at the minimum */
                              : blank_abs_is_input(x->value, lo, hi, (lo + hi) / 2, 25);
                    if (real && hw_blank_note_activity()) continue;
                }
                if (x->type == EV_REL && p < 0) {       /* any mouse or keyboard-with-pointer node */
                    if (menu_on) {          /* the menu: wheel and motion step the selection */
                        if (x->code == REL_WHEEL) mq_push(x->value > 0 ? MEV_UP : MEV_DOWN);
                        else if (x->code == REL_Y && (macy += x->value) && abs(macy) >= MENU_STEP) { mq_push(macy > 0 ? MEV_DOWN : MEV_UP); macy = 0; }
                        continue;
                    }
                    if (x->code == REL_X) mrx += x->value;
                    else if (x->code == REL_Y) mry += x->value;
                    else if (x->code == REL_WHEEL) mwh |= x->value > 0 ? 1 : 2;
                    continue;
                }
                if (x->type == EV_KEY && p < 0 && x->code >= BTN_LEFT && x->code <= BTN_MIDDLE) {
                    int b = 1 << (x->code - BTN_LEFT);   /* BTN_LEFT, BTN_RIGHT, BTN_MIDDLE are consecutive */
                    if (menu_on) { if (x->value && x->code == BTN_LEFT) mq_push(MEV_OK); else if (x->value && x->code == BTN_RIGHT) mq_push(MEV_BACK); }   /* left = OK, right = Back */
                    else if (x->value) mbtn |= (uint8_t)b;
                    else mbtn &= (uint8_t)~b;
                    continue;
                }
                if (x->type == EV_KEY && p >= 0) {
                    int b = jbit_of(input_pad_key(nodes[i].pad_layout, x->code));
                    if (b >= 0) { if (x->value) joy[p] |= (uint16_t)(1 << b); else joy[p] &= (uint16_t)~(1 << b); }
                } else if (x->type == EV_ABS && p >= 0) {
                    int a = x->code;
                    if (a == ABS_HAT0X || a == ABS_HAT0Y) {
                        int lo = a == ABS_HAT0X ? 6 : 4, hi = lo + 1;
                        joy[p] &= (uint16_t)~((1 << lo) | (1 << hi));
                        if (x->value < 0) joy[p] |= (uint16_t)(1 << lo);
                        if (x->value > 0) joy[p] |= (uint16_t)(1 << hi);
                    } else if (a < 8) {
                        int16_t v = norm(i, a, x->value);
                        if (a == ABS_X) ana[p][0][0] = v; else if (a == ABS_Y) ana[p][0][1] = v;
                        else if (a == ABS_RX) ana[p][1][0] = v; else if (a == ABS_RY) ana[p][1][1] = v;
                        else if (a == ABS_Z || a == ABS_RZ) {
                            int b = a == ABS_Z ? 12 : 13;
                            if (v > 0) joy[p] |= (uint16_t)(1 << b); else joy[p] &= (uint16_t)~(1 << b);
                            trig[p][b - 12] = (int16_t)(((int)v + 32768) >> 1);   /* rest at the minimum = 0 */
                        }
                    }
                } else if (x->type == EV_KEY && p == -1 && x->code < 256 && x->value != 2) {
                    unsigned rk = kmap[x->code];
                    if (!rk) continue;
                    bool down = x->value != 0;
                    /* F12 and (pad-style cores only: a computer core needs Esc as a key) Esc open the
                     * menu and never reach the core; in the menu every key is a menu event */
                    if (menu_on || rk == 293 || (rk == 27 && !in_computer)) {
                        if (down && menu_on) {
                            int ev = rk == 273 ? MEV_UP : rk == 274 ? MEV_DOWN : rk == 276 ? MEV_LEFT : rk == 275 ? MEV_RIGHT :
                                     rk == 13 || rk == 271 ? MEV_OK : rk == 27 || rk == 293 || rk == 8 ? MEV_BACK : 0;
                            if (ev) mq_push(ev);
                        } else if (down) menu_req = true;
                        continue;
                    }
                    key[rk] = down;
                    if (!in_computer && kport[i] >= 0) kbd_joy(rk, down, kport[i]);
                    if (in_kbd_cb) in_kbd_cb(down, rk, down ? ch_of(rk) : 0, mods());
                }
            }
        }
        if (r < 0 && errno == ENODEV) {
            fprintf(stderr, "retro: input %s gone\n", nodes[i].path);
            if (pad_of[i] >= 0) joy[pad_of[i]] = 0;
            if (pad_of[i] == -1 && kport[i] >= 0) kjoy[kport[i]] = 0;
            for (int j = i; j + 1 < nn; j++) { pad_of[j] = pad_of[j + 1]; kport[j] = kport[j + 1];
                memcpy(amin[j], amin[j + 1], sizeof amin[j]); memcpy(amax[j], amax[j + 1], sizeof amax[j]); }
            node_drop(i); i--;
        }
    }
    mx = mrx; my = mry; mrx = mry = 0; mwhp = mwh; mwh = 0;   /* libretro mouse X/Y are deltas since the last poll */
    for (int p = 0; p < 2; p++) {
        uint16_t m = joy[p];
        if (ana[p][0][0] < -16000) m |= 1 << 6;
        if (ana[p][0][0] > 16000) m |= 1 << 7;
        if (ana[p][0][1] < -16000) m |= 1 << 4;
        if (ana[p][0][1] > 16000) m |= 1 << 5;
        uint16_t e = (uint16_t)(m & ~pm[p]);
        if ((m & 0xC) == 0xC && (pm[p] & 0xC) != 0xC) {        /* Select+Start, on the press edge */
            if (menu_on) mq_push(MEV_BACK); else menu_req = true;
        } else if (menu_on) {
            if (e & 0x10) mq_push(MEV_UP);
            if (e & 0x20) mq_push(MEV_DOWN);
            if (e & 0x40) mq_push(MEV_LEFT);
            if (e & 0x80) mq_push(MEV_RIGHT);
            if (e & 0x01) mq_push(MEV_OK);                      /* Xbox A */
            if (e & 0x100) mq_push(MEV_BACK);                   /* Xbox B */
        }
        pm[p] = m;
    }
    /* A held button, key or stick sends no events: it is activity for as long as it is held. */
    bool held = kjoy[0] || kjoy[1] || mbtn;
    for (int p = 0; p < 2 && !held; p++) held = pm[p] != 0;
    for (unsigned rk = 0; rk < 512 && !held; rk++) held = key[rk] != 0;
    if (held) hw_blank_keepalive();
}

void in_release(void)
{
    for (unsigned rk = 0; rk < 512; rk++)
        if (key[rk]) { key[rk] = 0; if (in_kbd_cb) in_kbd_cb(false, rk, 0, 0); }
    memset(kjoy, 0, sizeof kjoy); memset(joy, 0, sizeof joy); memset(ana, 0, sizeof ana);
    mrx = mry = mx = my = 0; mbtn = mwh = mwhp = 0;
}

void in_menu_mode(bool on) { menu_on = on; menu_req = false; mq_n = 0; macy = 0; }
int in_menu_ev(void)
{
    if (!mq_n) return 0;
    int e = mq[0]; memmove(mq, mq + 1, (size_t)--mq_n); return e;
}

int16_t in_state(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
    /* One keyboard for every port: Fuse reads it on port 2, the port it gives its Sinclair keyboard */
    if (dev == RDEV_KEYBOARD) { in_computer = true; return id < 512 ? key[id] : 0; }
    if (dev == RDEV_MOUSE) {                 /* ids: X, Y, LEFT, RIGHT, WHEELUP, WHEELDOWN, MIDDLE */
        if (port != 0) return 0;
        switch (id) {
        case 0: return (int16_t)mx;  case 1: return (int16_t)my;
        case 2: return mbtn & 1;     case 3: return (mbtn >> 1) & 1;  case 6: return (mbtn >> 2) & 1;
        case 4: return mwhp & 1;     case 5: return (mwhp >> 1) & 1;
        }
        return 0;
    }
    if (port > 1) return 0;
    unsigned bits = joy[port] | (!in_computer ? (unsigned)kjoy[port] : 0);
    /* The left stick also drives the d-pad, for cores that only read digital.  A core that reads the stick
     * itself gets it once: folded too, a Dreamcast game saw a bank left as a bank plus d-pad left (AeroWings
     * lowered its gear, Flycast on a Pi 400). */
    if (dev == RDEV_ANALOG && idx == 0) core_reads_stick = true;
    int16_t ax = ana[port][0][0], ay = ana[port][0][1];
    if (!core_reads_stick) {
        if (ax < -16000) bits |= 1 << 6;
        if (ax > 16000) bits |= 1 << 7;
        if (ay < -16000) bits |= 1 << 4;
        if (ay > 16000) bits |= 1 << 5;
    }
    if (dev == RDEV_JOYPAD) return id == 256 ? (int16_t)bits : (int16_t)(id < 16 ? (bits >> id) & 1 : 0);
    if (dev == RDEV_ANALOG && idx < 2 && id < 2) return ana[port][idx][id];
    if (dev == RDEV_ANALOG && idx == 2 && id < 16) {     /* RETRO_DEVICE_INDEX_ANALOG_BUTTON: 0..0x7fff */
        if ((id == 12 || id == 13) && trig[port][id - 12]) return trig[port][id - 12];   /* an analog trigger */
        return (bits >> id) & 1 ? 0x7fff : 0;             /* a digital button: fully pressed */
    }
    return 0;
}

bool in_menu_req(void) { return menu_req; }

void in_close(void)
{
    if (helper_on) {
        pthread_mutex_lock(&hmu); h_quit = true; pthread_cond_signal(&hcv); pthread_mutex_unlock(&hmu);
        pthread_join(helper, NULL); helper_on = false;
        if (h_done) for (int k = h_in; k < h_out; k++) close(h_list[k].fd);   /* a scan nobody collected */
    }
    while (nn > 0) nn = input_scan_drop(nodes, nn, nn - 1);
}
