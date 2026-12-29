/* An open SSH channel against a scripted server (tests/fake_libssh2.h): what
 * reaches the terminal, what reaches the server, and what is left behind. */
#include "test_framework.h"
#include "cmd_dispatch.h"
#include "fake_libssh2.h"
#include "paste_write.h"
#include "ssh_io.h"
#include "ssh_pty.h"
#include "term_extract.h"
#include <stdlib.h>
#include <string.h>

/* What one poll reads from one stream at most: 10 rounds of 4096 bytes. */
#define TICK_MAX 40960u

typedef struct {
    SshSession *ssh;
    SSHChannel *ch;
    SessionIo   io;
    Terminal   *term;
    FILE       *log;
    const char *log_path;
} Tab;

/* An interactive tab, as window_connect.c leaves one: 80x24, not blocking. */
static int tab_open(Tab *t)
{
    memset(t, 0, sizeof *t);
    fake_ssh_begin();
    t->ssh = fake_ssh_session();
    t->ch = ssh_channel_open(t->ssh);
    if (!t->ch) return 0;
    (void)ssh_pty_request(t->ch, "xterm", 80, 24);
    (void)ssh_pty_shell(t->ch);
    ssh_session_set_blocking(t->ssh, false);
    t->io = session_io_ssh(t->ssh, t->ch);
    t->term = term_init(24, 80, 200);
    t->log_path = TEST_TMP("ssh_transport.txt");
    t->log = test_fopen_private(t->log_path);
    return t->term != NULL && t->log != NULL;
}

static void tab_close(Tab *t)
{
    if (t->io.close) t->io.close(t->io.ctx);
    if (t->log) fclose(t->log);
    if (t->log_path) remove(t->log_path);
    term_free(t->term);
    fake_ssh_end();
}

static int tick(Tab *t) { return t->io.poll(t->io.ctx, t->term, t->log); }

static int type(Tab *t, const char *text)
{
    return t->io.write(t->io.ctx, text, strlen(text));
}

/* The visible screen as text, in one static buffer. */
static const char *screen(const Tab *t)
{
    static char buf[16384];
    buf[0] = '\0';
    (void)term_extract_visible(t->term, buf, sizeof buf);
    return buf;
}

/* 1 when `a` is on the screen and `b` comes after it. */
static int shown_before(const Tab *t, const char *a, const char *b)
{
    const char *s = screen(t);
    const char *pa = strstr(s, a);
    return pa && strstr(pa, b) != NULL;
}

/* The session log so far; the caller frees it. */
static char *log_text(Tab *t)
{
    fflush(t->log);
    FILE *f = fopen(t->log_path, "rb");
    char *b = (char *)calloc(1, FAKE_RX_MAX);
    if (f && b) {
        size_t n = fread(b, 1, FAKE_RX_MAX - 1u, f);
        b[n] = '\0';
    }
    if (f) fclose(f);
    return b;
}

/* n bytes in which every six are a number of their own, so that a lost, a
 * doubled and a misplaced piece all show. */
static char *numbered(size_t n)
{
    char *b = (char *)malloc(n + 7u);
    if (!b) return NULL;
    for (size_t i = 0; i < n; i += 6u) snprintf(b + i, 7u, "%05u.", (unsigned)(i / 6u));
    b[n] = '\0';
    return b;
}

/* 1 when the server has exactly these bytes. */
static int server_has(const char *want, size_t n)
{
    return fake_ssh.rx_len == n && memcmp(fake_ssh.rx, want, n) == 0;
}

static int size_is(int i, int cols, int rows)
{
    return i < fake_ssh.n_sizes && fake_ssh.size[i].cols == cols && fake_ssh.size[i].rows == rows;
}

/* ---- reading ------------------------------------------------------------- */

int test_ssh_rx_nothing_yet_is_not_an_error(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    for (int i = 0; i < 5; i++) ASSERT_EQ(tick(&t), 0);
    fake_ssh_text(FAKE_STDOUT, "still here");
    ASSERT_EQ(tick(&t), 1);
    ASSERT_NOT_NULL(strstr(screen(&t), "still here"));
    ASSERT_EQ(tick(&t), 0);
    tab_close(&t);
    TEST_END();
}

