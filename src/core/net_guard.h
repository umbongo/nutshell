#ifndef NET_GUARD_H
#define NET_GUARD_H

/* A strict http(s) URL parser, the clear-text test used by the Settings
 * warning, and the escaping of a tool card's Details.
 * Text and bytes only: no sockets, no DNS, no Windows headers. */

#include <stddef.h>

#define NET_URL_MAX  2048
#define NET_HOST_MAX 256

typedef struct {
    int https;
    char host[NET_HOST_MAX];   /* userinfo dropped, brackets removed */
    unsigned short port;       /* explicit, or 80 / 443 */
    char path[NET_URL_MAX];    /* path plus query, never the fragment; starts with '/' */
} NetUrlParts;

/* Strict http:// or https:// parse (scheme case-insensitive). Refuses any
 * byte below 0x21, 0x7F or a backslash anywhere, a URL of NET_URL_MAX bytes or
 * more, an empty host, a host of NET_HOST_MAX bytes or more, a host with a
 * byte >= 0x80 (write an IDN host as punycode; the path and query may keep
 * such bytes) and a port that is not empty or 1-65535. Returns 0, or -1 (out is then unspecified). */
int net_url_parse(const char *url, NetUrlParts *out);

/* 1 when url is an http:// URL whose host is not loopback (localhost,
 * localhost., 127.x.x.x written as four decimal parts, or [::1]). An http://
 * URL that does not parse returns 1. 0 for https, an empty string, NULL and
 * anything that is not http(s). Text only, never a DNS lookup. */
int net_url_cleartext_remote(const char *url);

/* Escape len bytes of text for a tool-approval card's Details. Every
 * non-ASCII code point is escaped: a BMP one as \uXXXX, one beyond it as
 * \UXXXXXXXX (8 digits), hex in upper case; each C0 byte (0x00-0x1F, a NUL
 * included), DEL and each invalid or truncated UTF-8 byte is written as \xNN.
 * When the result does not fit cap, it is cut on an
 * escape boundary (never inside \xNN, \uXXXX or \UXXXXXXXX) and ends in
 * U+2026, the one non-ASCII mark that is ours; a cap too small for that gets
 * as much as fits, with no mark. Always NUL-terminated within cap (cap 0 or
 * NULL out writes nothing). Returns the length written. */
size_t net_text_escape(const char *text, size_t len, char *out, size_t cap);

#endif
