/* src/core/cmd_run_log.h */
#ifndef NUTSHELL_CMD_RUN_LOG_H
#define NUTSHELL_CMD_RUN_LOG_H

#include <stddef.h>
#include <stdint.h>
#include "ai_tools.h"
#include "cmd_batch.h"
#include "cmd_callout.h"

/*
 * cmd_run_log -- a record of every command batch the AI panel has finished
 * with, so a rebuilt display (tab switch and back, undock) can show again
 * which commands ran and which did not (spec 2026-11-05 run-command tool,
 * decision 21). One log per session, on AiSessionState: as many
 * records as the conversation holds batches, dropped only by
 * cmd_run_log_forget() and cmd_run_log_free().
 *
 * A record is taken from a batch's queue just before the batch is freed. It
 * holds a heap copy of each command and the inputs chat_cmd_label() needs
 * (approved, blocked, quoted, run) as the row ended, so the replay looks like
 * the live rows did. It is tied to the conversation by the index of the
 * assistant reply that produced the batch and a hash of that reply's text: a
 * record whose turn was popped (Retry) or whose index a new reply took does
 * not match and is not shown (cmd_run_record_matches()).
 *
 * Pure, portable, no windows.h -- fully testable on Linux.
 */

typedef struct {
    char *command;                       /* heap copy */
    CmdSafetyLevel safety;
    int quoted;
    char callout[CMD_CALLOUT_MAX];       /* the row's "Exposes secrets: ..." line, or "" */
    char why[CMD_CLASS_REASON_MAX];      /* the class reason, every level: the
                                          * details popup's "Why:" line */
    char note[CMD_NOTE_MAX];             /* the assistant's note for the command
                                          * (the live entry's), so a replayed
                                          * row's details popup is not blank */
    int approved, blocked, run;          /* chat_cmd_label's inputs as the row ended */
    int tool;                            /* 1: a tool call's card row (command is
                                          * the row text, note the Details) */
    int tool_outcome;                    /* its ToolDecision as int; 0 on a command */
    int settings;                        /* 1: a change_settings card's row (its chip
                                          * reads chat_settings_chip_label of
                                          * tool_outcome, per item) */
} CmdRunRow;

/* A record may instead (or also) carry the status rows of a reply answered
 * without a card (spec decision 5, R64): at most CMD_RUN_STATUS_ROWS texts of
 * CMD_RUN_STATUS_MAX bytes, drawn under the reply by the rebuild. */
#define CMD_RUN_STATUS_ROWS 2
#define CMD_RUN_STATUS_MAX  200

/* Rows of a reply the card did not show (fix round 3, H3). A record may also
 * carry: after_rows, the status rows of a card's calls that are on no card
 * line (runcmd_unqueued_row: an OVER_CAP call, a call the queue refused),
 * drawn right after the record's command rows; and quoted, the commands of
 * the markers a run_command chat showed as "quoted, not run" rows that landed
 * on no card (runcmd_quoted_row), drawn after the status rows. At most
 * CMD_RUN_QUOTED_MAX of them (the reply's markers). A record made before this
 * change has none of these and no_card 0, and rebuilds as it always did. */
#define CMD_RUN_QUOTED_MAX 16

typedef struct {
    int reply_msg;                       /* CmdBatch.reply_msg */
    uint32_t turn_hash;                  /* cmd_run_log_turn_hash() of that reply */
    int n;
    CmdRunRow *rows;                     /* heap, exactly n entries (NULL when n is 0):
                                          * a status-only record is a few hundred
                                          * bytes, not the 16-row worst case */
    int call_outcome;                    /* a tool card's record: how the card as a whole
                                          * ended (the batch's ToolDecision as int), which
                                          * decides whether the call ran; a settings
                                          * card's rows each carry their own item outcome */
    int settings_tone;                   /* a settings card's tone (chat_msg.h), else 0 */
    char settings_opening[96];           /* a settings card's opening line, else "" */
    char call_id[AI_TOOL_ID_MAX];        /* a tool card's record (rows[0].tool; n == 1,
                                          * or one per change on a settings card):
                                          * the call it answers; "" for every other
                                          * record. Such a record has reply_msg -1 and
                                          * turn_hash 0 and is matched by this id. */
    int n_status;                        /* status rows: 0 for a batch's record */
    char status[CMD_RUN_STATUS_ROWS][CMD_RUN_STATUS_MAX];
    int no_card;                         /* 1: the reply was answered without a
                                          * card, and the live view drew none of
                                          * its run_command calls (only the
                                          * status row): the rebuild draws none */
    char **after_rows; int n_after;      /* heap, owned by the record */
    char **quoted;     int n_quoted;     /* heap commands, owned by the record */
} CmdRunRecord;