/* Pieces of any size, "try again" between them, an escape sequence and a UTF-8
 * character cut in two: the terminal and the log get the whole, once. */
int test_ssh_rx_pieces_in_order(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh_text(FAKE_STDOUT, "one ");
    fake_ssh_text(FAKE_STDOUT, "two\x1b[3");
    fake_ssh_result(FAKE_STDOUT, FAKE_AGAIN);
    fake_ssh_text(FAKE_STDOUT, "1m red caf\xC3");
    fake_ssh_result(FAKE_STDOUT, FAKE_AGAIN);
    fake_ssh_text(FAKE_STDOUT, "\xA9 end");
    ASSERT_EQ(tick(&t), 1);
    ASSERT_EQ(tick(&t), 1);
    ASSERT_EQ(tick(&t), 1);
    ASSERT_EQ(tick(&t), 0);
    ASSERT_NOT_NULL(strstr(screen(&t), "one two red caf\xC3\xA9 end"));
    char *log = log_text(&t);
    ASSERT_NOT_NULL(log);
    if (log) ASSERT_STR_EQ(log, "one two red caf\xC3\xA9 end");
    free(log);
    tab_close(&t);
    TEST_END();
}

int test_ssh_rx_stderr_is_shown(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    /* only an error message: that is output too */
    fake_ssh_text(FAKE_STDERR, "no such file; ");
    ASSERT_EQ(tick(&t), 1);
    fake_ssh_text(FAKE_STDOUT, "out; ");
    fake_ssh_text(FAKE_STDERR, "err");
    ASSERT_EQ(tick(&t), 1);
    ASSERT_NOT_NULL(strstr(screen(&t), "no such file; out; err"));
    char *log = log_text(&t);
    ASSERT_NOT_NULL(log);
    if (log) ASSERT_STR_EQ(log, "no such file; out; err");
    free(log);
    tab_close(&t);
    TEST_END();
}

/* The server ends the session: said every time it is asked, whether the end is
 * seen by a read that gives 0 or by one that says "try again". */
int test_ssh_rx_end_is_reported(void)
{
    TEST_BEGIN();
    for (int again = 0; again < 2; again++) {
        Tab t;
        ASSERT_TRUE(tab_open(&t));
        ASSERT_EQ(tick(&t), 0);
        fake_ssh_eof();
        if (again) fake_ssh_broken(FAKE_AGAIN);
        ASSERT_EQ(tick(&t), -2);
        ASSERT_EQ(tick(&t), -2);
        tab_close(&t);
    }
    TEST_END();
}

/* The last output is on the screen before the end is reported, so the closing
 * line the window then writes stands below it. */
int test_ssh_rx_last_output_before_closing_line(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh_text(FAKE_STDOUT, "$ exit\r\nlogout\r\n");
    fake_ssh_text(FAKE_STDERR, "there are stopped jobs\r\n");
    fake_ssh_eof();
    ASSERT_EQ(tick(&t), -2);
    term_end_connection(t.term, "[Connection Closed]");
    ASSERT_TRUE(shown_before(&t, "logout", "there are stopped jobs"));
    ASSERT_TRUE(shown_before(&t, "there are stopped jobs", "[Connection Closed]"));
    tab_close(&t);
    TEST_END();
}

/* The end waits for everything: more error output than one tick takes, and
 * nothing on the other stream. */
int test_ssh_rx_end_waits_for_stderr(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    const size_t n = 2u * TICK_MAX + 600u;
    char *text = numbered(n);
    ASSERT_NOT_NULL(text);
    if (text) {
        fake_ssh_data(FAKE_STDERR, text, n);
        fake_ssh_eof();
        ASSERT_EQ(tick(&t), 1);
        ASSERT_EQ(tick(&t), 1);
        ASSERT_EQ(tick(&t), -2);
        char *log = log_text(&t);
        ASSERT_NOT_NULL(log);
        if (log) ASSERT_TRUE(strcmp(log, text) == 0);
        free(log);
    }
    tab_close(&t);
    free(text);
    TEST_END();
}

