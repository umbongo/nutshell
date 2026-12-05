#ifndef NUTSHELL_CONPTY_ANCHOR_H
#define NUTSHELL_CONPTY_ANCHOR_H

/*
 * conpty_anchor -- which sessions keep the top line when the window is
 * resized (docs/superpowers/specs/2026-12-05-conpty-anchor-design.md 4.1).
 * A ConPTY host redraws its screen from the top after a resize, so a session
 * whose PTY host is ConPTY (a local shell, an OpenSSH for Windows server)
 * must be reflowed top-anchored. Pure functions, no I/O.
 */

#include <stddef.h>
#include "term.h"
#include "profile_kind.h"

typedef enum { TOP_ANCHOR_AUTO = 0, TOP_ANCHOR_OFF = 1, TOP_ANCHOR_ON = 2 } TopAnchorMode;

/* "auto", "off", "on" exact; NULL, "" and any other token read as Auto. */
TopAnchorMode top_anchor_mode_from_name(const char *tok);

/* "auto", "off", "on"; a value out of range reads as "auto". */
const char *top_anchor_mode_name(TopAnchorMode m);

/* 1 when the banner contains "OpenSSH_for_Windows", ASCII case-insensitive
 * (with or without the "SSH-2.0-" prefix); NULL gives 0. */
int ssh_banner_is_windows(const char *banner);

/* Local shells are always top, telnet always bottom; SSH is bottom for Off,
 * top for On, and for Auto top exactly when the banner says Windows. */
TermAnchor session_anchor_for(ProfileKind kind, TopAnchorMode mode, const char *banner);

/* The Session Manager's carry for a profile saved as local or telnet, whose
 * form does not set the Resize token: when dst is empty it takes `stored` (the
 * profile's existing token, NULL or empty for none), else "auto". A non-empty
 * dst is left alone. */
void top_anchor_carry(char *dst, size_t cap, const char *stored);

/* The most banner bytes the log shows; a buffer of SSH_BANNER_LOG_MAX + 1
 * holds any result. */
#define SSH_BANNER_LOG_MAX 64

/* Writes the banner into out for the log: "-" for NULL, otherwise at most
 * min(SSH_BANNER_LOG_MAX, cap - 1) bytes with every byte outside 0x20-0x7E
 * replaced by '?' (the text comes from the server). Always terminated when
 * cap > 0; out NULL or cap 0 does nothing. */
void ssh_banner_for_log(const char *banner, char *out, size_t cap);

#endif