typedef struct {
    CmdRunRecord **rec;                  /* heap array, grows with the conversation */
    int count;                           /* rec[0] is the oldest */
    int cap;
} CmdRunLog;

/* Empty the log without freeing (use on a log that holds nothing). NULL-safe. */
void cmd_run_log_init(CmdRunLog *log);

/* FNV-1a 32 of `len` bytes of `text` (a NULL text is the empty string). */
uint32_t cmd_run_log_turn_hash(const char *text, size_t len);

/* The hash that keys a record to the reply that produced it. A reply with no
 * calls (n_calls <= 0 or calls NULL: a plain [EXEC] reply) hashes exactly as
 * cmd_run_log_turn_hash(text, len). A reply that made tool calls mixes in the
 * calls' ids as well, in order: after the content's FNV-1a, for each call a 0
 * byte and then the id's bytes (the same FNV-1a steps). A run_command reply
 * that is only a tool call has empty content, so without the ids every such
 * turn at one index would hash alike and a recorded batch would be replayed
 * under the next reply at that index. Names and inputs do not enter it. The
 * batch builder (from the stored turn's calls) and the rebuild (from the
 * assistant turn's tool_calls) both call this one function. */
uint32_t cmd_run_log_reply_hash(const char *text, size_t len,
                                const AiToolCall *calls, int n_calls);

/* Map one queue entry to the row it leaves in a record: the label inputs
 * only, `command` is left NULL (not copied). `batch_ending` is 1 when the
 * batch is being removed with work undone:
 *
 *   COMPLETED -> approved 1, run DONE
 *   EXECUTING -> approved 1, run RUNNING, or UNFINISHED when batch_ending
 *   APPROVED  -> approved 1, run NONE, or ABORTED when batch_ending
 *   DENIED    -> approved 0
 *   PENDING -> approved -1, blocked 0 (chat_cmd_label: "skipped")
 *   BLOCKED -> approved -1, blocked 1 (chat_cmd_label: "held", as live)
 *
 * `safety`, `quoted` and `reason` are copied from the entry; quoted wins in
 * chat_cmd_label(). NULL `e` or `out` does nothing. */
void cmd_run_row_from_entry(const ApprovalEntry *e, int batch_ending,
                            CmdRunRow *out);

/* Record `batch`'s queue as a new record at the end of the log, also keeping
 * the batch's runcmd rows no card line shows (after_rows), with the
 * batch's reply_msg and `turn_hash` (the caller, which can see the
 * conversation, hashes the reply at batch->reply_msg). Returns 0 when
 * recorded; -1, with nothing recorded and the log unchanged, for a NULL log
 * or batch, a tool batch (cmd_batch_is_tool), an empty queue, or an
 * allocation failure. */
int cmd_run_log_record(CmdRunLog *log, const CmdBatch *batch, uint32_t turn_hash,
                       int batch_ending);

/* Record a finished tool card (`batch` is a tool batch: cmd_batch_is_tool, one
 * entry, a non-empty tool_call_id) as a record of one row: command = the row
 * text, note = the Details text, safety and approved as the entry ended,
 * tool = 1, tool_outcome = `outcome` (a ToolDecision as int; PENDING and NONE
 * read as CANCELLED, since a removed card is never still waiting). The record
 * has reply_msg -1, turn_hash 0 and call_id = the batch's: it is found by
 * cmd_run_log_find_tool(). Every removal of a tool batch (the click, expiry,
 * the sweep) goes through here first. Returns 0 when recorded; -1, nothing
 * recorded, for a NULL log or batch, a command batch, an empty queue, no call
 * id or an allocation failure. */
int cmd_run_log_record_tool(CmdRunLog *log, const CmdBatch *batch, int outcome);

/* The index of the record that answers tool call `call_id` (the newest when
 * more than one), or -1 for a NULL log or id, "" or no match. */
int cmd_run_log_find_tool(const CmdRunLog *log, const char *call_id);

/* Set the per-row outcome (a ToolDecision as int) of the newest tool record
 * with `call_id`, once a settings card's changes are applied and each knows
 * its own result. `n` must equal the record's row count. Returns 0 when set;
 * -1 for a NULL argument, an unknown id or a count that does not match. */
int cmd_run_log_set_tool_outcomes(CmdRunLog *log, const char *call_id,
                                  const int *outcomes, int n);