int test_ssh_rx_lost_connection_is_reported(void)
{
    TEST_BEGIN();
    const long rc[] = { FAKE_LOST, LIBSSH2_ERROR_SOCKET_RECV, LIBSSH2_ERROR_DECRYPT, -1 };
    for (size_t i = 0; i < sizeof rc / sizeof rc[0]; i++) {
        Tab t;
        ASSERT_TRUE(tab_open(&t));
        ASSERT_EQ(tick(&t), 0);
        fake_ssh_broken(rc[i]);
        ASSERT_EQ(tick(&t), -1);
        ASSERT_EQ(tick(&t), -1);
        tab_close(&t);
    }
    TEST_END();
}

/* Output read in the same tick as the error: shown first, the loss a tick later. */
int test_ssh_rx_output_before_the_loss(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh_text(FAKE_STDOUT, "The system is going down");
    fake_ssh_broken(FAKE_LOST);
    ASSERT_EQ(tick(&t), 1);
    ASSERT_NOT_NULL(strstr(screen(&t), "The system is going down"));
    ASSERT_EQ(tick(&t), -1);
    term_end_connection(t.term, "[Connection lost]");
    ASSERT_TRUE(shown_before(&t, "going down", "[Connection lost]"));
    tab_close(&t);
    TEST_END();
}

/* A flood: one tick takes its share and gives the window its turn, what was
 * typed goes out in the same tick, and no byte is lost or out of place. */
int test_ssh_rx_flood_is_shared_out(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    const size_t n = 4u * TICK_MAX + 1200u;
    char *text = numbered(n);
    ASSERT_NOT_NULL(text);
    if (text) {
        fake_ssh.write_rc[0] = FAKE_AGAIN;
        fake_ssh.n_write = 1;
        ASSERT_EQ(type(&t, "\x03"), 1);          /* Ctrl+C, not taken at once */
        fake_ssh_data(FAKE_STDOUT, text, n);
        ASSERT_EQ(tick(&t), 1);
        ASSERT_EQ(fake_ssh_unread(), n - TICK_MAX);
        ASSERT_TRUE(server_has("\x03", 1u));
        for (int i = 0; i < 4; i++) ASSERT_EQ(tick(&t), 1);
        ASSERT_EQ(fake_ssh_unread(), (size_t)0);
        ASSERT_EQ(tick(&t), 0);
        char *log = log_text(&t);
        ASSERT_NOT_NULL(log);
        if (log) ASSERT_TRUE(strcmp(log, text) == 0);
        free(log);
        ASSERT_NOT_NULL(strstr(screen(&t), text + n - 12u));
    }
    tab_close(&t);
    free(text);
    TEST_END();
}

/* ---- writing ------------------------------------------------------------- */

/* Short writes, "try again" and a closed window (0) while more is typed: every
 * byte arrives once, in order, and libssh2 sees the same bytes again. */
