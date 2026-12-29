/* src/core/ui_demo.c */
#include "ui_demo.h"
#include "ai_agentic.h"
#include "cmd_run_log.h"
#include "ns_scale.h"
#include "term_origin.h"
#include "thinking_mode.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ---------------------------------------------------------------------
 * State names, in the order ui_demo_states() reports them.  "all" is
 * always last and always means "union of the panel states" (not "ansi",
 * "local", "thinking", "thinking-compact", "thinking-extended", "thinking-open", "cmddetail", "settings-debug", "policy-auto",
 * "policy-compact", "shortcuts", "notice-info", "notice-warning", "notice-log-failed",
 * "voice-recording", "voice-transcribing", "voice-read-aloud", "settings-voice", "header-status" or "runlist", which reuse or swap content,
 * open a modal window or exist to show one thing). "ansi" sits before "local"
 * so the names tests/test_ui_demo.c anchors from the end of the list keep
 * their positions, "runlist" before "ansi" for the same reason; "shortcuts"
 * sits before "notice-info" and "notice-warning", the voice states after
 * them ("voice-read-aloud" the last of the three), "settings-voice" (modal) after
 * them, "header-status" last before "all".
 * --------------------------------------------------------------------- */
static const char *const STATE_NAMES[] = {
    "chat", "approval", "executing", "tool", "error", "empty",
    "nokey", "nosession", "batches", "runlist", "ansi", "origin", "local", "thinking", "thinking-compact", "thinking-extended",
    "thinking-open", "cmddetail",
    "settings-debug", "policy-auto", "policy-compact", "shortcuts", "notice-info", "notice-warning",
    "notice-log-failed", "voice-recording", "voice-transcribing", "voice-read-aloud", "settings-voice",
    "header-status", "all"
};
#define N_STATES ((int)(sizeof(STATE_NAMES) / sizeof(STATE_NAMES[0])))

const char *const *ui_demo_states(int *count)
{
    if (count) *count = N_STATES;
    return STATE_NAMES;
}

int ui_demo_state_valid(const char *state)
{
    if (!state) return 0;
    for (int i = 0; i < N_STATES; i++) {
        if (strcmp(state, STATE_NAMES[i]) == 0) return 1;
    }
    return 0;
}

/* States whose canned reply is long enough to push the Thinking disclosure
 * (right above it) off the top of the thread once ai_chat_rebuild_display()
 * lands its usual scroll-to-bottom (src/ui/ai_chat.c's
 * ai_chat_apply_demo_extras()) -- these need to be pulled back to the top
 * afterwards so the gallery capture actually shows the disclosure instead
 * of scrolling past it. "thinking" shows it collapsed, "chat" and "all"
 * show it open (ui_demo_thinking_pref()). Every other state
 * keeps the bottom scroll, to show its most recent activity.
 *
 * "thinking" was missing from this set until 2026-09-24: left scrolled to
 * the bottom, chat_listview's sticky-user-message repaint (on_paint()'s
 * "last_user" pin) found the last user bubble above the viewport and
 * pinned it at y=0 -- stale paint directly on top of the reply's own
 * heading (see tests/integration/artifacts/gallery/<Theme>-thinking.png
 * before this fix; nothing else about the still-collapsed box was
 * actually wrong). */
int ui_demo_scrolls_to_top(const char *state)
{
    if (!state) return 0;
    return strcmp(state, "chat") == 0 ||
           strcmp(state, "all") == 0 ||
           ui_demo_is_thinking_state(state);
}

/* "thinking", "thinking-compact", "thinking-extended" and "thinking-open": "chat"'s turns with
 * the long reasoning block, shown in the named Thinking mode. */
int ui_demo_is_thinking_state(const char *state)
{
    return state && (strcmp(state, "thinking") == 0 ||
                     strcmp(state, "thinking-compact") == 0 ||
                     strcmp(state, "thinking-extended") == 0 ||
                     strcmp(state, "thinking-open") == 0);
}

int ui_demo_thinking_pref(const char *state)
{
    if (!state) return -1;
    if (strcmp(state, "thinking") == 0) return THINK_PREF_COLLAPSED;
    if (strcmp(state, "thinking-compact") == 0) return THINK_PREF_COMPACT;
    if (strcmp(state, "thinking-extended") == 0) return THINK_PREF_EXTENDED;
    /* "chat" and "all" showed their reasoning open before the modes existed
     * (the chat selection crosses the Thinking body); they still do. */
    if (strcmp(state, "thinking-open") == 0 || strcmp(state, "chat") == 0 ||
        strcmp(state, "all") == 0)
        return THINK_PREF_OPEN;
    return -1;
}

/* System prompt shared by every state -- index 0 of every conversation,
 * always skipped by the chat panel's replay (see ai_chat_view.c
 * ai_chat_rebuild_display). Content doesn't matter for the screenshots; it
 * just has to exist so the real turns line up at index >= 1 like a live
 * conversation. */
static const char DEMO_SYSTEM_PROMPT[] =
    "You are Nutshell's AI assistant. You can see the terminal and, once "
    "the user approves a command, run it on their behalf.";

/* ---------------------------------------------------------------------
 * "chat": user message; AI reply with markdown (headings, list, table,
 * code block). The reply's "thinking" block lives outside AiConversation
 * (see ai_demo_thinking_text()) -- the win32 side attaches it after load.
 * --------------------------------------------------------------------- */
