/* The scripted server behind the SSH transport tests -- see fake_libssh2.h. */
#include "fake_libssh2.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <ws2tcpip.h>
#define FAKE_SOCKLEN int
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#define FAKE_SOCKLEN socklen_t
#endif

FakeSsh fake_ssh;

typedef struct { const char *data; size_t len; long rc; } Step;

/* The part of the state no test needs to see. */
static struct {
    int      on;
    Step     step[2][FAKE_MAX_STEPS];
    int      n_step[2], at[2];
    int      eof;
    long     broken;
    int      i_write, i_size;
    const char *held;                /* the write that got "try again" */
    size_t   held_len;
    char     held_copy[64];          /* and how it began */
    FakeSize held_size;              /* the size request that did */
    libssh2_socket_t sock;
    int      has_sock;
    int      channel_live, session_live, channel_closed;
} st;

static char g_session_mem, g_channel_mem;
#define THE_SESSION ((LIBSSH2_SESSION *)(void *)&g_session_mem)
#define THE_CHANNEL ((LIBSSH2_CHANNEL *)(void *)&g_channel_mem)

static void use_session(const LIBSSH2_SESSION *s)
{
    if (s != THE_SESSION || !st.session_live) fake_ssh.misuse++;
}

static void use_channel(const LIBSSH2_CHANNEL *c)
{
    if (c != THE_CHANNEL || !st.channel_live) fake_ssh.misuse++;
}

/* ---- script ------------------------------------------------------------- */

void fake_ssh_begin(void)
{
    memset(&fake_ssh, 0, sizeof fake_ssh);
    memset(&st, 0, sizeof st);
    fake_ssh.blocking = -1;
    fake_ssh.timeout = -1;
    st.on = 1;
}

void fake_ssh_end(void) { st.on = 0; }

static void add_step(int stream, const char *data, size_t len, long rc)
{
    int i = st.n_step[stream];
    if (i >= FAKE_MAX_STEPS) { fake_ssh.misuse++; return; }
    st.step[stream][i].data = data;
    st.step[stream][i].len = len;
    st.step[stream][i].rc = rc;
    st.n_step[stream]++;
}

void fake_ssh_data(int stream, const char *data, size_t len) { add_step(stream, data, len, 0); }
void fake_ssh_text(int stream, const char *text) { add_step(stream, text, strlen(text), 0); }
void fake_ssh_result(int stream, long rc) { add_step(stream, NULL, 0, rc); }
void fake_ssh_eof(void) { st.eof = 1; }
void fake_ssh_broken(long rc) { st.broken = rc; }

size_t fake_ssh_unread(void)
{
    size_t n = 0;
    for (int s = 0; s < 2; s++)
        for (int i = st.at[s]; i < st.n_step[s]; i++) n += st.step[s][i].len;
    return n;
}

SshSession *fake_ssh_session(void)
{
    SshSession *s = ssh_session_new();
    if (s) s->connected = true;
    return s;
}

/* ---- the wrapped calls --------------------------------------------------- *
 * __real_X is libssh2's own X, __wrap_X what the product's call reaches. */

