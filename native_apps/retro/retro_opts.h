/* retro_opts: the per-game options page, pure part.  No file, no framebuffer.
 *
 * ONE table, retro_opt_table: core name -> core option key, label on screen, the values it cycles
 * through.  A new core's page is rows added here and nothing else.  A row with restart=1 is
 * stored and sent to the core, but the page says the change applies on restart (the core reads
 * it only while it starts).  Test: tests/retro_opts_test.c. */
#ifndef RETRO_OPTS_H
#define RETRO_OPTS_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

struct retro_opt_row {
    const char *core;      /* corename as retro_main.c derives it: "flycast" for flycast_libretro.so */
    const char *key;       /* the core's own option key */
    const char *label;     /* shown on the page */
    const char *values;    /* '|' separated, in cycling order */
    bool restart;          /* applies at the next start of the game only */
};

static const struct retro_opt_row retro_opt_table[] = {
    { "flycast", "reicast_frame_skipping",    "Frame skipping",    "disabled|1|2|3|4|5|6", false },
    { "flycast", "reicast_auto_skip_frame",   "Auto frame skip",   "disabled|some|more",   false },
    { "flycast", "reicast_internal_resolution", "Resolution",      "320x240|640x480",      true  },
    { "dosbox_pure", "dosbox_pure_cycles",      "CPU speed",        "auto|max|315|1320|4720|13400|77000", false },
    { "dosbox_pure", "dosbox_pure_cpu_type",    "CPU type",         "auto|386|386_slow|486_slow|pentium_slow", true },
    { "dosbox_pure", "dosbox_pure_memory_size", "Memory (MB)",      "4|8|16|32|64",         true  },
    { "dosbox_pure", "dosbox_pure_machine",     "Graphics chip",    "svga|vga|ega|cga",     true  },
    { "dosbox_pure", "dosbox_pure_sblaster_type", "Sound card",     "sb16|sbpro1|sb2|sb1|gb|none", false },
    /* keys and values are those of the pinned core's libretro_core_options.h (v1.20.4); the resolution is capped at 4x, which a Pi 4 cannot fill anyway */
    { "ppsspp", "ppsspp_internal_resolution", "Resolution",      "480x272|960x544|1440x816|1920x1088", false },
    { "ppsspp", "ppsspp_frameskip",           "Frame skipping",  "disabled|1|2|3|4|5|6|7|8", false },
    { "ppsspp", "ppsspp_auto_frameskip",      "Auto frame skip", "disabled|enabled", false },
    { "ppsspp", "ppsspp_cpu_core",            "CPU core",        "JIT|IR JIT|Interpreter", true },
    { "ppsspp", "ppsspp_fast_memory",         "Fast memory",     "enabled|disabled", true },
};
#define RETRO_OPT_N ((int)(sizeof retro_opt_table / sizeof retro_opt_table[0]))

/* The nth row of this core, or NULL past the last. */
static inline const struct retro_opt_row *retro_opt_nth(const char *core, int n)
{
    for (int i = 0; i < RETRO_OPT_N; i++)
        if (!strcmp(retro_opt_table[i].core, core) && n-- == 0) return &retro_opt_table[i];
    return NULL;
}

/* How many rows this core has (0: no GAME OPTIONS item). */
static inline int retro_opt_count(const char *core)
{
    int n = 0;
    while (retro_opt_nth(core, n)) n++;
    return n;
}

/* The value after (dir > 0) or before (dir < 0) `cur` in the row, wrapping.  A `cur` that is not
 * in the list (a value set by hand) goes to the first value.  Copies into out; returns out. */
static inline const char *retro_opt_cycle(const struct retro_opt_row *r, const char *cur, int dir, char *out, size_t outsz)
{
    const char *vals[16]; size_t lens[16]; int n = 0, at = -1;
    for (const char *p = r->values; *p && n < 16;) {
        size_t l = strcspn(p, "|");
        vals[n] = p; lens[n] = l;
        if (cur && strlen(cur) == l && !strncmp(cur, p, l)) at = n;
        n++; p += l; if (*p) p++;
    }
    int to = at < 0 ? 0 : (at + (dir < 0 ? n - 1 : 1)) % n;
    size_t l = lens[to] < outsz - 1 ? lens[to] : outsz - 1;
    memcpy(out, vals[to], l); out[l] = 0;
    return out;
}

/* Rewrites an option file's text: a line "key=value" or `key = "value"` of `key` becomes
 * key=val (later duplicates are dropped, since the last one would win), every other line is kept
 * byte for byte, and a missing key is appended.  Returns the new length, or 0 when out is too small. */
static inline size_t retro_opt_rewrite(const char *in, size_t inlen, const char *key, const char *val,
                                       char *out, size_t outsz)
{
    size_t o = 0, kl = strlen(key), vl = strlen(val);
    bool done = false;
    for (size_t i = 0; i < inlen;) {
        size_t e = i; while (e < inlen && in[e] != '\n') e++;
        size_t next = e < inlen ? e + 1 : e;
        size_t s = i; while (s < e && (in[s] == ' ' || in[s] == '\t')) s++;
        bool match = false;
        if (s + kl <= e && !strncmp(in + s, key, kl)) {
            size_t q = s + kl; while (q < e && (in[q] == ' ' || in[q] == '\t')) q++;
            match = q < e && in[q] == '=';
        }
        if (match) {
            if (!done) {
                if (o + kl + 1 + vl + 1 >= outsz) return 0;
                memcpy(out + o, key, kl); o += kl; out[o++] = '=';
                memcpy(out + o, val, vl); o += vl; out[o++] = '\n';
                done = true;
            }
        } else {
            size_t n = next - i, add = n + (e == inlen && e > i ? 1 : 0);   /* last line without \n gets one */
            if (o + add + 1 >= outsz) return 0;
            memcpy(out + o, in + i, n); o += n;
            if (e == inlen && e > i) out[o++] = '\n';
        }
        i = next;
    }
    if (!done) {
        if (o + kl + 1 + vl + 2 >= outsz) return 0;
        memcpy(out + o, key, kl); o += kl; out[o++] = '=';
        memcpy(out + o, val, vl); o += vl; out[o++] = '\n';
    }
    out[o] = 0;
    return o;
}

#endif /* RETRO_OPTS_H */
