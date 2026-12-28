#include "net_guard.h"

#include "paste_filter.h"

#include <stdlib.h>
#include <string.h>

static char lower_c(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Case-insensitive prefix test; returns the prefix length or 0. */
static size_t scheme_len(const char *url, int *https)
{
    static const char http[] = "http://";
    static const char https_s[] = "https://";
    size_t i;
    for (i = 0; i < sizeof http - 1; i++)
        if (lower_c(url[i]) != http[i]) break;
    if (i == sizeof http - 1) { *https = 0; return i; }
    for (i = 0; i < sizeof https_s - 1; i++)
        if (lower_c(url[i]) != https_s[i]) break;
    if (i == sizeof https_s - 1) { *https = 1; return i; }
    return 0;
}

int net_url_parse(const char *url, NetUrlParts *out)
{
    size_t len = 0, pos, auth_end, at, hlen;
    const char *auth, *host, *rest;
    int https = 0;
    unsigned long port = 0;

    if (!url || !out) return -1;

    for (len = 0; len < NET_URL_MAX && url[len]; len++) {
        unsigned char c = (unsigned char)url[len];
        if (c < 0x21 || c == 0x7F || c == '\\') return -1;
    }
    if (len >= NET_URL_MAX) return -1;

    pos = scheme_len(url, &https);
    if (pos == 0) return -1;

    auth = url + pos;
    auth_end = 0;
    while (auth[auth_end] && auth[auth_end] != '/' && auth[auth_end] != '?' &&
           auth[auth_end] != '#')
        auth_end++;

    /* Userinfo is everything up to the last '@' in the authority. */
    at = 0;
    for (hlen = 0; hlen < auth_end; hlen++)
        if (auth[hlen] == '@') at = hlen + 1;
    host = auth + at;
    hlen = auth_end - at;           /* host[0..hlen) is host[:port] */

    if (hlen > 0 && host[0] == '[') {
        size_t close = 1;
        while (close < hlen && host[close] != ']') close++;
        if (close >= hlen) return -1;            /* no closing bracket */
        if (close == 1) return -1;               /* empty "[]" */
        if (close - 1 >= NET_HOST_MAX) return -1;
        {   /* an IPv6 literal only: hex digits, ':' and '.', and a ':' */
            size_t k;
            int colons = 0;
            for (k = 1; k < close; k++) {
                char c = host[k];
                if (c == ':') colons++;
                else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                           (c >= 'A' && c <= 'F') || c == '.'))
                    return -1;
            }
            if (colons == 0) return -1;
        }
        memcpy(out->host, host + 1, close - 1);
        out->host[close - 1] = '\0';
        rest = host + close + 1;
        hlen -= close + 1;                       /* rest[0..hlen) is ":port" or empty */
        if (hlen > 0 && rest[0] != ':') return -1;
    } else {
        size_t n = 0;
        while (n < hlen && host[n] != ':') n++;
        if (n == 0) return -1;                   /* empty host */
        if (n >= NET_HOST_MAX) return -1;
        memcpy(out->host, host, n);
        out->host[n] = '\0';
        rest = host + n;
        hlen -= n;
    }

    {   /* ASCII only: a byte >= 0x80 would reach GetAddrInfoW (IDN mapping,
         * so full-width digits can name 127.0.0.1) and WinHttpConnect (which
         * wants punycode) behind the guard's back. The path may keep them. */
        const char *h;
        for (h = out->host; *h; h++)
            if ((unsigned char)*h >= 0x80) return -1;
    }

    if (hlen > 0) {                              /* rest is ':' digits* */
        size_t i;
        for (i = 1; i < hlen; i++) {
            if (rest[i] < '0' || rest[i] > '9') return -1;
            port = port * 10 + (unsigned long)(rest[i] - '0');
            if (port > 65535) return -1;
        }
        if (hlen > 1 && port == 0) return -1;    /* ":0" */
    }
    if (hlen <= 1) port = https ? 443 : 80;      /* none, or an empty ":" */

    out->https = https;
    out->port = (unsigned short)port;

    /* Path plus query, no fragment, always beginning with '/'. */
    {
        const char *p = auth + auth_end;
        size_t n = 0, w = 0;
        out->path[w++] = '/';
        if (*p == '/') p++;
        while (p[n] && p[n] != '#') n++;
        /* url < NET_URL_MAX bytes, so path (<= url) plus '/' and NUL fits */
        memcpy(out->path + w, p, n);
        w += n;
        out->path[w] = '\0';
    }
    return 0;
}

static int is_loopback_host(const char *h)
{
    static const char lh[] = "localhost";
    size_t i, n = strlen(h);

    /* localhost, with or without one trailing dot */
    if (n == sizeof lh - 1 || n == sizeof lh) {
        int match = 1;
        for (i = 0; i < sizeof lh - 1; i++)
            if (lower_c(h[i]) != lh[i]) { match = 0; break; }
        if (match && (n == sizeof lh - 1 || h[n - 1] == '.')) return 1;
    }

    if (strcmp(h, "::1") == 0) return 1;

    /* dotted quad: four decimal parts of 1-3 digits, each 0-255, first 127 */
    {
        int parts = 0;
        unsigned long first = 0;
        const char *p = h;
        while (parts < 4) {
            unsigned long v = 0;
            int digits = 0;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (unsigned long)(*p - '0');
                digits++;
                p++;
                if (digits > 3) return 0;
            }
            if (digits == 0 || v > 255) return 0;
            if (parts == 0) first = v;
            parts++;
            if (parts < 4) {
                if (*p != '.') return 0;
                p++;
            }
        }
        if (*p != '\0') return 0;
        return first == 127;
    }
}

