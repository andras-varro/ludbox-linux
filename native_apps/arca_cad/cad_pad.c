#include "cad_pad.h"

void cadpad_init(CadPad *p, bool need_release)
{
    p->on = p->fired = false;
    p->t0 = 0;
    p->armed = !need_release;
}

bool cadpad_update(CadPad *p, bool chord, uint32_t now)
{
    if (!chord) {
        p->on = p->fired = false;
        p->armed = true;
        return false;
    }
    if (!p->armed)
        return false;
    if (!p->on) {
        p->on = true;
        p->fired = false;
        p->t0 = now;
    }
    if (!p->fired && (uint32_t)(now - p->t0) >= CADPAD_HOLD_MS) {
        p->fired = true;
        return true;
    }
    return false;
}

int cadpad_timeout(const CadPad *p, uint32_t now)
{
    if (!p->on || p->fired)
        return -1;
    uint32_t el = now - p->t0;
    return el >= CADPAD_HOLD_MS ? 0 : (int)(CADPAD_HOLD_MS - el);
}

bool cadpad_wait_release(const CadPad *p) { return p->fired; }