int test_ssh_tx_short_writes_keep_the_order(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    const long rc[] = { 3, FAKE_AGAIN, FAKE_AGAIN, 1, FAKE_AGAIN, 0, 2, FAKE_AGAIN };
    memcpy(fake_ssh.write_rc, rc, sizeof rc);
    fake_ssh.n_write = (int)(sizeof rc / sizeof rc[0]);
    ASSERT_EQ(type(&t, "ls -la /var"), 11);
    ASSERT_TRUE(server_has("ls ", 3u));
    ASSERT_EQ(type(&t, "/log\r"), 5);
    ASSERT_EQ(type(&t, "pwd\r"), 4);
    for (int i = 0; i < 8; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_TRUE(server_has("ls -la /var/log\rpwd\r", 20u));
    ASSERT_EQ(fake_ssh.misuse, 0);
    /* sent is sent: nothing goes out again */
    const int calls = fake_ssh.write_calls;
    for (int i = 0; i < 3; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.write_calls, calls);
    tab_close(&t);
    TEST_END();
}

/* A server that takes nothing for a while: the queue says how much waits and
 * for how long, and empties when the server reads again. */
int test_ssh_tx_queued_reports_what_waits(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    unsigned long stalled = 99;
    ASSERT_EQ(t.io.queued(t.io.ctx, 1000ul, &stalled), (size_t)0);
    ASSERT_EQ(stalled, 0ul);
    fake_ssh.write_after = FAKE_AGAIN;
    ASSERT_EQ(type(&t, "abc"), 3);
    ASSERT_EQ(type(&t, "de"), 2);
    t.ch->outq.progress_tick = 5000ul;
    ASSERT_EQ(t.io.queued(t.io.ctx, 12000ul, &stalled), (size_t)5);
    ASSERT_EQ(stalled, 7000ul);
    ASSERT_EQ(t.io.queued(NULL, 12000ul, &stalled), (size_t)0);
    ASSERT_EQ(stalled, 0ul);
    fake_ssh.write_after = 0;
    ASSERT_EQ(tick(&t), 0);
    ASSERT_TRUE(server_has("abcde", 5u));
    ASSERT_EQ(t.io.queued(t.io.ctx, 12000ul, NULL), (size_t)0);
    tab_close(&t);
    TEST_END();
}

/* A full queue refuses the whole write and says so; what it had taken before
 * still arrives, and nothing of the refused text does. */
int test_ssh_tx_full_queue_refuses(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    char *text = numbered(30000u);
    ASSERT_NOT_NULL(text);
    if (text) {
        t.ch->outq.cap = 40000u;
        fake_ssh.write_after = FAKE_AGAIN;
        ASSERT_EQ(t.io.write(t.io.ctx, text, 30000u), 30000);
        ASSERT_EQ(t.io.write(t.io.ctx, text, 20000u), -1);
        ASSERT_EQ(tick(&t), 0);                  /* full is not dead */
        ASSERT_EQ(session_io_live_conn(&t.io), t.io.conn);
        fake_ssh.write_after = 0;
        ASSERT_EQ(tick(&t), 0);
        ASSERT_TRUE(server_has(text, 30000u));
        ASSERT_EQ(type(&t, "!"), 1);             /* and there is room again */
        ASSERT_EQ(fake_ssh.rx_len, (size_t)30001u);
        /* a command too long for what is left: refused by a link that lives */
        t.ch->outq.cap = 10u;
        text[100] = '\0';
        ASSERT_EQ(cmd_dispatch_write(&t.io, text, DISPATCH_LINE_CLEAR_READLINE),
                  CMD_SEND_REFUSED);
        ASSERT_EQ(fake_ssh.rx_len, (size_t)30003u);   /* the prefix, no Enter */
        ASSERT_EQ(session_io_live_conn(&t.io), t.io.conn);
    }
    tab_close(&t);
    free(text);
    TEST_END();
}

/* The connection breaks inside a paste: the paste stops and says so, the
 * server has an unbroken beginning of it, and the tab reports the loss. */
int test_ssh_tx_error_inside_a_paste(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    const size_t n = 5u * PASTE_WRITE_CHUNK;
    char *text = numbered(n);
    ASSERT_NOT_NULL(text);
    if (text) {
        fake_ssh.write_rc[0] = (long)PASTE_WRITE_CHUNK;
        fake_ssh.write_rc[1] = 1000;
        fake_ssh.n_write = 2;
        fake_ssh.write_after = LIBSSH2_ERROR_SOCKET_SEND;
        WriteAgg agg;
        memset(&agg, 0, sizeof agg);
        PasteWriteResult r = paste_write_chunked_ex(text, n, 0, t.io.write, t.io.ctx,
                                                    PASTE_WRITE_CHUNK, &agg);
        ASSERT_EQ(r.stopped, 1);
        ASSERT_EQ(r.expected, n);
        ASSERT_TRUE(r.accepted < n);
        ASSERT_TRUE(server_has(text, PASTE_WRITE_CHUNK + 1000u));
        ASSERT_EQ(tick(&t), -1);
    }
    tab_close(&t);
    free(text);
    TEST_END();
}

/* Once a write has failed the channel stays dead, even if libssh2 would take
 * more: nothing else is sent, every write is refused, every poll says lost. */
int test_ssh_tx_dead_channel_stays_dead(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh.write_rc[0] = LIBSSH2_ERROR_SOCKET_SEND;
    fake_ssh.n_write = 1;
    ASSERT_EQ(type(&t, "rm "), 3);               /* queued; the failure is the poll's to report */
    const int calls = fake_ssh.write_calls;
    ASSERT_EQ(type(&t, "-r x\r"), -1);
    ASSERT_EQ(tick(&t), -1);
    ASSERT_EQ(tick(&t), -1);
    ASSERT_EQ(ssh_channel_drain(t.ch), -1);
    ASSERT_EQ(fake_ssh.write_calls, calls);
    ASSERT_EQ(fake_ssh.rx_len, (size_t)0);
    tab_close(&t);
    TEST_END();
}

/* A command is typed on a link that is already gone: the clear-line prefix finds
 * out, and still says it was taken. */
int test_ssh_tx_link_dies_under_a_command(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    ASSERT_EQ(session_io_live_conn(&t.io), t.io.conn);
    fake_ssh.write_rc[0] = LIBSSH2_ERROR_SOCKET_SEND;
    fake_ssh.n_write = 1;
    ASSERT_EQ(cmd_dispatch_write(&t.io, "ls", DISPATCH_LINE_CLEAR_READLINE),
              CMD_SEND_NO_SESSION);
    ASSERT_EQ(session_io_live_conn(&t.io), 0u);
    ASSERT_EQ(fake_ssh.rx_len, (size_t)0);
    ASSERT_EQ(tick(&t), -1);
    tab_close(&t);
    TEST_END();
}

/* The failure met by the poll's own send, and output that was waiting: shown
 * first, then the loss. */
int test_ssh_tx_poll_meets_the_dead_channel(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh.write_rc[0] = FAKE_AGAIN;
    fake_ssh.write_rc[1] = LIBSSH2_ERROR_SOCKET_SEND;
    fake_ssh.n_write = 2;
    ASSERT_EQ(type(&t, "x"), 1);
    fake_ssh_text(FAKE_STDOUT, "last words");
    ASSERT_EQ(tick(&t), 1);
    ASSERT_NOT_NULL(strstr(screen(&t), "last words"));
    ASSERT_EQ(tick(&t), -1);
    ASSERT_EQ(type(&t, "y"), -1);
    tab_close(&t);
    TEST_END();
}

/* ---- the window's size --------------------------------------------------- */

int test_ssh_pty_request_is_what_the_window_has(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    ASSERT_STR_EQ(fake_ssh.pty_term, "xterm");
    ASSERT_STR_EQ(fake_ssh.startup, "shell");
    ASSERT_TRUE(size_is(0, 80, 24));
    /* the size the server has is not sent again, by hand or by the poll */
    ASSERT_EQ(t.io.resize(t.io.ctx, 80, 24), 0);
    for (int i = 0; i < 3; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.size_calls, 0);
    ASSERT_EQ(t.io.resize(t.io.ctx, 132, 43), 0);
    ASSERT_TRUE(size_is(1, 132, 43));
    for (int i = 0; i < 3; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.size_calls, 1);
    tab_close(&t);
    TEST_END();
}

/* A refused pty is not remembered as one that has the size: the next resize to
 * that very size is sent. */
int test_ssh_pty_refused_leaves_the_size_unsent(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    SshSession *s = fake_ssh_session();
    SSHChannel *ch = ssh_channel_open(s);
    ASSERT_NOT_NULL(ch);
    if (ch) {
        fake_ssh.pty_rc = LIBSSH2_ERROR_CHANNEL_REQUEST_DENIED;
        ASSERT_EQ(ssh_pty_request(ch, "xterm", 80, 24), LIBSSH2_ERROR_CHANNEL_REQUEST_DENIED);
        ASSERT_EQ(ssh_pty_resize(ch, 80, 24), 0);
        ASSERT_EQ(fake_ssh.n_sizes, 1);
        ASSERT_TRUE(size_is(0, 80, 24));
    }
    ASSERT_EQ(ssh_pty_shell(NULL), -1);
    ssh_channel_free(ch);
    ssh_session_free(s);
    fake_ssh_end();
    TEST_END();
}

/* "Try again", twice, and no further resize from the user: the poll alone gets
 * the size through, once. */
int test_ssh_resize_refused_is_sent_again(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh.size_rc[0] = fake_ssh.size_rc[1] = LIBSSH2_ERROR_EAGAIN;
    fake_ssh.n_size = 2;
    ASSERT_EQ(t.io.resize(t.io.ctx, 100, 30), LIBSSH2_ERROR_EAGAIN);
    ASSERT_EQ(fake_ssh.n_sizes, 1);
    for (int i = 0; i < 4; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.n_sizes, 2);
    ASSERT_TRUE(size_is(1, 100, 30));
    tab_close(&t);
    TEST_END();
}

/* A size request that fails outright leaves the server with the old size, so
 * the size is owed still. */
int test_ssh_resize_failed_is_still_owed(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh.size_rc[0] = LIBSSH2_ERROR_ALLOC;
    fake_ssh.n_size = 1;
    ASSERT_EQ(t.io.resize(t.io.ctx, 100, 30), LIBSSH2_ERROR_ALLOC);
    ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.n_sizes, 2);
    ASSERT_TRUE(size_is(1, 100, 30));
    tab_close(&t);
    TEST_END();
}

