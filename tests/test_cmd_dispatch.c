/* When the assistant's next approved command is typed (src/core/cmd_dispatch.h):
 * a real terminal, a transport that records what is written to it, and a clock
 * the test moves. */
#include "test_framework.h"
#include "cmd_dispatch.h"
#include <stdlib.h>
#include <string.h>

/* What the dispatcher writes before a command on a readline shell. */
#define CLR "\x05\x15"

typedef struct {
    CmdDispatch  d;
    CmdBatchSet  set;
    CmdBatch    *b;
    Terminal    *term;
    SessionIo    io;
    char         typed[4096];     /* everything the session was sent */
    size_t       typed_len;
    int          writes;
    int          refuse_from;     /* writes from this one (1 = first) are refused; 0 = none */
    unsigned long last_key;
    const char  *shell;
    int          fullscreen;
    int          lost;            /* the session has ended */
    unsigned long long now;
    /* What the last step said, and what was said since the run began. */
    CmdDispatchStep last;
    int          rows;            /* status rows */
    char         row[256];        /* the last of them */
    int          settled, gave_up, ended, gone, refused;
} Rig;

static int rig_write(void *ctx, const char *data, size_t len)
{
    Rig *r = (Rig *)ctx;
    r->writes++;
    if (r->refuse_from && r->writes >= r->refuse_from) return -1;
    if (len > sizeof(r->typed) - 1 - r->typed_len) return -1;
    memcpy(r->typed + r->typed_len, data, len);
    r->typed_len += len;
    r->typed[r->typed_len] = '\0';
    return (int)len;
}

static void out(Rig *r, const char *text) { term_process(r->term, text, strlen(text)); }

static void rig_open(Rig *r, SessionKind kind, const char *shell)
{
    memset(r, 0, sizeof *r);
    r->term = term_init(24, 80, 200);
    r->io.write = rig_write;
    r->io.ctx = r;
    r->io.kind = kind;
    r->io.conn = session_io_next_conn();
    r->shell = shell;
    r->now = 1000000;
    cmd_batch_set_init(&r->set);
    r->b = cmd_batch_add(&r->set, NULL, NULL);
}

static void rig_close(Rig *r)
{
    cmd_batch_set_free(&r->set);
    term_free(r->term);
}

static void approve(Rig *r, const char *cmd)
{
    int i = chat_approval_add(&r->b->q, cmd, CMD_PLATFORM_LINUX);
    if (i < 0) return;
    r->b->q.entries[i].status = APPROVE_APPROVED;
    r->b->q.entries[i].conn = r->io.conn;
}

static int start(Rig *r)
{
    return cmd_dispatch_start(&r->d, r->b, 0, r->term, r->lost ? NULL : &r->io, r->now);
}

/* One timer tick `ms` after the last, acted on as the panel does. */
static CmdDispatchAction tick(Rig *r, unsigned ms)
{
    r->now += ms;
    CmdDispatchEnv env;
    env.term = r->term;
    env.io = r->lost ? NULL : &r->io;
    env.shell_name = r->shell;
    env.fullscreen_typing = r->fullscreen;
    env.now_ms = r->now;
    CmdBatch *b = cmd_batch_find(&r->set, r->d.batch_id);
    cmd_dispatch_step(&r->d, b, &env, &r->last);
    if (r->last.status) {
        r->rows++;
        snprintf(r->row, sizeof r->row, "%s", r->last.status);
    }
    switch (r->last.action) {
    case CMD_DISPATCH_WAIT: break;
    case CMD_DISPATCH_SEND: {
        const char *cmd = b->q.entries[r->last.idx].command;
        if (cmd_dispatch_send_check(&r->io, cmd) == CMD_SEND_OK &&
            cmd_dispatch_write(&r->io, cmd, r->last.line_clear) == CMD_SEND_OK) {
            cmd_dispatch_sent(&r->d, r->last.idx, r->now);
        } else {
            r->refused++;
            cmd_dispatch_not_sent(b, r->last.idx);
            cmd_dispatch_stop(&r->d);
        }
        break;
    }
    case CMD_DISPATCH_SETTLED:       r->settled++; cmd_dispatch_stop(&r->d); break;
    case CMD_DISPATCH_GIVE_UP:       r->gave_up++; cmd_dispatch_stop(&r->d); break;
    case CMD_DISPATCH_SESSION_ENDED: r->ended++;   cmd_dispatch_stop(&r->d); break;
    case CMD_DISPATCH_BATCH_GONE:    r->gone++;    cmd_dispatch_stop(&r->d); break;
    }
    return r->last.action;
}

