#include <stdio.h>
#include "tetris_save.h"
#include "../common/round_save.h"

static void put_piece(RsCursor *c, const TetrisSnapPiece *p)
{
    rs_put_u8(c, (uint8_t)p->type);
    rs_put_u8(c, (uint8_t)p->rotation);
    rs_put_i32(c, p->x);
    rs_put_i32(c, p->y);
}

static bool get_piece(RsCursor *c, TetrisSnapPiece *p)
{
    p->type = rs_get_u8(c);
    p->rotation = rs_get_u8(c);
    p->x = rs_get_i32(c);
    p->y = rs_get_i32(c);
    /* A piece may stick out above or to the side while it is a kick away from
     * fitting; anything further is a corrupt file. */
    return p->type < 7 && p->rotation < 4 &&
           p->x >= -4 && p->x <= TETRIS_SAVE_COLS &&
           p->y >= -4 && p->y <= TETRIS_SAVE_ROWS;
}

int tetris_save_pack(const TetrisSnap *s, void *buf, size_t cap)
{
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    for (int y = 0; y < TETRIS_SAVE_ROWS; y++)
        for (int x = 0; x < TETRIS_SAVE_COLS; x++)
            rs_put_u8(&c, (uint8_t)s->board[y][x]);
    put_piece(&c, &s->current);
    put_piece(&c, &s->next);
    rs_put_i32(&c, s->score);
    rs_put_i32(&c, s->lines);
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

bool tetris_save_unpack(TetrisSnap *s, const void *buf, size_t len)
{
    if (len != TETRIS_SAVE_BYTES) return false;
    TetrisSnap t;
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    bool ok = true;
    for (int y = 0; y < TETRIS_SAVE_ROWS; y++)
        for (int x = 0; x < TETRIS_SAVE_COLS; x++) {
            int v = rs_get_u8(&c);
            if (v > 7) ok = false;
            t.board[y][x] = v;
        }
    if (!get_piece(&c, &t.current)) ok = false;
    if (!get_piece(&c, &t.next)) ok = false;
    t.score = rs_get_i32(&c);
    t.lines = rs_get_i32(&c);
    if (t.score < 0 || t.lines < 0) ok = false;
    if (!ok || !rs_ok(&c) || rs_pos(&c) != len) return false;
    *s = t;
    return true;
}

void tetris_save_summary(const TetrisSnap *s, char *out, size_t n)
{
    snprintf(out, n, "Level %d  %d", 1 + s->lines / 10, s->score);
}
