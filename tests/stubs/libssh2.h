#ifndef LIBSSH2_H
#define LIBSSH2_H

#include <stddef.h>
#include <sys/types.h>

/* The stub has no real version; build_info_deps() only needs the numbers to
 * exist so the native test build compiles. */
#define LIBSSH2_VERSION_MAJOR 0
#define LIBSSH2_VERSION_MINOR 0
#define LIBSSH2_VERSION_PATCH 0

#define LIBSSH2_ERROR_EAGAIN -37

#define LIBSSH2_CALLBACK_RECV 1

typedef int libssh2_socket_t;
typedef struct _LIBSSH2_SESSION LIBSSH2_SESSION;
typedef struct _LIBSSH2_CHANNEL LIBSSH2_CHANNEL;

/* keyboard-interactive: copied from libssh2 1.11.1 include/libssh2.h */
typedef struct _LIBSSH2_USERAUTH_KBDINT_PROMPT
{
    unsigned char *text;
    size_t length;
    unsigned char echo;
} LIBSSH2_USERAUTH_KBDINT_PROMPT;

typedef struct _LIBSSH2_USERAUTH_KBDINT_RESPONSE
{
    char *text;
    unsigned int length;  /* FIXME: change type to size_t */
} LIBSSH2_USERAUTH_KBDINT_RESPONSE;

/* 'keyboard-interactive' authentication callback */
#define LIBSSH2_USERAUTH_KBDINT_RESPONSE_FUNC(name_) \
    void name_(const char *name, int name_len, const char *instruction, \
               int instruction_len, int num_prompts, \
               const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts, \
               LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses, void **abstract)

LIBSSH2_SESSION *libssh2_session_init(void);
int libssh2_session_free(LIBSSH2_SESSION *session);
int libssh2_session_disconnect(LIBSSH2_SESSION *session, const char *description);
int libssh2_session_handshake(LIBSSH2_SESSION *session, libssh2_socket_t socket);
void libssh2_session_set_blocking(LIBSSH2_SESSION *session, int blocking);
void **libssh2_session_abstract(LIBSSH2_SESSION *session);
typedef void (libssh2_cb_generic)(void);
libssh2_cb_generic *libssh2_session_callback_set2(LIBSSH2_SESSION *session,
                                                  int cbtype,
                                                  libssh2_cb_generic *callback);

const char *libssh2_session_banner_get(LIBSSH2_SESSION *session);
void libssh2_keepalive_config(LIBSSH2_SESSION *session, int want_reply, unsigned int interval);
int libssh2_keepalive_send(LIBSSH2_SESSION *session, int *seconds_to_next);

int libssh2_userauth_password(LIBSSH2_SESSION *session, const char *username, const char *password);
int libssh2_userauth_publickey_fromfile(LIBSSH2_SESSION *session, const char *username, const char *publickey, const char *privatekey, const char *passphrase);

LIBSSH2_CHANNEL *libssh2_channel_open_session(LIBSSH2_SESSION *session);
int libssh2_channel_free(LIBSSH2_CHANNEL *channel);
int libssh2_channel_close(LIBSSH2_CHANNEL *channel);

ssize_t libssh2_channel_read_ex(LIBSSH2_CHANNEL *channel, int stream_id, char *buf, size_t buflen);
#define libssh2_channel_read(channel, buf, buflen) libssh2_channel_read_ex((channel), 0, (buf), (buflen))
#define libssh2_channel_read_stderr(channel, buf, buflen) libssh2_channel_read_ex((channel), 1, (buf), (buflen))

ssize_t libssh2_channel_write(LIBSSH2_CHANNEL *channel, const char *buf, size_t buflen);
int libssh2_channel_request_pty_ex(LIBSSH2_CHANNEL *channel, const char *term, unsigned int term_len, const char *modes, unsigned int modes_len, int width, int height, int width_px, int height_px);
int libssh2_channel_request_pty_size_ex(LIBSSH2_CHANNEL *channel, int width, int height, int width_px, int height_px);

#endif