/* A minute of the panel's 250 ms ticks. */
static void minute(Rig *r)
{
    for (int i = 0; i < 240; i++) (void)tick(r, 250);
}

static ApprovalStatus status(const Rig *r, int i) { return r->b->q.entries[i].status; }

/* ---- the prompt gate ---- */

int test_dispatch_sends_one_command_at_each_prompt(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "cd /srv");
    approve(&r, "ls -la");
    out(&r, "tom@web:~$ ");
    ASSERT_EQ(start(&r), 1);

    ASSERT_EQ(tick(&r, 0), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 399), CMD_DISPATCH_WAIT);     /* not quiet long enough yet */
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, CLR "cd /srv\r");
    ASSERT_EQ(r.last.idx, 0);
    ASSERT_EQ(r.last.total, 2);
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);
    ASSERT_EQ(status(&r, 1), APPROVE_APPROVED);

    /* It runs: its echo and its output are no prompt, however long it takes. */
    out(&r, "cd /srv\r\nworking");
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "cd /srv\r");
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);

    out(&r, "\r\ntom@web:/srv$ ");
    ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_WAIT);     /* the prompt has only just come */
    ASSERT_EQ(tick(&r, 399), CMD_DISPATCH_WAIT);
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, CLR "cd /srv\r" CLR "ls -la\r");
    ASSERT_EQ(r.last.completed, 0);
    ASSERT_EQ(r.last.idx, 1);
    ASSERT_EQ(r.last.total, 2);
    ASSERT_EQ(status(&r, 0), APPROVE_COMPLETED);

    out(&r, "ls -la\r\ntotal 0\r\ntom@web:/srv$ ");
    ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SETTLED);
    ASSERT_EQ(r.last.completed, 1);
    ASSERT_EQ(status(&r, 1), APPROVE_COMPLETED);
    ASSERT_EQ(r.rows, 0);

    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "cd /srv\r" CLR "ls -la\r");
    rig_close(&r);
    TEST_END();
}

/* The prompt still on screen is the one the command was typed at. Until the
 * terminal changes nothing more goes out: no second command, and never the same
 * one twice. */
int test_dispatch_old_prompt_is_not_the_next_one(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "sleep 5");
    approve(&r, "reboot");
    out(&r, "$ ");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    minute(&r);
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "sleep 5\r");
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);
    ASSERT_EQ(r.settled, 0);
    rig_close(&r);
    TEST_END();
}

/* Output that keeps coming holds the next command back, prompt or not. */
int test_dispatch_waits_for_quiet(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "uptime");
    out(&r, "$ ");
    (void)start(&r);
    for (int i = 0; i < 200; i++) {
        out(&r, "\r\nbackground job line\r\n$ ");
        ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_WAIT);
    }
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    rig_close(&r);
    TEST_END();
}

/* A question on the cursor row takes the user's answer, never a command. */
int test_dispatch_never_answers_a_question(void)
{
    TEST_BEGIN();
    static const char *const questions[] = {
        "[sudo] password for tom: ",
        "tom@db's password: ",
        "Enter passphrase for key '/home/tom/.ssh/id_ed25519': ",
        "Do you want to continue? [Y/n] ",
        "Are you sure you want to continue connecting (yes/no/[fingerprint])? ",
        "rm: remove write-protected regular file 'a'? ",
        "Password:",
        "--More-- ",
        "Proceed with reload? [confirm]",
    };
    for (size_t i = 0; i < sizeof questions / sizeof questions[0]; i++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        approve(&r, "sudo apt upgrade");
        approve(&r, "rm -rf /tmp/x");
        out(&r, "$ ");
        (void)start(&r);
        ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
        out(&r, "sudo apt upgrade\r\n");
        out(&r, questions[i]);
        minute(&r);
        if (strcmp(r.typed, CLR "sudo apt upgrade\r") != 0) {
            printf("  typed into \"%s\"\n", questions[i]);
            ASSERT_TRUE(0);
        }
        ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);
        /* Answered: the prompt comes back and the queue goes on. */
        out(&r, "\r\ndone\r\n$ ");
        (void)tick(&r, 0);
        ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
        ASSERT_EQ(r.last.idx, 1);
        rig_close(&r);
    }
    TEST_END();
}

