#ifndef NUTSHELL_TEST_FAKE_LIBSSH2_H
#define NUTSHELL_TEST_FAKE_LIBSSH2_H

/*
 * A scripted server standing in for the libssh2 calls that the SSH transport
 * makes (src/config/ssh_io.c, src/term/ssh_channel.c, ssh_pty.c, ssh_session.c).
 *
 * The Makefile links the native runner with ld's --wrap for each call named in
 * FAKE_SSH_CALLS, so the product files are the ones that ship, compiled as they
 * are. Between fake_ssh_begin() and fake_ssh_end() those calls land here; at
 * any other time they go straight on to the real libssh2, which the rest of the
 * suite keeps using. Nothing is replaced in src/.
 *
 * It keeps libssh2's own rules, so that a test can catch them being broken:
 *   - a write that got "try again" must be repeated with the same bytes;
 *   - a size request that got "try again" is kept, and the next request, for
 *     whatever size, sends the kept one;
 *   - a channel is at its end only when both its streams have been read;
 *   - on a non-blocking session a channel is not released until the server has
 *     closed it too or the connection is gone, and neither is its session.
 * Breaking the first, or using a handle after its release, counts in
 * fake_ssh.misuse. One session and one channel at a time.
 */

#include "ssh_session.h"
#include <stddef.h>

#define FAKE_AGAIN   ((long)LIBSSH2_ERROR_EAGAIN)
#define FAKE_LOST    ((long)LIBSSH2_ERROR_SOCKET_DISCONNECT)
#define FAKE_STDOUT  0
#define FAKE_STDERR  1

#define FAKE_MAX_STEPS   64
#define FAKE_MAX_SIZES   32
#define FAKE_MAX_ROUNDS  4
#define FAKE_MAX_PROMPTS 4
#define FAKE_RX_MAX      (256u * 1024u)

/* One keyboard-interactive round the server runs, and what it got back. */
typedef struct {
    const char *instruction;                 /* NULL = none */
    int         n;                           /* prompts; 0 is allowed */
    const char *prompt[FAKE_MAX_PROMPTS];
    int         echo[FAKE_MAX_PROMPTS];
    char        answer[FAKE_MAX_PROMPTS][64];
    int         answered[FAKE_MAX_PROMPTS];  /* 1: a response text was given */
    long        timeout_after;               /* the session timeout after the round */
} FakeKbdRound;

typedef struct { int cols, rows; } FakeSize;

typedef struct {
    /* ---- the script: set by the test ---- */
    int  init_fails, open_fails;
    int  handshake_rc, pty_rc;
    int  last_errno;
    int  server_open;       /* 1: the server has not closed the channel yet */
    long write_rc[FAKE_MAX_STEPS];           /* n > 0: takes at most n bytes */
    int  n_write;                            /* then every write is taken whole */
    long write_after;                        /* unless this is not 0: its result for ever */
    int  size_rc[FAKE_MAX_STEPS];
    int  n_size;                             /* then every size is accepted */
    char *auth_list;                         /* NULL: the call fails, or "none" passed */
    int  authenticated;
    const char *good_password, *good_passphrase;
    FakeKbdRound round[FAKE_MAX_ROUNDS];
    int  n_rounds, kbd_rc;
    int  ka_next_s;                          /* the wait a keepalive call reports */
    const SshSession *watch;                 /* its cached passphrase is looked at on release */

    /* ---- the record: read by the test ---- */
    int  misuse;
    int  sessions, session_disconnects, sessions_released;
    int  channels, channels_released;
    int  channel_free_calls;                 /* an unfreed channel goes with its session */
    int  passphrase_left;                    /* bytes of it still set when the session went */
    int  read_calls, write_calls, size_calls;
    char rx[FAKE_RX_MAX];                    /* what the server received */
    size_t rx_len;
    size_t rx_len_at_size;                   /* rx_len when the last size arrived */
    FakeSize size[FAKE_MAX_SIZES];           /* sizes the server received, in order */
    int  n_sizes;
    char pty_term[32], startup[16];
    int  password_calls, key_calls, kbd_calls, list_calls;
    char user[64], password[64], key_path[128], passphrase[64];
    int  key_public_given;
    int  blocking;                           /* -1 until set */
    long timeout;                            /* -1 until set */
    int  ka_calls, ka_reply, ka_interval, ka_sends;
    int  handshakes;
    void *abstract;
    ssize_t (*recv_cb)(libssh2_socket_t, void *, size_t, int, void **);
    LIBSSH2_USERAUTH_KBDINT_RESPONSE_FUNC((*kbd_cb));
} FakeSsh;

extern FakeSsh fake_ssh;

/* Start with an empty script and an empty record; end by handing the calls back
 * to the real library. */
void fake_ssh_begin(void);
void fake_ssh_end(void);

/* What the server sends on a stream, in order. Data is not copied and may be
 * read in pieces; a result (FAKE_AGAIN, or an error) is given once. Once a
 * stream's steps are used up a read says "try again", or 0 after
 * fake_ssh_eof(), or `rc` for ever after fake_ssh_broken(rc). */
void fake_ssh_data(int stream, const char *data, size_t len);
void fake_ssh_text(int stream, const char *text);
void fake_ssh_result(int stream, long rc);
void fake_ssh_eof(void);
void fake_ssh_broken(long rc);

/* Bytes of the script not read yet. */
size_t fake_ssh_unread(void);

/* A connected session and an open channel, without a socket. */
SshSession *fake_ssh_session(void);

/* A listening loopback socket and its port (0 on failure), the far end of a
 * connection to it, and the usual questions about that far end. */
SOCKET fake_listen(int *port);
SOCKET fake_accept(SOCKET listener);
int    fake_socket_send(SOCKET s, const char *data, int len);
int    fake_socket_readable(SOCKET s);       /* waits for data or a close, at most 5 s */
int    fake_socket_closed(SOCKET s);         /* 1: the other side has closed */
int    fake_socket_is_open(SOCKET s);        /* 1: s is still an open socket of ours */
void   fake_socket_close(SOCKET s);
void   fake_socket_reset(SOCKET s);          /* closes with a reset, as a crashed peer does */

#endif
