# Finished command cards after a tab switch: decision note

**Date**: 2026-12-05
**Status**: DRAFT, for the maintainer's approval. Made unattended by claude-opus-5-5;
nothing is built until approved.
**Base**: branch `feat/ai-assistant-batch` (unmerged, head `fb91e7b`), not `main`.
**Todo item**: notes, Open list, "commands of a **finished** batch have no details popup
and no copy icon after a session switch" (from
`2026-10-13-command-detail-and-copy-design.md` §1).

## 1. The problem, and how much of it is left

The todo item is older than the run log. It says `cmd_batch_remove` drops the batch, so a
rebuild shows its commands only as inline `[EXEC]` text. Since the run-command tool
(spec 2026-11-05, decision 21) a batch is copied into the session's `CmdRunLog` just
before it is freed (`ai_chat_batch_remove_recorded`). `chat_rebuild_replay` draws each
record as settled `CHAT_ITEM_COMMAND` rows (`append_record_rows`), and they carry the
command, safety, quoted flag, reason, the assistant's note and the outcome. The copy glyph
and the popup (`chatlv_command_click`, `IDC_CMD_DETAIL` -> `cmd_detail_show`) need nothing
more than those fields. So "keep finished batches alive" was already done on `main` in a
compact form. On `main` three holes are left:

1. **Past 16 batches.** `CMD_RUN_LOG_MAX` 16 dropped the oldest record. Repro on `main`:
   in one session, have the AI run 17 `[EXEC]` batches. Switch to another tab and back.
   The first batch now shows as inline `[EXEC]ls[/EXEC]` text, with no copy glyph and no
   popup.
2. **A reply keyed -1.** When `ai_conv_add` refused the reply (the 64-message cap),
   `cmd_run_reply_index` gave -1, and the record matched no turn.
3. **Tool-call cards** (an approved or refused `web_fetch`, say) are never recorded:
   `cmd_run_log_record` refuses `cmd_batch_is_tool`, and the sweep and expiry paths call
   `cmd_batch_remove` directly.

**What the AI batch branch already fixes** (Task 6, commit `ac4d316`, spec
`2026-12-05-ai-assistant-batch-design.md` §6.5 item 2). It fixes holes 1 and 2:

- the log grows with the conversation (`push_record` doubles from 16; records leave only
  through `cmd_run_log_forget` on Retry, and `cmd_run_log_free` on New Chat or tab close);
- `claim_records` matches a record keyed -1 to the newest unclaimed assistant turn with
  the same reply hash;
- §6.2 removes the 64-message cap that produced the -1 keys;
- native tests cover it: `test_chat_rebuild_settled_rows_from_run_log`,
  `_record_without_reply_msg_matches_hash`, `_unkeyed_records_take_distinct_turns` and
  `_40_records_each_matched`.

**Left on the branch:**

- **Hole 3.** Repro: with the tool gate asking, let the AI `web_fetch` a URL and approve
  the card. It settles into a "tool call" row with an outcome chip, a copy glyph and a
  popup ("Address to fetch:"). Switch tabs and back: the row is gone. In its place is
  `using tool: web_fetch - <url>` (cut to 160 bytes), with no chip, no copy and no popup.
  For a refused card it is worse: live showed no "using tool" row, so the rebuild now
  shows one for a call that never ran.
- **A test gap.** No native test asserts that a replayed row's note, reason, safety and
  outcome equal the live row's, and nothing exercises the copy glyph or the popup on a
  rebuilt row.

## 2. Approaches

- **A. Keep the run log as the branch leaves it, and record tool cards too** (chosen).
  - *Memory.* A record is about 6 KB (`rows[16]` of 352 bytes each, inline, plus the
    status texts), plus the heap command copies. With no cap that is linear in batches:
    1,000 batches is about 6 MB, held only while the conversation is.
  - *What survives.* Exactly what the conversation survives. Conversations are in memory
    only: nothing survives a restart, and there is no Load AI Chat. Save AI Chat writes
    the conversation, which the log does not change.
  - *Secrets.* A record holds commands and notes, never output. Output lives only in the
    conversation's tool results, as today. A command with a password in it is already in
    the conversation's text; the record is a second in-memory copy with the same lifetime.
    It is never written to disk.