/* Text after the cursor: the user, or a redraw, is ahead of the prompt. */
int test_dispatch_waits_while_text_follows_the_cursor(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "uptime");
    out(&r, "$ half typed\x1b[1;3H");   /* the cursor back at the prompt */
    (void)start(&r);
    minute(&r);
    ASSERT_EQ(r.typed_len, 0u);
    rig_close(&r);
    TEST_END();
}

/* ---- full-screen programs ---- */

int test_dispatch_never_types_into_a_pager(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "git log");
    approve(&r, "git status");
    out(&r, "$ ");
    (void)start(&r);
    (void)tick(&r, 400);
    /* less on the alternate screen, a line that ends like a prompt included */
    out(&r, "git log\r\n\x1b[?1049h\x1b[Hcommit 1\r\nroot@web:~# ");
    ASSERT_EQ(tick(&r, 0), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 2999), CMD_DISPATCH_WAIT);
    ASSERT_EQ(r.rows, 0);
    (void)tick(&r, 1);
    ASSERT_EQ(r.rows, 1);
    ASSERT_STR_EQ(r.row, DISPATCH_ALT_STALL_OFF_TEXT);
    minute(&r);
    ASSERT_EQ(r.rows, 1);                             /* said once */
    ASSERT_STR_EQ(r.typed, CLR "git log\r");

    out(&r, "\x1b[?1049l$ ");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, CLR "git log\r" CLR "git status\r");
    rig_close(&r);
    TEST_END();
}

/* With the setting on, a prompt inside tmux counts; the program's own screen
 * still does not. */
int test_dispatch_full_screen_setting_needs_a_prompt_there(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    r.fullscreen = 1;
    approve(&r, "uptime");
    out(&r, "\x1b[?1049h\x1b[H~\r\n~\r\n\"a.txt\" 3 lines");
    (void)start(&r);
    minute(&r);
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(r.rows, 1);
    ASSERT_STR_EQ(r.row, DISPATCH_ALT_STALL_ON_TEXT);
    out(&r, "\x1b[2J\x1b[H$ ");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, CLR "uptime\r");
    rig_close(&r);
    TEST_END();
}

/* ---- unfinished lines ---- */

int test_dispatch_waits_at_a_continuation_prompt(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "echo 'one");
    approve(&r, "rm -rf build");
    out(&r, "$ ");
    (void)start(&r);
    (void)tick(&r, 400);
    out(&r, "echo 'one\r\n> ");
    (void)tick(&r, 0);
    ASSERT_EQ(r.rows, 0);
    (void)tick(&r, 400);
    ASSERT_EQ(r.rows, 1);
    ASSERT_TRUE(strstr(r.row, "waiting for more input") != NULL);
    minute(&r);
    ASSERT_EQ(r.rows, 1);
    ASSERT_STR_EQ(r.typed, CLR "echo 'one\r");
    /* The user closes one quote and opens another: a new stall, a new row. */
    out(&r, "two\r\n> ");
    (void)tick(&r, 0);
    (void)tick(&r, 400);
    ASSERT_EQ(r.rows, 2);
    ASSERT_STR_EQ(r.typed, CLR "echo 'one\r");
    out(&r, "'\r\n$ ");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_EQ(r.last.idx, 1);
    rig_close(&r);
    TEST_END();
}