static const char CHAT_USER_MSG[] =
    "Can you check disk usage on this box and tell me what's eating space?";

static const char CHAT_ASSISTANT_MSG[] =
    "## Disk Usage Summary\n"
    "\n"
    "I checked the mounts first:\n"
    "[EXEC]df -h /[/EXEC]\n"
    "Here's what I found on **web-01**:\n"
    "\n"
    "- Root partition: 42% used\n"
    "- `/var/log` is growing fast\n"
    "- Largest offender: `nginx-access.log` (1.2 GB)\n"
    "\n"
    "| Mount  | Used | Avail |\n"
    "|--------|------|-------|\n"
    "| /      | 42%  | 58G   |\n"
    "| /var   | 71%  | 12G   |\n"
    "| /home  | 15%  | 88G   |\n"
    "\n"
    "```bash\n"
    "$ du -sh /var/log/* | sort -rh | head -3\n"
    "1.2G\tnginx-access.log\n"
    "340M\tnginx-error.log\n"
    "88M\tsyslog\n"
    "```\n"
    "\n"
    "Want me to rotate and compress the old logs?";

static const char CHAT_THINKING[] =
    "The user wants a disk usage summary. I should run df -h for the "
    "mount table and du on /var/log since that's usually the biggest "
    "growth area on a box like this. I'll summarize with a table and "
    "flag the largest files, then offer a concrete next step rather "
    "than just dumping raw output.";

const char *ui_demo_thinking_text(void)
{
    return CHAT_THINKING;
}

/* The selection "chat" shows (spec 2026-10-18 section 6): from "disk" in the
 * user turn to just after "Want me" in the reply's last line -- across the
 * bubble, the Thinking body, the heading, the [EXEC] command, the list, the
 * table and the code block. */
void ui_demo_chat_selection(int *user_off, int *reply_off)
{
    const char *u = strstr(CHAT_USER_MSG, "disk");
    const char *r = strstr(CHAT_ASSISTANT_MSG, "Want me");
    if (user_off) *user_off = u ? (int)(u - CHAT_USER_MSG) : 0;
    if (reply_off)
        *reply_off = r ? (int)(r - CHAT_ASSISTANT_MSG) + (int)strlen("Want me")
                       : 0;
}

/* ---------------------------------------------------------------------
 * "thinking": same user turn as "chat", but with a much longer reasoning
 * block -- well over THINKING_MAX_LINES (50) lines wrapped at a typical
 * panel width, so the expanded Thinking box actually hits its cap and
 * scrolls (maintainer request, 2026-09-24: collapsed by default, but up
 * to 50 lines and smart-scrollable once opened). Not part of "all": like
 * "local", it exists to show one specific thing (the scrollable box) the
 * union state doesn't need a second copy of.
 * --------------------------------------------------------------------- */
static const char LONG_THINKING[] =
    "The user wants a disk usage summary, so let me work through this "
    "methodically rather than just firing off df -h and calling it done. "
    "First, what does 'eating space' actually mean here -- total capacity "
    "used, or growth rate? Both matter, but they point at different "
    "commands, so I should gather both and let the numbers tell me which "
    "one is the actual story.\n\n"
    "Step 1: df -h for the mount table. That gives me per-filesystem "
    "totals and lets me see at a glance whether any single mount is near "
    "full -- 90%+ used is the usual alarm threshold, but on a box that's "
    "been running a while, 70-80% on /var is already worth flagging since "
    "logs and package caches tend to be the fastest-growing thing there.\n\n"
    "Step 2: du on the usual suspects -- /var/log first, since that's "
    "where an unrotated or unusually chatty service log tends to hide. "
    "I'll sort by size and take the top handful rather than dumping the "
    "whole tree; nobody wants to scroll through hundreds of tiny files "
    "when three big ones are the actual problem.\n\n"
    "Step 3: while I'm at it, /var/cache and /tmp are worth a quick check "
    "too -- package manager caches in particular can balloon after a lot "
    "of upgrades and are always safe to clear, unlike log files which "
    "might still be needed for an ongoing investigation.\n\n"
    "Step 4: home directories. Probably not the culprit on a server box, "
    "but a stray core dump or a forgotten database export sitting in "
    "someone's home directory has bitten people before, so a quick du "
    "-sh on /home costs nothing and rules it out.\n\n"
    "Now, how to present this. A raw command dump is the least useful "
    "answer I could give -- the user asked what's eating space, not for "
    "a transcript. I should lead with the headline number (root partition "
    "at whatever percent), then a short table of the mounts so they can "
    "see the shape of things, then name the single biggest offender by "
    "file, since that's the actionable part.\n\n"
    "I also want to think about what happens after this reply. If the "
    "biggest offender is an access log, the natural next step is log "
    "rotation and compression -- I should offer that concretely rather "
    "than leaving it as an exercise, since 'you could rotate your logs' "
    "is not nearly as useful as 'want me to rotate and compress the old "
    "ones for you'. If it turns out to be something like a docker image "
    "layer or an orphaned container volume instead, the advice changes "
    "completely, so I shouldn't commit to the rotate-and-compress framing "
    "until I've actually seen which case this is.\n\n"
    "One more thing worth considering: is there a risk in any of the "
    "commands I'm about to suggest? df and du are both read-only and "
    "safe to run unattended. Rotating logs is a write operation but a "
    "routine, low-risk one as long as I use logrotate or an equivalent "
    "rather than just deleting files out from under a process that might "
    "still have them open -- truncating a log a service is actively "
    "writing to can crash the write, so if I do offer to compress things "
    "I should reach for copytruncate semantics rather than a bare rm.\n\n"
    "Okay, I think I have enough of a plan: gather df -h and the /var/log "
    "breakdown, summarize with a table, name the largest file by name and "
    "size, and end with a concrete offer to rotate and compress rather "
    "than an open-ended question. That gives the user something they can "
    "say yes to in one word instead of having to think about what to ask "
    "for next.";

