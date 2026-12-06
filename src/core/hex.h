/* src/core/hex.h -- hex decoding, for MiniMax's audio string. Pure: no I/O, no logging. */
#ifndef NUTSHELL_HEX_H
#define NUTSHELL_HEX_H

#include <stddef.h>

/* Decodes an even-length hex string (either case) into dst. The byte count, or (size_t)-1 for an
 * odd length, a non-hex byte, or cap too small (dst is then wiped). */
size_t hex_decode(const char *src, size_t len, unsigned char *dst, size_t cap);

#endif