int test_dispatch_stop_drops_only_an_unfinished_line(void)
{
    TEST_BEGIN();
    static const struct { const char *screen; const char *sent; } cases[] = {
        { "$ echo 'one\r\n> ", "\x03" },
        { "PS C:\\> if (1) {\r\n>> ", "\x03" },
        { "$ ", "" },                       /* a prompt: nothing to drop */
        { "$ make\r\ncc -c a.c", "" },      /* a program runs: Stop never kills it */
        { "Password: ", "" },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        out(&r, cases[i].screen);
        cmd_dispatch_drop_unfinished_line(&r.io, r.term, 0);
        ASSERT_STR_EQ(r.typed, cases[i].sent);
        cmd_dispatch_drop_unfinished_line(NULL, r.term, 0);
        cmd_dispatch_drop_unfinished_line(&r.io, NULL, 0);
        ASSERT_STR_EQ(r.typed, cases[i].sent);
        rig_close(&r);
    }
    TEST_END();
}

/* ---- a shell that gets no clear-line prefix ---- */

/* The user's own half-typed line ends like a prompt: nothing is added to it, it
 * is said once, and after 5 s the batch is given up. */
int test_dispatch_never_adds_to_a_line_being_typed(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_LOCAL, "PowerShell");
    approve(&r, "Get-Date");
    out(&r, "PS C:\\Users\\tom> dir >");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_WAIT);
    ASSERT_EQ(r.rows, 1);
    ASSERT_TRUE(strstr(r.row, "not sent yet") != NULL);
    /* Output that leaves the line as it was does not start the 5 s again. */
    for (int i = 0; i < 9; i++) {
        out(&r, "\x1b[0m");
        ASSERT_EQ(tick(&r, 100), CMD_DISPATCH_WAIT);
        ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_WAIT);
    }
    ASSERT_EQ(r.rows, 1);
    ASSERT_EQ(tick(&r, 499), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_GIVE_UP);
    ASSERT_TRUE(strstr(r.row, "[not sent: ") != NULL);
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(status(&r, 0), APPROVE_APPROVED);       /* "not run", not "ran" */
    rig_close(&r);
    TEST_END();
}

/* The line is cleared in time: the command goes out bare, and a second such
 * wait has its own row and its own 5 s. */
int test_dispatch_each_unclear_line_has_its_own_wait(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_LOCAL, "PowerShell");
    approve(&r, "Get-Date");
    approve(&r, "Get-Location");
    out(&r, "PS C:\\> dir >");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 4000), CMD_DISPATCH_WAIT);
    out(&r, "\r\x1b[2KPS C:\\> ");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, "Get-Date\r");             /* no ^E^U in front */

    out(&r, "Get-Date\r\nMonday\r\nPS C:\\> x >");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_WAIT);
    ASSERT_EQ(r.rows, 2);
    /* The finished command is reported at once, not when the next one goes. */
    ASSERT_EQ(r.last.completed, 0);
    ASSERT_EQ(status(&r, 0), APPROVE_COMPLETED);
    ASSERT_EQ(tick(&r, 4999), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_GIVE_UP);
    ASSERT_STR_EQ(r.typed, "Get-Date\r");
    rig_close(&r);
    TEST_END();
}

/* A key pressed a moment ago may not be on screen yet. The wait is silent and
 * does not count towards the 5 s. */
int test_dispatch_waits_for_a_key_just_pressed(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_LOCAL, "cmd");
    r.io.last_input_tick = &r.last_key;
    approve(&r, "dir");
    out(&r, "C:\\>");
    (void)start(&r);
    for (int i = 0; i < 40; i++) {                    /* 10 s of typing */
        r.last_key = (unsigned long)(r.now + 250);
        ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_WAIT);
    }
    ASSERT_EQ(r.rows, 0);
    ASSERT_EQ(tick(&r, 399), CMD_DISPATCH_WAIT);
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, "dir\r");
    rig_close(&r);
    TEST_END();
}

/* The prompt now on screen decides the prefix, not the session's kind: ssh to a
 * Windows host, then back. */
int test_dispatch_prefix_follows_the_live_prompt(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "Get-Date");
    approve(&r, "uptime");
    out(&r, "PS C:\\Users\\tom> ");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    out(&r, "Get-Date\r\n\r\ntom@web:~$ ");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_STR_EQ(r.typed, "Get-Date\r" CLR "uptime\r");
    rig_close(&r);
    TEST_END();
}

/* ---- the end of a batch ---- */

/* Stop at every step of a two-command batch: nothing is typed afterwards,
 * whatever the terminal shows, and nothing that did not run is marked as run. */