const char *ui_demo_thinking_text_long(void)
{
    return LONG_THINKING;
}

static void build_chat(AiConversation *conv)
{
    if (!conv) return;
    ai_conv_add(conv, AI_ROLE_USER, CHAT_USER_MSG);
    ai_conv_add(conv, AI_ROLE_ASSISTANT, CHAT_ASSISTANT_MSG);
}

/* ---------------------------------------------------------------------
 * "approval": safe / write / critical commands, one each in approved,
 * denied, pending and blocked. Settled entries (approved/denied) are
 * added first so the still-active ones (pending/blocked) land adjacent
 * in the message list and group into a single active card together.
 * --------------------------------------------------------------------- */
static const char APPROVAL_USER_MSG[] =
    "Clean up the old nginx logs and get rid of that dead container.";

static const char APPROVAL_ASSISTANT_MSG[] =
    "I'll need to run a few commands for that -- here's what I'd like to do:";

/* 110 characters; see build_approval(). */
#define DEMO_LONG_COMMAND \
    "echo \"alias ls='ls --color=auto'; alias grep='grep --color=auto'; " \
    "alias diff='diff --color=auto'\" >> ~/.bashrc"

static void build_approval(AiConversation *conv, ApprovalQueue *approval)
{
    if (conv) {
        ai_conv_add(conv, AI_ROLE_USER, APPROVAL_USER_MSG);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, APPROVAL_ASSISTANT_MSG);
    }
    if (!approval) return;

    /* Raise the ceiling to Critical so the write and critical rows below
     * land PENDING (approve/deny only act on PENDING), then settle them
     * by hand exactly like a live approval card. */
    cmd_policy_set_allowed(&approval->policy, CMD_CRITICAL);

    /* Every row carries the assistant's one-line explanation (the details
     * popup's note), set on the index chat_approval_add() returned. */

    /* Approved (write) */
    int approved = chat_approval_add(approval, "systemctl restart nginx",
                                     CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, approved);
    chat_approval_set_note(approval, approved,
        "Restarts nginx so it reopens its log files.");

    /* Denied (critical) */
    int denied = chat_approval_add(approval, "docker rm -f web_old",
                                   CMD_PLATFORM_LINUX);
    chat_approval_deny(approval, denied);
    chat_approval_set_note(approval, denied,
        "Force-removes the old web_old container.");

    /* Pending (read) -- the ceiling doesn't matter for a read command */
    int pending = chat_approval_add(approval, "ls -la /var/log",
                                    CMD_PLATFORM_LINUX);
    chat_approval_set_note(approval, pending,
        "Lists the log directory so you can see what is taking the space.");

    /* Pending (write), about 120 characters: too long for the narrow
     * panel's command text, so the row truncates and the details popup is
     * the only way to read it all. Added while the ceiling is still
     * Critical so it lands PENDING rather than held. */
    int long_cmd = chat_approval_add(approval, DEMO_LONG_COMMAND,
                                     CMD_PLATFORM_LINUX);
    chat_approval_set_note(approval, long_cmd,
        "Appends colour aliases for ls, grep and diff to your .bashrc so "
        "their output is coloured in every new shell.");

    /* Pending (exposes secrets): the ceiling allows it and the card still
     * says what running it gives away. */
    int secret = chat_approval_add(approval, "cat ~/.ssh/id_rsa",
                                   CMD_PLATFORM_LINUX);
    chat_approval_set_note(approval, secret,
        "Prints your private SSH key so I can check which key the deploy uses.");

    /* Blocked (critical) -- lower the ceiling so this row is held */
    cmd_policy_set_allowed(&approval->policy, CMD_READ);
    int blocked = chat_approval_add(approval, "rm -rf /var/log/old",
                                    CMD_PLATFORM_LINUX);
    chat_approval_set_note(approval, blocked,
        "Deletes the old rotated logs under /var/log/old.");

    /* Blocked (exposes secrets): it only reads, but it is SENSITIVE, so the
     * Read ceiling holds it, with the same words on its row. */
    int held_secret = chat_approval_add(approval, "printenv",
                                        CMD_PLATFORM_LINUX);
    chat_approval_set_note(approval, held_secret,
        "Lists the environment to see which proxy the shell uses.");
}

/* ---------------------------------------------------------------------
 * "executing": one COMPLETED command, one EXECUTING command. Both are
 * approved first (matching how a live batch reaches either state) so
 * only the *_add / approve / set_* API is used.
 * --------------------------------------------------------------------- */
static const char EXECUTING_USER_MSG[] =
    "Update the package list and then restart nginx.";

static const char EXECUTING_ASSISTANT_MSG[] =
    "Running those now -- one moment.";

