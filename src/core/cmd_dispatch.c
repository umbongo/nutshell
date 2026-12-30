/* src/core/cmd_dispatch.c */
#include "cmd_dispatch.h"
#include "paste_filter.h"
#include <string.h>

#define STALL_ROW \
    "[the shell is waiting for more input (a \">\" or \">>\" prompt). " \
    "Finish the line in the terminal, or press Stop to cancel.]"
#define AMBIGUOUS_ROW \
    "[not sent yet: the input line isn't empty, or the " \
    "prompt ends with a space before its last " \
    "character. Waiting...]"
#define GIVE_UP_ROW \
    "[not sent: the input line isn't empty, or the " \
    "prompt ends with a space before its last " \
    "character]"

int cmd_dispatch_start(CmdDispatch *d, const CmdBatch *batch, int stream_busy,
                       const Terminal *term, const SessionIo *io,
                       unsigned long long now_ms)
{
    if (!d || d->active || stream_busy) return 0;
    if (!batch || cmd_batch_undecided(batch)) return 0;
    if (chat_approval_next_approved(&batch->q) < 0) return 0;

    const uint32_t now = (uint32_t)now_ms;
    memset(d, 0, sizeof(*d));
    d->active = 1;
    d->batch_id = batch->id;
    d->conn = io ? io->conn : 0;
    d->seq = term ? term->write_seq : 0;
    d->last_change_tick = now;
    d->last_idx = -1;
    d->start_tick = now;
    d->last_progress_tick = now;
    return 1;
}

void cmd_dispatch_stop(CmdDispatch *d)
{
    if (!d) return;
    d->active = 0;
    d->batch_id = 0;
    d->stall_reported = 0;
    d->ambiguous_since_tick = 0;
    d->ambiguous_reported = 0;
    dispatch_alt_stall_reset(&d->alt_stall);
}

/* Not ready to send: is there something to tell the user about the wait? */
static const char *wait_row(CmdDispatch *d, const ApprovalQueue *q,
                            const CmdDispatchEnv *env, int quiet, int output_arrived)
{
    const int continuation = term_at_continuation_prompt_ex(env->term,
                                                            env->fullscreen_typing);
    /* A command is ready to send but a full-screen program (tmux, vim...)
     * holds the alternate screen: after 3 s say why, once per wait
     * (dispatch_alt_stall.h). Leaving the alternate screen, a send,
     * a cancel or the batch ending resets the tracker. Not while the
     * continuation report below fires, and with the switch on not while an
     * echo is awaited (the dispatcher's own send is still landing). */
    const int blocked_on_alt = chat_approval_next_approved(q) >= 0 &&
                               env->term->alt_screen_active &&
                               !(env->fullscreen_typing && d->await_echo) &&
                               !continuation;
    const char *row = dispatch_alt_stall_step(&d->alt_stall, blocked_on_alt,
                                              env->fullscreen_typing,
                                              output_arrived, env->now_ms);
    /* A shell waiting for the rest of an unfinished line looks exactly
     * like a hang from here: no output, and no primary prompt to send
     * the next command to. Say so once per stall and keep waiting --
     * never a Ctrl+C of our own accord, because a command that prompts
     * with "> " itself (read -p, a REPL) is indistinguishable from an
     * unclosed quote and killing it would be worse. The check runs
     * whether or not a command has been sent, so a quote the user
     * opened by hand before the batch is reported too. */
    if (quiet && !d->await_echo && !d->stall_reported && continuation) {
        d->stall_reported = 1;
        row = STALL_ROW;
    }
    return row;
}

/* The no-prefix path (DISPATCH_LINE_CLEAR_NONE): may the command be written
 * straight onto the input line now? 1 when it may; 0 to wait, or to give up
 * (out->action). */
