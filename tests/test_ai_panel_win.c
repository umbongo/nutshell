/* tests/test_ai_panel_win.c -- the real AI panel (src/ui/ai_chat*.c) with a tab,
 * a session, a reply or the panel itself going away under work in flight: what
 * is typed, into which session, and which conversation a reply lands in. The
 * sessions are real terminals over a transport that records what is written;
 * the provider is the loopback server. Built only by `make wintest`. */
#ifdef _WIN32
#include <winsock2.h>
#include "admin_pty.h"
#include "ai_chat_internal.h"
#include "ai_gate.h"
#include "ai_input_text.h"
#include "cmd_detail_dlg.h"
#include "http_loopback_win.h"
#include "local_pty.h"
#include "test_framework.h"
#include "win_own_window.h"

#define CLR "\x05\x15"      /* what goes in front of a command on a readline shell */

/* ---- what the panel asks of the rest of the program ---- */

static int g_tap_panel_closed;   /* voice_on_panel_closed() calls */

void voice_mic_clicked(void) {}
void voice_read_clicked(int item_id) { (void)item_id; }
int  voice_send_pressed(void) { return 0; }
void voice_on_activateapp(int active) { (void)active; }
void voice_on_activation(void) {}
void voice_on_box_changed(void) {}
void voice_on_chat_changed(void) {}
void voice_on_chat_stop(void) {}
void voice_on_deactivate(void) {}
void voice_on_external_send(void) {}
void voice_on_panel_closed(void) { g_tap_panel_closed++; }
const Settings *ui_current_settings(void) { return NULL; }
void session_mark_user_active(void) {}
void cmd_detail_show(HWND owner, const char *command, const char *note,
                     const char *reason, const char *callout,
                     CmdSafetyLevel safety, int tool, int dpi)
{
    (void)owner; (void)command; (void)note; (void)reason; (void)callout; (void)safety; (void)tool; (void)dpi;
}

/* ---- the rig ---- */

typedef struct {
    AiSessionState *st;      /* on the heap: closing the tab really frees it */
    Terminal       *term;
    SessionIo       io;
    char            typed[1024];
    size_t          len;
    int             writes, refuse_from;
    int             dies_at;     /* this write is taken, and the link is gone after it */
} Tab;

typedef struct {
    HWND parent, panel;
    Tab  a, b;
} Rig;

static int tab_write(void *ctx, const char *data, size_t len)
{
    Tab *t = (Tab *)ctx;
    t->writes++;
    if (t->refuse_from && t->writes >= t->refuse_from) return -1;
    if (t->dies_at && t->writes > t->dies_at) return -1;
    if (len > sizeof t->typed - 1 - t->len) return -1;
    memcpy(t->typed + t->len, data, len);
    t->len += len;
    t->typed[t->len] = '\0';
    return (int)len;
}

static int tab_dead(void *ctx)
{
    const Tab *t = (const Tab *)ctx;
    return t->dies_at && t->writes >= t->dies_at;
}

static void out(Tab *t, const char *text) { term_process(t->term, text, strlen(text)); }

static void tab_connect(Tab *t)
{
    memset(&t->io, 0, sizeof t->io);
    t->io.write = tab_write;
    t->io.dead = tab_dead;
    t->io.ctx = t;
    t->dies_at = 0;
    t->io.kind = SESSION_SSH;
    t->io.conn = session_io_next_conn();
}

/* session_close_io() of a tab, and its next connection: the same struct, a new
 * transport in it. */
static void tab_lose(Tab *t) { memset(&t->io, 0, sizeof t->io); }
static void tab_reconnect(Tab *t)
{
    tab_lose(t);
    tab_connect(t);
    out(t, "\r\ntom@web:~$ ");
}

static void tab_open(Tab *t)
{
    memset(t, 0, sizeof *t);
    t->st = (AiSessionState *)calloc(1, sizeof *t->st);
    cmd_batch_set_init(&t->st->batches);
    cmd_run_log_init(&t->st->run_log);
    t->term = term_init(24, 80, 200);
    tab_connect(t);
    out(t, "tom@web:~$ ");
}

/* What free_session() does with a tab, after ai_chat_notify_session_closed(). */
static void tab_free(Tab *t)
{
    if (!t->st) return;
    cmd_batch_set_free(&t->st->batches);
    cmd_run_log_free(&t->st->run_log);
    ai_session_settings_undo_free(t->st);
    free(t->st->stream_content);
    free(t->st->stream_thinking);
    ai_conv_reset(&t->st->conv);
    memset(t->st, 0xDD, sizeof *t->st);     /* a late use shows */
    free(t->st);
    t->st = NULL;
    term_free(t->term);
    t->term = NULL;
}

static AiChatData *data(const Rig *r)
{
    return (AiChatData *)GetWindowLongPtr(r->panel, GWLP_USERDATA);
}

static void panel_open(Rig *r, const char *url, Tab *t)
{
    r->panel = ai_chat_show(r->parent, "test-key-not-real", "custom", url ? url : "",
                            "test-model", 0, NULL, NULL, NULL, NULL, NULL,
                            t->st, "a", 1);
    ai_chat_set_session(r->panel, t->term, &t->io);
}

/* Tab a is shown. Without a url the assistant is off, so a request ends at once
 * and never reaches a network. */
static int rig_open(Rig *r, const char *url)
{
    static int s_registered;
    if (!s_registered) { ai_chat_init(GetModuleHandle(NULL)); s_registered = 1; }
    memset(r, 0, sizeof *r);
    ai_gate_set_enabled(url != NULL);
    r->parent = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 400, 500, NULL, NULL,
                                GetModuleHandle(NULL), NULL);
    tab_open(&r->a);
    tab_open(&r->b);
    panel_open(r, url, &r->a);
    return r->panel != NULL && data(r) != NULL;
}

/* Returns how many reply threads are still running (ai_chat_join_streams()). */
static int rig_close(Rig *r)
{
    if (r->panel && IsWindow(r->panel)) DestroyWindow(r->panel);
    const int left = ai_chat_join_streams(5000);
    tab_free(&r->a);
    tab_free(&r->b);
    DestroyWindow(r->parent);
    ai_gate_set_enabled(0);
    return left;
}

/* The shown tab's connection is lost; it is up again. */
static void lose(Rig *r)
{
    ai_chat_set_session(r->panel, NULL, NULL);
    tab_lose(&r->a);
}

static void reconnect(Rig *r)
{
    tab_reconnect(&r->a);
    ai_chat_set_session(r->panel, r->a.term, &r->a.io);
}

static void show_tab(Rig *r, Tab *t)
{
    ai_chat_switch_session(r->panel, t->st, t->term, t->io.ctx ? &t->io : NULL, "", "", "tab");
}

/* on_tab_close() of the shown tab, as far as the panel and the memory go. */
static void close_shown_tab(Rig *r, Tab *t)
{
    ai_chat_set_session(r->panel, NULL, NULL);
    ai_chat_notify_session_closed(r->panel, t->st);
    tab_free(t);
}

