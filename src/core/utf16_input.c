/* src/core/utf16_input.c -- see utf16_input.h. */
#include "utf16_input.h"

static size_t put_cp(uint32_t cp, unsigned char *o)
{
    if (cp < 0x80u) { o[0] = (unsigned char)cp; return 1; }
    if (cp < 0x800u) {
        o[0] = (unsigned char)(0xC0u | (cp >> 6));
        o[1] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        o[0] = (unsigned char)(0xE0u | (cp >> 12));
        o[1] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
        o[2] = (unsigned char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    o[0] = (unsigned char)(0xF0u | (cp >> 18));
    o[1] = (unsigned char)(0x80u | ((cp >> 12) & 0x3Fu));
    o[2] = (unsigned char)(0x80u | ((cp >> 6) & 0x3Fu));
    o[3] = (unsigned char)(0x80u | (cp & 0x3Fu));
    return 4;
}

void utf16_input_reset(Utf16Input *st)
{
    if (st) st->high = 0;
}

size_t utf16_input_feed(Utf16Input *st, uint16_t unit, unsigned char out[8])
{
    size_t n = 0;
    if (!st || !out) return 0;
    if (st->high) {
        uint16_t hi = st->high;
        st->high = 0;
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            uint32_t cp = 0x10000u + (((uint32_t)hi - 0xD800u) << 10)
                          + ((uint32_t)unit - 0xDC00u);
            return put_cp(cp, out);
        }
        n = put_cp(0xFFFDu, out);       /* the high half was broken */
    }
    if (unit >= 0xD800u && unit <= 0xDBFFu) {
        st->high = unit;
        return n;
    }
    if (unit >= 0xDC00u && unit <= 0xDFFFu)
        return n + put_cp(0xFFFDu, out + n);
    return n + put_cp(unit, out + n);
}

Utf16Route utf16_input_route(Utf16Input *st, uint16_t unit, bool alt,
                             unsigned char out[10], size_t *n)
{
    unsigned char u8[8];
    size_t k;
    if (n) *n = 0;
    if (!st || !out || !n) return UTF16_ROUTE_HELD;
    k = utf16_input_feed(st, unit, u8);
    if (k == 0) return UTF16_ROUTE_HELD;
    if (k == 1 && u8[0] < 0x80u) {
        out[0] = u8[0];
        *n = 1;
        return UTF16_ROUTE_RULES;
    }
    if (alt) {
        out[0] = 0x1Bu;
        for (size_t i = 0; i < k; i++) out[1 + i] = u8[i];
        *n = k + 1;
    } else {
        for (size_t i = 0; i < k; i++) out[i] = u8[i];
        *n = k;
    }
    return UTF16_ROUTE_SEND;
}
