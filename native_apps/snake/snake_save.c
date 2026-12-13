#include <stdio.h>
#include "snake_save.h"
#include "../common/round_save.h"

static const char *const DIFF_TEXT[SNAKE_SAVE_DIFFS] = { "Easy", "Normal", "Hard" };

int snake_save_pack(const SnakeSnap *s, void *buf, size_t cap)
{
    if (s->length < SNAKE_SAVE_MIN_LEN || s->length > SNAKE_SAVE_MAX_LEN) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u16(&c, (uint16_t)s->length);
    rs_put_u8(&c, (uint8_t)s->direction);
    rs_put_u8(&c, (uint8_t)s->next_direction);
    rs_put_u8(&c, (uint8_t)s->difficulty);
    rs_put_u8(&c, (uint8_t)s->food.x);
    rs_put_u8(&c, (uint8_t)s->food.y);
    rs_put_i32(&c, s->score);
    rs_put_i32(&c, s->speed);
    for (int i = 0; i < s->length; i++) {
        rs_put_u8(&c, (uint8_t)s->body[i].x);
        rs_put_u8(&c, (uint8_t)s->body[i].y);
    }
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

static bool on_grid(int x, int y)
{
    return x >= 0 && x < SNAKE_SAVE_GRID && y >= 0 && y < SNAKE_SAVE_GRID;
}

bool snake_save_unpack(SnakeSnap *s, const void *buf, size_t len)
{
    if (len < SNAKE_SAVE_HEAD_BYTES || len > SNAKE_SAVE_MAX_BYTES) return false;
    static SnakeSnap t;                 /* 3 KB: off the stack, host and device alike */
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    t.length = rs_get_u16(&c);
    t.direction = rs_get_u8(&c);
    t.next_direction = rs_get_u8(&c);
    t.difficulty = rs_get_u8(&c);
    t.food.x = rs_get_u8(&c);
    t.food.y = rs_get_u8(&c);
    t.score = rs_get_i32(&c);
    t.speed = rs_get_i32(&c);
    if (t.length < SNAKE_SAVE_MIN_LEN || t.length > SNAKE_SAVE_MAX_LEN) return false;
    if (len != (size_t)(SNAKE_SAVE_HEAD_BYTES + 2 * t.length)) return false;
    bool ok = true;
    if (t.direction > 3 || t.next_direction > 3 || t.next_direction == (t.direction ^ 1)) ok = false;
    if (t.difficulty >= SNAKE_SAVE_DIFFS) ok = false;
    if (t.score < 0) ok = false;
    if (t.speed < SNAKE_SAVE_SPEED_MIN || t.speed > SNAKE_SAVE_SPEED_MAX) ok = false;
    if (!on_grid(t.food.x, t.food.y)) ok = false;
    for (int i = 0; i < t.length; i++) {
        t.body[i].x = rs_get_u8(&c);
        t.body[i].y = rs_get_u8(&c);
        if (!on_grid(t.body[i].x, t.body[i].y)) { ok = false; continue; }
        if (t.body[i].x == t.food.x && t.body[i].y == t.food.y) ok = false;
        if (i > 0) {
            int dx = t.body[i].x - t.body[i - 1].x, dy = t.body[i].y - t.body[i - 1].y;
            if ((dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) != 1) ok = false;
        }
        for (int j = 0; j < i; j++)
            if (t.body[j].x == t.body[i].x && t.body[j].y == t.body[i].y) ok = false;
    }
    if (!ok || !rs_ok(&c) || rs_pos(&c) != len) return false;
    *s = t;
    return true;
}

void snake_save_summary(const SnakeSnap *s, char *out, size_t n)
{
    int d = s->difficulty;
    snprintf(out, n, "%s  score %d",
             DIFF_TEXT[d >= 0 && d < SNAKE_SAVE_DIFFS ? d : 1], s->score);
}
