#include "string_utils.h"
#include "xmalloc.h"
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>

char *str_dup(const char *s)
{
    if (!s) {
        return NULL;
    }
    size_t len = strlen(s) + 1u;
    char *copy = xmalloc(len);
    memcpy(copy, s, len);
    return copy;
}

void str_cat(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0u || !src) {
        return;
    }
    size_t dst_len = strlen(dst);
    if (dst_len >= dst_size - 1u) {
        return;  /* buffer already full */
    }
    size_t remaining = dst_size - dst_len - 1u;
    strncat(dst, src, remaining);
}

void str_trim(char *s)
{
    if (!s) {
        return;
    }

    /* Trim trailing whitespace */
    size_t len = strlen(s);
    while (len > 0u && isspace((unsigned char)s[len - 1u])) {
        s[--len] = '\0';
    }

    /* Trim leading whitespace */
    size_t start = 0u;
    while (s[start] != '\0' && isspace((unsigned char)s[start])) {
        start++;
    }
    if (start > 0u) {
        memmove(s, s + start, len - start + 1u);
    }
}

int str_starts_with(const char *s, const char *prefix)
{
    if (!s || !prefix) {
        return 0;
    }
    size_t plen = strlen(prefix);
    return strncmp(s, prefix, plen) == 0;
}

int str_ends_with(const char *s, const char *suffix)
{
    if (!s || !suffix) {
        return 0;
    }
    size_t slen   = strlen(s);
    size_t suflen = strlen(suffix);
    if (suflen > slen) {
        return 0;
    }
    return strcmp(s + (slen - suflen), suffix) == 0;
}

int str_append_fmt(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    if (!buf || !len || !fmt || cap == 0u) {
        return 0;
    }
    if (*len >= cap) {
        return 0;  /* already full (or an invalid offset was passed in) */
    }

    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);

    if (n < 0 || (size_t)n >= cap - *len) {
        /* Didn't fit (or an encoding error). vsnprintf may have written a
         * truncated prefix into buf[*len..]; put back the terminator at
         * the original length so buf reads exactly as it did before. */
        buf[*len] = '\0';
        return 0;
    }

    *len += (size_t)n;
    return 1;
}

/* ---- UTF-8 encoder ---------------------------------------------------- */

int utf8_encode(uint32_t cp, char *buf)
{
    if (cp < 0x80) {
        buf[0] = (char)cp;
        return 1;
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    } else if (cp < 0x110000) {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

size_t utf8_codepoint_count(const char *s, size_t len)
{
    if (!s) return 0;
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0u) != 0x80u) n++;
    }
    return n;
}

/* ---- Cell-text hardening ------------------------------------------------ */

uint32_t cell_text_codepoint(uint32_t cp)
{
    if (cp == 0u) return (uint32_t)' ';
    if (cp <= 0x1Fu) return (uint32_t)' ';                    /* C0 */
    if (cp == 0x7Fu) return (uint32_t)' ';                    /* DEL */
    if (cp >= 0x80u && cp <= 0x9Fu) return (uint32_t)' ';     /* C1 */
    return cp;
}

/* ---- ANSI escape sequence stripper ------------------------------------- */

typedef enum {
    AS_NORMAL = 0,  /* plain text */
    AS_ESC,         /* saw ESC (0x1B) */
    AS_CSI,         /* inside ESC [ ... sequence */
    AS_OSC,         /* inside ESC ] ... sequence (OSC) */
    AS_OSC_ESC,     /* saw ESC inside an OSC (potential ST: ESC \) */
    AS_ESC_INTER,   /* ESC and intermediate bytes, e.g. ESC ( B */
    AS_STRING,      /* inside DCS, APC, PM or SOS */
    AS_STRING_ESC   /* saw ESC inside one: it ends it and starts an escape */
} AnsiState;

/* CAN and SUB abort a sequence (as in src/term/parser.c). */
static int aborts(unsigned char c)
{
    return c == 0x18u || c == 0x1Au;
}

