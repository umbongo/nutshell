/* ssh_connect(), the receive callback and the sign-in calls of ssh_session.c
 * against a scripted server (tests/fake_libssh2.h). The connection is a real one
 * to a loopback socket of the test's own; nothing speaks SSH on it. */
#include "test_framework.h"
#include "fake_libssh2.h"
#include "ssh_auth_plan.h"
#include "ssh_channel.h"
#include "ssh_io.h"
#include "ssh_kbd.h"
#include "ssh_timeout.h"
#include <errno.h>
#include <string.h>

typedef struct { SOCKET listener, far_end; SshSession *s; int rc; } Link;

/* The script (fake_ssh.*) may be set between begin and link_open. */
static int link_open(Link *l)
{
    int port = 0;
    l->far_end = INVALID_SOCKET;
    l->s = NULL;
    l->rc = -99;
    l->listener = fake_listen(&port);
    if (port == 0) return 0;
    l->s = ssh_session_new();
    if (!l->s) return 0;
    l->rc = ssh_connect(l->s, "127.0.0.1", port);
    l->far_end = fake_accept(l->listener);
    return l->far_end != INVALID_SOCKET;
}

static void link_close(Link *l)
{
    ssh_session_free(l->s);
    fake_socket_close(l->far_end);
    fake_socket_close(l->listener);
    fake_ssh_end();
}

static ssize_t receive(const Link *l, char *buf, size_t cap)
{
    if (!fake_ssh.recv_cb) return -9999;
    return fake_ssh.recv_cb(l->s->socket, buf, cap, 0, &fake_ssh.abstract);
}

/* ---- connecting ----------------------------------------------------------- */

int test_ssh_connect_sets_the_session_up(void)
{
    TEST_BEGIN();
    Link l;
    fake_ssh_begin();
    ASSERT_TRUE(link_open(&l));
    ASSERT_EQ(l.rc, 0);
    ASSERT_TRUE(l.s->connected);
    ASSERT_EQ(fake_ssh.handshakes, 1);
    ASSERT_TRUE(fake_ssh.abstract == l.s);
    ASSERT_TRUE(fake_ssh.recv_cb != NULL);
    ASSERT_EQ(fake_ssh.timeout, (long)SSH_SETUP_TIMEOUT_MS);
    /* no keepalive while signing in: it would cut a long prompt short */
    ASSERT_EQ(fake_ssh.ka_calls, 1);
    ASSERT_EQ(fake_ssh.ka_interval, 0);
    int on = 0;
#ifdef _WIN32
    int n = (int)sizeof on;
#else
    socklen_t n = (socklen_t)sizeof on;
#endif
    ASSERT_EQ(getsockopt(l.s->socket, SOL_SOCKET, SO_KEEPALIVE, (char *)&on, &n), 0);
    ASSERT_TRUE(on != 0);
    link_close(&l);
    ASSERT_EQ(fake_ssh.sessions_released, 1);
    TEST_END();
}

int test_ssh_connect_handshake_fails(void)
{
    TEST_BEGIN();
    for (int timeout = 0; timeout < 2; timeout++) {
        Link l;
        fake_ssh_begin();
        fake_ssh.handshake_rc = timeout ? LIBSSH2_ERROR_TIMEOUT : LIBSSH2_ERROR_KEX_FAILURE;
        fake_ssh.last_errno = fake_ssh.handshake_rc;
        ASSERT_TRUE(link_open(&l));
        ASSERT_EQ(l.rc, -1);
        ASSERT_FALSE(l.s->connected);
        ASSERT_EQ(ssh_session_timed_out(l.s), timeout);
        ASSERT_NOT_NULL(strstr(l.s->last_error, timeout ? "Timed out after 15 s waiting for 127.0.0.1:"
                                                        : "SSH handshake failed"));
        /* the connection is given up at once, not when the tab is closed */
        ASSERT_TRUE(fake_socket_closed(l.far_end));
        ASSERT_TRUE(l.s->socket == INVALID_SOCKET);
        ASSERT_EQ(ssh_session_peer_closed(l.s), 1);
        /* and no sign-in is tried on it */
        ASSERT_EQ(ssh_auth_password(l.s, "ann", "pw"), -1);
        ASSERT_EQ(fake_ssh.password_calls, 0);
        link_close(&l);
    }
    TEST_END();
}