#define WRAP(ret, name, params, args) \
    ret __real_##name params;         \
    ret __wrap_##name params;         \
    ret __wrap_##name params          \
    {                                 \
        if (!st.on) return __real_##name args;

#define WRAP_VOID(name, params, args) \
    void __real_##name params;        \
    void __wrap_##name params;        \
    void __wrap_##name params         \
    {                                 \
        if (!st.on) { __real_##name args; return; }

WRAP(LIBSSH2_SESSION *, libssh2_session_init_ex,
     (LIBSSH2_ALLOC_FUNC((*a)), LIBSSH2_FREE_FUNC((*f)), LIBSSH2_REALLOC_FUNC((*r)), void *abstract),
     (a, f, r, abstract))
    if (fake_ssh.init_fails) return NULL;
    fake_ssh.sessions++;
    st.session_live = 1;
    return THE_SESSION;
}

/* 1 while the server could still answer: it has not closed the channel, and the
 * connection is up. Reads the socket the way libssh2 does, through the callback. */
static int must_wait_for_close(void)
{
    if (!fake_ssh.server_open || fake_ssh.blocking != 0) return 0;
    if (!st.has_sock || !fake_ssh.recv_cb) return 1;
    char b[64];
    ssize_t n;
    do {
        n = fake_ssh.recv_cb(st.sock, b, sizeof b, 0, &fake_ssh.abstract);
    } while (n > 0);
    return n == -EAGAIN;
}

static int let_channel_go(void)
{
    if (!st.channel_closed && must_wait_for_close()) return LIBSSH2_ERROR_EAGAIN;
    st.channel_live = 0;
    fake_ssh.channels_released++;
    return 0;
}

WRAP(int, libssh2_session_free, (LIBSSH2_SESSION *s), (s))
    use_session(s);
    if (st.channel_live) {
        int rc = let_channel_go();
        if (rc) return rc;
    }
    st.session_live = 0;
    fake_ssh.sessions_released++;
    return 0;
}

WRAP(int, libssh2_session_disconnect_ex,
     (LIBSSH2_SESSION *s, int reason, const char *description, const char *lang),
     (s, reason, description, lang))
    use_session(s);
    fake_ssh.session_disconnects++;
    if (fake_ssh.watch) {
        for (size_t i = 0; i < sizeof fake_ssh.watch->cached_passphrase; i++)
            if (fake_ssh.watch->cached_passphrase[i]) fake_ssh.passphrase_left++;
    }
    return 0;
}

WRAP(int, libssh2_session_handshake, (LIBSSH2_SESSION *s, libssh2_socket_t sock), (s, sock))
    use_session(s);
    fake_ssh.handshakes++;
    st.sock = sock;
    st.has_sock = 1;
    /* libssh2 switches the socket to non-blocking and does its own waiting. */
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(sock, (long)FIONBIO, &nb);
#else
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
#endif
    return fake_ssh.handshake_rc;
}

WRAP(void **, libssh2_session_abstract, (LIBSSH2_SESSION *s), (s))
    use_session(s);
    return &fake_ssh.abstract;
}

#if defined(LIBSSH2_VERSION_NUM) && LIBSSH2_VERSION_NUM >= 0x010b01
WRAP(libssh2_cb_generic *, libssh2_session_callback_set2,
     (LIBSSH2_SESSION *s, int type, libssh2_cb_generic *cb), (s, type, cb))
    use_session(s);
    if (type == LIBSSH2_CALLBACK_RECV)
        fake_ssh.recv_cb = (ssize_t (*)(libssh2_socket_t, void *, size_t, int, void **))cb;
    return NULL;
}
#else
WRAP(void *, libssh2_session_callback_set,
     (LIBSSH2_SESSION *s, int type, void *cb), (s, type, cb))
    use_session(s);
    if (type == LIBSSH2_CALLBACK_RECV) memcpy(&fake_ssh.recv_cb, &cb, sizeof cb);
    return NULL;
}
#endif

WRAP_VOID(libssh2_session_set_blocking, (LIBSSH2_SESSION *s, int blocking), (s, blocking))
    use_session(s);
    fake_ssh.blocking = blocking;
}

WRAP_VOID(libssh2_session_set_timeout, (LIBSSH2_SESSION *s, long ms), (s, ms))
    use_session(s);
    fake_ssh.timeout = ms;
}

WRAP(int, libssh2_session_last_errno, (LIBSSH2_SESSION *s), (s))
    use_session(s);
    return fake_ssh.last_errno;
}

WRAP(const char *, libssh2_session_banner_get, (LIBSSH2_SESSION *s), (s))
    use_session(s);
    return "SSH-2.0-Scripted";
}

WRAP_VOID(libssh2_keepalive_config, (LIBSSH2_SESSION *s, int want_reply, unsigned int interval),
          (s, want_reply, interval))
    use_session(s);
    fake_ssh.ka_calls++;
    fake_ssh.ka_reply = want_reply;
    fake_ssh.ka_interval = (int)interval;
}

WRAP(int, libssh2_keepalive_send, (LIBSSH2_SESSION *s, int *next_s), (s, next_s))
    use_session(s);
    fake_ssh.ka_sends++;
    *next_s = fake_ssh.ka_next_s;
    return 0;
}