int test_dispatch_stopped_at_any_step_types_nothing_more(void)
{
    TEST_BEGIN();
    for (int at = 0; at < 6; at++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        approve(&r, "one");
        approve(&r, "two");
        out(&r, "$ ");
        (void)start(&r);
        if (at > 0) (void)tick(&r, 250);               /* 0: before the first tick */
        if (at > 1) (void)tick(&r, 150);               /* 1: waiting for quiet */
        if (at > 2) { out(&r, "one\r\n"); (void)tick(&r, 250); }   /* 2: just sent */
        if (at > 3) { out(&r, "out\r\n$ "); (void)tick(&r, 0); }   /* 3: running */
        if (at > 4) (void)tick(&r, 400);               /* 4: its prompt is back; 5: "two" is sent */
        const size_t sent = r.typed_len;
        const ApprovalStatus s0 = status(&r, 0), s1 = status(&r, 1);
        cmd_dispatch_stop(&r.d);
        out(&r, "\r\n$ ");
        minute(&r);
        out(&r, "\r\n$ ");
        minute(&r);
        ASSERT_EQ(r.typed_len, sent);
        ASSERT_EQ(r.rows, 0);
        ASSERT_EQ(r.d.active, 0);
        ASSERT_EQ(r.gone, 0);
        ASSERT_EQ(status(&r, 0), s0);
        ASSERT_EQ(status(&r, 1), s1);
        ASSERT_TRUE(s0 != APPROVE_COMPLETED || at == 5);
        ASSERT_EQ(s1, at == 5 ? APPROVE_EXECUTING : APPROVE_APPROVED);
        /* The next card runs from its own first command, and only it. */
        cmd_batch_remove(&r.set, r.b->id);
        r.b = cmd_batch_add(&r.set, NULL, NULL);
        approve(&r, "three");
        ASSERT_EQ(start(&r), 1);
        ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
        ASSERT_EQ(r.last.completed, -1);
        ASSERT_STR_EQ(r.typed + sent, CLR "three\r");
        rig_close(&r);
    }
    TEST_END();
}

int test_dispatch_session_ended_ends_the_batch(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "one");
    approve(&r, "two");
    out(&r, "$ ");
    (void)start(&r);
    (void)tick(&r, 400);
    out(&r, "one\r\n[Connection lost]\r\n$ ");
    r.lost = 1;
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SESSION_ENDED);
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);      /* started, never seen to finish */
    ASSERT_EQ(status(&r, 1), APPROVE_APPROVED);       /* not run */
    /* Reconnected: the old batch does not go on in the new session. */
    r.lost = 0;
    out(&r, "\r\n$ ");
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "one\r");
    ASSERT_EQ(r.ended, 1);
    rig_close(&r);
    TEST_END();
}

/* Lost and connected again between two ticks: the new shell's prompt is not the
 * one the rest of the batch was approved for. The next batch runs normally. */
int test_dispatch_reconnect_between_ticks_ends_the_batch(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "one");
    approve(&r, "two");
    out(&r, "$ ");
    (void)start(&r);
    (void)tick(&r, 400);
    r.io.conn = session_io_next_conn();
    out(&r, "\r\n$ ");
    ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_SESSION_ENDED);
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "one\r");
    ASSERT_EQ(status(&r, 1), APPROVE_APPROVED);

    cmd_batch_remove(&r.set, r.b->id);
    r.b = cmd_batch_add(&r.set, NULL, NULL);
    approve(&r, "three");
    ASSERT_EQ(start(&r), 1);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    rig_close(&r);
    TEST_END();
}

/* The last command runs, nothing is left to send, and the connection is another
 * one: its prompt does not say that the command is done. */
int test_dispatch_reconnect_does_not_finish_a_command(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "one");
    out(&r, "$ ");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    r.io.conn = session_io_next_conn();
    out(&r, "\r\n$ ");
    ASSERT_EQ(tick(&r, 250), CMD_DISPATCH_SESSION_ENDED);
    ASSERT_EQ(status(&r, 0), APPROVE_EXECUTING);
    rig_close(&r);
    TEST_END();
}

