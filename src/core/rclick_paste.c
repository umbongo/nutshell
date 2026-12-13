#include "rclick_paste.h"

int rclick_paste_hold_ms(int mode)
{
    switch (mode) {
    case RCLICK_PASTE_OFF:
    case RCLICK_PASTE_NOW:       return 0;
    case RCLICK_PASTE_HOLD_500:  return 500;
    case RCLICK_PASTE_HOLD_1000: return 1000;
    default:                     return 250;
    }
}

RclickAction rclick_paste_press(RclickPaste *rp, int mode, int is_dblclk)
{
    rp->pending = 0;
    rp->reporting_at_arm = 0;
    if (mode == RCLICK_PASTE_OFF) return RCLICK_ACT_NONE;
    if (mode == RCLICK_PASTE_NOW) return is_dblclk ? RCLICK_ACT_NONE : RCLICK_ACT_PASTE;
    rp->pending = 1;
    return RCLICK_ACT_ARM;
}

void rclick_paste_cancel(RclickPaste *rp)
{
    rp->pending = 0;
}

int rclick_paste_fire(RclickPaste *rp)
{
    if (!rp->pending) return 0;
    rp->pending = 0;
    return 1;
}

void rclick_paste_note_reporting(RclickPaste *rp, int reporting)
{
    rp->reporting_at_arm = reporting ? 1 : 0;
}

int rclick_paste_should_fire(const RclickPaste *rp, int reporting_now)
{
    return !(reporting_now && !rp->reporting_at_arm);
}
