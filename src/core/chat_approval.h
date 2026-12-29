/* src/core/chat_approval.h */
#ifndef NUTSHELL_CHAT_APPROVAL_H
#define NUTSHELL_CHAT_APPROVAL_H

#include <stdint.h>
#include "cmd_classify.h"
#include "cmd_policy.h"

#define APPROVAL_MAX_CMDS 16

/* Longest per-command note (the assistant's one-line explanation shown in the
 * command details popup), including the NUL. Defined here rather than in
 * ai_prompt.h because ai_prompt.h includes this header; ai_prompt.h users
 * still see it through that include. */
#define CMD_NOTE_MAX 256

typedef enum {
    APPROVE_PENDING,
    APPROVE_APPROVED,
    APPROVE_DENIED,
    APPROVE_BLOCKED,
    APPROVE_EXECUTING,
    APPROVE_COMPLETED
} ApprovalStatus;

typedef struct {
    char command[1024];
    CmdSafetyLevel safety;      /* the worst category across the command's segments --
                                  * what the approval card's chip shows */
    unsigned safety_mask;       /* the SET of categories across the command's segments
                                  * (CMD_MASK_OF(level) per segment) -- what the
                                  * unattended gate tests. Not the same information
                                  * as `safety`: a {CMD_SENSITIVE, CMD_WRITE} pipeline has
                                  * safety == CMD_WRITE, so a gate that only looked at
                                  * `safety` could not tell it from a plain write. */
    ApprovalStatus status;
    int quoted;                 /* 1 = the [EXEC] marker sat inside a code span or
                                  * block: the row is shown but can never run, so
                                  * it is always APPROVE_BLOCKED and no policy
                                  * change releases it. Zeroed on every add. */
    char reason[CMD_CLASS_REASON_MAX]; /* the classifier's why: what the
                                  * command exposes ("reads credentials", "opens a network
                                  * share: h") when safety_mask has
                                  * CMD_MASK_SECRETS, else the class reason, cut
                                  * to CMD_CLASS_REASON_MAX with "…". Zeroed on
                                  * every add. */
    char note[CMD_NOTE_MAX];    /* the assistant's explanation for this command
                                  * (may be empty); set with
                                  * chat_approval_set_note(), zeroed on add */
    int tool;                   /* 1 = a tool call's card row (chat_approval_add_tool()):
                                  * only a click decides it, and no command walker
                                  * (next_approved, block_disallowed, unblock_all, the
                                  * continue text) touches it. Zeroed on every add. */
    uint32_t conn;              /* the queue's `conn` when the entry became APPROVED:
                                  * the connection the yes was given for. 0 on
                                  * every add that does not approve. */
} ApprovalEntry;

typedef struct {
    ApprovalEntry entries[APPROVAL_MAX_CMDS];
    int count;
    CmdPolicy policy;   /* the session's one policy: the `allowed` ceiling and
                          * the `unattended` marker (src/core/cmd_policy.h). */
    uint32_t conn;      /* the connection (SessionIo.conn) an approval is given for
                          * from now on: the owner sets it before each one. 0: no
                          * transport attached. */
} ApprovalQueue;

/* Initialize approval queue. */
void chat_approval_init(ApprovalQueue *q);

/* Add a command to the approval queue. Classifies it against the given
 * platform, filling both `safety` (the worst category) and `safety_mask`
 * (the set of categories across its segments), then decides against the
 * queue's own policy, in this order:
 *
 *   worst category above policy.allowed            -> APPROVE_BLOCKED
 *   every category at or below policy.unattended   -> APPROVE_APPROVED
 *   otherwise                                      -> APPROVE_PENDING
 *
 * A command that exposes secrets (CMD_MASK_SECRETS in safety_mask, `reason`
 * holds the phrase) goes by its level like any other; the level is at least
 * SENSITIVE. One that opens a network share (CMD_MASK_ASKS) is never APPROVED
 * here, at any policy: it is PENDING, or BLOCKED above the ceiling.
 *
 * The second test is a set test over safety_mask, not a threshold over
 * `safety` -- see cmd_policy_runs_unattended().
 * Returns the entry index, or -1 if the queue is full, the command is
 * blank, contains a control character, or is too long for
 * ApprovalEntry.command (strlen(command) >= sizeof(e->command)) -- the
 * command is rejected outright rather than clamped to fit. */
int chat_approval_add(ApprovalQueue *q, const char *command,
                      CmdPlatform platform);

/* chat_approval_add() for a live AI session: classifies with
 * cmd_classify_session(), so a session whose platform host output has
 * contradicted (cmd_detect.h) is judged under the worse of its platform's
 * ruleset and CMD_PLATFORM_UNKNOWN's. Every caller queueing an AI session's
 * commands passes the session's platform AND its contradicted flag through
 * this; chat_approval_add() is this with contradicted = 0. */
int chat_approval_add_session(ApprovalQueue *q, const char *command,
                              CmdPlatform platform, int contradicted);