/* A card with these commands (NULL ends them) in `t`'s own set. Returns its id. */
static int card(Tab *t, const char *c1, const char *c2, int approved)
{
    CmdBatch *b = cmd_batch_add(&t->st->batches, NULL, NULL);
    const char *const cmds[2] = { c1, c2 };
    for (int i = 0; i < 2 && cmds[i]; i++) {
        const int at = chat_approval_add(&b->q, cmds[i], CMD_PLATFORM_LINUX);
        if (at < 0) continue;
        b->q.entries[at].status = approved ? APPROVE_APPROVED : APPROVE_PENDING;
        b->q.entries[at].conn = approved ? t->io.conn : 0;
    }
    return b->id;
}

/* The same as a run_command reply of the shown tab: its tool calls are open in the
 * conversation until the batch ends. */
static int runcmd_card(Rig *r, const char *c1, const char *c2)
{
    static AiToolCall calls[2];
    const char *const cmds[2] = { c1, c2 };
    memset(calls, 0, sizeof calls);
    for (int i = 0; i < 2; i++) {
        snprintf(calls[i].id, sizeof calls[i].id, "call_%d", i);
        snprintf(calls[i].name, sizeof calls[i].name, "%s", RUNCMD_TOOL_NAME);
        snprintf(calls[i].input_json, sizeof calls[i].input_json, "{\"command\":\"%s\"}", cmds[i]);
    }
    AiConversation *c = &data(r)->conv;
    if (c->msg_count == 0) (void)ai_conv_add(c, AI_ROLE_SYSTEM, "");
    (void)ai_conv_add(c, AI_ROLE_USER, "go on");
    (void)agentic_add_assistant_tool_msg_ex(c, "", NULL, NULL, NULL, calls, 2, NULL);
    CmdBatch *b = cmd_batch_find(&r->a.st->batches, card(&r->a, c1, c2, 0));
    b->runcmd = runcmd_plan(calls, 2);
    for (int i = 0; i < 2; i++) b->runcmd->calls[i].entry = i;
    return b->id;
}

/* How many stored results carry this note. */
static int noted(const AiConversation *c, const char *text)
{
    int n = 0;
    for (int i = 0; i < c->msg_count; i++)
        for (int k = 0; k < c->messages[i].n_parts; k++)
            if (strstr(c->messages[i].parts[k].tool_note, text)) n++;
    return n;
}

static void press(Rig *r, int id, int batch)
{
    SendMessage(r->panel, WM_COMMAND, MAKEWPARAM(id, 0), (LPARAM)batch);
}

/* The dispatcher's timer, with the terminal quiet for long enough: once to see
 * what came in, once to act on it. */
static void tick(Rig *r)
{
    for (int i = 0; i < 2; i++) {
        if (!IsWindow(r->panel)) return;
        data(r)->dispatch.last_change_tick -= CMD_DISPATCH_QUIET_MS;
        SendMessage(r->panel, WM_TIMER, TIMER_CMD_QUEUE, 0);
    }
}

static void ticks(Rig *r) { for (int i = 0; i < 5; i++) tick(r); }

static int conv_has(const AiConversation *c, const char *text)
{
    for (int i = 0; i < c->msg_count; i++) {
        const char *m = ai_msg_content(&c->messages[i]);
        if (m && strstr(m, text)) return 1;
    }
    return 0;
}

static int row_shown(const Rig *r, const char *text)
{
    int n = 0;
    for (const ChatMsgItem *it = data(r)->msg_list.head; it; it = it->next)
        if (it->text && strstr(it->text, text)) n++;
    return n;
}

/* Runs the thread's messages until `*flag` is at least `want`, 10 s at most. */
typedef int (*DoneFn)(void *ctx);
static int pump_until(DoneFn done, void *ctx)
{
    const ULONGLONG end = GetTickCount64() + 10000;
    while (!done(ctx)) {
        MSG m;
        if (GetTickCount64() > end) return 0;
        while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        (void)MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
    }
    return 1;
}

static int shown_idle(void *ctx) { return !((const Rig *)ctx)->a.st->busy; }

/* The request that follows a batch has ended (the assistant is off: at once). */
static int answered(Rig *r) { return pump_until(shown_idle, r); }

/* ---- a queue half run ---- */

