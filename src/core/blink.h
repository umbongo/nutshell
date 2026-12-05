/* src/core/blink.h -- the blink phase and the per-cell rule for SGR 5. */
#ifndef NUTSHELL_CORE_BLINK_H
#define NUTSHELL_CORE_BLINK_H

#include <stdint.h>

/* 1 when blinking text is shown: always when reduced_motion (steady text),
 * otherwise for the first 500 ms of every 1000 ms. */
int blink_text_visible(unsigned long long now_ms, int reduced_motion);

/* While hidden, a cell with TERM_ATTR_BLINK draws as a blank: *cp = 0 and
 * TERM_ATTR_UNDERLINE is cleared. Any other cell is unchanged. */
void blink_cell_apply(int hidden, uint32_t *cp, uint8_t *flags);

#endif