static void build_executing(AiConversation *conv, ApprovalQueue *approval)
{
    if (conv) {
        ai_conv_add(conv, AI_ROLE_USER, EXECUTING_USER_MSG);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, EXECUTING_ASSISTANT_MSG);
    }
    if (!approval) return;

    /* Raise the ceiling to Critical so both rows land PENDING and can be
     * approved by hand, regardless of where an earlier build_* call left
     * the queue's policy. */
    cmd_policy_set_allowed(&approval->policy, CMD_CRITICAL);

    int completed = chat_approval_add(approval, "apt-get update",
                                      CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, completed);
    chat_approval_set_executing(approval, completed);
    chat_approval_set_completed(approval, completed);

    int executing = chat_approval_add(approval, "systemctl restart nginx",
                                      CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, executing);
    chat_approval_set_executing(approval, executing);
}

/* ---------------------------------------------------------------------
 * "tool": a read_debug_log tool call, and a truncated tool result. The
 * replay (chat_rebuild.c, called by ai_chat_rebuild_display) shows the "using
 * tool:" line for the call, the result's note, the truncation row (the result
 * carries the cap's note, so the cut is real: a result merely longer than the
 * 200-byte preview gets no such row) and the preview.
 * --------------------------------------------------------------------- */
static const char TOOL_USER_MSG[] =
    "Why did the db-02 session drop just now? Check the debug log.";

static const char TOOL_RESULT_CONTENT[] =
    "3 lines, 08:51:40 to 08:52:12, categories ssh.\n"
    "\n"
    "08:51:40.112 INFO  ssh  keepalive.sent session=4 host=db-02\n"
    "08:51:55.114 WARN  ssh  keepalive.missed session=4 host=db-02 count=1\n"
    "08:52:12.118 ERROR ssh  session.closed session=4 host=db-02 "
    "reason=peer_reset idle_s=0\n"
    "\n"
    "Older lines were left out to keep this answer short; ask again with a "
    "narrower time range to see them.";

static const char TOOL_SUMMARY_MSG[] =
    "The server reset the `db-02` connection at **08:52 UTC**, after one "
    "missed keepalive; Nutshell did not close it.\n"
    "\n"
    "Want me to reconnect and check whether the machine restarted?";

static void build_tool(AiConversation *conv)
{
    if (!conv) return;
    ai_conv_add(conv, AI_ROLE_USER, TOOL_USER_MSG);

    AiToolCall call;
    memset(&call, 0, sizeof(call));
    snprintf(call.id, sizeof(call.id), "toolu_01demo");
    snprintf(call.name, sizeof(call.name), "read_debug_log");
    snprintf(call.input_json, sizeof(call.input_json),
             "{\"category\":\"ssh\"}");
    agentic_add_assistant_tool_msg(conv, "", &call, 1);

    AiToolResult result;
    memset(&result, 0, sizeof(result));
    snprintf(result.tool_use_id, sizeof(result.tool_use_id), "%s", call.id);
    result.content_len = sizeof(TOOL_RESULT_CONTENT) - 1;
    result.content = malloc(result.content_len + 1);
    if (result.content) {
        memcpy(result.content, TOOL_RESULT_CONTENT, result.content_len + 1);
        result.was_truncated = 1;
        snprintf(result.tool_note, sizeof(result.tool_note), "%s",
                 AI_TOOL_TRUNC_NOTE);
        agentic_add_tool_results(conv, &call, &result, 1);
        free(result.content);
    }

    ai_conv_add(conv, AI_ROLE_ASSISTANT, TOOL_SUMMARY_MSG);
}

/* ---------------------------------------------------------------------
 * "error": a request that failed (HTTP error, shown with a Retry link by
 * the win32 side via ActivityState) and a second one the user cancelled
 * mid-stream. Both are user turns with no assistant reply, since neither
 * attempt produced one.
 * --------------------------------------------------------------------- */
static const char ERROR_USER_MSG_1[] =
    "Check the deploy webhook status.";

static const char ERROR_USER_MSG_2[] =
    "Actually never mind, I'll check it myself -- stop.";

static void build_error(AiConversation *conv)
{
    if (!conv) return;
    ai_conv_add(conv, AI_ROLE_USER, ERROR_USER_MSG_1);
    ai_conv_add(conv, AI_ROLE_USER, ERROR_USER_MSG_2);
}

/* ---------------------------------------------------------------------
 * "batches": two independent pending command cards from two separate
 * assistant replies, with a user turn between them so the transcript
 * shows the interleaving (docs/superpowers/specs/
 * 2026-09-09-pending-command-batches.md). Batch 1 reuses "approval"'s
 * pending/blocked pair (ls -la /var/log, rm -rf /var/log/old); batch 2 is
 * a fresh pending/blocked pair from the second reply.
 * --------------------------------------------------------------------- */
static const char BATCH1_USER_MSG[] =
    "Check the log directory and clear out anything stale.";

static const char BATCH1_ASSISTANT_MSG[] =
    "Here's what I'd like to run for that:";

static const char BATCH_INTERLEAVE_USER_MSG[] =
    "Also -- while that's pending, can you check nginx and update packages?";

static const char BATCH2_ASSISTANT_MSG[] =
    "Sure, here's a second batch for that:";