/* Record the status rows of a reply that was answered without a card (R64):
 * a record with no command rows (n 0) and `n_texts` (1 to
 * CMD_RUN_STATUS_ROWS) non-empty texts, each cut to CMD_RUN_STATUS_MAX - 1
 * bytes, keyed to `reply_msg` with `turn_hash` (cmd_run_log_reply_hash of the
 * stored turn) like any record, so Retry's cmd_run_log_forget() treats it the same. `no_card` is stored in the record
 * (see CmdRunRecord): 1 when the reply was answered without a card, 0 for the
 * store of a card's results. Returns 0 when recorded; -1, nothing recorded and
 * the log unchanged, for a NULL log or texts, n_texts outside the range, an
 * empty text or an allocation failure (the row is then just not kept). */
int cmd_run_log_record_status(CmdRunLog *log, int reply_msg, uint32_t turn_hash,
                              const char *const *texts, int n_texts, int no_card);

/* Record the markers a run_command chat showed as "quoted, not run" rows: a
 * record with no command rows and no status, `n_cmds` (1 to CMD_RUN_QUOTED_MAX)
 * non-empty commands copied whole, keyed like any record. The rebuild draws
 * them as runcmd_quoted_row() rows after the reply's status rows, and splits
 * the reply's text at its first marker, as the live view did. Returns 0, or -1
 * with nothing recorded and the log unchanged for a NULL log or cmds, n_cmds
 * outside the range, an empty command or an allocation failure. */
int cmd_run_log_record_quoted(CmdRunLog *log, int reply_msg, uint32_t turn_hash,
                              const char *const *cmds, int n_cmds);

/* The rebuild's rule: 1 when `rec` belongs to message `msg_index`, i.e. its
 * reply_msg == msg_index, that message is an assistant turn (`is_assistant`)
 * and the FNV-1a 32 of its `content` (`len` bytes) equals rec->turn_hash. A
 * NULL `rec` is 0; a NULL `content` is the empty string. Plain arguments so
 * this header need not include ai_prompt.h (which includes this one). */
int cmd_run_record_matches(const CmdRunRecord *rec, int msg_index,
                           int is_assistant, const char *content, size_t len);

/* cmd_run_record_matches() with the reply's hash already taken
 * (cmd_run_log_reply_hash of the assistant turn): 1 when rec->reply_msg ==
 * msg_index, the message is an assistant turn and the hashes are equal. A NULL
 * rec is 0. cmd_run_record_matches() is this with cmd_run_log_turn_hash(). */
int cmd_run_record_matches_hash(const CmdRunRecord *rec, int msg_index,
                                int is_assistant, uint32_t reply_hash);

/* The index to key a new batch's rows to (CmdBatch.reply_msg): the last
 * message of the conversation, `msg_count - 1`, when it is the reply that was
 * just stored, else -1 (matches no turn). That needs all of: `stored` (the
 * code that produced the reply added it to the conversation: ai_conv_add()
 * returned 0 -- a full conversation refuses the add, and then "the last
 * message" is an older turn), a conversation with a message, and the last
 * message an assistant turn (`last_is_assistant`). The reply's text is not
 * compared: a reply that went through a tool round is posted as every
 * iteration's text joined, while the conversation holds only the last. */
int cmd_run_reply_index(int stored, int msg_count, int last_is_assistant);

/* Drop (free) every record keyed to `reply_msg`, keeping the others in
 * order. Called where a reply is popped (Retry), so a new reply with the
 * same text at that index does not match the old reply's rows as well.
 * Returns the number dropped; NULL log or no match is 0. */
int cmd_run_log_forget(CmdRunLog *log, int reply_msg);

/* Detach every batch of `set` keyed to `reply_msg` (the popped reply's
 * index): reply_msg = -1 and reply_hash = 0, so its rows match no turn when
 * recorded. The other half of Retry's pop beside cmd_run_log_forget(): that
 * drops the records already made, this stops the batches still live from
 * making one for the old reply. A negative `reply_msg` does nothing. Returns
 * the number detached; NULL set is 0. */
int cmd_run_batches_unkey(CmdBatchSet *set, int reply_msg);

/* Free every record, then cmd_run_log_init(). Safe twice and on NULL. */
void cmd_run_log_free(CmdRunLog *log);

/* TEST ONLY. Replace the allocator the log uses for records and command
 * copies (default malloc; NULL restores it), so a test can fail one
 * allocation. Never xmalloc, which aborts: a failure must be observable and
 * leave nothing recorded (spec decision 25). Not for product code. */
void cmd_run_log_set_alloc_for_test(void *(*alloc)(size_t));

#endif /* NUTSHELL_CMD_RUN_LOG_H */