/* ---- signing in ---- */

static void copy_text(char *out, size_t cap, const char *in, size_t len)
{
    if (!in) len = 0;
    if (len >= cap) len = cap - 1;
    if (len) memcpy(out, in, len);
    out[len] = '\0';
}

static int auth_result(int ok, int refused)
{
    if (ok) fake_ssh.authenticated = 1;
    fake_ssh.last_errno = ok ? 0 : refused;
    return ok ? 0 : refused;
}

WRAP(char *, libssh2_userauth_list, (LIBSSH2_SESSION *s, const char *user, unsigned int len),
     (s, user, len))
    use_session(s);
    fake_ssh.list_calls++;
    copy_text(fake_ssh.user, sizeof fake_ssh.user, user, len);
    return fake_ssh.auth_list;
}

WRAP(int, libssh2_userauth_authenticated, (LIBSSH2_SESSION *s), (s))
    use_session(s);
    return fake_ssh.authenticated;
}

WRAP(int, libssh2_userauth_password_ex,
     (LIBSSH2_SESSION *s, const char *user, unsigned int ulen, const char *pw, unsigned int plen,
      LIBSSH2_PASSWD_CHANGEREQ_FUNC((*cb))),
     (s, user, ulen, pw, plen, cb))
    use_session(s);
    fake_ssh.password_calls++;
    copy_text(fake_ssh.user, sizeof fake_ssh.user, user, ulen);
    copy_text(fake_ssh.password, sizeof fake_ssh.password, pw, plen);
    return auth_result(fake_ssh.good_password &&
                       strcmp(fake_ssh.password, fake_ssh.good_password) == 0,
                       LIBSSH2_ERROR_AUTHENTICATION_FAILED);
}

WRAP(int, libssh2_userauth_publickey_fromfile_ex,
     (LIBSSH2_SESSION *s, const char *user, unsigned int ulen, const char *pub, const char *priv,
      const char *pp),
     (s, user, ulen, pub, priv, pp))
    use_session(s);
    fake_ssh.key_calls++;
    fake_ssh.key_public_given = pub != NULL;
    copy_text(fake_ssh.user, sizeof fake_ssh.user, user, ulen);
    copy_text(fake_ssh.key_path, sizeof fake_ssh.key_path, priv, priv ? strlen(priv) : 0);
    copy_text(fake_ssh.passphrase, sizeof fake_ssh.passphrase, pp, pp ? strlen(pp) : 0);
    /* a key file that cannot be opened with this passphrase */
    return auth_result(fake_ssh.good_passphrase &&
                       strcmp(fake_ssh.passphrase, fake_ssh.good_passphrase) == 0,
                       LIBSSH2_ERROR_FILE);
}

WRAP(int, libssh2_userauth_keyboard_interactive_ex,
     (LIBSSH2_SESSION *s, const char *user, unsigned int ulen,
      LIBSSH2_USERAUTH_KBDINT_RESPONSE_FUNC((*cb))),
     (s, user, ulen, cb))
    use_session(s);
    fake_ssh.kbd_calls++;
    fake_ssh.kbd_cb = cb;
    copy_text(fake_ssh.user, sizeof fake_ssh.user, user, ulen);
    for (int r = 0; r < fake_ssh.n_rounds; r++) {
        FakeKbdRound *k = &fake_ssh.round[r];
        LIBSSH2_USERAUTH_KBDINT_PROMPT p[FAKE_MAX_PROMPTS];
        LIBSSH2_USERAUTH_KBDINT_RESPONSE a[FAKE_MAX_PROMPTS];
        memset(p, 0, sizeof p);
        memset(a, 0, sizeof a);
        for (int i = 0; i < k->n; i++) {
            /* the length is right, but nothing ends the text: libssh2 gives no NUL */
            size_t n = strlen(k->prompt[i]);
            p[i].text = (unsigned char *)malloc(n + 1);
            if (!p[i].text) return LIBSSH2_ERROR_ALLOC;
            memcpy(p[i].text, k->prompt[i], n);
            p[i].text[n] = '#';
            p[i].length = n;
            p[i].echo = (unsigned char)k->echo[i];
        }
        cb("", 0, k->instruction, k->instruction ? (int)strlen(k->instruction) : 0,
           k->n, k->n ? p : NULL, k->n ? a : NULL, &fake_ssh.abstract);
        for (int i = 0; i < k->n; i++) {
            k->answered[i] = a[i].text != NULL;
            copy_text(k->answer[i], sizeof k->answer[i], a[i].text, a[i].length);
            free(a[i].text);
            free(p[i].text);
        }
        k->timeout_after = fake_ssh.timeout;
    }
    return auth_result(fake_ssh.kbd_rc == 0, fake_ssh.kbd_rc);
}

