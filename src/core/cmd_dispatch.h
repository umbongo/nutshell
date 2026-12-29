/* src/core/cmd_dispatch.h */
#ifndef NUTSHELL_CMD_DISPATCH_H
#define NUTSHELL_CMD_DISPATCH_H

#include <stdint.h>
#include "cmd_batch.h"
#include "dispatch_alt_stall.h"
#include "dispatch_line_clear.h"
#include "session_io.h"
#include "term.h"

/*
 * cmd_dispatch -- when the assistant's next approved command is typed.
 *
 * One batch runs at a time, one command at a time: a command is typed only
 * while the terminal sits quietly at a shell prompt, and it counts as finished
 * when the terminal has changed since it was typed and is quiet at a prompt
 * again. The panel (src/ui/ai_chat_dispatch.c) calls cmd_dispatch_step() on its
 * timer and does what the step says: draws the rows, writes the command, ends
 * the batch. Everything that cancels a batch (Stop, a tab switch, the tab or
 * the panel closing, New Chat, Retry) goes through the panel's one cancel,
 * which calls cmd_dispatch_stop(): a stopped dispatcher decides nothing.
 *
 * A command goes to the connection it was approved for (SessionIo.conn) or
 * nowhere: the step compares the numbers each time, so it needs nobody to tell
 * it that a transport ended or was replaced.
 *
 * Pure: no window, no thread, and the clock is the caller's (GetTickCount64),
 * so it is tested natively (tests/test_cmd_dispatch.c).
 */

/* The terminal must have been quiet this long at a prompt. */
#define CMD_DISPATCH_QUIET_MS 400

/* The panel's state. Zeroed is "not running". Ticks are the low 32 bits of the
 * caller's clock, so they wrap as GetTickCount() does. */
typedef struct {
    int active;                    /* 1 while a batch is being run */
    int batch_id;                  /* its CmdBatch id, or 0. Ids repeat between two
                                    * sessions' sets: it means nothing once the
                                    * displayed session has changed */
    unsigned long seq;             /* the last Terminal.write_seq seen */
    uint32_t conn;                 /* the connection the run started in, 0: none; kept
                                    * when it stops, for the request that follows */
    int await_echo;                /* 1 until the terminal changes after a send */
    uint32_t last_change_tick;     /* when seq last changed */
    int last_idx;                  /* queue index of the command sent last, or -1 */
    int sent_count;                /* commands sent so far in this run */
    int stall_reported;            /* 1 once the "waiting for more input" row is out
                                    * for this stall; cleared by any output */
    uint32_t ambiguous_since_tick; /* when the next command first found the input
                                    * line ambiguous, or 0. Unlike the stall above
                                    * this wait is bounded: see
                                    * dispatch_ambiguous_prompt_timed_out() */
    int ambiguous_reported;        /* 1 once that wait's row is out */
    DispatchAltStall alt_stall;    /* the "full-screen program is open" row */
    /* For the debug log only: when the run started, when it last sent a
     * command, and when a stalled run was last logged. */
    uint32_t start_tick;
    uint32_t last_progress_tick;
    uint32_t last_diag_log_tick;
} CmdDispatch;

/* What the step reads of the displayed session. term or io NULL: it has ended. */
typedef struct {
    const Terminal  *term;
    const SessionIo *io;
    const char      *shell_name;   /* a local session's resolved shell, or NULL */
    int fullscreen_typing;         /* the "type inside full-screen programs" setting */
    unsigned long long now_ms;
} CmdDispatchEnv;

typedef enum {
    CMD_DISPATCH_WAIT,          /* nothing to do this tick (or not running) */
    CMD_DISPATCH_SEND,          /* type entry `idx`, which is now EXECUTING */
    CMD_DISPATCH_SETTLED,       /* nothing is left to send and the last command is done */
    CMD_DISPATCH_GIVE_UP,       /* the input line stayed ambiguous too long: cancel */
    CMD_DISPATCH_SESSION_ENDED, /* no terminal or transport any more, or another
                                 * connection than the batch was approved for: cancel */
    CMD_DISPATCH_BATCH_GONE     /* the batch is no longer in the session's set: stop */
} CmdDispatchAction;

typedef struct {
    CmdDispatchAction action;
    int completed;                 /* the entry this step saw finish (now COMPLETED), or -1 */
    int idx;                       /* SEND: the entry to type */
    DispatchLineClearMode line_clear;   /* SEND: what to write before it */
    int total;                     /* SEND: commands sent and still approved, idx included */
    const char *status;            /* a row for the chat, or NULL; GIVE_UP's is the cancel's */
} CmdDispatchStep;

/* Start running `batch`. Refused (0, nothing changed) while a batch runs, while
 * the session's stream is busy, for a NULL batch, for one with nothing approved
 * and for one whose card still waits for the user (cmd_batch_undecided()).
 * Sends nothing itself. `term` and `io` may be NULL: the first step then ends
 * the run. */
int cmd_dispatch_start(CmdDispatch *d, const CmdBatch *batch, int stream_busy,
                       const Terminal *term, const SessionIo *io,
                       unsigned long long now_ms);

/* The batch is over, however it ended. */
void cmd_dispatch_stop(CmdDispatch *d);

/* One timer tick: decide, and move the queue's entries along (EXECUTING to
 * COMPLETED, APPROVED to EXECUTING). At most one command a step. After SEND the
 * caller writes the command (cmd_dispatch_write) and calls cmd_dispatch_sent(),
 * or, when the write was refused, cmd_dispatch_not_sent() and ends the batch.
 * After any other end it calls cmd_dispatch_stop(). `batch` is the running batch
 * looked up in the displayed session's set, or NULL when it is not there. */
void cmd_dispatch_step(CmdDispatch *d, CmdBatch *batch, const CmdDispatchEnv *env,
                       CmdDispatchStep *out);

/* Entry `idx` was typed: nothing more is sent until the terminal changes. */
void cmd_dispatch_sent(CmdDispatch *d, int idx, unsigned long long now_ms);

/* Entry `idx` could not be written: it is APPROVED again, so its card and the
 * model read "not run" when the batch is ended. */
void cmd_dispatch_not_sent(CmdBatch *batch, int idx);

typedef enum {
    CMD_SEND_OK,
    CMD_SEND_NO_SESSION,   /* no transport, or one that is dead */
    CMD_SEND_UNSAFE,       /* a control or bidirectional character in the command */
    CMD_SEND_REFUSED       /* the transport lives and did not take it (its queue is full) */
} CmdSendCheck;

/* May `cmd` be typed at all? The last check before the bytes leave: the reply's
 * parser and the approval queue have refused such a command already. */
CmdSendCheck cmd_dispatch_send_check(const SessionIo *io, const char *cmd);

/* Type `cmd`: the clear-line prefix if the mode says so, the command, Enter.
 * Stops at the first refused write, so a command the transport did not take is
 * never followed by a bare Enter. OK when all of it was taken; else NO_SESSION
 * when the link turned out to be lost, REFUSED when it is still there. */
CmdSendCheck cmd_dispatch_write(const SessionIo *io, const char *cmd, DispatchLineClearMode mode);

/* A batch the user saw end (Stop, the session ending): when the shell holds an
 * unfinished line, send Ctrl+C so that what the user types next is not swallowed
 * by it. At a primary prompt, or with no session, nothing is sent. */
void cmd_dispatch_drop_unfinished_line(const SessionIo *io, const Terminal *term,
                                       int fullscreen_typing);

#endif /* NUTSHELL_CMD_DISPATCH_H */