int test_ai_panel_runs_a_card_into_its_own_tab(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    const int id = card(&r.a, "one", "two", 0);
    ticks(&r);
    ASSERT_EQ(r.a.len, 0u);                          /* nobody has pressed Run */
    press(&r, IDC_CMD_APPROVE_ALL, id);
    ASSERT_EQ(r.a.len, 0u);                          /* Run itself types nothing */
    tick(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    press(&r, IDC_CMD_APPROVE_ALL, id);              /* pressed twice */
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    out(&r.a, "one\r\ntom@web:~$ ");
    tick(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "two\r");
    out(&r.a, "two\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "two\r");
    ASSERT_EQ(r.b.len, 0u);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

int test_ai_panel_stop_types_nothing_more(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    press(&r, IDC_CHAT_SEND, 0);                     /* the button reads Stop */
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(r.a.st->batches.count, 0);
    out(&r.a, "one\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    /* The model is told what did not run. */
    ASSERT_TRUE(conv_has(&data(&r)->conv, "started, stopped before it finished"));
    ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped)"));
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* Both tabs' first card is batch 1 of its own set. */
int test_ai_panel_tab_switch_leaves_the_queue_behind(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    const int ia = card(&r.a, "one", "two", 0);
    const int ib = card(&r.b, "other", NULL, 0);
    ASSERT_EQ(ia, ib);
    press(&r, IDC_CMD_APPROVE_ALL, ia);
    tick(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");

    show_tab(&r, &r.b);
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    out(&r.a, "one\r\ntom@web:~$ ");
    out(&r.b, "\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_EQ(r.b.len, 0u);                          /* its own card waits for Run */
    ASSERT_EQ(r.b.st->batches.count, 1);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(r.a.st->run_log.count, 1);             /* what it did is kept */

    show_tab(&r, &r.a);
    out(&r.a, "\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");           /* and it does not start again */
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* Two tabs each with approved commands: each is typed into its own session, and
 * only while that tab is shown. */
int test_ai_panel_two_queues_never_mix(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    (void)card(&r.a, "a1", "a2", 1);
    (void)card(&r.b, "b1", "b2", 1);
    ai_chat_dispatch_start(data(&r), 1);
    tick(&r);
    show_tab(&r, &r.b);
    ASSERT_EQ(data(&r)->dispatch.active, 1);         /* already approved: it goes on */
    tick(&r);
    ASSERT_STR_EQ(r.b.typed, CLR "b1\r");
    out(&r.a, "a1\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.b.typed, CLR "b1\r");            /* a's prompt says nothing about b */
    out(&r.b, "b1\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.b.typed, CLR "b1\r" CLR "b2\r");
    ASSERT_STR_EQ(r.a.typed, CLR "a1\r");
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

int test_ai_panel_lost_session_ends_the_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    lose(&r);
    tick(&r);
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
    ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped)"));

    reconnect(&r);
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The connection is lost and a new one is up before the dispatcher's next tick:
 * the rest of the queue was approved for the old session. */
int test_ai_panel_quick_reconnect_ends_the_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    lose(&r);
    reconnect(&r);
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* ---- approved for one connection, never sent to the next ---- */

/* The local transports number their connections as SSH and telnet do (tested
 * beside those). The constructors only keep the pointer. */
int test_local_transports_are_numbered(void)
{
    TEST_BEGIN();
    static long long s_shell;
    uint32_t seen[4];
    for (int i = 0; i < 2; i++) {
        seen[2 * i] = session_io_local((LocalPty *)(void *)&s_shell).conn;
        seen[2 * i + 1] = session_io_admin((AdminPty *)(void *)&s_shell).conn;
    }
    for (int i = 0; i < 4; i++) {
        ASSERT_TRUE(seen[i] != 0u);
        for (int k = 0; k < i; k++) ASSERT_TRUE(seen[i] != seen[k]);
    }
    ASSERT_EQ(session_io_local(NULL).conn, 0u);
    ASSERT_EQ(session_io_admin(NULL).conn, 0u);
    TEST_END();
}

/* A second approved card waits behind the running one when the connection is
 * lost: neither is typed after the reconnect, quick or not. */
int test_ai_panel_reconnect_ends_every_approved_card(void)
{
    TEST_BEGIN();
    for (int quick = 0; quick <= 1; quick++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "three", "four", 0));
        tick(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "one\r");
        lose(&r);
        if (!quick) {
            tick(&r);
            ASSERT_TRUE(answered(&r));
            ticks(&r);
            ASSERT_EQ(r.a.st->batches.count, 0);
        }
        reconnect(&r);
        ticks(&r);
        ASSERT_TRUE(answered(&r));
        ticks(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "one\r");
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
        /* The model hears about both. */
        ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped): two"));
        ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped): three"));

        /* What is approved now is for this connection. */
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "five", NULL, 0));
        tick(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "five\r");
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* An approved card waits in a tab in the background, whose connection is lost
 * there. Shown again, connected again or not, it types nothing. */
int test_ai_panel_reconnect_in_the_background_ends_the_card(void)
{
    TEST_BEGIN();
    for (int up = 0; up <= 1; up++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", NULL, 0));
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "two", NULL, 0));
        (void)card(&r.a, "asked", NULL, 0);          /* nobody has decided this one */
        tick(&r);
        show_tab(&r, &r.b);
        ASSERT_EQ(r.a.st->batches.count, 2);         /* "two" waits for its tab */
        tab_lose(&r.a);
        if (up) tab_reconnect(&r.a);
        show_tab(&r, &r.a);
        ticks(&r);
        ASSERT_TRUE(answered(&r));
        ticks(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "one\r");
        ASSERT_EQ(r.a.st->batches.count, 1);
        ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
        ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped): two"));

        /* The undecided card is there and runs, in the connection of its Run. */
        if (!up) reconnect(&r);
        press(&r, IDC_CMD_APPROVE_ALL, 0);
        tick(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "asked\r");
        ASSERT_EQ(r.b.len, 0u);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* The same tab switch with the connection kept: the card goes on. */
int test_ai_panel_background_card_goes_on_in_its_own_connection(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", NULL, 0));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "two", NULL, 0));
    tick(&r);
    show_tab(&r, &r.b);
    out(&r.a, "one\r\ntom@web:~$ ");
    show_tab(&r, &r.a);
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "two\r");
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 0);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* Run pressed with no connection is not a yes for the next one, whether the
 * dispatcher had started on it or a reply was still streaming. */
int test_ai_panel_run_in_the_gap_is_not_for_the_next_connection(void)
{
    TEST_BEGIN();
    for (int streaming = 0; streaming <= 1; streaming++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        const int id = card(&r.a, "one", "two", 0);
        lose(&r);
        r.a.st->busy = streaming;
        press(&r, IDC_CMD_APPROVE_ALL, id);
        ASSERT_EQ(data(&r)->dispatch.active, !streaming);
        reconnect(&r);
        r.a.st->busy = 0;
        ai_chat_maybe_start_next_batch(data(&r));    /* what the end of a reply does */
        ticks(&r);
        ASSERT_TRUE(answered(&r));
        ticks(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* Approved while a reply streams, and the connection is replaced before it ends. */
int test_ai_panel_reconnect_while_a_reply_streams(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    r.a.st->busy = 1;
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", NULL, 0));
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    lose(&r);
    reconnect(&r);
    r.a.st->busy = 0;
    ai_chat_maybe_start_next_batch(data(&r));
    ticks(&r);
    ASSERT_EQ(r.a.len, 0u);
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The transport under the running batch is another one and nobody told the
 * panel. The new shell waits in the middle of a line: that is not ours to drop. */
int test_ai_panel_replaced_transport_gets_nothing(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    tab_reconnect(&r.a);
    out(&r.a, "echo '\r\n> ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);

    /* A transport nobody gave a number is not trusted either. */
    ASSERT_TRUE(answered(&r));
    out(&r.a, "\r\ntom@web:~$ ");
    r.a.io.conn = 0;
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "three", NULL, 0));
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* A run_command card approved behind another one: its calls are answered. */
int test_ai_panel_reconnect_answers_a_waiting_run_command(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", NULL, 0));
    press(&r, IDC_CMD_APPROVE_ALL, runcmd_card(&r, "two", "three"));
    tick(&r);
    lose(&r);
    reconnect(&r);
    ticks(&r);
    ASSERT_TRUE(answered(&r));
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(noted(&data(&r)->conv, "cancelled before it was sent (the session ended)"), 2);
    ASSERT_NULL(ai_conv_open_tool_turn(&data(&r)->conv));
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The "session ended" row of a connection already replaced by a new one is not
 * the new one's: when that one ends, it gets its own. */
int test_ai_panel_every_ended_session_has_its_row(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    lose(&r);
    reconnect(&r);
    ticks(&r);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);

    ASSERT_TRUE(answered(&r));
    out(&r.a, "\r\ntom@web:~$ ");
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "three", "four", 0));
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "three\r");
    lose(&r);
    ticks(&r);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 2);
    /* Run on a card in the same ended session adds none. */
    ASSERT_TRUE(answered(&r));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "five", NULL, 0));
    ticks(&r);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 2);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "three\r");
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* A command the session would not take did not run: it is not reported as run,
 * and what comes after it is not typed. */