static void build_batches(AiConversation *conv, ApprovalQueue *approval,
                          ApprovalQueue *approval2)
{
    if (conv) {
        ai_conv_add(conv, AI_ROLE_USER, BATCH1_USER_MSG);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, BATCH1_ASSISTANT_MSG);
    }
    if (approval) {
        /* Pending (read) -- the ceiling doesn't matter for a read command */
        chat_approval_add(approval, "ls -la /var/log", CMD_PLATFORM_LINUX);
        /* Blocked (critical) -- lower the ceiling so this row is held,
         * regardless of where an earlier build_* call left it. */
        cmd_policy_set_allowed(&approval->policy, CMD_READ);
        chat_approval_add(approval, "rm -rf /var/log/old", CMD_PLATFORM_LINUX);
    }

    if (conv) {
        ai_conv_add(conv, AI_ROLE_USER, BATCH_INTERLEAVE_USER_MSG);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, BATCH2_ASSISTANT_MSG);
    }
    if (approval2) {
        /* approval2 is freshly initialized (chat_approval_init) with the
         * default policy (allowed = Read, unattended = none), which is
         * already the ceiling both rows below need. */

        /* Pending (read) */
        chat_approval_add(approval2, "systemctl status nginx", CMD_PLATFORM_LINUX);
        /* Blocked (write) -- above the default Read ceiling */
        chat_approval_add(approval2, "sudo apt update", CMD_PLATFORM_LINUX);
    }
}

/* ---------------------------------------------------------------------
 * "runlist" (spec 2026-11-05 run-command tool, decision 21): the command
 * list. Two replies. The second one's batch is live -- a "ran", a "running"
 * and two "queued" rows, under the summary line
 * "4 commands: 1 ran, 1 running, 2 queued" -- and its rows are built into
 * `approval` like "executing"'s. The first one's batch finished earlier and
 * was recorded (ui_demo_run_log()): an "unfinished", a "not run" and a
 * "denied" row, "3 commands: 1 unfinished, 1 not run, 1 denied". Not part of
 * "all", which keeps its pinned shape.
 * --------------------------------------------------------------------- */
static const char RUNLIST_USER_MSG_1[] =
    "Back up the web root, then clear the cache.";

static const char RUNLIST_ASSISTANT_MSG_1[] =
    "I'll archive the web root, copy it off this box and clear the cache:";

static const char RUNLIST_USER_MSG_2[] =
    "Thanks. Now update the packages and restart nginx.";

static const char RUNLIST_ASSISTANT_MSG_2[] =
    "Running those now -- one moment.";

/* Index of the first reply, which the recorded batch sits under. */
#define RUNLIST_FIRST_REPLY 2

static void build_runlist(AiConversation *conv, ApprovalQueue *approval)
{
    if (conv) {
        ai_conv_add(conv, AI_ROLE_USER, RUNLIST_USER_MSG_1);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, RUNLIST_ASSISTANT_MSG_1);
        ai_conv_add(conv, AI_ROLE_USER, RUNLIST_USER_MSG_2);
        ai_conv_add(conv, AI_ROLE_ASSISTANT, RUNLIST_ASSISTANT_MSG_2);
    }
    if (!approval) return;

    /* Raise the ceiling so every row lands PENDING and can be approved by
     * hand, as in build_executing(). */
    cmd_policy_set_allowed(&approval->policy, CMD_CRITICAL);

    int ran = chat_approval_add(approval, "apt-get update", CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, ran);
    chat_approval_set_executing(approval, ran);
    chat_approval_set_completed(approval, ran);

    int running = chat_approval_add(approval, "apt-get -y upgrade",
                                    CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, running);
    chat_approval_set_executing(approval, running);

    int queued1 = chat_approval_add(approval, "nginx -t", CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, queued1);
    int queued2 = chat_approval_add(approval, "systemctl restart nginx",
                                    CMD_PLATFORM_LINUX);
    chat_approval_approve(approval, queued2);
}

void ui_demo_run_log(const char *state, CmdRunLog *log, const AiConversation *conv)
{
    if (!state || !log || !conv || strcmp(state, "runlist") != 0) return;
    if (conv->msg_count <= RUNLIST_FIRST_REPLY ||
        conv->messages[RUNLIST_FIRST_REPLY].role != AI_ROLE_ASSISTANT)
        return;

    CmdBatch *b = calloc(1, sizeof(*b));
    if (!b) return;
    chat_approval_init(&b->q);
    cmd_policy_set_allowed(&b->q.policy, CMD_CRITICAL);

    /* The batch ended while the first command ran: "unfinished"; the second
     * was approved and never sent: "not run"; the third the user denied. */
    int unfinished = chat_approval_add(&b->q, "tar czf /backup/www.tar.gz /var/www",
                                       CMD_PLATFORM_LINUX);
    chat_approval_approve(&b->q, unfinished);
    chat_approval_set_executing(&b->q, unfinished);
    int not_run = chat_approval_add(&b->q, "rsync -a /backup/ backup01:/srv/backups/",
                                    CMD_PLATFORM_LINUX);
    chat_approval_approve(&b->q, not_run);
    int denied = chat_approval_add(&b->q, "rm -rf /var/www/cache",
                                   CMD_PLATFORM_LINUX);
    chat_approval_deny(&b->q, denied);

    b->reply_msg = RUNLIST_FIRST_REPLY;
    const AiMessage *reply = &conv->messages[RUNLIST_FIRST_REPLY];
    b->reply_hash = cmd_run_log_turn_hash(ai_msg_content(reply), reply->content_len);
    (void)cmd_run_log_record(log, b, b->reply_hash, 1);
    cmd_batch_release(b);
}

/* ---------------------------------------------------------------------
 * Terminal transcript: ~30 lines of plausible shell output ending at a
 * bare prompt, fed through term_process() by the win32 side.
 * --------------------------------------------------------------------- */