- **B. Keep finished `CmdBatch` objects alive per conversation** (the notes' first fix).
  - *Memory.* About 22 KB or more per batch (`ApprovalQueue` with 16 1,024-byte commands,
    notes and reasons, plus the `RunCmdReply`): roughly 4x a record.
  - *Cost.* `CmdBatchSet` is capped at `CMD_BATCH_MAX` 8, and the dispatcher treats every
    batch in it as live: it starts the next one, sweeps them and counts them for voice.
    Each of those loops would need a "finished" test.
  - *What survives.* No more than A.
  - Rejected: more memory and more risk for the same rows.
- **C. Parse the stored conversation into settled rows** (the notes' second fix): rebuild
  rows from `[EXEC]` markers and `run_command` calls, with no log.
  - *Memory and lifetime.* None extra, and it would survive a future Load.
  - *What it cannot show.* The outcome: approved, denied, skipped and held are not in
    the conversation. `[EXEC]` carries no note. Safety would be re-classified now, under a
    platform that may have changed since, so the chip could claim a level the user never
    saw.
  - Rejected as the main path. Kept in mind as a fallback only if a Load is ever added.

**Call (claude-opus-5-5, unattended 2026-12-05): A.** The branch already holds 90% of it,
and its rows show what the user really decided. If this is wrong, the cost is about 6 KB
of RAM per batch in very long sessions. A row-count-sized record (below) cuts that, and B
or C can still be built on top.

## 3. What A adds after the branch

1. **Tool cards are recorded.**
   - `AiToolDecideMsg` gains the call's id. The stream thread has it when it posts the
     card.
   - `CmdBatch` keeps the id.
   - A tool batch's record is one row with: the row text as `command`, the Details text
     (the escaped address, `CMD_NOTE_MAX`) as `note`, the safety, `tool = 1` and the
     `ToolDecision` outcome.
   - The record is keyed by **call id**, not by reply hash: the card is posted before its
     turn is stored, so it has no `reply_msg`.
   - The rebuild draws the settled tool row where live drew the card. It drops the
     "using tool" row for a call live never announced (not run) and keeps it for one
     that ran.
   - Every removal of a tool batch records first: the sweep, expiry, and a refused add
     (which has no row and records nothing).
2. **Record size.** **Call (claude-opus-5-5, unattended 2026-12-05):** allocate `rows` for
   `n` entries, not `APPROVAL_MAX_CMDS`. A status-only or quoted-only record is then about
   450 bytes instead of 6 KB. If wrong, it costs one more `free` path, which the tests
   cover.
3. **No change to secrets handling.** **Call (claude-opus-5-5, unattended 2026-12-05):**
   records are not `secure_zero`'d, matching the conversation they mirror. If wrong, a
   freed command lingers in the heap. That is the same exposure as the conversation's
   text, so fixing one alone buys nothing.

**Data each settled row needs** (all already in `CmdRunRow` except the last two):

| Field | Used for |
|---|---|
| `command` | the copy glyph and the popup |
| `note` | the popup |
| `reason` | the popup's "Why:" line |
| `safety` | the chip and the popup |
| `quoted`, `approved`, `blocked`, `run` | the chip label |
| `tool` (new) | marks a tool-call row |
| `tool_outcome` (new) | the tool row's chip |

The batch id stays `-(record index + 1)`, so folding by batch id (§6.5 item 5) works on
replayed rows.

## 4. Tests

- **Native** (`tests/test_chat_rebuild.c`, `tests/test_cmd_run_log.c`):
  - a replayed row's command, note, reason, safety, quoted flag and outcome equal those
    of the batch it was recorded from (for each `ApprovalStatus`);
  - a tool record replays as one settled row with `tool = 1` and its outcome, matched by
    call id;
  - a refused tool call draws no "using tool" row, and an approved one draws it once;
  - an unknown call id draws nothing;
  - the sweep and expiry paths leave a record (through a pure helper in `src/core`);
  - a record's size follows `n`;
  - Retry's `cmd_run_log_forget` drops tool records too.
- **`wintest`** (beside `tests/test_chat_select_win.c`, which already builds a list
  view):
  - rebuild a list from a conversation and a run log;
  - click the replayed row's copy glyph: the clipboard holds the command;
  - click its text: `IDC_CMD_DETAIL` is posted with that row's id;
  - the same for a replayed tool row.

## 5. Windows test log

Only what Wine cannot show: on Windows 11, after a tab switch, the replayed command row
and tool row look the same as before the switch, and the popup opens over the right
window at 100 % and 200 % DPI. Everything else is proven by the tests above. If this
rides on another `src/` pull request, the checks go into that pull request's log file.

## 6. Questions for the maintainer

1. **Should a tool-call card survive a switch as a settled row, with chip, copy and
   popup?** Recommended: yes. The rebuild today shows a refused fetch as if it ran.
2. **Where does it land?** Recommended: as its own small pull request after
   `feat/ai-assistant-batch` merges, or folded into the next code-changing pull request.
   Not added to the batch branch, whose 96-file diff is already in review. That pull
   request also closes the todo item.
3. **Is about 450 bytes per record (6 KB with 16 commands), held for the conversation's
   life with no cap, acceptable?** Recommended: yes. It is bounded by what the user did,
   it is freed by New Chat and tab close, and it is small beside the conversation itself.