/* A run started, by whatever path, on a batch that was approved for another
 * connection, for none, or in part for another; and in a transport without a
 * number. None of it is typed. */
int test_dispatch_sends_only_to_the_connection_of_the_approval(void)
{
    TEST_BEGIN();
    for (int k = 0; k < 5; k++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        out(&r, "$ ");
        const uint32_t now_conn = r.io.conn;
        if (k == 0) r.io.conn = now_conn + 100u;      /* the one before */
        if (k == 1) r.lost = 1, r.io.conn = 0;        /* Run in the gap */
        if (k == 3) r.io.conn = 0;                    /* nobody numbered it */
        approve(&r, "one");
        if (k == 1) { ASSERT_EQ(start(&r), 1); r.lost = 0; }
        if (k == 2) { r.io.conn = now_conn + 100u; approve(&r, "two"); }
        if (k != 3) r.io.conn = now_conn;
        if (k != 1) ASSERT_EQ(start(&r), 1);
        if (k == 4) {                                 /* this one is right */
            ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
        } else {
            ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SESSION_ENDED);
            minute(&r);
            ASSERT_EQ(r.typed_len, 0u);
            ASSERT_EQ(status(&r, 0), APPROVE_APPROVED);
        }
        rig_close(&r);
    }
    TEST_END();
}

int test_session_io_numbers_are_new_and_never_zero(void)
{
    TEST_BEGIN();
    uint32_t last = 0;
    for (int i = 0; i < 1000; i++) {
        const uint32_t n = session_io_next_conn();
        ASSERT_TRUE(n != 0u && n != last);
        last = n;
    }
    TEST_END();
}

/* The batch is not in the displayed session's set: another tab's queue is never
 * run in its place. */
int test_dispatch_missing_batch_stops_the_run(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "one");
    out(&r, "$ ");
    (void)start(&r);
    const int id = r.b->id;
    CmdBatch *other = cmd_batch_add(&r.set, NULL, NULL);
    (void)chat_approval_add(&other->q, "other", CMD_PLATFORM_LINUX);
    other->q.entries[0].status = APPROVE_APPROVED;
    cmd_batch_remove(&r.set, id);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_BATCH_GONE);
    minute(&r);
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(other->q.entries[0].status, APPROVE_APPROVED);
    rig_close(&r);
    TEST_END();
}

/* ---- starting ---- */

int test_dispatch_start_refusals(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    out(&r, "$ ");
    ASSERT_EQ(start(&r), 0);                          /* an empty queue */
    (void)chat_approval_add(&r.b->q, "ls /srv", CMD_PLATFORM_LINUX);
    ASSERT_EQ(start(&r), 0);                          /* nothing approved */
    ASSERT_EQ(cmd_dispatch_start(&r.d, NULL, 0, r.term, &r.io, r.now), 0);
    ASSERT_EQ(r.d.active, 0);
    approve(&r, "uptime");
    ASSERT_EQ(cmd_dispatch_start(&r.d, r.b, 1, r.term, &r.io, r.now), 0);   /* a reply streams */
    minute(&r);
    ASSERT_EQ(r.typed_len, 0u);
    ASSERT_EQ(start(&r), 0);                          /* its card still asks about "ls" */
    ASSERT_EQ(r.d.active, 0);

    r.b->settled = 1;
    ASSERT_EQ(start(&r), 1);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    /* Run on a second card meanwhile: the first run is not disturbed. */
    const int id = r.b->id;
    CmdBatch *second = cmd_batch_add(&r.set, NULL, NULL);
    (void)chat_approval_add(&second->q, "whoami", CMD_PLATFORM_LINUX);
    second->q.entries[0].status = APPROVE_APPROVED;
    ASSERT_EQ(cmd_dispatch_start(&r.d, second, 0, r.term, &r.io, r.now), 0);
    ASSERT_EQ(r.d.batch_id, id);
    ASSERT_EQ(r.d.sent_count, 1);
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "uptime\r");
    ASSERT_EQ(status(&r, 0), APPROVE_PENDING);        /* never sent without a yes */
    rig_close(&r);
    TEST_END();
}

