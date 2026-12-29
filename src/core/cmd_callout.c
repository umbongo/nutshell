#include "cmd_callout.h"
#include "utf8_cut.h"

#include <stdio.h>
#include <string.h>

static int starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

size_t cmd_callout_text(unsigned mask, const char *phrase, char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    if (!(mask & CMD_MASK_SENSITIVE)) return 0;
    if (!phrase) phrase = "";

    const char *lead = "Exposes secrets";
    if (starts_with(phrase, CMD_PHRASE_NET_SHARE))
        lead = "Exposes secrets: your Windows sign-in";
    else if (starts_with(phrase, CMD_PHRASE_TOO_COMPLEX) ||
             starts_with(phrase, CMD_PHRASE_TOO_MANY))
        lead = "May expose secrets";

    char whole[CMD_CALLOUT_MAX + CMD_CLASS_REASON_MAX];
    snprintf(whole, sizeof(whole), "%s%s%s", lead,
             !phrase[0] ? "" : strchr(lead, ':') ? "; " : ": ", phrase);
    utf8_cut_copy(buf, cap, whole, 0);
    return strlen(buf);
}

size_t cmd_callout_lead_len(const char *callout)
{
    if (!callout) return 0;
    const char *colon = strchr(callout, ':');
    return colon ? (size_t)(colon - callout) + 1 : strlen(callout);
}

size_t cmd_callout_detail(const char *callout, char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    buf[0] = '\0';
    if (!callout || !callout[0]) return 0;
    snprintf(buf, cap, "%s.\nWhen it runs, what it prints is sent to your AI provider.",
             callout);
    return strlen(buf);
}