static int line_is_clear(CmdDispatch *d, const CmdDispatchEnv *env, CmdDispatchStep *out)
{
    const uint32_t now = (uint32_t)env->now_ms;

    /* A keystroke landed too recently to trust the cursor row (ConPTY echoes
     * asynchronously, so a character just typed but not yet echoed is
     * invisible to the row text below -- see dispatch_keystroke_too_recent()).
     * Delay silently: this is not "an ambiguous prompt" -- it resolves on its
     * own the moment the echo catches up (almost always well under a second),
     * so it must not post the status line below, nor start or advance the 5 s
     * cancel clock -- only a prompt row that is genuinely ambiguous does
     * either of those. last_input_tick (SessionIo.last_input_tick) counts only
     * a keystroke or paste written to *this* terminal's session -- not
     * AI-panel typing or mouse-wheel scrolling, neither of which can glue text
     * onto a dispatched command, so typing the AI's next question cannot stall
     * or cancel this batch. NULL when nothing tracks one for this session, in
     * which case there is nothing to guard against. */
    if (env->io->last_input_tick &&
        dispatch_keystroke_too_recent(
            (uint32_t)(now - (uint32_t)*env->io->last_input_tick)))
        return 0;

    /* The stricter, bare-prompt-only check: an ordinary prompt can
     * legitimately have a space right before its terminator (cmd's default
     * "$P $G" renders as "C:\x >"; a themed prompt like "[main] >"), so this
     * alone must not cancel the batch outright. */
    if (term_at_unambiguous_prompt_ex(env->term, env->fullscreen_typing)) {
        /* Clear -- reset the wait so a later, unrelated ambiguity
         * (a different command, later in the batch) gets its own
         * timeout window and its own status line. */
        d->ambiguous_since_tick = 0;
        d->ambiguous_reported = 0;
        return 1;
    }

    /* Not something waiting out can necessarily fix -- unlike a continuation
     * prompt, finishing the command does not make an oddly-shaped prompt stop
     * looking ambiguous -- but a single failed check must not cancel outright
     * either: report once and keep waiting, the same pattern as the
     * continuation-prompt stall above, and cancel only once the condition has
     * persisted past DISPATCH_AMBIGUOUS_PROMPT_TIMEOUT_MS (see
     * dispatch_line_clear.h for why that bound exists and how it was chosen).
     * The timer and the report-once flag are cleared only when this check
     * passes, or the batch starts or stops -- never merely because output
     * arrived -- so a command that keeps refreshing a prompt-shaped line (a
     * progress bar's "... 50 %") cannot re-arm this every burst without ever
     * timing out. */
    if (d->ambiguous_since_tick == 0) d->ambiguous_since_tick = now;
    if (dispatch_ambiguous_prompt_timed_out((uint32_t)(now - d->ambiguous_since_tick))) {
        out->action = CMD_DISPATCH_GIVE_UP;
        out->status = GIVE_UP_ROW;
        return 0;
    }
    if (!d->ambiguous_reported) {
        d->ambiguous_reported = 1;
        out->status = AMBIGUOUS_ROW;
    }
    return 0;
}