int net_url_cleartext_remote(const char *url)
{
    NetUrlParts p;
    int https = 0;

    if (!url) return 0;
    if (scheme_len(url, &https) == 0 || https) return 0;
    if (net_url_parse(url, &p) != 0) return 1;   /* unparseable http: warn */
    return is_loopback_host(p.host) ? 0 : 1;
}

/* ---- the approval card's detail text ------------------------------- */

#define NG_ELLIPSIS "\xE2\x80\xA6"

/* The length of the valid UTF-8 sequence at s[0] (n >= 1, s[0] >= 0x80), with
 * its code point in *cp, or 0 when the bytes are invalid: a stray
 * continuation byte, a lead without its continuations, an overlong form, a
 * surrogate, a value above U+10FFFF, 0xC0, 0xC1 or 0xF5-0xFF. */
static size_t ng_utf8_decode(const unsigned char *s, size_t n, unsigned *cp)
{
    if (s[0] >= 0xC2 && s[0] <= 0xDF) {
        if (n < 2 || (s[1] & 0xC0) != 0x80) return 0;
        *cp = ((unsigned)(s[0] & 0x1F) << 6) | (s[1] & 0x3Fu);
        return 2;
    }
    if (s[0] >= 0xE0 && s[0] <= 0xEF) {
        unsigned lo = s[0] == 0xE0 ? 0xA0u : 0x80u;
        unsigned hi = s[0] == 0xED ? 0x9Fu : 0xBFu;
        if (n < 3 || s[1] < lo || s[1] > hi || (s[2] & 0xC0) != 0x80) return 0;
        *cp = ((unsigned)(s[0] & 0x0F) << 12) | ((unsigned)(s[1] & 0x3F) << 6) |
              (s[2] & 0x3Fu);
        return 3;
    }
    if (s[0] >= 0xF0 && s[0] <= 0xF4) {
        unsigned lo = s[0] == 0xF0 ? 0x90u : 0x80u;
        unsigned hi = s[0] == 0xF4 ? 0x8Fu : 0xBFu;
        if (n < 4 || s[1] < lo || s[1] > hi || (s[2] & 0xC0) != 0x80 ||
            (s[3] & 0xC0) != 0x80)
            return 0;
        *cp = ((unsigned)(s[0] & 0x07) << 18) | ((unsigned)(s[1] & 0x3F) << 12) |
              ((unsigned)(s[2] & 0x3F) << 6) | (s[3] & 0x3Fu);
        return 4;
    }
    return 0;
}

/* How many input bytes form the next unit of text and what it is written as:
 * printable ASCII as itself; a C0 control, DEL or an invalid UTF-8 byte as
 * \xNN; every other code point as \uXXXX (BMP) or \UXXXXXXXX (beyond it),
 * hex in upper case, so no invisible or look-alike character is written
 * raw. Returns the input bytes consumed (>= 1) and sets *unit / *unit_len.
 * s[0..n) is the remaining input, n >= 1. */
static size_t ng_unit(const unsigned char *s, size_t n, char unit[12], size_t *unit_len)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t k, i;
    unsigned cp = 0;

    if (s[0] < 0x20 || s[0] == 0x7F) k = 0;
    else if (s[0] < 0x80) {
        unit[0] = (char)s[0];
        *unit_len = 1;
        return 1;
    } else k = ng_utf8_decode(s, n, &cp);

    if (k == 0) {
        unit[0] = '\\'; unit[1] = 'x';
        unit[2] = hex[s[0] >> 4]; unit[3] = hex[s[0] & 0xF];
        *unit_len = 4;
        return 1;
    }
    unit[0] = '\\';
    if (cp <= 0xFFFF) {
        unit[1] = 'u';
        for (i = 0; i < 4; i++) unit[2 + i] = hex[(cp >> (12 - 4 * i)) & 0xF];
        *unit_len = 6;
    } else {
        unit[1] = 'U';
        for (i = 0; i < 8; i++) unit[2 + i] = hex[(cp >> (28 - 4 * i)) & 0xF];
        *unit_len = 10;
    }
    return k;
}

size_t net_text_escape(const char *text, size_t len, char *out, size_t cap)
{
    const unsigned char *s = (const unsigned char *)text;
    char unit[12];
    size_t ulen, used, total, w, limit, avail;

    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!text) return 0;
    avail = cap - 1;

    /* First pass: does everything fit? */
    total = 0;
    for (used = 0; used < len; ) {
        used += ng_unit(s + used, len - used, unit, &ulen);
        total += ulen;
    }
    limit = avail;
    if (total > avail && avail >= 3) limit = avail - 3;

    w = 0;
    for (used = 0; used < len; ) {
        size_t k = ng_unit(s + used, len - used, unit, &ulen);
        if (w + ulen > limit) break;
        memcpy(out + w, unit, ulen);
        w += ulen;
        used += k;
    }
    if (used < len && avail >= 3) {
        memcpy(out + w, NG_ELLIPSIS, 3);
        w += 3;
    }
    out[w] = '\0';
    return w;
}
