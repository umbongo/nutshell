#ifndef NUTSHELL_TELNET_SESSION_H
#define NUTSHELL_TELNET_SESSION_H

#include "term.h"
#include <stddef.h>
#include <stdio.h>

/* Transport-free telnet session engine. Owns the protocol state, the
 * auto-login matcher, the credentials, local echo and the outgoing queue;
 * the socket layer only moves bytes in and out of it.
 *
 * Secrets: the profile password and a password-box answer go straight into
 * the outgoing queue (IAC doubled, CR LF), never to the terminal, the
 * session log, DLOG or local echo. Every buffer that held one is wiped with
 * secure_zero(). */

#define TN_OUTQ_MAX ((size_t)256 * 1024)

typedef struct {
    const char *username, *password;  /* copied; either may be "" */
    int cols, rows;
    unsigned log_id;
    unsigned long now_ms;             /* connect time */
} TnSessionOpts;

typedef struct TnSession TnSession;

TnSession *tn_session_new(const TnSessionOpts *o);      /* NULL on OOM */
void tn_session_free(TnSession *s);                      /* wipes credentials and the queue; NULL-safe */

/* Received bytes: strip IAC, queue answers, feed the terminal, the session log
 * (ANSI-stripped) and the term.rx debug event. Returns the number of terminal
 * bytes delivered. */
size_t tn_session_rx(TnSession *s, Terminal *term, FILE *log,
                     const unsigned char *buf, size_t len, unsigned long now_ms);

/* Every poll: flush pending local echo (dropped when the cursor row is a
 * password prompt), then run the matcher. */
void tn_session_tick(TnSession *s, Terminal *term, FILE *log, unsigned long now_ms);

/* Keys, pastes, AI dispatch: switches auto-login off, encodes into the queue,
 * queues local echo when the server does not echo. Returns (int)len, or -1
 * when the queue would pass TN_OUTQ_MAX (nothing queued). */
int  tn_session_user_write(TnSession *s, const char *data, size_t len);
/* The terminal's own answers to the host (OSC colour queries): queued like a
 * key but without tn_login_on_user_input, so an answer never switches the
 * automatic login off. Same return and cap as tn_session_user_write. */
int  tn_session_reply_write(TnSession *s, const char *data, size_t len);

void tn_session_resize(TnSession *s, int cols, int rows);     /* queues NAWS when agreed */
int  tn_session_take_password_request(TnSession *s);          /* 1 once after ASK_PASSWORD */
/* NULL = cancelled. Returns 1 when sent. If the cursor line is no longer a
 * password prompt the answer is dropped (wiped, 0) and a status line is
 * written to term. Never echoed or logged. */
int  tn_session_answer_password(TnSession *s, Terminal *term, const char *password);

/* Flush pending local echo (dropped when the cursor row is a password prompt).
 * The transport calls this before it receives, so the decision is made with
 * the screen the user typed against. */
void tn_session_flush_echo(TnSession *s, Terminal *term, FILE *log);

const unsigned char *tn_session_outq(const TnSession *s, size_t *len);
void tn_session_outq_consume(TnSession *s, size_t n);          /* the consumed bytes are secure_zero'd */
int  tn_session_login_armed(const TnSession *s);

/* The stall clock behind the tab's "server stopped accepting input" warning:
 * milliseconds since the send queue last moved, 0 while it is empty. The
 * transport calls tn_stall_progress() when bytes leave the queue and
 * tn_stall_ms() from its poll tick; an empty queue keeps the clock current,
 * so the first bytes after an idle spell do not look stalled. Wrap-safe. */
typedef struct { unsigned long tick; } TnStallClock;
void          tn_stall_init(TnStallClock *c, unsigned long now_tick);
void          tn_stall_progress(TnStallClock *c, unsigned long now_tick);
unsigned long tn_stall_ms(TnStallClock *c, size_t queued, unsigned long now_tick);

/* Local echo filter (state carries an escape sequence split across writes).
 * cap must be >= 3*len. */
typedef struct { int esc; } TnEchoState;
size_t tn_echo_filter(TnEchoState *st, const unsigned char *in, size_t len,
                      unsigned char *out, size_t cap);

#endif