void cmd_dispatch_step(CmdDispatch *d, CmdBatch *batch, const CmdDispatchEnv *env,
                       CmdDispatchStep *out)
{
    memset(out, 0, sizeof(*out));
    out->action = CMD_DISPATCH_WAIT;
    out->completed = -1;
    out->idx = -1;
    if (!d || !d->active) return;

    /* No number is no connection we know: refused like another one. */
    if (!env->term || !env->io || !env->io->conn || env->io->conn != d->conn) {
        out->action = CMD_DISPATCH_SESSION_ENDED;
        return;
    }
    if (!batch) {
        out->action = CMD_DISPATCH_BATCH_GONE;
        return;
    }
    if (cmd_batch_lapsed(batch, d->conn)) {
        out->action = CMD_DISPATCH_SESSION_ENDED;
        return;
    }
    ApprovalQueue *q = &batch->q;
    const uint32_t now = (uint32_t)env->now_ms;

    /* "Changed since the last send" and "quiet" both come from write_seq, so
     * the prompt that was on screen before a command ran can never be mistaken
     * for the next prompt. */
    int output_arrived = 0;
    if (env->term->write_seq != d->seq) {
        output_arrived = 1;
        d->seq = env->term->write_seq;
        d->last_change_tick = now;
        d->await_echo = 0;
        /* Output means the stall (if there was one) is over: the next one
         * gets its own row. The ambiguous-prompt wait is deliberately not
         * reset here (see line_is_clear()). */
        d->stall_reported = 0;
    }

    const int quiet = (uint32_t)(now - d->last_change_tick) >= CMD_DISPATCH_QUIET_MS;
    if (d->await_echo || !quiet ||
        !term_at_prompt_ex(env->term, env->fullscreen_typing)) {
        out->status = wait_row(d, q, env, quiet, output_arrived);
        return;
    }
    dispatch_alt_stall_reset(&d->alt_stall);   /* the wait (if any) is over */

    const int idx = chat_approval_next_approved(q);
    if (d->last_idx >= 0) {
        /* Reported now, not only with the next send: the checks below can hold
         * that back for several ticks, and the finished command's card must
         * not read "running" for that whole wait. */
        chat_approval_set_completed(q, d->last_idx);
        out->completed = d->last_idx;
    }
    if (idx < 0) {
        out->action = CMD_DISPATCH_SETTLED;
        return;
    }

    /* Decided once per step and handed to the write, so the prefix written can
     * never disagree with the check that made it safe to send.
     * term_cursor_row_is_windows_prompt() overrides the session's own kind and
     * shell name whenever the live cursor row looks like a PowerShell or cmd
     * prompt: an SSH session to a Windows host, or a pwsh/cmd started as a
     * nested shell inside a local Git bash/MSYS2 session
     * (dispatch_line_clear.h). */
    out->line_clear = dispatch_line_clear_mode(
        env->io->kind, env->shell_name, term_cursor_row_is_windows_prompt(env->term));

    /* A shell that gets no clear-line prefix (PowerShell, cmd, custom, or one
     * not yet resolved) needs more than term_at_prompt()'s loose check -- the
     * cursor row simply ends in a prompt character: "PS C:\Users\thoma> ls -la
     * >" also ends in '>' (a redirection operator mid-command) and would have
     * the AI's command appended to a line the user is still typing. A readline
     * shell gets the Ctrl+E Ctrl+U prefix whatever is on the line, so the loose
     * check already covers it. Only here, after the previous entry is marked
     * completed, so a fully-sent batch settling above is never at risk of it. */
    if (out->line_clear == DISPATCH_LINE_CLEAR_NONE && !line_is_clear(d, env, out))
        return;

    /* Commands already sent plus everything still approved right now (idx
     * included), so the label tracks correctly even when more commands get
     * approved after the run started. */
    out->total = d->sent_count;
    for (int i = 0; i < q->count; i++)
        if (q->entries[i].status == APPROVE_APPROVED) out->total++;

    chat_approval_set_executing(q, idx);
    out->idx = idx;
    out->action = CMD_DISPATCH_SEND;
}

void cmd_dispatch_not_sent(CmdBatch *batch, int idx)
{
    if (!batch || idx < 0 || idx >= batch->q.count) return;
    if (batch->q.entries[idx].status == APPROVE_EXECUTING)
        batch->q.entries[idx].status = APPROVE_APPROVED;
}

void cmd_dispatch_sent(CmdDispatch *d, int idx, unsigned long long now_ms)
{
    if (!d) return;
    d->last_idx = idx;
    d->sent_count++;
    d->await_echo = 1;
    d->last_progress_tick = (uint32_t)now_ms;
}

CmdSendCheck cmd_dispatch_send_check(const SessionIo *io, const char *cmd)
{
    if (!io || !io->write || (io->dead && io->dead(io->ctx))) return CMD_SEND_NO_SESSION;
    if (text_has_unsafe_command_char(cmd)) return CMD_SEND_UNSAFE;
    return CMD_SEND_OK;
}

CmdSendCheck cmd_dispatch_write(const SessionIo *io, const char *cmd, DispatchLineClearMode mode)
{
    /* CR = the Enter key, same as WM_CHAR. */
    if ((mode != DISPATCH_LINE_CLEAR_READLINE || io->write(io->ctx, "\x05\x15", 2) >= 0) &&
        io->write(io->ctx, cmd, strlen(cmd)) >= 0 &&
        io->write(io->ctx, "\r", 1) >= 0)
        return CMD_SEND_OK;
    /* The prefix may have been taken by the very write that lost the link. */
    return (io->dead && io->dead(io->ctx)) ? CMD_SEND_NO_SESSION : CMD_SEND_REFUSED;
}

void cmd_dispatch_drop_unfinished_line(const SessionIo *io, const Terminal *term,
                                       int fullscreen_typing)
{
    if (io && io->write && term &&
        term_at_continuation_prompt_ex(term, fullscreen_typing))
        (void)io->write(io->ctx, "\x03", 1);
}