static const char DEMO_TERM_TEXT[] =
    "Last login: Sun Sep  6 09:12:44 2026 from 10.0.4.18\r\n"
    "web-01:~$ uname -a\r\n"
    "Linux web-01 6.8.0-45-generic #45-Ubuntu SMP x86_64 GNU/Linux\r\n"
    "web-01:~$ uptime\r\n"
    " 09:14:02 up 42 days,  3:11,  2 users,  load average: 0.18, 0.22, 0.19\r\n"
    "web-01:~$ df -h\r\n"
    "Filesystem      Size  Used Avail Use% Mounted on\r\n"
    "/dev/sda1        80G   34G   46G  43% /\r\n"
    "/dev/sdb1       120G   85G   35G  71% /var\r\n"
    "web-01:~$ systemctl status nginx\r\n"
    "\xe2\x97\x8f nginx.service - A high performance web server\r\n"
    "     Loaded: loaded (/lib/systemd/system/nginx.service; enabled)\r\n"
    "     Active: active (running) since Mon 2026-08-25 04:02:11 UTC\r\n"
    "   Main PID: 1142 (nginx)\r\n"
    "      Tasks: 5 (limit: 4915)\r\n"
    "     Memory: 12.4M\r\n"
    "web-01:~$ tail -n 5 /var/log/nginx/access.log\r\n"
    "10.0.4.9 - - [06/Sep/2026:09:10:02] \"GET /health HTTP/1.1\" 200 12\r\n"
    "10.0.4.9 - - [06/Sep/2026:09:10:12] \"GET /health HTTP/1.1\" 200 12\r\n"
    "10.0.4.22 - - [06/Sep/2026:09:11:45] \"POST /api/v1/orders HTTP/1.1\" 201 340\r\n"
    "10.0.4.9 - - [06/Sep/2026:09:12:02] \"GET /health HTTP/1.1\" 200 12\r\n"
    "10.0.4.31 - - [06/Sep/2026:09:12:58] \"GET /api/v1/orders?limit=20 HTTP/1.1\" 200 5120\r\n"
    "web-01:~$ free -h\r\n"
    "              total        used        free      shared  buff/cache   available\r\n"
    "Mem:           7.8G        2.1G        1.2G        128M        4.5G        5.3G\r\n"
    "Swap:          2.0G          0B        2.0G\r\n"
    "web-01:~$ ps aux --sort=-%cpu | head -3\r\n"
    "USER       PID %CPU %MEM    VSZ   RSS TTY      STAT START   TIME COMMAND\r\n"
    "www-data  1142  2.1  1.4 231232 54212 ?        Ssl  Aug25   3:14 nginx: master\r\n"
    "postgres  2044  1.3  3.2 512004 98120 ?        Ss   Aug25   9:02 postgres\r\n"
    "web-01:~$ ";

/* ---------------------------------------------------------------------
 * "local": the same window with no remote host at all -- PowerShell on
 * this PC, the automatic local-shell search's first pick since busybox was
 * removed as an option (2026-09-24; spec 2026-09-22-local-shell-design.md
 * sections 5 and 9). It changes only the terminal transcript; the tab
 * chrome and status line are the win32 side's doing (create_demo_session in
 * window_demo.c) and there is no process behind either. The conversation is left
 * empty on purpose: this state is about the terminal and the tab, not the
 * panel.
 * --------------------------------------------------------------------- */
static const char LOCAL_TERM_TEXT[] =
    "Nutshell local shell -- PowerShell 7, no SSH session.\r\n"
    "\r\n"
    "PS C:\\Users\\thomas> Get-ChildItem\r\n"
    "\r\n"
    "    Directory: C:\\Users\\thomas\r\n"
    "\r\n"
    "Mode                 LastWriteTime         Length Name\r\n"
    "----                 -------------         ------ ----\r\n"
    "d-----         9/21/2026   6:02 PM                Desktop\r\n"
    "d-----         9/19/2026   9:44 AM                Documents\r\n"
    "d-----         9/22/2026   7:15 AM                Downloads\r\n"
    "-a----         9/22/2026   7:51 AM           4096 notes.md\r\n"
    "\r\n"
    "PS C:\\Users\\thomas> (Select-String notes.md -Pattern TODO).Count\r\n"
    "7\r\n"
    "PS C:\\Users\\thomas> ";

/* ---------------------------------------------------------------------
 * "ansi" (spec 2026-10-19-light-theme-ansi-contrast-design.md section 6):
 * the 16-colour palette as it paints on the current theme, for the eye
 * (the gallery) and for the harness's pixel samples
 * (tests/integration/cases/30-ui-demo.ps1). Line N (0-15) is the index,
 * a four-cell full block (U+2588) and "Ab", in palette index N; line 16
 * is the same in SGR 2;97 (dim bright white, PSReadLine's inline
 * prediction). 11 columns a line, so nothing wraps on any supported grid;
 * no trailing newline, so 17 rows hold it all without scrolling. The
 * harness samples the centre of each line's second block cell (column 5).
 * --------------------------------------------------------------------- */
