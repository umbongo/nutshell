/* src/core/utf16_input.h -- typed UTF-16 units (WM_CHAR on a Unicode window)
 * to the UTF-8 bytes the host receives. */
#ifndef NUTSHELL_UTF16_INPUT_H
#define NUTSHELL_UTF16_INPUT_H

#include <stddef.h>
#include <stdint.h>

typedef struct { uint16_t high; } Utf16Input;      /* pending high surrogate, 0 if none */

/* Feed one UTF-16 unit; writes 0..4 UTF-8 bytes to out and returns the count.
 * A high surrogate is held until its low half; a lone low half, or a high half
 * followed by anything but a low half, yields U+FFFD (EF BF BD) for the broken
 * unit (before the bytes of the unit that broke it). */
size_t utf16_input_feed(Utf16Input *st, uint16_t unit, unsigned char out[8]);
void   utf16_input_reset(Utf16Input *st);

#endif
