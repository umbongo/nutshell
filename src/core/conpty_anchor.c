#include "conpty_anchor.h"
#include <string.h>

TopAnchorMode top_anchor_mode_from_name(const char *tok)
{
    if (!tok) return TOP_ANCHOR_AUTO;
    if (strcmp(tok, "off") == 0) return TOP_ANCHOR_OFF;
    if (strcmp(tok, "on") == 0) return TOP_ANCHOR_ON;
    return TOP_ANCHOR_AUTO;
}

const char *top_anchor_mode_name(TopAnchorMode m)
{
    switch (m) {
    case TOP_ANCHOR_OFF: return "off";
    case TOP_ANCHOR_ON:  return "on";
    case TOP_ANCHOR_AUTO:
    default:             return "auto";
    }
}

static char ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

int ssh_banner_is_windows(const char *banner)
{
    static const char marker[] = "openssh_for_windows";
    if (!banner) return 0;
    size_t mlen = sizeof marker - 1;
    for (const char *p = banner; *p; p++) {
        size_t i = 0;
        while (i < mlen && p[i] && ascii_lower(p[i]) == marker[i]) i++;
        if (i == mlen) return 1;
        if (!p[i]) return 0; /* the rest is shorter than the marker */
    }
    return 0;
}

TermAnchor session_anchor_for(ProfileKind kind, TopAnchorMode mode, const char *banner)
{
    if (kind == PROFILE_KIND_LOCAL) return TERM_ANCHOR_TOP;
    if (kind != PROFILE_KIND_SSH) return TERM_ANCHOR_BOTTOM;
    if (mode == TOP_ANCHOR_OFF) return TERM_ANCHOR_BOTTOM;
    if (mode == TOP_ANCHOR_ON) return TERM_ANCHOR_TOP;
    return ssh_banner_is_windows(banner) ? TERM_ANCHOR_TOP : TERM_ANCHOR_BOTTOM;
}

void top_anchor_carry(char *dst, size_t cap, const char *stored)
{
    if (!dst || cap == 0 || dst[0] != '\0') return;
    const char *src = (stored && stored[0]) ? stored : "auto";
    size_t n = strlen(src);
    if (n > cap - 1) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void ssh_banner_for_log(const char *banner, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!banner) {
        if (cap >= 2) { out[0] = '-'; out[1] = '\0'; }
        else out[0] = '\0';
        return;
    }
    size_t limit = cap - 1 < (size_t)SSH_BANNER_LOG_MAX ? cap - 1 : (size_t)SSH_BANNER_LOG_MAX;
    size_t n = 0;
    while (n < limit && banner[n]) {
        unsigned char c = (unsigned char)banner[n];
        out[n] = (c >= 0x20 && c <= 0x7E) ? (char)c : '?';
        n++;
    }
    out[n] = '\0';
}