/* Add an [EXEC] marker that was found quoted inside code. Classifies exactly
 * like chat_approval_add_session() (so the chip shows its real category) but
 * the entry is always APPROVE_BLOCKED with quoted = 1, whatever the policy:
 * auto-run never takes it, raising the ceiling never releases it
 * (chat_approval_unblock_all() skips it), chat_approval_approve() on it
 * fails. Same -1 cases as chat_approval_add_session(). */
int chat_approval_add_quoted(ApprovalQueue *q, const char *command,
                             CmdPlatform platform, int contradicted);

/* Add the row of a tool call that needs the user's decision. `row_text` is
 * copied into `command` (what the card row shows), `detail` into `note` (the
 * card's Details; NULL is ""), `safety = level`, `safety_mask =
 * CMD_MASK_OF(level)`, `tool = 1`. The status is APPROVE_PENDING whatever the
 * policy: no ceiling holds it and no Auto-approve takes it. Refuses (-1,
 * queue unchanged) exactly what chat_approval_add() refuses for `row_text`:
 * blank, 1024 bytes or more, a control or bidi character, a full queue.
 * A `detail` that does not fit CMD_NOTE_MAX is cut on a UTF-8 boundary so
 * that it ends in U+2026 (E2 80 A6), never cut silently. */
int chat_approval_add_tool(ApprovalQueue *q, const char *row_text,
                           const char *detail, CmdSafetyLevel level);

/* Attach the assistant's explanation to entry `idx` (the index returned by
 * chat_approval_add_session()). Copies with truncation to CMD_NOTE_MAX-1
 * bytes and always NUL-terminates. An out-of-range idx or a NULL queue or
 * note is ignored. The status of the entry is not touched. */
void chat_approval_set_note(ApprovalQueue *q, int idx, const char *note);

/* Approve a specific command by index. Returns 0 on success; -1 when the
 * entry is not PENDING, which includes every quoted entry (always BLOCKED). */
int chat_approval_approve(ApprovalQueue *q, int index);

/* Deny a specific command by index. Returns 0 on success. */
int chat_approval_deny(ApprovalQueue *q, int index);

/* The user takes back the whole card: deny entry `index` when it is PENDING, or
 * APPROVED and not sent yet (its connection is forgotten). Returns 0 on success;
 * -1, and nothing changed, for any other status and for an approved tool entry. */
int chat_approval_deny_unsent(ApprovalQueue *q, int index);

/* A card waits as a whole. Call once, when every entry of a reply's queue has
 * been added and before the card is shown or started: with any entry PENDING,
 * each command the policy approved by itself goes back to PENDING and forgets
 * its connection, so the user decides all of them together. Entries that are
 * BLOCKED (quoted ones too), EXECUTING, COMPLETED or DENIED, and tool entries,
 * stay as they are. With nothing PENDING nothing changes: approved commands
 * beside held ones run without a question. Returns how many went back. */
int chat_approval_mixed_waits(ApprovalQueue *q);

/* Approve all pending commands. Returns number approved. */
int chat_approval_approve_all(ApprovalQueue *q);

/* Check if all commands have been decided (no PENDING). */
int chat_approval_all_decided(const ApprovalQueue *q);

/* Does the approval card need to stay up for the user to act on?
 * Returns 1 when any entry is still PENDING, or when at least one entry
 * is BLOCKED and nothing in the queue is APPROVED (so nothing would run
 * -- the card must stay up so the user can raise the policy ceiling
 * and run, or Deny all). Returns 0 for an empty queue, or once every entry
 * is settled into APPROVED/DENIED (with at least one APPROVED alongside
 * any BLOCKED entries -- the auto-approve case, where something runs). */
int chat_approval_needs_user(const ApprovalQueue *q);

/* Get next approved command that hasn't started executing. A tool entry
 * is never returned. Returns entry index, or -1 if none. */
int chat_approval_next_approved(const ApprovalQueue *q);

/* Mark a command as executing. A quoted entry is left untouched. */
void chat_approval_set_executing(ApprovalQueue *q, int index);

/* Mark a command as completed. A quoted entry is left untouched. */
void chat_approval_set_completed(ApprovalQueue *q, int index);

/* Unblock every blocked command the policy now allows (the ceiling was
 * raised). Changes BLOCKED -> PENDING for entries whose worst category is
 * at or below policy.allowed, and LEAVES the rest blocked -- raising the
 * ceiling from Read to Write must not release a CRITICAL row. A quoted entry
 * (see chat_approval_add_quoted()) is never released, whatever the ceiling,
 * and neither is a tool entry (the ceiling never holds a tool).
 * Returns the
 * number unblocked. The exact inverse of chat_approval_block_disallowed(). */
int chat_approval_unblock_all(ApprovalQueue *q);

/* Block every pending command the policy no longer allows (the ceiling was
 * lowered). Changes PENDING -> BLOCKED for entries whose worst category is
 * above policy.allowed. A tool entry is never blocked. Returns number blocked. */
int chat_approval_block_disallowed(ApprovalQueue *q);

/* Reset the queue (e.g., for new AI response). Preserves the policy and `conn`. */
void chat_approval_reset(ApprovalQueue *q);

#endif /* NUTSHELL_CHAT_APPROVAL_H */
