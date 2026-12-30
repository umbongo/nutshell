/* src/core/reconnect_platform.c -- see reconnect_platform.h */
#include "reconnect_platform.h"
#include "cmd_classify.h"
#include <string.h>

const Profile *reconnect_own_profile(const Config *cfg, const Profile *conn)
{
    if (!cfg || !conn) return NULL;
    size_t n = vec_size(&cfg->profiles);
    for (size_t i = 0u; i < n; i++) {
        const Profile *p = (const Profile *)vec_get(&cfg->profiles, i);
        if (p && p->port == conn->port &&
            strcmp(p->name, conn->name) == 0 &&
            strcmp(p->kind, conn->kind) == 0 &&
            strcmp(p->host, conn->host) == 0 &&
            strcmp(p->username, conn->username) == 0)
            return p;
    }
    return NULL;
}

void reconnect_apply_platform(const char *token, int *platform, int *locked,
                              int *scanned, int *scan_ticks)
{
    const CmdPlatform named = cmd_platform_from_name(token);
    if (named == CMD_PLATFORM_UNKNOWN && !*locked) return;
    *platform   = (int)named;
    *locked     = (named != CMD_PLATFORM_UNKNOWN);
    *scanned    = 0;
    *scan_ticks = 0;
}