size_t ansi_strip_feed(AnsiStripper *st, char *dst, size_t dst_size,
                       const char *src, size_t src_len)
{
    if (!dst || dst_size == 0u) return 0u;
    if (!st || !src) { dst[0] = '\0'; return 0u; }

    AnsiState state = (AnsiState)st->state;
    size_t out = 0u;

    for (size_t i = 0u; i < src_len; i++) {
        unsigned char c = (unsigned char)src[i];

        if (state == AS_NORMAL) {
            st->seq_len = 0u;
        } else if (st->seq_len >= ANSI_SEQ_MAX) {
            state = AS_NORMAL;            /* it never ended: give it up */
            st->seq_len = 0u;
        } else {
            st->seq_len++;
        }

        /* The ESC that ended a string starts the next escape, as on screen:
         * a second ESC restarts it, anything else is its first byte. */
        if (state == AS_STRING_ESC) {
            if (c == 0x1Bu) continue;
            state = aborts(c) ? AS_NORMAL : AS_ESC;
            st->seq_len = 1u;
            if (state == AS_NORMAL) continue;
        }

        switch (state) {
        case AS_NORMAL:
            if (c == 0x1Bu) {             /* ESC */
                state = AS_ESC;
            } else if (c == '\r') {
                /* suppress bare CR — the log is line-based plain text */
            } else {
                if (out < dst_size - 1u) dst[out++] = (char)c;
            }
            break;

        case AS_ESC:
            if (c == '[') {
                state = AS_CSI;
            } else if (c == ']') {
                state = AS_OSC;
            } else if (c == 'P' || c == '_' || c == '^' || c == 'X') {
                state = AS_STRING;        /* DCS, APC, PM, SOS */
            } else if (c >= 0x20u && c <= 0x2Fu) {
                state = AS_ESC_INTER;
            } else {
                /* Two-char escape sequence (e.g., ESC M reverse-index):
                 * skip just the introducer byte and return to normal. */
                state = AS_NORMAL;
            }
            break;

        case AS_CSI:
            /* Accumulate until a letter (final byte, 0x40–0x7E) */
            if (c >= 0x40u && c <= 0x7Eu) {
                state = AS_NORMAL;
            }
            /* else: still in sequence parameters/intermediates — skip */
            break;

        case AS_OSC:
            if (c == 0x07u) {             /* BEL terminates OSC */
                state = AS_NORMAL;
            } else if (c == 0x1Bu) {       /* ESC inside OSC → maybe ST */
                state = AS_OSC_ESC;
            }
            /* else: inside OSC payload — skip */
            break;

        case AS_OSC_ESC:
            /* ESC \ = String Terminator; anything else is odd but end OSC */
            state = AS_NORMAL;
            break;

        case AS_ESC_INTER:
            if (c == 0x1Bu) {
                state = AS_ESC;
                st->seq_len = 0u;
            } else if (aborts(c)) {
                state = AS_NORMAL;
            } else if (c < 0x20u) {       /* the terminal acts on it */
                if (c != '\r' && out < dst_size - 1u) dst[out++] = (char)c;
            } else if (c >= 0x30u && c != 0x7Fu) {
                state = AS_NORMAL;        /* the final byte */
            }
            /* else: another intermediate (or DEL), stay */
            break;

        case AS_STRING:
            /* BEL does not end these; ESC (of ST), CAN and SUB do. */
            if (c == 0x1Bu) {
                state = AS_STRING_ESC;
            } else if (aborts(c)) {
                state = AS_NORMAL;
            }
            break;

        case AS_STRING_ESC:               /* handled above */
            break;
        }
    }

    st->state = (unsigned char)state;
    dst[out] = '\0';
    return out;
}

size_t ansi_strip(char *dst, size_t dst_size,
                  const char *src, size_t src_len)
{
    AnsiStripper st = { 0, 0u };
    return ansi_strip_feed(&st, dst, dst_size, src, src_len);
}