/* The last row of a card may be approved, denied or held by a lowered ceiling:
 * the approved one before it starts then, and not a moment earlier. A settled
 * batch starts although a raised ceiling left a row of it waiting. */
int test_dispatch_starts_a_card_only_when_it_is_decided(void)
{
    TEST_BEGIN();
    static const ApprovalStatus last[] = {
        APPROVE_APPROVED, APPROVE_DENIED, APPROVE_BLOCKED, APPROVE_PENDING
    };
    for (int i = 0; i < 4; i++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        out(&r, "$ ");
        approve(&r, "uptime");
        approve(&r, "whoami");
        r.b->q.entries[1].status = APPROVE_PENDING;
        ASSERT_EQ(start(&r), 0);
        minute(&r);
        ASSERT_EQ(r.typed_len, 0u);
        r.b->q.entries[1].status = last[i];
        if (last[i] == APPROVE_PENDING) {
            ASSERT_EQ(start(&r), 0);
            r.b->settled = 1;
        }
        ASSERT_EQ(start(&r), 1);
        ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
        ASSERT_STR_EQ(r.typed, CLR "uptime\r");
        rig_close(&r);
    }
    TEST_END();
}

/* What the user has not approved is stepped over, and a row approved while the
 * batch runs is picked up. */
int test_dispatch_sends_only_what_is_approved(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    ApprovalQueue *q = &r.b->q;
    static const char *const cmds[] = { "a", "denied", "blocked", "later", "b" };
    for (int i = 0; i < 5; i++) (void)chat_approval_add(q, cmds[i], CMD_PLATFORM_LINUX);
    q->entries[0].status = APPROVE_APPROVED;
    q->entries[1].status = APPROVE_DENIED;
    q->entries[2].status = APPROVE_BLOCKED;
    q->entries[3].status = APPROVE_PENDING;
    q->entries[4].status = APPROVE_APPROVED;
    ASSERT_EQ(chat_approval_add_tool(q, "tool", NULL, CMD_READ), 5);
    q->entries[5].status = APPROVE_APPROVED;
    q->conn = r.io.conn;
    q->entries[0].conn = q->entries[4].conn = q->conn;
    r.b->settled = 1;                                 /* a raised ceiling left one waiting */
    out(&r, "$ ");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_SEND);
    ASSERT_EQ(chat_approval_approve(q, 3), 0);
    for (int i = 0; i < 4; i++) {
        out(&r, "x\r\n$ ");
        (void)tick(&r, 0);
        (void)tick(&r, 400);
    }
    ASSERT_STR_EQ(r.typed, CLR "a\r" CLR "later\r" CLR "b\r");
    ASSERT_EQ(r.settled, 1);
    ASSERT_EQ(status(&r, 1), APPROVE_DENIED);
    ASSERT_EQ(status(&r, 2), APPROVE_BLOCKED);
    rig_close(&r);
    TEST_END();
}

/* ---- what is written ---- */

/* One command is one line. A line break or a control character would run
 * something the card did not show. */
int test_dispatch_one_command_is_one_line(void)
{
    TEST_BEGIN();
    static const char *const bad[] = {
        "ls\nrm -rf /", "ls\rrm -rf /", "ls\x03", "ls\x1b[A", "ls \x05\x15", "ls \xE2\x80\xAE sl",
    };
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        ASSERT_EQ(chat_approval_add(&r.b->q, bad[i], CMD_PLATFORM_LINUX), -1);
        ASSERT_EQ(cmd_dispatch_send_check(&r.io, bad[i]), CMD_SEND_UNSAFE);
    }
    ASSERT_EQ(cmd_dispatch_send_check(&r.io, "for i in 1 2; do echo $i; done"), CMD_SEND_OK);
    ASSERT_EQ(cmd_dispatch_send_check(NULL, "ls"), CMD_SEND_NO_SESSION);
    r.io.write = NULL;
    ASSERT_EQ(cmd_dispatch_send_check(&r.io, "ls"), CMD_SEND_NO_SESSION);
    rig_close(&r);
    TEST_END();
}

/* A command the session would not take is not followed by Enter: that would run
 * whatever is on the line. */