/* The window is dragged on while the first size waits. libssh2 sends the size
 * it holds; the last one wanted follows it, and those between never go. */
int test_ssh_resize_last_one_wins(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    const int again = LIBSSH2_ERROR_EAGAIN;
    for (int i = 0; i < 3; i++) fake_ssh.size_rc[i] = again;
    fake_ssh.n_size = 3;
    ASSERT_EQ(t.io.resize(t.io.ctx, 100, 30), again);
    ASSERT_EQ(t.io.resize(t.io.ctx, 110, 31), again);
    ASSERT_EQ(t.io.resize(t.io.ctx, 120, 40), again);
    for (int i = 0; i < 3; i++) ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.n_sizes, 3);
    ASSERT_TRUE(size_is(1, 100, 30));
    ASSERT_TRUE(size_is(2, 120, 40));
    tab_close(&t);
    TEST_END();
}

/* What is typed after a resize reaches the server after the size does: a
 * program started by it finds the window as it is. */
int test_ssh_resize_goes_before_new_input(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    fake_ssh.size_rc[0] = fake_ssh.size_rc[1] = LIBSSH2_ERROR_EAGAIN;
    fake_ssh.n_size = 2;
    ASSERT_EQ(t.io.resize(t.io.ctx, 100, 30), LIBSSH2_ERROR_EAGAIN);
    ASSERT_EQ(type(&t, "vim\r"), 4);
    ASSERT_EQ(fake_ssh.rx_len, (size_t)0);
    ASSERT_EQ(type(&t, "i"), 1);                 /* this drain gets the size through */
    ASSERT_TRUE(size_is(1, 100, 30));
    ASSERT_EQ(fake_ssh.rx_len_at_size, (size_t)0);
    ASSERT_TRUE(server_has("vim\ri", 5u));
    /* the size sent by the drain is known: the poll does not send it again */
    ASSERT_EQ(tick(&t), 0);
    ASSERT_EQ(fake_ssh.n_sizes, 2);
    tab_close(&t);
    TEST_END();
}

