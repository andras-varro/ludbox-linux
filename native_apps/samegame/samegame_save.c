#include <stdio.h>
#include "samegame_save.h"
#include "../common/round_save.h"

static const char *const DIFF_TEXT[SAMEGAME_SAVE_DIFFS] = { "Easy", "Normal" };

int samegame_save_colors(int difficulty)
{
    return difficulty == 0 ? 4 : difficulty == 1 ? 5 : 0;
}

int samegame_save_blocks(const SamegameSnap *s)
{
    int n = 0;
    for (int c = 0; c < s->cols; c++)
        for (int r = 0; r < s->rows; r++)
            if (s->cell[c][r]) n++;
    return n;
}

bool samegame_save_has_move(const SamegameSnap *s)
{
    for (int c = 0; c < s->cols; c++)
        for (int r = 0; r < s->rows; r++) {
            int v = s->cell[c][r];
            if (!v) continue;
            if (c + 1 < s->cols && s->cell[c + 1][r] == v) return true;
            if (r + 1 < s->rows && s->cell[c][r + 1] == v) return true;
        }
    return false;
}

static bool dims_ok(int cols, int rows)
{
    return cols >= SAMEGAME_SAVE_MIN_DIM && cols <= SAMEGAME_SAVE_MAX_COLS &&
           rows >= SAMEGAME_SAVE_MIN_DIM && rows <= SAMEGAME_SAVE_MAX_ROWS;
}

int samegame_save_pack(const SamegameSnap *s, void *buf, size_t cap)
{
    if (!dims_ok(s->cols, s->rows)) return -1;
    RsCursor c;
    rs_cursor_init(&c, buf, cap);
    rs_put_u8(&c, (uint8_t)s->cols);
    rs_put_u8(&c, (uint8_t)s->rows);
    rs_put_u8(&c, (uint8_t)s->difficulty);
    rs_put_i32(&c, s->score);
    for (int x = 0; x < s->cols; x++)
        for (int y = 0; y < s->rows; y++)
            rs_put_u8(&c, s->cell[x][y]);
    return rs_ok(&c) ? (int)rs_pos(&c) : -1;
}

bool samegame_save_unpack(SamegameSnap *s, const void *buf, size_t len)
{
    if (len < SAMEGAME_SAVE_HEAD_BYTES || len > SAMEGAME_SAVE_MAX_BYTES) return false;
    static SamegameSnap t;              /* ~800 bytes, off the stack on the device too */
    RsCursor c;
    rs_cursor_init(&c, (void *)buf, len);
    t.cols = rs_get_u8(&c);
    t.rows = rs_get_u8(&c);
    t.difficulty = rs_get_u8(&c);
    t.score = rs_get_i32(&c);
    if (!dims_ok(t.cols, t.rows)) return false;
    if (len != (size_t)(SAMEGAME_SAVE_HEAD_BYTES + t.cols * t.rows)) return false;
    if (t.difficulty >= SAMEGAME_SAVE_DIFFS) return false;
    if (t.score < 0) return false;
    int colors = samegame_save_colors(t.difficulty);
    bool ok = true;
    for (int x = 0; x < SAMEGAME_SAVE_MAX_COLS; x++)
        for (int y = 0; y < SAMEGAME_SAVE_MAX_ROWS; y++)
            t.cell[x][y] = 0;
    for (int x = 0; x < t.cols; x++)
        for (int y = 0; y < t.rows; y++) {
            t.cell[x][y] = rs_get_u8(&c);
            if (t.cell[x][y] > colors) ok = false;
        }
    if (!ok || !rs_ok(&c) || rs_pos(&c) != len) return false;
    /* A board at rest: blocks sit on the bottom of their column (no empty cell
     * below a block) and the occupied columns are packed to the left. */
    bool seen_empty_col = false;
    for (int x = 0; x < t.cols; x++) {
        bool seen_empty = false, any = false;
        for (int y = t.rows - 1; y >= 0; y--) {
            if (t.cell[x][y] == 0) seen_empty = true;
            else { any = true; if (seen_empty) return false; }
        }
        if (!any) seen_empty_col = true;
        else if (seen_empty_col) return false;
    }
    /* A round in progress has blocks left and a legal move; anything else is
     * a finished one, which is never saved. */
    if (samegame_save_blocks(&t) == 0 || !samegame_save_has_move(&t)) return false;
    *s = t;
    return true;
}

void samegame_save_summary(const SamegameSnap *s, char *out, size_t n)
{
    int d = s->difficulty;
    snprintf(out, n, "%s  score %d",
             DIFF_TEXT[d >= 0 && d < SAMEGAME_SAVE_DIFFS ? d : 1], s->score);
}
