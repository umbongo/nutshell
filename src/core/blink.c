/* src/core/blink.c -- see blink.h. */
#include "blink.h"

#include "term.h"

int blink_text_visible(unsigned long long tick_count, int reduced_motion)
{
    if (reduced_motion) return 1;
    return (tick_count & 1ULL) == 0ULL;
}

void blink_cell_apply(int hidden, uint32_t *cp, uint8_t *flags)
{
    if (!hidden || !cp || !flags) return;
    if (!(*flags & TERM_ATTR_BLINK)) return;
    *cp = 0;
    *flags = (uint8_t)(*flags & ~TERM_ATTR_UNDERLINE);
}
