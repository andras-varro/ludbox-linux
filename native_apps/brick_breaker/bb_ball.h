/*
 * Brick Breaker ball helpers: the pure parts of keeping a ball from looping.
 *
 *  - bb_ball_clamp(): keeps |dx| and |dy| each at >= 25% of the speed, so a
 *    ball never travels (nearly) along one axis; the speed is unchanged.
 *  - bb_ball_rotate(): turns a velocity by an angle in degrees, then clamps.
 *  - BbStuck: the "no progress" decision. Progress is a paddle hit or a
 *    destroyed brick; 6 s or 10 bounces without either is stuck.
 *
 * No libm (a Newton square root and a short series for the small angles
 * used), no globals, no clock of its own: the caller passes get_time_ms().
 */
#ifndef BB_BALL_H
#define BB_BALL_H

#include <stdint.h>
#include <stdbool.h>

#define BB_MIN_COMPONENT   0.25f   /* of the speed, for each axis */
#define BB_STUCK_MS        6000u
#define BB_STUCK_BOUNCES   10

static inline float bb_sqrtf(float v) {
    if (v <= 0.0f) return 0.0f;
    float x = v > 1.0f ? v : 1.0f;
    for (int i = 0; i < 24; i++) x = 0.5f * (x + v / x);
    return x;
}

static inline void bb_ball_clamp(float *dx, float *dy) {
    float sp = bb_sqrtf(*dx * *dx + *dy * *dy);
    if (sp < 0.01f) return;
    float min = BB_MIN_COMPONENT * sp;
    float ax = *dx < 0 ? -*dx : *dx;
    float ay = *dy < 0 ? -*dy : *dy;
    float sx = *dx < 0 ? -1.0f : 1.0f;
    float sy = *dy < 0 ? -1.0f : 1.0f;
    if (ax < min) {
        ax = min;
        ay = bb_sqrtf(sp * sp - ax * ax);
    } else if (ay < min) {
        ay = min;
        ax = bb_sqrtf(sp * sp - ay * ay);
    }
    *dx = sx * ax;
    *dy = sy * ay;
}

/* Rotate by `deg` (|deg| <= 45), keep the speed, then clamp the angle. */
static inline void bb_ball_rotate(float *dx, float *dy, float deg) {
    float a = deg * 0.01745329252f;
    float a2 = a * a;
    float c = 1.0f - a2 / 2.0f + a2 * a2 / 24.0f - a2 * a2 * a2 / 720.0f;
    float s = a * (1.0f - a2 / 6.0f + a2 * a2 / 120.0f - a2 * a2 * a2 / 5040.0f);
    float x = *dx * c - *dy * s;
    float y = *dx * s + *dy * c;
    *dx = x;
    *dy = y;
    bb_ball_clamp(dx, dy);
}

typedef struct {
    uint32_t last_ms;   /* last progress (or re-baseline) */
    int      bounces;   /* bounces since then */
} BbStuck;

static inline void bb_stuck_reset(BbStuck *s, uint32_t now) {
    s->last_ms = now;
    s->bounces = 0;
}

static inline void bb_stuck_bounce(BbStuck *s) { s->bounces++; }

/* True when a lone ball has gone BB_STUCK_MS or BB_STUCK_BOUNCES without
 * progress.  The caller rotates the ball and calls bb_stuck_reset(). */
static inline bool bb_stuck_check(const BbStuck *s, uint32_t now, bool lone_ball) {
    if (!lone_ball) return false;
    return (uint32_t)(now - s->last_ms) >= BB_STUCK_MS ||
           s->bounces >= BB_STUCK_BOUNCES;
}

#endif