/* ---- the channel ---- */

WRAP(LIBSSH2_CHANNEL *, libssh2_channel_open_ex,
     (LIBSSH2_SESSION *s, const char *type, unsigned int tlen, unsigned int window,
      unsigned int packet, const char *msg, unsigned int mlen),
     (s, type, tlen, window, packet, msg, mlen))
    use_session(s);
    if (fake_ssh.open_fails) return NULL;
    fake_ssh.channels++;
    st.channel_live = 1;
    return THE_CHANNEL;
}

WRAP(int, libssh2_channel_close, (LIBSSH2_CHANNEL *c), (c))
    use_channel(c);
    if (must_wait_for_close()) return LIBSSH2_ERROR_EAGAIN;
    st.channel_closed = 1;
    return 0;
}

WRAP(int, libssh2_channel_free, (LIBSSH2_CHANNEL *c), (c))
    use_channel(c);
    fake_ssh.channel_free_calls++;
    return let_channel_go();
}

/* The library's end of channel: said by the server, and nothing left to read. */
WRAP(int, libssh2_channel_eof, (LIBSSH2_CHANNEL *c), (c))
    use_channel(c);
    return st.eof && fake_ssh_unread() == 0;
}

WRAP(ssize_t, libssh2_channel_read_ex, (LIBSSH2_CHANNEL *c, int stream, char *buf, size_t cap),
     (c, stream, buf, cap))
    use_channel(c);
    fake_ssh.read_calls++;
    int s = stream == FAKE_STDOUT ? 0 : 1;
    if (st.at[s] >= st.n_step[s]) {
        if (st.broken) return (ssize_t)st.broken;
        return st.eof ? 0 : LIBSSH2_ERROR_EAGAIN;
    }
    Step *p = &st.step[s][st.at[s]];
    if (p->rc) { st.at[s]++; return (ssize_t)p->rc; }
    size_t n = p->len < cap ? p->len : cap;
    memcpy(buf, p->data, n);
    p->data += n;
    p->len -= n;
    if (p->len == 0) st.at[s]++;
    return (ssize_t)n;
}

WRAP(ssize_t, libssh2_channel_write_ex,
     (LIBSSH2_CHANNEL *c, int stream, const char *buf, size_t len), (c, stream, buf, len))
    use_channel(c);
    fake_ssh.write_calls++;
    size_t head = len < sizeof st.held_copy ? len : sizeof st.held_copy;
    if (st.held) {
        /* the packet is half sent: other bytes now would garble it */
        if (buf != st.held || len != st.held_len || memcmp(buf, st.held_copy, head) != 0)
            fake_ssh.misuse++;
        st.held = NULL;
    }
    long rc = (long)len;
    if (st.i_write < fake_ssh.n_write) rc = fake_ssh.write_rc[st.i_write++];
    else if (fake_ssh.write_after) rc = fake_ssh.write_after;
    if (rc == FAKE_AGAIN) {
        st.held = buf;
        st.held_len = len;
        memcpy(st.held_copy, buf, head);
    }
    if (rc <= 0) return (ssize_t)rc;
    size_t n = (size_t)rc < len ? (size_t)rc : len;
    if (fake_ssh.rx_len + n > sizeof fake_ssh.rx) { fake_ssh.misuse++; return -1; }
    memcpy(fake_ssh.rx + fake_ssh.rx_len, buf, n);
    fake_ssh.rx_len += n;
    return (ssize_t)n;
}