int test_dispatch_refused_write_sends_no_enter(void)
{
    TEST_BEGIN();
    static const struct { int from; const char *typed; int writes; } cases[] = {
        { 1, "",          1 },    /* not even the prefix */
        { 2, CLR,         2 },    /* the prefix, not the command */
        { 3, CLR "ls",    3 },    /* all but Enter */
        { 0, CLR "ls\r",  3 },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        r.refuse_from = cases[i].from;
        ASSERT_EQ(cmd_dispatch_write(&r.io, "ls", DISPATCH_LINE_CLEAR_READLINE),
                  cases[i].from ? CMD_SEND_REFUSED : CMD_SEND_OK);
        ASSERT_STR_EQ(r.typed, cases[i].typed);
        ASSERT_EQ(r.writes, cases[i].writes);
        rig_close(&r);
    }
    TEST_END();
}

/* The same refusal by a transport that has just died is a lost session, also
 * when the death was found by a write that still said yes. */
static int rig_dead(void *ctx)
{
    const Rig *r = (const Rig *)ctx;
    return r->refuse_from && r->writes + 1 >= r->refuse_from;
}

int test_dispatch_dead_link_is_no_refusal(void)
{
    TEST_BEGIN();
    for (int from = 1; from <= 3; from++) {
        Rig r;
        rig_open(&r, SESSION_SSH, NULL);
        r.io.dead = rig_dead;
        ASSERT_EQ(cmd_dispatch_send_check(&r.io, "ls"), CMD_SEND_OK);
        ASSERT_EQ(session_io_live_conn(&r.io), r.io.conn);
        r.refuse_from = from;
        ASSERT_EQ(cmd_dispatch_write(&r.io, "ls", DISPATCH_LINE_CLEAR_READLINE),
                  CMD_SEND_NO_SESSION);
        ASSERT_EQ(r.writes, from);
        ASSERT_EQ(cmd_dispatch_send_check(&r.io, "ls"), CMD_SEND_NO_SESSION);
        ASSERT_EQ(session_io_live_conn(&r.io), 0u);
        rig_close(&r);
    }
    ASSERT_EQ(session_io_live_conn(NULL), 0u);
    TEST_END();
}

/* The second command is refused: the first ran, the second did not, and the
 * third is not typed. */
int test_dispatch_refused_command_reads_not_run(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_SSH, NULL);
    approve(&r, "one");
    approve(&r, "two");
    approve(&r, "three");
    out(&r, "$ ");
    (void)start(&r);
    (void)tick(&r, 400);
    out(&r, "one\r\n$ ");
    (void)tick(&r, 0);
    r.refuse_from = r.writes + 1;
    (void)tick(&r, 400);
    ASSERT_EQ(r.refused, 1);
    r.refuse_from = 0;
    out(&r, "\r\n$ ");
    minute(&r);
    ASSERT_STR_EQ(r.typed, CLR "one\r");
    ASSERT_EQ(status(&r, 0), APPROVE_COMPLETED);
    ASSERT_EQ(status(&r, 1), APPROVE_APPROVED);
    ASSERT_EQ(status(&r, 2), APPROVE_APPROVED);
    rig_close(&r);
    TEST_END();
}

/* The clock is 32 bits of a tick count: the PC has been up for 49.7 days. */
int test_dispatch_clock_wraps(void)
{
    TEST_BEGIN();
    Rig r;
    rig_open(&r, SESSION_LOCAL, "PowerShell");
    r.now = 0xFFFFFF38ull;                            /* 200 ms before it wraps */
    approve(&r, "Get-Date");
    approve(&r, "Get-Location");
    out(&r, "PS C:\\> ");
    (void)start(&r);
    ASSERT_EQ(tick(&r, 399), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_SEND);

    r.now = 0x1FFFFFC00ull;
    r.io.last_input_tick = &r.last_key;
    r.last_key = 0xFFFFFC00ul;
    out(&r, "Get-Date\r\nPS C:\\> x >");
    (void)tick(&r, 0);
    ASSERT_EQ(tick(&r, 400), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 4999), CMD_DISPATCH_WAIT);
    ASSERT_EQ(tick(&r, 1), CMD_DISPATCH_GIVE_UP);
    rig_close(&r);
    TEST_END();
}
