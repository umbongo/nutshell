#include "caption_text.h"

#include <stdint.h>
#include <string.h>

#define CLEAN_MAX 1000u

/* Spec 6.5: a program can set the title to anything. Two things keep it from
 * passing for the application's own text: the fixed "Nutshell v<version> - " prefix, so
 * the program's words always come after ours, and the removal of the control
 * and bidirectional-formatting characters, which could otherwise reorder or
 * hide that prefix. That is the whole defence; the title is plain text. */

static int removed_cp(uint32_t cp)
{
    return cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu) ||
           cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu ||
           cp == 0x2028u || cp == 0x2029u ||
           (cp >= 0x202Au && cp <= 0x202Eu) ||
           (cp >= 0x2066u && cp <= 0x2069u);
}

static size_t put_cp(char *o, uint32_t cp)
{
    if (cp < 0x80u) { o[0] = (char)cp; return 1; }
    if (cp < 0x800u) {
        o[0] = (char)(0xC0u | (cp >> 6));
        o[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        o[0] = (char)(0xE0u | (cp >> 12));
        o[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        o[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    o[0] = (char)(0xF0u | (cp >> 18));
    o[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    o[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    o[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4;
}

/* Cleans s into dst (valid UTF-8, no NUL); returns its length. */
static size_t clean_title(const char *s, char *dst)
{
    const unsigned char *p = (const unsigned char *)s;
    size_t n = 0;
    while (*p && n + 4u <= CLEAN_MAX) {
        unsigned c = *p;
        uint32_t cp;
        int need;
        unsigned lo = 0x80u, hi = 0xBFu;
        if (c < 0x80u) { p++; if (!removed_cp(c)) dst[n++] = (char)c; continue; }
        if (c >= 0xC2u && c <= 0xDFu) { need = 1; cp = c & 0x1Fu; }
        else if (c >= 0xE0u && c <= 0xEFu) {
            need = 2; cp = c & 0x0Fu;
            if (c == 0xE0u) lo = 0xA0u;
            if (c == 0xEDu) hi = 0x9Fu;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            need = 3; cp = c & 0x07u;
            if (c == 0xF0u) lo = 0x90u;
            if (c == 0xF4u) hi = 0x8Fu;
        } else {
            /* cannot start a sequence */
            p++;
            n += put_cp(dst + n, 0xFFFDu);
            continue;
        }
        p++;
        int ok = 1;
        for (int i = 0; i < need; i++) {
            unsigned b = *p;
            if (b < lo || b > hi) { ok = 0; break; }
            cp = (cp << 6) | (b & 0x3Fu);
            p++;
            lo = 0x80u; hi = 0xBFu;
        }
        if (!ok) cp = 0xFFFDu;
        if (!removed_cp(cp)) n += put_cp(dst + n, cp);
    }
    return n;
}

static size_t emit(const char *src, size_t len, char *out, size_t cap)
{
    if (cap == 0) return 0;
    if (len > cap - 1u) {
        len = cap - 1u;
        /* back off to a code point boundary */
        while (len > 0 && ((unsigned char)src[len] & 0xC0u) == 0x80u) len--;
    }
    memcpy(out, src, len);
    out[len] = '\0';
    return len;
}

size_t caption_format(const char *title_utf8, const char *version,
                      char *out, size_t cap)
{
    if (cap == 0 || !out) return 0;
    char full[CLEAN_MAX + 96];
    char app_title[48];
    size_t vlen = version ? strlen(version) : 0u;
    if (vlen > 31u) vlen = 31u;
    /* "Nutshell v<version>", or plain "Nutshell" when there is no version. */
    size_t alen = 8u;
    memcpy(app_title, "Nutshell", 8u);
    if (vlen) {
        app_title[alen++] = ' ';
        app_title[alen++] = 'v';
        memcpy(app_title + alen, version, vlen);
        alen += vlen;
    }
    app_title[alen] = '\0';
    const size_t plen = alen + 3u;
    memcpy(full, app_title, alen);
    memcpy(full + alen, " - ", 3u);
    char *c = full + plen;
    size_t n = title_utf8 ? clean_title(title_utf8, c) : 0;
    size_t b = 0;
    while (b < n && c[b] == ' ') b++;
    while (n > b && c[n - 1u] == ' ') n--;
    if (n == b) {
        return emit(app_title, alen, out, cap);
    }
    memmove(c, c + b, n - b);
    c[n - b] = '\0';
    return emit(full, plen + (n - b), out, cap);
}