static void got_size(int cols, int rows)
{
    if (fake_ssh.n_sizes < FAKE_MAX_SIZES) {
        fake_ssh.size[fake_ssh.n_sizes].cols = cols;
        fake_ssh.size[fake_ssh.n_sizes].rows = rows;
        fake_ssh.n_sizes++;
    } else {
        fake_ssh.misuse++;
    }
    fake_ssh.rx_len_at_size = fake_ssh.rx_len;
}

WRAP(int, libssh2_channel_request_pty_ex,
     (LIBSSH2_CHANNEL *c, const char *term, unsigned int tlen, const char *modes,
      unsigned int mlen, int width, int height, int wpx, int hpx),
     (c, term, tlen, modes, mlen, width, height, wpx, hpx))
    use_channel(c);
    if (fake_ssh.pty_rc) return fake_ssh.pty_rc;
    copy_text(fake_ssh.pty_term, sizeof fake_ssh.pty_term, term, tlen);
    got_size(width, height);
    return 0;
}

WRAP(int, libssh2_channel_request_pty_size_ex,
     (LIBSSH2_CHANNEL *c, int width, int height, int wpx, int hpx), (c, width, height, wpx, hpx))
    use_channel(c);
    fake_ssh.size_calls++;
    int rc = st.i_size < fake_ssh.n_size ? fake_ssh.size_rc[st.i_size++] : 0;
    if (st.held_size.cols) { width = st.held_size.cols; height = st.held_size.rows; }
    st.held_size.cols = st.held_size.rows = 0;
    if (rc == LIBSSH2_ERROR_EAGAIN) {
        st.held_size.cols = width;
        st.held_size.rows = height;
    }
    if (rc == 0) got_size(width, height);
    return rc;
}

WRAP(int, libssh2_channel_process_startup,
     (LIBSSH2_CHANNEL *c, const char *req, unsigned int rlen, const char *msg, unsigned int mlen),
     (c, req, rlen, msg, mlen))
    use_channel(c);
    copy_text(fake_ssh.startup, sizeof fake_ssh.startup, req, rlen);
    return 0;
}

/* ---- loopback sockets ----------------------------------------------------- */

SOCKET fake_listen(int *port)
{
#ifdef _WIN32
    static int started;
    if (!started) { WSADATA wd; started = WSAStartup(MAKEWORD(2, 2), &wd) == 0; }
#endif
    *port = 0;
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
    if (l == INVALID_SOCKET) return l;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    FAKE_SOCKLEN n = (FAKE_SOCKLEN)sizeof a;
    if (bind(l, (struct sockaddr *)&a, n) == 0 && listen(l, 4) == 0 &&
        getsockname(l, (struct sockaddr *)&a, &n) == 0)
        *port = (int)ntohs(a.sin_port);
    return l;
}

int fake_socket_readable(SOCKET s)
{
    if (s == INVALID_SOCKET) return 0;
    fd_set r;
    struct timeval tv = { 5, 0 };
    FD_ZERO(&r);
    FD_SET(s, &r);
    return select((int)s + 1, &r, NULL, NULL, &tv) > 0;
}

SOCKET fake_accept(SOCKET listener)
{
    if (!fake_socket_readable(listener)) return INVALID_SOCKET;
    return accept(listener, NULL, NULL);
}

int fake_socket_send(SOCKET s, const char *data, int len)
{
    return send(s, data, (size_t)len, 0) == len;
}

int fake_socket_closed(SOCKET s)
{
    char b;
    return fake_socket_readable(s) && recv(s, &b, 1, 0) <= 0;
}

int fake_socket_is_open(SOCKET s)
{
    int type = 0;
    FAKE_SOCKLEN n = (FAKE_SOCKLEN)sizeof type;
    return getsockopt(s, SOL_SOCKET, SO_TYPE, (char *)&type, &n) == 0;
}

void fake_socket_close(SOCKET s)
{
    if (s == INVALID_SOCKET) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

void fake_socket_reset(SOCKET s)
{
    struct linger now = { 1, 0 };
    (void)setsockopt(s, SOL_SOCKET, SO_LINGER, (const char *)&now, (FAKE_SOCKLEN)sizeof now);
    fake_socket_close(s);
}