#define ANSI_BLOCK4 "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88"
static const char ANSI_TERM_TEXT[] =
    "000 \x1b[30m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "001 \x1b[31m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "002 \x1b[32m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "003 \x1b[33m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "004 \x1b[34m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "005 \x1b[35m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "006 \x1b[36m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "007 \x1b[37m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "008 \x1b[90m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "009 \x1b[91m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "010 \x1b[92m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "011 \x1b[93m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "012 \x1b[94m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "013 \x1b[95m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "014 \x1b[96m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "015 \x1b[97m" ANSI_BLOCK4 " Ab\x1b[0m\r\n"
    "dim \x1b[2;97m" ANSI_BLOCK4 " Ab\x1b[0m";

/* ---------------------------------------------------------------------
 * "origin" (AI command marker, spec 2026-12-05-ai-command-marker-design.md
 * section 10): an SSH-style transcript in which three commands count as sent
 * by the assistant -- two on adjacent rows (the first has no output, so the
 * second's row is the next one), then, after a typed line, one long enough to
 * wrap below 240 columns. The two before them and the one between are typed
 * and stay unmarked. The pieces are macros so the mark offsets are the
 * sizes of their concatenations (ui_demo_feed_terminal() stops there).
 * --------------------------------------------------------------------- */
#define OR_PROMPT "web-01:~$ "
#define OR_CMD1 "cd /var/log"
#define OR_CMD2 "ls -1 | head -3"
#define OR_CMD3 "tar -czf /var/backups/web-01-logs-2026-12-12.tar.gz --exclude='*.gz' --exclude='*.1' " \
                "/var/log/nginx /var/log/postgresql /var/log/syslog /var/log/auth.log /var/log/apt " \
                "/var/log/dpkg.log /var/log/kern.log /var/log/ufw.log /var/log/fail2ban.log " \
                "&& ls -lh /var/backups/web-01-logs-2026-12-12.tar.gz"
#define OR_SEG0 OR_PROMPT "uptime\r\n" \
    " 09:14:02 up 12 days,  3:41,  2 users,  load average: 0.08, 0.11, 0.09\r\n" \
    OR_PROMPT "df -h /\r\n" \
    "Filesystem      Size  Used Avail Use% Mounted on\r\n" \
    "/dev/sda1        40G   17G   21G  45% /\r\n" \
    OR_PROMPT
#define OR_SEG1 OR_CMD1 "\r\n" OR_PROMPT
#define OR_SEG2 OR_CMD2 "\r\nsyslog\r\nauth.log\r\nnginx\r\n" OR_PROMPT
#define OR_SEG3 "whoami\r\nthomas\r\n" OR_PROMPT
#define OR_SEG4 OR_CMD3 "\r\n-rw-r--r-- 1 thomas thomas 18M Dec 12 09:15 " \
                "/var/backups/web-01-logs-2026-12-12.tar.gz\r\n" OR_PROMPT
static const char ORIGIN_TERM_TEXT[] = OR_SEG0 OR_SEG1 OR_SEG2 OR_SEG3 OR_SEG4;

static const UiDemoOriginMark ORIGIN_MARKS[] = {
    { sizeof(OR_SEG0) - 1,
      sizeof(OR_SEG0 OR_SEG1) - 1, OR_CMD1 },
    { sizeof(OR_SEG0 OR_SEG1) - 1,
      sizeof(OR_SEG0 OR_SEG1 OR_SEG2) - 1, OR_CMD2 },
    { sizeof(OR_SEG0 OR_SEG1 OR_SEG2 OR_SEG3) - 1,
      sizeof(OR_SEG0 OR_SEG1 OR_SEG2 OR_SEG3 OR_SEG4) - 1, OR_CMD3 },
};
#define N_ORIGIN_MARKS ((int)(sizeof(ORIGIN_MARKS) / sizeof(ORIGIN_MARKS[0])))

int ui_demo_origin_marks(const char *state, const UiDemoOriginMark **out)
{
    if (out) *out = NULL;
    if (!state || strcmp(state, "origin") != 0) return 0;
    if (out) *out = ORIGIN_MARKS;
    return N_ORIGIN_MARKS;
}

void ui_demo_feed_terminal(Terminal *t, const char *state, const char *text)
{
    if (!t || !state || !text) return;
    size_t len = strlen(text);
    const UiDemoOriginMark *marks = NULL;
    int n = ui_demo_origin_marks(state, &marks);
    size_t pos = 0;
    /* Stamp with the cursor after the prompt, feed the command's echo and
     * its output, seal at the next prompt: the dispatcher's own sequence. */
    for (int i = 0; i < n; i++) {
        if (marks[i].stamp_off < pos || marks[i].seal_off > len) break;
        term_process(t, text + pos, marks[i].stamp_off - pos);
        (void)term_origin_stamp(t, marks[i].cmd);
        term_process(t, text + marks[i].stamp_off,
                     marks[i].seal_off - marks[i].stamp_off);
        term_origin_seal(t);
        pos = marks[i].seal_off;
    }
    if (pos < len) term_process(t, text + pos, len - pos);
}

/* ---------------------------------------------------------------------
 * Entry point
 * --------------------------------------------------------------------- */
int ui_demo_build(const char *state, AiConversation *conv,
                  ApprovalQueue *approval, ApprovalQueue *approval2,
                  char *term_text, size_t term_cap)
{
    if (!ui_demo_state_valid(state)) return -1;

    if (conv) {
        ai_conv_init(conv, "demo");
        ai_conv_add(conv, AI_ROLE_SYSTEM, DEMO_SYSTEM_PROMPT);
    }
    if (approval) {
        chat_approval_init(approval);
    }
    if (approval2) {
        chat_approval_init(approval2);
    }
    /* "local" swaps the transcript for a local-shell one, "ansi" for
     * the palette swatches and "origin" for the AI-command-marker one; "all" keeps the SSH transcript, since it is the
     * union of the panel states and neither adds to the conversation. */
    if (term_text && term_cap > 0) {
        const char *text = DEMO_TERM_TEXT;
        if (strcmp(state, "local") == 0) text = LOCAL_TERM_TEXT;
        else if (strcmp(state, "ansi") == 0) text = ANSI_TERM_TEXT;
        else if (strcmp(state, "origin") == 0) text = ORIGIN_TERM_TEXT;
        (void)snprintf(term_text, term_cap, "%s", text);
    }

    int is_all = strcmp(state, "all") == 0;

    if (is_all || strcmp(state, "chat") == 0)
        build_chat(conv);
    /* "thinking" reuses "chat"'s own turns -- the only difference is which
     * thinking text ai_chat_apply_demo_extras() (src/ui/ai_chat.c) attaches
     * to the reply afterwards. Deliberately not part of "all": it exists
     * only to demo the 50-line scrollable box, which "all" doesn't need a
     * second copy of. */
    if (ui_demo_is_thinking_state(state))
        build_chat(conv);
    /* "cmddetail" is "approval" with the command details popup opened on the
     * long row by the win32 side (ai_chat_apply_demo_extras()); like
     * "thinking" it is deliberately not part of "all", which already holds
     * the approval rows once. */
    if (is_all || strcmp(state, "approval") == 0 ||
        strcmp(state, "cmddetail") == 0)
        build_approval(conv, approval);
    if (is_all || strcmp(state, "executing") == 0 ||
        strcmp(state, "header-status") == 0)
        build_executing(conv, approval);
    if (is_all || strcmp(state, "tool") == 0)
        build_tool(conv);
    if (is_all || strcmp(state, "error") == 0)
        build_error(conv);
    if (is_all || strcmp(state, "batches") == 0)
        build_batches(conv, approval, approval2);
    /* "runlist" (2026-11-11): two replies, a live batch and a recorded one;
     * not part of "all". */
    if (strcmp(state, "runlist") == 0)
        build_runlist(conv, approval);
    /* "policy-auto" (2026-10-18) is "executing" -- a running card -- and the
     * win32 side seeds the tab's policy from ui_demo_policy(): Write with
     * Auto-approve on, so the pill's solid cells and the filled button
     * show. "policy-compact" is "approval" in a panel ui_demo_panel_width_px()
     * makes narrow enough for R S W C and "Auto". Neither is part of "all". */
    if (strcmp(state, "policy-auto") == 0)
        build_executing(conv, approval);
    if (strcmp(state, "policy-compact") == 0)
        build_approval(conv, approval);
    /* "settings-debug" adds nothing either: the win32 side opens the Settings
     * window on its Debugging page (debugging ticked in memory only, never
     * saved) over the otherwise empty demo session. Not part of "all": the
     * Settings window is modal and is not an AI panel state. */
    /* "shortcuts" (2026-10-20) adds nothing either: the win32 side opens the
     * keyboard shortcuts sheet (Help > Keyboard Shortcuts) over the empty
     * demo session. Not part of "all": the sheet is modal. */
    /* "notice-info", "notice-warning" (the AI switch, Task 3) and
     * "notice-log-failed" (a session log that cannot be written) likewise add
     * nothing: the win32 side opens the themed notice dialog over the empty
     * demo session. Not part of "all": the dialog is modal. */

    /* "voice-recording" and "voice-transcribing" (voice input, Task 9) add
     * nothing either: the win32 side puts the mic button in that state over
     * the empty-state panel, with no audio thread and no COM. "settings-voice"
     * opens Settings on the Voice page, modal. None is part of "all", which
     * keeps its pinned shape. */

    /* "voice-read-aloud" (2026-11-28): "chat"'s turn then "tool"'s, two
     * finished replies; the win32 side shows the Read aloud button under
     * each, one idle and one reading. Not part of "all". */
    if (strcmp(state, "voice-read-aloud") == 0) {
        build_chat(conv);
        build_tool(conv);
    }

    /* "empty", "nokey" and "nosession" add nothing beyond the system
     * message -- their distinct look comes entirely from the forced
     * AiPanelStateId the win32 side applies via ai_chat_force_state()
     * (see ai_chat_apply_demo_extras() in ai_chat.c). */

    return 0;
}

int ui_demo_is_voice_input_state(const char *state)
{
    return state && (strcmp(state, "voice-recording") == 0 ||
                     strcmp(state, "voice-transcribing") == 0);
}

const char *ui_demo_header_status(const char *state)
{
    if (state && (strcmp(state, "header-status") == 0 ||
                  strcmp(state, "all") == 0))
        return "Still transcribing the last recording: wait for it to finish, "
               "or press Esc to cancel it first";
    return NULL;
}

CmdPolicy ui_demo_policy(const char *state)
{
    CmdPolicy p = cmd_policy_default();
    cmd_policy_set_allowed(&p, CMD_WRITE);
    if (state && strcmp(state, "policy-auto") == 0)
        cmd_policy_set_auto(&p, 1);
    cmd_policy_clamp(&p);
    return p;
}

int ui_demo_panel_width_px(const char *state, int dpi)
{
    /* "ansi" takes the same narrow dock, so the terminal keeps every
     * swatch line whole (and at least 24 columns) at any supported DPI. */
    if (state && (strcmp(state, "policy-compact") == 0 ||
                  strcmp(state, "ansi") == 0))
        return ns_scale(260, dpi);
    return 0;
}
