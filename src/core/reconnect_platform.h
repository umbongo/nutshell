/* src/core/reconnect_platform.h -- the platform a reconnecting tab takes from
 * its saved profile, which may have been edited since the tab was opened. */
#ifndef NUTSHELL_CORE_RECONNECT_PLATFORM_H
#define NUTSHELL_CORE_RECONNECT_PLATFORM_H

#include "../config/config.h"

/* The saved profile the tab was opened from: same name, kind, host, port and
 * user. NULL when there is none. config_find_profile_match() leaves the name
 * out, so it could hand back another profile for the same host (or any other
 * local shell), and that one's platform must not be applied to this tab. */
const Profile *reconnect_own_profile(const Config *cfg, const Profile *conn);

/* Apply the profile's platform token to the tab's state. A named platform is
 * set and locked, as at first connect. "auto" releases a lock and goes back to
 * unresolved; a session that was detecting keeps what it has. The sticky
 * "contradicted" flag is not touched here. */
void reconnect_apply_platform(const char *token, int *platform, int *locked,
                              int *scanned, int *scan_ticks);

#endif
