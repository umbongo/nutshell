/* src/core/utf16_input.h -- typed UTF-16 units (WM_CHAR on a Unicode window)
 * to the UTF-8 bytes the host receives. */
#ifndef NUTSHELL_UTF16_INPUT_H
#define NUTSHELL_UTF16_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint16_t high; } Utf16Input;      /* pending high surrogate, 0 if none */

/* Feed one UTF-16 unit; writes 0..4 UTF-8 bytes to out and returns the count.
 * A high surrogate is held until its low half; a lone low half, or a high half
 * followed by anything but a low half, yields U+FFFD (EF BF BD) for the broken
 * unit (before the bytes of the unit that broke it). */
size_t utf16_input_feed(Utf16Input *st, uint16_t unit, unsigned char out[8]);
void   utf16_input_reset(Utf16Input *st);

/* Routing of a typed unit (WM_CHAR, or WM_SYSCHAR with the real Alt held). */
typedef enum {
    UTF16_ROUTE_RULES = 0,  /* below U+0080: out[0] is the byte, the caller's old rules apply */
    UTF16_ROUTE_HELD,       /* a high surrogate is held: send nothing, consume nothing */
    UTF16_ROUTE_SEND        /* send out[0..*n): ESC first when alt, then the UTF-8 */
} Utf16Route;

/* Feed a unit and say what to do. out takes up to 1 + 6 bytes. */
Utf16Route utf16_input_route(Utf16Input *st, uint16_t unit, bool alt,
                             unsigned char out[10], size_t *n);

#endif