int test_ai_panel_refused_command_ends_the_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "cd /tmp/x", "rm -rf build", 0));
    r.a.refuse_from = 2;                             /* the prefix goes, the command does not */
    tick(&r);
    r.a.refuse_from = 0;
    out(&r.a, "\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR);
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_EQ(row_shown(&r, "could not be sent"), 1);
    ASSERT_FALSE(conv_has(&data(&r)->conv, ". ran: "));
    ASSERT_FALSE(conv_has(&data(&r)->conv, "started, stopped"));
    ASSERT_TRUE(conv_has(&data(&r)->conv, "not run (batch stopped)"));
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The same for run_command: the session is there, so nobody is told that it
 * ended, and the assistant gets its turn with what happened. */
int test_ai_panel_refused_run_command_goes_on(void)
{
    TEST_BEGIN();
    for (int unsafe = 0; unsafe <= 1; unsafe++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        const int id = runcmd_card(&r, "cd /tmp/x", "ls build");
        press(&r, IDC_CMD_APPROVE_ALL, id);
        if (unsafe) cmd_batch_find(&r.a.st->batches, id)->q.entries[0].command[2] = '\n';
        else r.a.refuse_from = 2;
        tick(&r);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 0);
        const AiConversation *c = &data(&r)->conv;
        ASSERT_EQ(noted(c, "session ended"), 0);
        ASSERT_EQ(noted(c, unsafe ? "not run (command rejected: control characters)"
                                  : "not run (the session did not accept the command)"), 1);
        ASSERT_EQ(noted(c, "cancelled before it was sent (an earlier command could not be sent)"), 1);
        ASSERT_EQ(row_shown(&r, "session ended"), 0);
        ASSERT_EQ(r.a.st->busy, 1);                  /* the next request is on its way */
        ASSERT_TRUE(answered(&r));
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* The link is lost and the command's own clear-line prefix finds out, before the
 * window does: that is an ended session, not a refusal by a live one. */
int test_ai_panel_link_dies_under_a_command(void)
{
    TEST_BEGIN();
    for (int runcmd = 0; runcmd <= 1; runcmd++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        press(&r, IDC_CMD_APPROVE_ALL, runcmd ? runcmd_card(&r, "cd /tmp/x", "ls build")
                                              : card(&r.a, "cd /tmp/x", "ls build", 0));
        press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "behind", NULL, 0));
        r.a.dies_at = r.a.writes + 1;
        tick(&r);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(row_shown(&r, "session ended"), 1);
        ASSERT_EQ(row_shown(&r, "could not be sent"), 0);
        const AiConversation *c = &data(&r)->conv;
        if (runcmd) {
            ASSERT_EQ(r.a.st->busy, 0);              /* nothing asks for more on a dead link */
            ASSERT_EQ(noted(c, "not run (session ended)"), 1);
            ASSERT_EQ(noted(c, "cancelled before it was sent (the session ended)"), 1);
        } else {
            ASSERT_TRUE(conv_has(c, "session these commands were for has ended"));
        }
        ASSERT_TRUE(answered(&r));
        /* The window hears of it: said once is enough. */
        lose(&r);
        ticks(&r);
        ASSERT_EQ(row_shown(&r, "session ended"), 1);
        reconnect(&r);
        ticks(&r);
        ASSERT_STR_EQ(r.a.typed, CLR);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* Approved on a link that is already dead, before the window has noticed. */
int test_ai_panel_run_on_a_dead_link(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    r.a.dies_at = 1;
    r.a.writes = 1;
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", NULL, 0));
    ticks(&r);
    lose(&r);
    reconnect(&r);
    ticks(&r);
    ASSERT_EQ(r.a.len, 0u);
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(row_shown(&r, "session ended"), 1);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* A run_command batch ends with its connection; before the tick sees that, the
 * user presses Run on another card in the new one. That card runs: no request
 * follows the ended batch, so nothing else would start it. */
int test_ai_panel_run_in_the_new_connection_is_not_stranded(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, runcmd_card(&r, "one", "two"));
    tick(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    lose(&r);
    reconnect(&r);
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "three", NULL, 0));
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r" CLR "three\r");
    ASSERT_EQ(r.a.st->batches.count, 1);
    ASSERT_EQ(row_shown(&r, "remaining commands cancelled"), 1);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

int test_ai_panel_new_chat_drops_the_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    (void)card(&r.a, "three", NULL, 1);              /* waits behind it */
    tick(&r);
    press(&r, IDC_CHAT_NEWCHAT, 0);
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(data(&r)->dispatch.active, 0);         /* the Send button is one again */
    out(&r.a, "one\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(data(&r)->conv.msg_count, 0);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The panel is closed with a command running. The next panel over the same
 * session starts nothing by itself, and the first one's voice work is told. */
int test_ai_panel_destroyed_with_a_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    tick(&r);
    g_tap_panel_closed = 0;
    DestroyWindow(r.panel);
    ASSERT_EQ(g_tap_panel_closed, 1);
    ASSERT_EQ(r.a.st->batches.count, 0);
    ASSERT_EQ(r.a.st->run_log.count, 1);
    panel_open(&r, NULL, &r.a);
    ASSERT_NOT_NULL(data(&r));
    out(&r.a, "one\r\ntom@web:~$ ");
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The shown tab is closed with a command running and another card waiting. */
int test_ai_panel_tab_closed_with_a_queue(void)
{
    TEST_BEGIN();
    Rig r;
    ASSERT_TRUE(rig_open(&r, NULL));
    press(&r, IDC_CMD_APPROVE_ALL, card(&r.a, "one", "two", 0));
    (void)card(&r.a, "three", NULL, 1);
    (void)card(&r.b, "other", NULL, 0);
    tick(&r);
    close_shown_tab(&r, &r.a);
    ASSERT_EQ(data(&r)->dispatch.active, 0);
    ASSERT_NULL(data(&r)->active_state);
    ticks(&r);
    press(&r, IDC_CMD_APPROVE_ALL, 1);               /* the dead card's button */
    press(&r, IDC_CHAT_SEND, 0);
    ticks(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "one\r");

    show_tab(&r, &r.b);
    ticks(&r);
    ASSERT_EQ(r.b.len, 0u);
    ASSERT_EQ(r.b.st->batches.count, 1);
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* ---- a reply in flight ---- */

typedef struct { Rig *r; HttpLoop *h; int want; const char *text; } Wait;

static int asked(void *ctx)
{
    const Wait *w = (const Wait *)ctx;
    return hl_requests(w->h) >= w->want;
}

static int streamed(void *ctx)    /* the first words are on screen */
{
    const Wait *w = (const Wait *)ctx;
    return data(w->r)->stream_content_len > 0;
}

static int a_streamed(void *ctx)  /* the same for tab a in the background */
{
    return ((const Wait *)ctx)->r->a.st->stream_content_len > 0;
}

static int a_idle(void *ctx) { return !((const Wait *)ctx)->r->a.st->busy; }
static int b_idle(void *ctx) { return !((const Wait *)ctx)->r->b.st->busy; }
static int no_threads(void *ctx) { (void)ctx; return ai_stream_live_count() == 0; }

static int ask(Rig *r, const char *text)
{
    ai_input_set_utf8(data(r)->hInput, text);
    return ai_chat_send_user_message_ex(data(r), 0) == VSS_SENT;
}

static HttpLoop *serve(int mode, const HlAudio *a, char *url, size_t cap)
{
    HttpLoop *h = hl_start(mode, a);
    if (h) (void)snprintf(url, cap, "http://127.0.0.1:%d/v1/chat/completions", hl_port(h));
    return h;
}

/* The tab is closed while its reply streams. Its memory is reused by the next
 * tab at once; the late reply reaches neither that one nor the tab now shown. */
int test_ai_panel_tab_closed_while_a_reply_streams(void)
{
    TEST_BEGIN();
    char url[96];
    HttpLoop *h = serve(HLS_CHAT_SLOW, NULL, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    Wait w = { &r, h, 1, NULL };
    ASSERT_TRUE(ask(&r, "question of a"));
    ASSERT_TRUE(pump_until(asked, &w));
    close_shown_tab(&r, &r.a);
    ASSERT_EQ(data(&r)->streams.count, 0);
    tab_open(&r.a);
    show_tab(&r, &r.b);
    ASSERT_TRUE(pump_until(no_threads, NULL));
    ASSERT_EQ(r.a.st->conv.msg_count, 0);
    ASSERT_EQ(r.a.st->busy, 0);
    ASSERT_EQ(data(&r)->conv.msg_count, 0);
    ASSERT_EQ(r.b.st->busy, 0);
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    TEST_END();
}

/* A message the closed tab's thread had already posted. */
int test_ai_panel_late_reply_of_a_closed_tab_is_dropped(void)
{
    TEST_BEGIN();
    char url[96];
    HttpLoop *h = serve(HLS_CHAT, NULL, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    ASSERT_TRUE(ask(&r, "question of a"));
    /* The whole reply is posted to this thread's queue, unread. */
    ASSERT_EQ(ai_chat_join_streams(10000), 0);
    close_shown_tab(&r, &r.a);
    tab_open(&r.a);
    show_tab(&r, &r.a);
    MSG m;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessage(&m);
    ASSERT_EQ(data(&r)->conv.msg_count, 0);
    ASSERT_EQ(row_shown(&r, "Hello"), 0);
    ASSERT_EQ(ai_stream_live_count(), 0);
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    TEST_END();
}

/* Two replies at once: each lands in the conversation that asked. */
int test_ai_panel_replies_land_in_their_own_tabs(void)
{
    TEST_BEGIN();
    char url[96];
    HttpLoop *h = serve(HLS_CHAT_SLOW, NULL, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    Wait w = { &r, h, 1, NULL };
    ASSERT_TRUE(ask(&r, "question of a"));
    ASSERT_TRUE(pump_until(asked, &w));
    show_tab(&r, &r.b);
    /* a's first words go to a, not to the tab on screen. */
    ASSERT_TRUE(pump_until(a_streamed, &w));
    ASSERT_EQ(data(&r)->stream_content_len, 0u);
    ASSERT_EQ(row_shown(&r, "Hello"), 0);
    ASSERT_TRUE(ask(&r, "question of b"));
    ASSERT_EQ(data(&r)->streams.count, 2);
    ASSERT_TRUE(pump_until(a_idle, &w));
    ASSERT_TRUE(conv_has(&r.a.st->conv, "question of a"));
    ASSERT_TRUE(conv_has(&r.a.st->conv, "Hello world"));
    ASSERT_FALSE(conv_has(&r.a.st->conv, "question of b"));
    ASSERT_TRUE(pump_until(b_idle, &w));
    ASSERT_TRUE(conv_has(&data(&r)->conv, "question of b"));
    ASSERT_TRUE(conv_has(&data(&r)->conv, "Hello world"));
    ASSERT_FALSE(conv_has(&data(&r)->conv, "question of a"));
    show_tab(&r, &r.a);
    ASSERT_TRUE(conv_has(&data(&r)->conv, "question of a"));
    ASSERT_FALSE(conv_has(&data(&r)->conv, "question of b"));
    ASSERT_TRUE(conv_has(&r.b.st->conv, "question of b"));
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    TEST_END();
}

/* A reply with commands for a tab that is no longer shown: a card in that tab,
 * which waits for Run, and nothing typed anywhere. */
int test_ai_panel_background_commands_wait_in_their_tab(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("panel_reply.sse");
    FILE *f = fopen(path, "wb");
    ASSERT_NOT_NULL(f);
    fputs("data: {\"choices\":[{\"delta\":{\"content\":\"[EXEC]uptime[/EXEC]\"},"
          "\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n", f);
    fclose(f);
    HlAudio body = { 0, 0, 0.0, path };
    char url[96];
    HttpLoop *h = serve(HLS_SSE, &body, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    Wait w = { &r, h, 1, NULL };
    ASSERT_TRUE(ask(&r, "how long is it up"));
    show_tab(&r, &r.b);
    ASSERT_TRUE(pump_until(a_idle, &w));
    ASSERT_EQ(r.a.st->batches.count, 1);
    ASSERT_EQ(r.b.st->batches.count, 0);
    ticks(&r);
    show_tab(&r, &r.a);
    ticks(&r);
    ASSERT_EQ(r.a.len, 0u);
    ASSERT_EQ(r.b.len, 0u);
    press(&r, IDC_CMD_APPROVE_ALL, 0);
    tick(&r);
    ASSERT_STR_EQ(r.a.typed, CLR "uptime\r");
    ASSERT_EQ(r.b.len, 0u);
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    remove(path);
    TEST_END();
}

/* Auto-approve, and the connection changes between the question and its reply:
 * the commands were proposed for the old one, so the card asks. */
int test_ai_panel_auto_approve_asks_after_a_reconnect(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("panel_auto.sse");
    FILE *f = fopen(path, "wb");
    ASSERT_NOT_NULL(f);
    fputs("data: {\"choices\":[{\"delta\":{\"content\":\"[EXEC]uptime[/EXEC]\"},"
          "\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n", f);
    fclose(f);
    HlAudio body = { 0, 0, 0.0, path };
    for (int moved = 0; moved <= 1; moved++) {
        char url[96];
        HttpLoop *h = serve(HLS_SSE, &body, url, sizeof url);
        ASSERT_NOT_NULL(h);
        Rig r;
        ASSERT_TRUE(rig_open(&r, url));
        cmd_policy_set_auto(&data(&r)->approval_q.policy, 1);
        Wait w = { &r, h, 1, NULL };
        ASSERT_TRUE(ask(&r, "how long is it up"));
        if (moved) { lose(&r); reconnect(&r); }
        ASSERT_TRUE(pump_until(a_idle, &w));
        tick(&r);
        ASSERT_STR_EQ(r.a.typed, moved ? "" : CLR "uptime\r");
        ASSERT_EQ(row_shown(&r, "Auto-approve skipped"), moved);
        if (moved) {
            ASSERT_EQ(r.a.st->batches.count, 1);
            press(&r, IDC_CMD_APPROVE_ALL, 0);
            tick(&r);
            ASSERT_STR_EQ(r.a.typed, CLR "uptime\r");
        }
        ASSERT_EQ(cmd_policy_auto_on(data(&r)->approval_q.policy), 1);
        ASSERT_EQ(rig_close(&r), 0);
        hl_stop(h);
    }
    remove(path);
    TEST_END();
}

/* Auto-approve, and Nutshell's own follow-up request: it was asked by no user, so
 * it speaks for the connection its commands ran in and for no later one. Each
 * reply proposes the same command again. */
int test_ai_panel_follow_up_vouches_for_its_own_connection(void)
{
    TEST_BEGIN();
    const char *path = TEST_TMP("panel_follow.sse");
    FILE *f = fopen(path, "wb");
    ASSERT_NOT_NULL(f);
    fputs("data: {\"choices\":[{\"delta\":{\"content\":\"[EXEC]uptime[/EXEC]\"},"
          "\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n", f);
    fclose(f);
    HlAudio body = { 0, 0, 0.0, path };
    enum { SAME, REPLACED_WHILE_RUNNING, REPLY_IN_THE_GAP, STOPPED_AFTER, CASES };
    for (int c = 0; c < CASES; c++) {
        char url[96];
        HttpLoop *h = serve(HLS_SSE, &body, url, sizeof url);
        ASSERT_NOT_NULL(h);
        Rig r;
        ASSERT_TRUE(rig_open(&r, url));
        cmd_policy_set_auto(&data(&r)->approval_q.policy, 1);
        Wait w = { &r, h, 1, NULL };
        ASSERT_TRUE(ask(&r, "how long is it up"));
        if (c == REPLY_IN_THE_GAP) lose(&r);
        ASSERT_TRUE(pump_until(a_idle, &w));
        if (c != REPLY_IN_THE_GAP) {
            tick(&r);
            ASSERT_STR_EQ(r.a.typed, CLR "uptime\r");
        }
        if (c == REPLACED_WHILE_RUNNING || c == STOPPED_AFTER) lose(&r);
        if (c == SAME) out(&r.a, "up 3 days\r\ntom@web:~$ ");
        else reconnect(&r);
        r.a.len = 0;
        r.a.typed[0] = '\0';
        if (c == STOPPED_AFTER) ai_chat_stop_work(data(&r));
        else tick(&r);                                    /* the follow-up goes out */
        ASSERT_EQ(r.a.st->busy, 1);
        ASSERT_EQ(conv_has(&data(&r)->conv, "session these commands were for has ended"),
                  c != SAME);
        ASSERT_TRUE(pump_until(a_idle, &w));
        tick(&r);
        ASSERT_STR_EQ(r.a.typed, c == SAME ? CLR "uptime\r" : "");
        ASSERT_EQ(row_shown(&r, "Auto-approve skipped"), c != SAME);
        ASSERT_EQ(r.a.st->batches.count, 1);
        if (c != SAME) {
            /* Run speaks for this connection, and so does what follows it. */
            press(&r, IDC_CMD_APPROVE_ALL, 0);
            tick(&r);
            ASSERT_STR_EQ(r.a.typed, CLR "uptime\r");
            out(&r.a, "up 3 days\r\ntom@web:~$ ");
            tick(&r);
            ASSERT_TRUE(pump_until(a_idle, &w));
            tick(&r);
            ASSERT_STR_EQ(r.a.typed, CLR "uptime\r" CLR "uptime\r");
            ASSERT_EQ(row_shown(&r, "Auto-approve skipped"), 1);
        }
        ASSERT_EQ(rig_close(&r), 0);
        hl_stop(h);
    }
    remove(path);
    TEST_END();
}

/* What the user starts speaks for the connection it is started in: a typed
 * message, and Retry on a run_command batch of the old one. */
int test_ai_panel_a_click_vouches_for_the_new_connection(void)
{
    TEST_BEGIN();
    for (int c = 0; c <= 2; c++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        const int id = runcmd_card(&r, "one", "two");
        if (c == 2) { press(&r, IDC_CMD_APPROVE_ALL, id); tick(&r); }
        const uint32_t old = r.a.io.conn;
        r.a.st->asked_conn = old;
        lose(&r);
        reconnect(&r);
        ASSERT_TRUE(r.a.io.conn != old);
        if (c == 0) { ASSERT_TRUE(ask(&r, "and now")); }
        else press(&r, IDC_ACTIVITY_RETRY, 0);
        ASSERT_EQ(r.a.st->busy, 1);
        ASSERT_EQ(r.a.st->asked_conn, r.a.io.conn);
        ASSERT_TRUE(answered(&r));
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* The panel (and with it the app) goes while a reply hangs half way: the thread
 * leaves at once, not at a network timeout. */
int test_ai_panel_destroyed_while_a_reply_hangs(void)
{
    TEST_BEGIN();
    char url[96];
    HttpLoop *h = serve(HLS_CHAT_STALL, NULL, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    Wait w = { &r, h, 1, NULL };
    ASSERT_TRUE(ask(&r, "question of a"));
    ASSERT_TRUE(pump_until(streamed, &w));
    ASSERT_EQ(r.a.st->busy, 1);
    DestroyWindow(r.panel);
    ASSERT_EQ(ai_chat_join_streams(2000), 0);         /* what the app waits on exit */
    ASSERT_EQ(ai_stream_live_count(), 0);
    ASSERT_EQ(r.a.st->busy, 0);
    ASSERT_NULL(r.a.st->stream_content);
    ASSERT_TRUE(conv_has(&r.a.st->conv, "question of a"));
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    TEST_END();
}

/* New Chat while a reply streams: the old reply is not the new chat's first. */
int test_ai_panel_new_chat_while_a_reply_streams(void)
{
    TEST_BEGIN();
    char url[96];
    HttpLoop *h = serve(HLS_CHAT, NULL, url, sizeof url);
    ASSERT_NOT_NULL(h);
    Rig r;
    ASSERT_TRUE(rig_open(&r, url));
    ASSERT_TRUE(ask(&r, "old question"));
    ASSERT_EQ(ai_chat_join_streams(10000), 0);        /* posted, unread */
    press(&r, IDC_CHAT_NEWCHAT, 0);
    MSG m;
    while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessage(&m);
    ASSERT_EQ(data(&r)->conv.msg_count, 0);
    ASSERT_NULL(data(&r)->msg_list.head);
    ASSERT_EQ(r.a.st->busy, 0);
    ASSERT_EQ(rig_close(&r), 0);
    hl_stop(h);
    TEST_END();
}

/* ---- a card waits as a whole ---- */

/* A network share always asks, whatever Auto-approve covers; the two others run
 * by themselves. */
#define SHARE "ls //nas/share"
static const char *const k_mixed[3] = { "uptime", SHARE, "date" };

/* The model's reply: [EXEC] markers in its text, or run_command calls. */
static int write_reply(const char *path, int runcmd, const char *const *cmds, int n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fputs(runcmd ? "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                 : "data: {\"choices\":[{\"delta\":{\"content\":\"", f);
    for (int i = 0; i < n; i++) {
        if (runcmd)
            fprintf(f, "%s{\"index\":%d,\"id\":\"call_%d\",\"type\":\"function\",\"function\":"
                       "{\"name\":\"" RUNCMD_TOOL_NAME "\",\"arguments\":"
                       "\"{\\\"command\\\":\\\"%s\\\"}\"}}", i ? "," : "", i, i, cmds[i]);
        else
            fprintf(f, "%s[EXEC]%s[/EXEC]", i ? "\\n" : "", cmds[i]);
    }
    fprintf(f, "%s},\"finish_reason\":\"%s\"}]}\n\ndata: [DONE]\n\n",
            runcmd ? "]" : "\"", runcmd ? "tool_calls" : "stop");
    fclose(f);
    return 1;
}

/* Asks with Auto-approve on up to `level` and takes the reply with `cmds`. The
 * assistant is off from then on, so the request after the card ends at once. */
static int rig_reply(Rig *r, int runcmd, int level, const char *const *cmds, int n)
{
    const char *path = TEST_TMP("panel_card.sse");
    if (!write_reply(path, runcmd, cmds, n)) return 0;
    HlAudio body = { 0, 0, 0.0, path };
    char url[96];
    HttpLoop *h = serve(HLS_SSE, &body, url, sizeof url);
    if (!h) return 0;
    int ok = rig_open(r, url);
    if (ok) {
        ai_chat_set_runcmd_mode(r->panel, runcmd ? AI_RUNCMD_ON : AI_RUNCMD_OFF);
        CmdPolicy *p = &data(r)->approval_q.policy;
        cmd_policy_set_allowed(p, level);
        cmd_policy_set_auto(p, 1);
        Wait w = { r, h, 1, NULL };
        ok = ask(r, "how is it") && pump_until(a_idle, &w);
        ai_gate_set_enabled(0);
    }
    hl_stop(h);
    remove(path);
    return ok;
}

/* Row `i` of the reply's card, on the card or settled below it. */
static ChatMsgItem *card_row(const Rig *r, int i)
{
    for (ChatMsgItem *it = data(r)->msg_list.head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND && i-- == 0) return it;
    return NULL;
}

/* What the row's chip reads. */
static const char *chip(const Rig *r, int i)
{
    const ChatMsgItem *it = card_row(r, i);
    return it ? chat_cmd_label(it->u.cmd.approved, it->u.cmd.blocked, it->u.cmd.quoted,
                               it->u.cmd.run, NULL) : "no row";
}

/* The card is up and the panel's rows and its queue both say that all wait. */
static int all_wait(const Rig *r, int n)
{
    const CmdBatchSet *set = &r->a.st->batches;
    if (set->count != 1 || set->b[0]->q.count != n || set->b[0]->settled) return 0;
    for (int i = 0; i < n; i++) {
        const ChatMsgItem *it = card_row(r, i);
        if (set->b[0]->q.entries[i].status != APPROVE_PENDING) return 0;
        if (!it || it->u.cmd.settled || it->u.cmd.approved != -1 || it->u.cmd.blocked)
            return 0;
    }
    return data(r)->dispatch.active == 0;
}

/* The prompt comes back after each command, until the queue has ended. */
static void run_out(Rig *r)
{
    for (int i = 0; i < 5; i++) {
        tick(r);
        out(&r->a, "ok\r\ntom@web:~$ ");
    }
    ticks(r);
    (void)answered(r);
}

/* What the model was told of a command: a line of the [EXEC] follow-up, or the
 * note of a run_command result. */
static int told(const Rig *r, int runcmd, const char *outcome, const char *cmd)
{
    char line[160];
    if (runcmd) return noted(&data(r)->conv, outcome) > 0;
    snprintf(line, sizeof line, ". %s: %s", outcome, cmd);
    return conv_has(&data(r)->conv, line);
}

/* Auto-approve takes two rows of three. The card asks about all of them, types
 * nothing, and Run runs them in the order of the reply. */
int test_ai_panel_mixed_card_waits_then_runs_in_order(void)
{
    TEST_BEGIN();
    for (int runcmd = 0; runcmd <= 1; runcmd++) {
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_CRITICAL, k_mixed, 3));
        ASSERT_TRUE(all_wait(&r, 3));
        ticks(&r);
        ai_chat_maybe_start_next_batch(data(&r));     /* what the end of a reply does */
        ticks(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_TRUE(all_wait(&r, 3));

        r.a.st->auto_rounds = 2;
        press(&r, IDC_CMD_APPROVE_SEL, 0);
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "uptime\r" CLR SHARE "\r" CLR "date\r");
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(r.a.st->auto_rounds, 0);            /* the user pressed Run */
        for (int i = 0; i < 3; i++) {
            ASSERT_STR_EQ(chip(&r, i), "ran");
            ASSERT_TRUE(told(&r, runcmd, "ran", k_mixed[i]));
        }
        ASSERT_FALSE(told(&r, runcmd, "not run (never decided)", SHARE));
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* A row Auto-approve would have run is unticked like any other: it does not run,
 * and its chip and the model say so. */
int test_ai_panel_unticked_row_of_a_mixed_card_does_not_run(void)
{
    TEST_BEGIN();
    for (int runcmd = 0; runcmd <= 1; runcmd++) {
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_CRITICAL, k_mixed, 3));
        ASSERT_TRUE(all_wait(&r, 3));
        ASSERT_NOT_NULL(card_row(&r, 0));
        if (card_row(&r, 0)) card_row(&r, 0)->u.cmd.selected = 0;
        press(&r, IDC_CMD_APPROVE_SEL, 0);
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed, CLR SHARE "\r" CLR "date\r");
        ASSERT_STR_EQ(chip(&r, 0), "denied");
        ASSERT_STR_EQ(chip(&r, 1), "ran");
        ASSERT_STR_EQ(chip(&r, 2), "ran");
        ASSERT_TRUE(told(&r, runcmd, "not run (denied)", "uptime"));
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* Deny all, before and after one row was approved by itself. */
int test_ai_panel_deny_all_of_a_mixed_card_runs_nothing(void)
{
    TEST_BEGIN();
    for (int c = 0; c < 4; c++) {
        const int runcmd = c & 1, one_first = c >> 1;
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_CRITICAL, k_mixed, 3));
        if (one_first) {
            press(&r, IDC_CMD_APPROVE_BASE + 0, 0);
            ticks(&r);
            ASSERT_EQ(r.a.len, 0u);
        }
        press(&r, IDC_CMD_CANCEL_ALL, 0);
        run_out(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 0);
        for (int i = 0; i < 3; i++) ASSERT_STR_EQ(chip(&r, i), "denied");
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* No row waits and none is held: Auto-approve runs the card at once. */
int test_ai_panel_auto_approved_card_runs_at_once(void)
{
    TEST_BEGIN();
    static const char *const both[2] = { "uptime", "date" };
    for (int runcmd = 0; runcmd <= 1; runcmd++) {
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_READ, both, 2));
        ASSERT_EQ(data(&r)->dispatch.active, 1);
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed, CLR "uptime\r" CLR "date\r");
        ASSERT_STR_EQ(chip(&r, 0), "ran");
        ASSERT_STR_EQ(chip(&r, 1), "ran");
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* One command above the level: Auto-approve types nothing of the card. Then the
 * user runs the rest, denies all, or allows the level and runs all of it. */
int test_ai_panel_held_row_makes_the_card_wait(void)
{
    TEST_BEGIN();
    enum { RUN_THE_REST, DENY_ALL, RAISE_THEN_RUN, WAYS };
    static const char *const held[3] = { "uptime", "mv a b", "date" };
    for (int c = 0; c < 2 * WAYS; c++) {
        const int runcmd = c & 1, way = c >> 1;
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_READ, held, 3));
        ticks(&r);
        ai_chat_maybe_start_next_batch(data(&r));
        ticks(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 1);
        ASSERT_STR_EQ(chip(&r, 1), "held");
        ASSERT_NOT_NULL(card_row(&r, 0));
        ASSERT_NOT_NULL(card_row(&r, 2));
        if (card_row(&r, 0)) ASSERT_EQ(card_row(&r, 0)->u.cmd.approved, -1);
        if (card_row(&r, 2)) ASSERT_EQ(card_row(&r, 2)->u.cmd.approved, -1);

        if (way == RAISE_THEN_RUN) {
            press(&r, IDC_CHAT_POLICY_ALLOW_BASE + CMD_WRITE, 0);
            ticks(&r);
            ASSERT_EQ(r.a.len, 0u);                  /* the level alone runs nothing */
            ASSERT_TRUE(all_wait(&r, 3));
        }
        press(&r, way == DENY_ALL ? IDC_CMD_CANCEL_ALL : IDC_CMD_APPROVE_SEL, 0);
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed,
                      way == DENY_ALL ? "" :
                      way == RUN_THE_REST ? CLR "uptime\r" CLR "date\r"
                                          : CLR "uptime\r" CLR "mv a b\r" CLR "date\r");
        ASSERT_STR_EQ(chip(&r, 0), way == DENY_ALL ? "denied" : "ran");
        ASSERT_STR_EQ(chip(&r, 2), way == DENY_ALL ? "denied" : "ran");
        if (way == RUN_THE_REST) {
            ASSERT_STR_EQ(chip(&r, 1), "held");
            ASSERT_TRUE(told(&r, runcmd,
                             runcmd ? "not run (blocked by policy: above the command policy ceiling)"
                                    : "not run (above the command policy ceiling)", "mv a b"));
        }
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* One row approved by itself waits for the others. Whatever decides the last of
 * them starts it: a yes, a no, a level below it, or Run with nothing ticked. */
int test_ai_panel_approved_row_waits_for_the_last_decision(void)
{
    TEST_BEGIN();
    enum { APPROVE_LAST, DENY_LAST, LOWER_THE_LEVEL, RUN_NONE_TICKED, WAYS };
    static const char *const two[2] = { "uptime", SHARE };
    for (int c = 0; c < 2 * WAYS; c++) {
        const int runcmd = c & 1, way = c >> 1;
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_CRITICAL, two, 2));
        press(&r, IDC_CMD_APPROVE_BASE + 0, 0);
        ticks(&r);
        ai_chat_maybe_start_next_batch(data(&r));
        ticks(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_EQ(data(&r)->dispatch.active, 0);
        ASSERT_EQ(r.a.st->batches.count, 1);

        if (way == APPROVE_LAST) press(&r, IDC_CMD_APPROVE_BASE + 1, 0);
        if (way == DENY_LAST) press(&r, IDC_CMD_DENY_BASE + 1, 0);
        if (way == LOWER_THE_LEVEL) press(&r, IDC_CHAT_POLICY_ALLOW_BASE + CMD_READ, 0);
        if (way == RUN_NONE_TICKED) {
            ASSERT_NOT_NULL(card_row(&r, 1));
            if (card_row(&r, 1)) card_row(&r, 1)->u.cmd.selected = 0;
            press(&r, IDC_CMD_APPROVE_SEL, 0);
            ASSERT_EQ(row_shown(&r, "no commands selected"), 0);
        }
        ASSERT_EQ(data(&r)->dispatch.active, 1);
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed, way == APPROVE_LAST ? CLR "uptime\r" CLR SHARE "\r"
                                                     : CLR "uptime\r");
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_STR_EQ(chip(&r, 0), "ran");
        ASSERT_STR_EQ(chip(&r, 1), way == APPROVE_LAST ? "ran" :
                                   way == LOWER_THE_LEVEL ? "held" : "denied");
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* A level that holds every row of a card leaves the card up, and raising it
 * again gives the same card back. */
int test_ai_panel_lowered_level_leaves_an_undecided_card(void)
{
    TEST_BEGIN();
    static const char *const two[2] = { "mv a b", SHARE };
    Rig r;
    ASSERT_TRUE(rig_reply(&r, 0, CMD_WRITE, two, 2));
    ASSERT_TRUE(all_wait(&r, 2));
    press(&r, IDC_CHAT_POLICY_ALLOW_BASE + CMD_READ, 0);
    ticks(&r);
    ASSERT_EQ(r.a.st->batches.count, 1);
    ASSERT_STR_EQ(chip(&r, 0), "held");
    ASSERT_STR_EQ(chip(&r, 1), "held");
    press(&r, IDC_CHAT_POLICY_ALLOW_BASE + CMD_WRITE, 0);
    ticks(&r);
    ASSERT_EQ(r.a.len, 0u);                          /* Auto-approve releases nothing */
    ASSERT_TRUE(all_wait(&r, 2));
    ASSERT_EQ(rig_close(&r), 0);
    TEST_END();
}

/* The connection is replaced under a mixed card: nothing on it was approved for
 * the old one, so it stays and runs in the connection of its Run. A row approved
 * by itself in the old one ends the card. */
int test_ai_panel_mixed_card_outlives_its_connection(void)
{
    TEST_BEGIN();
    for (int c = 0; c < 4; c++) {
        const int runcmd = c & 1, one_first = c >> 1;
        Rig r;
        ASSERT_TRUE(rig_reply(&r, runcmd, CMD_CRITICAL, k_mixed, 3));
        if (one_first) press(&r, IDC_CMD_APPROVE_BASE + 0, 0);
        lose(&r);
        reconnect(&r);
        ticks(&r);
        ASSERT_EQ(r.a.len, 0u);
        ASSERT_EQ(r.a.st->batches.count, !one_first);
        if (!one_first) {
            ASSERT_TRUE(all_wait(&r, 3));
            press(&r, IDC_CMD_APPROVE_SEL, 0);
        }
        run_out(&r);
        ASSERT_STR_EQ(r.a.typed, one_first ? "" :
                      CLR "uptime\r" CLR SHARE "\r" CLR "date\r");
        ASSERT_EQ(r.a.st->batches.count, 0);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

/* ---- the Critical question up while its tab goes ---- */

static Rig *g_box_rig;
static int  g_box_close_tab;     /* 1: the tab closes, 0: another tab is shown, -1: neither */
static int  g_box_seen;

static void CALLBACK box_timer(HWND hwnd, UINT msg, UINT_PTR id, DWORD now)
{
    (void)hwnd; (void)msg; (void)now;
    HWND box = own_window("#32770", NULL);
    if (!box) return;
    KillTimer(NULL, id);
    g_box_seen++;
    if (g_box_close_tab == 1) close_shown_tab(g_box_rig, &g_box_rig->a);
    if (g_box_close_tab >= 0) show_tab(g_box_rig, &g_box_rig->b);
    PostMessage(box, WM_COMMAND, IDYES, 0);
}

/* Yes to "run everything unattended" answers for the tab that was asked about. */
int test_ai_panel_policy_answer_dies_with_its_tab(void)
{
    TEST_BEGIN();
    for (int c = -1; c <= 1; c++) {
        Rig r;
        ASSERT_TRUE(rig_open(&r, NULL));
        CmdPolicy p = cmd_policy_default();
        cmd_policy_set_allowed(&p, CMD_CRITICAL);
        cmd_policy_set_auto(&p, 0);
        data(&r)->approval_q.policy = p;
        r.b.st->policy = p;
        r.b.st->policy_seeded = 1;
        g_box_rig = &r;
        g_box_close_tab = c;
        g_box_seen = 0;
        SetTimer(NULL, 0, 30, box_timer);
        press(&r, IDC_CHAT_AUTOAPPROVE, 0);
        ASSERT_EQ(g_box_seen, 1);
        /* Only with the same tab still shown does the answer count. */
        ASSERT_EQ(cmd_policy_auto_on(data(&r)->approval_q.policy), c == -1);
        ASSERT_EQ(data(&r)->policy_confirm_open, 0);
        ASSERT_EQ(rig_close(&r), 0);
    }
    TEST_END();
}

#endif /* _WIN32 */
