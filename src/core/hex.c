/* src/core/hex.c -- see hex.h. */
#include "hex.h"
#include "secure_zero.h"

static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

size_t hex_decode(const char *src, size_t len, unsigned char *dst, size_t cap)
{
    if ((len & 1u) != 0 || len / 2 > cap || (len > 0 && (!src || !dst))) {
        if (dst && cap) secure_zero(dst, cap);
        return (size_t)-1;
    }
    for (size_t i = 0; i < len / 2; i++) {
        const int hi = nibble(src[2 * i]), lo = nibble(src[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            secure_zero(dst, cap);
            return (size_t)-1;
        }
        dst[i] = (unsigned char)(hi << 4 | lo);
    }
    return len / 2;
}