int test_ssh_connect_refuses_a_bad_port(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    SshSession *s = ssh_session_new();
    ASSERT_NOT_NULL(s);
    const int bad[] = { 0, -1, 65536 };
    for (size_t i = 0; s && i < sizeof bad / sizeof bad[0]; i++) {
        s->last_error[0] = '\0';
        ASSERT_EQ(ssh_connect(s, "127.0.0.1", bad[i]), -1);
        ASSERT_STR_EQ(s->last_error, "Invalid port number");
    }
    ASSERT_EQ(ssh_connect(NULL, "127.0.0.1", 22), -1);
    ASSERT_EQ(fake_ssh.handshakes, 0);
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* libssh2 reads the socket through our callback and takes exactly -EAGAIN for
 * "nothing yet"; any other negative value ends the session. */
int test_ssh_recv_callback_contract(void)
{
    TEST_BEGIN();
    Link l;
    char b[16];
    fake_ssh_begin();
    ASSERT_TRUE(link_open(&l));
    ASSERT_EQ((long)receive(&l, b, sizeof b), (long)-EAGAIN);
    ASSERT_EQ(l.s->bytes_read_total, (uint64_t)0);

    ASSERT_TRUE(fake_socket_send(l.far_end, "0123456789", 10));
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    ASSERT_EQ((long)receive(&l, b, 4), 4L);
    ASSERT_TRUE(memcmp(b, "0123", 4) == 0);
    ASSERT_EQ((long)receive(&l, b, sizeof b), 6L);
    /* every byte counts as a sign of life for the silent-link check */
    ASSERT_EQ(l.s->bytes_read_total, (uint64_t)10);
    ASSERT_EQ((long)receive(&l, b, sizeof b), (long)-EAGAIN);
    ASSERT_EQ(l.s->bytes_read_total, (uint64_t)10);

    /* without a session to count for, it still reads */
    ASSERT_TRUE(fake_socket_send(l.far_end, "x", 1));
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    void *none = NULL;
    ASSERT_TRUE(fake_ssh.recv_cb != NULL);
    if (fake_ssh.recv_cb) {
        ASSERT_EQ((long)fake_ssh.recv_cb(l.s->socket, b, sizeof b, 0, &none), 1L);
        ASSERT_EQ((long)fake_ssh.recv_cb((libssh2_socket_t)INVALID_SOCKET, b, sizeof b, 0, &none),
                  (long)-EBADF);
    }

    fake_socket_close(l.far_end);
    l.far_end = INVALID_SOCKET;
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    ASSERT_EQ((long)receive(&l, b, sizeof b), 0L);
    link_close(&l);
    TEST_END();
}

/* As test_session_peer_closed, which needs a socketpair, on every system. */
int test_ssh_peer_closed_over_loopback(void)
{
    TEST_BEGIN();
    Link l;
    char b[4];
    fake_ssh_begin();
    ASSERT_TRUE(link_open(&l));
    ASSERT_EQ(ssh_session_peer_closed(l.s), 0);
    ASSERT_TRUE(fake_socket_send(l.far_end, "x", 1));
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    ASSERT_EQ(ssh_session_peer_closed(l.s), 0);
    ASSERT_EQ((long)receive(&l, b, sizeof b), 1L);   /* asking took nothing away */
    fake_socket_close(l.far_end);
    l.far_end = INVALID_SOCKET;
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    ASSERT_EQ(ssh_session_peer_closed(l.s), 1);
    link_close(&l);
    TEST_END();
}

/* A reset is an end too, and must never pass for "nothing yet". */
int test_ssh_reset_is_not_nothing_yet(void)
{
    TEST_BEGIN();
    Link l;
    char b[4];
    fake_ssh_begin();
    ASSERT_TRUE(link_open(&l));
    fake_socket_reset(l.far_end);
    l.far_end = INVALID_SOCKET;
    ASSERT_TRUE(fake_socket_readable(l.s->socket));
    ASSERT_EQ(ssh_session_peer_closed(l.s), 1);
    /* the system may report a reset once and a plain end after it */
    long n = (long)receive(&l, b, sizeof b);
    ASSERT_TRUE(n <= 0);
    ASSERT_TRUE(n != (long)-EAGAIN);
    link_close(&l);
    TEST_END();
}

int test_ssh_session_settings_reach_libssh2(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    SshSession *s = fake_ssh_session();
    ASSERT_NOT_NULL(s);
    ssh_session_set_blocking(s, false);
    ASSERT_EQ(fake_ssh.blocking, 0);
    ssh_session_set_blocking(s, true);
    ASSERT_EQ(fake_ssh.blocking, 1);
    ssh_session_set_timeout(s, 0);
    ASSERT_EQ(fake_ssh.timeout, 0L);
    /* a keepalive has to ask for a reply: the reply is the sign of life */
    ssh_session_set_keepalive(s, 30);
    ASSERT_EQ(fake_ssh.ka_interval, 30);
    ASSERT_EQ(fake_ssh.ka_reply, 1);
    ssh_session_set_keepalive(s, -5);
    ASSERT_EQ(fake_ssh.ka_interval, 0);
    /* each call reaches libssh2, and its wait comes back */
    int next_s = 7;
    fake_ssh.ka_next_s = 41;
    ssh_session_keepalive(s, &next_s);
    ASSERT_EQ(fake_ssh.ka_sends, 1);
    ASSERT_EQ(next_s, 41);
    ASSERT_STR_EQ(ssh_session_banner(s), "SSH-2.0-Scripted");
    ASSERT_NULL(ssh_session_banner(NULL));
    fake_ssh.last_errno = LIBSSH2_ERROR_SOCKET_SEND;
    ASSERT_EQ(ssh_session_last_errno(s), LIBSSH2_ERROR_SOCKET_SEND);
    ASSERT_EQ(ssh_session_timed_out(s), 0);
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* ---- signing in ------------------------------------------------------------ */

/* The saved password is wrong, the typed one right: the plan is asked what is
 * next after each answer, as the connection thread does. */
int test_ssh_password_wrong_then_right(void)
{
    TEST_BEGIN();
    char list[] = "publickey,password";
    fake_ssh_begin();
    fake_ssh.auth_list = list;
    fake_ssh.good_password = "right";
    SshSession *s = fake_ssh_session();
    ASSERT_NOT_NULL(s);

    SshAuthPlan p;
    ssh_auth_plan_init(&p, 0, "wrong", ssh_auth_methods_parse(ssh_auth_list(s, "ann"), NULL, 0));
    ASSERT_STR_EQ(fake_ssh.user, "ann");
    ASSERT_EQ((int)ssh_auth_next(&p), (int)SSH_STEP_PASSWORD_SAVED);
    int rc = ssh_auth_password(s, "ann", ssh_auth_saved_for(&p, SSH_STEP_PASSWORD_SAVED, "wrong"));
    ssh_auth_plan_record(&p, SSH_STEP_PASSWORD_SAVED, 1);
    ASSERT_EQ(rc, SSH_RC_AUTH_FAILED);
    ASSERT_EQ(ssh_session_authenticated(s), 0);
    ASSERT_STR_EQ(fake_ssh.password, "wrong");
    ASSERT_TRUE(ssh_auth_may_continue(rc, ssh_session_timed_out(s), ssh_session_last_errno(s)));

    ASSERT_EQ((int)ssh_auth_next(&p), (int)SSH_STEP_PASSWORD_ASK);
    rc = ssh_auth_password(s, "ann", "right");
    ASSERT_EQ(rc, 0);
    ASSERT_STR_EQ(fake_ssh.password, "right");
    ASSERT_EQ(ssh_session_authenticated(s), 1);
    ASSERT_EQ(fake_ssh.password_calls, 2);
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* A server that takes only keys, for a profile with a password: no password
 * leaves the PC. And one that asks for nothing at all. */
int test_ssh_no_method_in_common(void)
{
    TEST_BEGIN();
    char list[] = "publickey";
    fake_ssh_begin();
    fake_ssh.auth_list = list;
    SshSession *s = fake_ssh_session();
    ASSERT_NOT_NULL(s);
    SshAuthPlan p;
    ssh_auth_plan_init(&p, 0, "pw", ssh_auth_methods_parse(ssh_auth_list(s, "ann"), NULL, 0));
    ASSERT_EQ((int)ssh_auth_next(&p), (int)SSH_STEP_DONE);

    fake_ssh.auth_list = NULL;
    ASSERT_NULL(ssh_auth_list(s, "ann"));
    ASSERT_EQ(ssh_session_authenticated(s), 0);       /* the call failed */
    fake_ssh.authenticated = 1;
    ASSERT_EQ(ssh_session_authenticated(s), 1);       /* the server wants no proof */
    ASSERT_NULL(ssh_auth_list(s, NULL));
    ASSERT_EQ(fake_ssh.list_calls, 2);
    ASSERT_EQ(fake_ssh.password_calls + fake_ssh.key_calls + fake_ssh.kbd_calls, 0);
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* A key file that needs a passphrase: a wrong one gives the code that makes the
 * connection thread ask, the right one signs in. */
int test_ssh_key_passphrase_wrong_then_right(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    fake_ssh.good_passphrase = "open sesame";
    SshSession *s = fake_ssh_session();
    ASSERT_NOT_NULL(s);
    ASSERT_EQ(ssh_auth_key(s, "ann", "C:/keys/id_ed25519", ""), LIBSSH2_ERROR_FILE);
    ASSERT_EQ(ssh_auth_key(s, "ann", "C:/keys/id_ed25519", "wrong"), LIBSSH2_ERROR_FILE);
    ASSERT_EQ(ssh_session_authenticated(s), 0);
    ASSERT_EQ(ssh_auth_key(s, "ann", "C:/keys/id_ed25519", "open sesame"), 0);
    ASSERT_EQ(ssh_session_authenticated(s), 1);
    ASSERT_STR_EQ(fake_ssh.user, "ann");
    ASSERT_STR_EQ(fake_ssh.key_path, "C:/keys/id_ed25519");
    ASSERT_EQ(fake_ssh.key_public_given, 0);          /* derived from the private key */
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* The passphrase kept for the session is gone before the session is. */
int test_ssh_kept_passphrase_is_wiped(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    SshSession *s = fake_ssh_session();
    ASSERT_NOT_NULL(s);
    if (s) memset(s->cached_passphrase, 'p', sizeof s->cached_passphrase - 1u);
    fake_ssh.watch = s;
    ssh_session_free(s);
    fake_ssh.watch = NULL;
    ASSERT_EQ(fake_ssh.session_disconnects, 1);
    ASSERT_EQ(fake_ssh.passphrase_left, 0);
    fake_ssh_end();
    TEST_END();
}

/* ---- keyboard-interactive -------------------------------------------------- */

typedef struct { int asked; const char *answers[4]; char label[4][64]; char text[4][128]; } User;

/* The person at the keyboard: gives the next answer, cancels at a NULL one. */
static int user_answers(void *ui, const SshKbdAsk *q, char *answer, size_t cap, int *save)
{
    User *u = (User *)ui;
    int i = u->asked < 4 ? u->asked : 3;
    u->asked++;
    *save = 0;
    snprintf(u->label[i], sizeof u->label[i], "%s", q->label);
    snprintf(u->text[i], sizeof u->text[i], "%s", q->text);
    if (!u->answers[i]) return 0;
    snprintf(answer, cap, "%s", u->answers[i]);
    return 1;
}

static void kbd_ctx(SshKbdCtx *c, User *u, const char *saved)
{
    memset(c, 0, sizeof *c);
    c->ask = user_answers;
    c->ui_user = u;
    c->saved = saved;
    c->setup_limit_ms = SSH_SETUP_TIMEOUT_MS;
}

/* A round with nothing to answer, one with two prompts, one with a code: each
 * answer goes to its own prompt, the saved password without asking. */
int test_ssh_kbdint_rounds(void)
{
    TEST_BEGIN();
    Link l;
    fake_ssh_begin();
    fake_ssh.n_rounds = 3;
    fake_ssh.round[0].instruction = "Maintenance tonight";
    fake_ssh.round[1].n = 2;
    fake_ssh.round[1].prompt[0] = "Password: ";
    fake_ssh.round[1].prompt[1] = "Town: ";
    fake_ssh.round[1].echo[1] = 1;
    fake_ssh.round[2].n = 1;
    fake_ssh.round[2].prompt[0] = "Verification code: ";
    ASSERT_TRUE(link_open(&l));

    User u = { 0, { "Delft", "123456", NULL, NULL }, { { 0 } }, { { 0 } } };
    SshKbdCtx c;
    kbd_ctx(&c, &u, "s3cret");
    ASSERT_EQ(ssh_auth_kbdint(l.s, "ann", &c), 0);
    ASSERT_STR_EQ(fake_ssh.user, "ann");
    ASSERT_EQ(ssh_session_authenticated(l.s), 1);
    ASSERT_EQ(c.rounds, 3);
    ASSERT_EQ(u.asked, 2);
    ASSERT_STR_EQ(u.label[0], "Town:");
    ASSERT_NOT_NULL(strstr(u.text[0], "Maintenance tonight"));
    ASSERT_STR_EQ(u.label[1], "Verification code:");
    ASSERT_STR_EQ(fake_ssh.round[1].answer[0], "s3cret");
    ASSERT_STR_EQ(fake_ssh.round[1].answer[1], "Delft");
    ASSERT_STR_EQ(fake_ssh.round[2].answer[0], "123456");

    /* the server gets a minute after an answer; the usual limit comes back */
    ASSERT_TRUE(fake_ssh.round[1].timeout_after > SSH_KBD_ANSWER_WAIT_MS);
    ASSERT_TRUE(fake_ssh.round[1].timeout_after < SSH_KBD_ANSWER_WAIT_MS + 60000L);
    ASSERT_EQ(fake_ssh.timeout, (long)SSH_SETUP_TIMEOUT_MS);

    /* a round that comes when no sign-in runs is left alone */
    ASSERT_NULL(l.s->kbd_ctx);
    LIBSSH2_USERAUTH_KBDINT_PROMPT late = { (unsigned char *)"Password: ", 10, 0 };
    LIBSSH2_USERAUTH_KBDINT_RESPONSE r = { NULL, 0 };
    fake_ssh.kbd_cb("", 0, "", 0, 1, &late, &r, &fake_ssh.abstract);
    ASSERT_NULL(r.text);
    ASSERT_EQ(u.asked, 2);
    link_close(&l);
    TEST_END();
}

/* Cancel at the second prompt: the connection is shut down there and then, so
 * libssh2 cannot go on waiting for the server. */
int test_ssh_kbdint_cancel_ends_the_connection(void)
{
    TEST_BEGIN();
    Link l;
    fake_ssh_begin();
    fake_ssh.n_rounds = 1;
    fake_ssh.kbd_rc = LIBSSH2_ERROR_AUTHENTICATION_FAILED;
    fake_ssh.round[0].n = 3;
    fake_ssh.round[0].prompt[0] = "Password: ";
    fake_ssh.round[0].prompt[1] = "Code: ";
    fake_ssh.round[0].prompt[2] = "Town: ";
    ASSERT_TRUE(link_open(&l));
    User u = { 0, { "typed", NULL, NULL, NULL }, { { 0 } }, { { 0 } } };
    SshKbdCtx c;
    kbd_ctx(&c, &u, NULL);
    ASSERT_EQ(ssh_auth_kbdint(l.s, "ann", &c), LIBSSH2_ERROR_AUTHENTICATION_FAILED);
    ASSERT_EQ(c.cancelled, 1);
    ASSERT_EQ(u.asked, 2);
    ASSERT_EQ(fake_ssh.round[0].answered[1], 1);      /* libssh2 must have a text for each */
    ASSERT_STR_EQ(fake_ssh.round[0].answer[1], "");
    ASSERT_STR_EQ(fake_ssh.round[0].answer[2], "");
    ASSERT_TRUE(fake_socket_closed(l.far_end));
    ASSERT_NULL(l.s->kbd_ctx);
    link_close(&l);
    TEST_END();
}

/* ---- closing a live session ------------------------------------------------ */

/* The user closes a tab whose server is still there. The session does not block,
 * so libssh2 answers "try again" until the server's own close has come, and keeps
 * the session, keys and buffers included, unless the connection is gone. */
int test_ssh_close_live_tab_releases_the_session(void)
{
    TEST_BEGIN();
    Link l;
    fake_ssh_begin();
    fake_ssh.server_open = 1;
    ASSERT_TRUE(link_open(&l));
    ASSERT_EQ(l.rc, 0);
    ssh_session_set_blocking(l.s, false);
    SSHChannel *ch = ssh_channel_open(l.s);
    ASSERT_NOT_NULL(ch);
    SessionIo io = session_io_ssh(l.s, ch);
    const SOCKET sock = l.s->socket;
    ASSERT_TRUE(fake_socket_is_open(sock));
    if (io.close) io.close(io.ctx);
    ASSERT_FALSE(fake_socket_is_open(sock));
    l.s = NULL;
    ASSERT_EQ(fake_ssh.session_disconnects, 1);       /* the server is told */
    ASSERT_EQ(fake_ssh.channels_released, 1);
    ASSERT_EQ(fake_ssh.sessions_released, 1);
    ASSERT_EQ(fake_ssh.misuse, 0);
    ASSERT_TRUE(fake_socket_closed(l.far_end));
    link_close(&l);
    TEST_END();
}