/* ---- opening and closing -------------------------------------------------- */

int test_ssh_open_failures_leave_nothing(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    fake_ssh.init_fails = 1;
    ASSERT_NULL(ssh_session_new());
    fake_ssh.init_fails = 0;

    SshSession *s = ssh_session_new();
    ASSERT_NOT_NULL(s);
    ASSERT_NULL(ssh_channel_open(s));            /* not connected: libssh2 is not asked */
    ASSERT_EQ(fake_ssh.channels, 0);
    if (s) s->connected = true;
    fake_ssh.open_fails = 1;
    ASSERT_NULL(ssh_channel_open(s));

    SessionIo io = session_io_ssh(s, NULL);
    ASSERT_NULL(io.ctx);
    ASSERT_EQ((int)io.kind, (int)SESSION_SSH);
    ASSERT_TRUE(io.close == NULL && io.write == NULL);
    ASSERT_EQ(io.conn, 0u);                      /* no transport, no connection */

    ssh_session_free(s);
    ASSERT_EQ(fake_ssh.sessions_released, 1);
    ASSERT_EQ(fake_ssh.channels_released, 0);
    ASSERT_EQ(fake_ssh.misuse, 0);
    fake_ssh_end();
    TEST_END();
}

/* Closed in every state a tab can be in: the channel and its session are each
 * let go of once and not used afterwards, and nothing waiting is sent. */
