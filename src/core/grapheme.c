/* src/core/grapheme.c -- cluster boundaries in UTF-8 (grapheme.h). */
#include "grapheme.h"
#include "selection.h"
#include <stdint.h>

#define GR_INVALID 0xFFFFFFFFu

/* Decode the code point at s[off] (off < len). Returns its byte length,
 * at least 1; an invalid or truncated sequence is one byte and *cp is
 * GR_INVALID. */
static size_t gr_decode(const char *s, size_t len, size_t off, uint32_t *cp)
{
    unsigned char c = (unsigned char)s[off];
    size_t n = 0;
    uint32_t v = 0, min = 0;
    if (c < 0x80) { *cp = c; return 1; }
    if (c >= 0xC2 && c <= 0xDF) { n = 2; v = c & 0x1Fu; min = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; v = c & 0x0Fu; min = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; v = c & 0x07u; min = 0x10000; }
    else { *cp = GR_INVALID; return 1; }
    if (len - off < n) { *cp = GR_INVALID; return 1; }
    for (size_t i = 1; i < n; i++) {
        unsigned char t = (unsigned char)s[off + i];
        if ((t & 0xC0) != 0x80) { *cp = GR_INVALID; return 1; }
        v = (v << 6) | (t & 0x3Fu);
    }
    if (v < min || v > 0x10FFFFu || (v >= 0xD800u && v <= 0xDFFFu)) {
        *cp = GR_INVALID;
        return 1;
    }
    *cp = v;
    return n;
}

static int gr_is_ri(uint32_t cp)
{
    return cp >= 0x1F1E6u && cp <= 0x1F1FFu;
}

/* A code point that joins the cluster before it. */
static int gr_is_extend(uint32_t cp)
{
    if (cp == GR_INVALID) return 0;
    return selection_is_combining(cp) || cp == 0xFE0Eu || cp == 0xFE0Fu ||
           (cp >= 0x1F3FBu && cp <= 0x1F3FFu) ||
           (cp >= 0xE0020u && cp <= 0xE007Fu);
}

/* The end of the cluster that begins at `off`, which must be a boundary. */
static size_t next_from_boundary(const char *s, size_t len, size_t off)
{
    if (off >= len) return len;
    uint32_t cp;
    size_t pos = off + gr_decode(s, len, off, &cp);
    if (cp == '\r') {
        if (pos < len && s[pos] == '\n') pos++;
        return pos;
    }
    if (cp < 0x20) return pos;
    if (gr_is_ri(cp) && pos < len) {
        uint32_t c2;
        size_t l2 = gr_decode(s, len, pos, &c2);
        if (gr_is_ri(c2)) pos += l2;
    }
    while (pos < len) {
        uint32_t c2;
        size_t l2 = gr_decode(s, len, pos, &c2);
        if (gr_is_extend(c2)) {
            pos += l2;
        } else if (c2 == 0x200Du) {
            pos += l2;
            if (pos < len && s[pos] != '\n' && s[pos] != '\r') {
                uint32_t c3;
                pos += gr_decode(s, len, pos, &c3);
            }
        } else {
            break;
        }
    }
    return pos;
}

size_t grapheme_floor(const char *s, size_t len, size_t off);

size_t grapheme_next(const char *s, size_t len, size_t off)
{
    if (!s || off >= len) return len;
    size_t f = grapheme_floor(s, len, off);
    return next_from_boundary(s, len, f);
}

size_t grapheme_floor(const char *s, size_t len, size_t off)
{
    if (!s || off >= len) return len;
    /* No cluster spans a line feed except after a CR, which ends before it;
     * scan from the start of the line holding off. */
    size_t pos = off;
    while (pos > 0 && s[pos - 1] != '\n') pos--;
    for (;;) {
        size_t nx = next_from_boundary(s, len, pos);
        if (nx > off) return pos;
        pos = nx;
    }
}

size_t grapheme_prev(const char *s, size_t len, size_t off)
{
    if (!s || off == 0) return 0;
    if (off > len) off = len;
    return grapheme_floor(s, len, off - 1);
}