int test_ssh_close_in_every_state(void)
{
    TEST_BEGIN();
    enum { IDLE, UNREAD, QUEUED, SIZE_WAITS, DEAD, ENDED, LOST, STATES };
    for (int state = IDLE; state < STATES; state++) {
        Tab t;
        ASSERT_TRUE(tab_open(&t));
        switch (state) {
        case UNREAD: fake_ssh_text(FAKE_STDOUT, "output"); break;
        case QUEUED:
            fake_ssh.write_after = FAKE_AGAIN;
            ASSERT_EQ(type(&t, "secret"), 6);
            fake_ssh.write_after = 0;
            break;
        case SIZE_WAITS:
            fake_ssh.size_rc[0] = LIBSSH2_ERROR_EAGAIN;
            fake_ssh.n_size = 1;
            ASSERT_EQ(t.io.resize(t.io.ctx, 90, 20), LIBSSH2_ERROR_EAGAIN);
            break;
        case DEAD:
            fake_ssh.write_after = LIBSSH2_ERROR_SOCKET_SEND;
            (void)type(&t, "x");
            ASSERT_EQ(tick(&t), -1);
            break;
        case ENDED: fake_ssh_eof(); ASSERT_EQ(tick(&t), -2); break;
        case LOST: fake_ssh_broken(FAKE_LOST); ASSERT_EQ(tick(&t), -1); break;
        default: break;
        }
        t.io.close(t.io.ctx);
        t.io.close(NULL);                        /* what is left after a first close */
        ASSERT_EQ(fake_ssh.channel_free_calls, 1);
        ASSERT_EQ(fake_ssh.channels_released, 1);
        ASSERT_EQ(fake_ssh.sessions_released, 1);
        ASSERT_EQ(fake_ssh.session_disconnects, 1);
        ASSERT_EQ(fake_ssh.rx_len, (size_t)0);
        ASSERT_EQ(fake_ssh.misuse, 0);
        t.io.close = NULL;
        tab_close(&t);
    }
    TEST_END();
}

static size_t g_seen, g_not_wiped;
static void see_release(const unsigned char *data, size_t n)
{
    g_seen++;
    for (size_t i = 0; i < n; i++) if (data[i]) g_not_wiped++;
}

/* A password typed into a stalled session and never sent does not stay in
 * memory when the tab closes. */
int test_ssh_close_wipes_unsent_input(void)
{
    TEST_BEGIN();
    Tab t;
    ASSERT_TRUE(tab_open(&t));
    g_seen = g_not_wiped = 0;
    outq_set_hooks_for_test(NULL, see_release);
    fake_ssh.write_after = FAKE_AGAIN;
    ASSERT_EQ(type(&t, "hunter2\r"), 8);
    tab_close(&t);
    outq_set_hooks_for_test(NULL, NULL);
    ASSERT_EQ(g_seen, (size_t)1);
    ASSERT_EQ(g_not_wiped, (size_t)0);
    TEST_END();
}

/* The session handed to session_io_ssh() is the one close() lets go of. */
int test_ssh_io_closes_the_session_it_was_given(void)
{
    TEST_BEGIN();
    fake_ssh_begin();
    SshSession *s = fake_ssh_session();
    SSHChannel *ch = ssh_channel_open(s);
    ASSERT_NOT_NULL(ch);
    if (ch) {
        ch->ssh = NULL;
        SessionIo io = session_io_ssh(s, ch);
        ASSERT_TRUE(io.ctx == ch);
        /* Each one a connection of its own, over the same channel too. */
        const uint32_t before = io.conn;
        ASSERT_TRUE(before != 0u);
        io = session_io_ssh(s, ch);
        ASSERT_TRUE(io.conn != 0u && io.conn != before);
        io.close(io.ctx);
    }
    ASSERT_EQ(fake_ssh.channels_released, 1);
    ASSERT_EQ(fake_ssh.sessions_released, 1);
    fake_ssh_end();
    TEST_END();
}
