# AI assistant batch: design

*The command level called Unknown here is called Sensitive since v1.3.57.*

**Date**: 2026-12-05
**Status**: DRAFT, for the maintainer's approval
**Scope**: one pull request clearing the AI assistant items on the notes' Open list
(`docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`), chosen by the maintainer on
2026-12-05: "lets work on the ai assistant todo items now. lets address them at 1 merge
request", then "Fixes + conversation full".

## 1. Why

The AI assistant's open items are a mix of a blocking bug (queued commands never run
inside tmux), a wall the maintainer hit mid-task ("[conversation full: 1 tool call(s) not
run; start a New Chat]" at 23.8k of 1000k tokens), a header the maintainer dislikes, and
leftovers from earlier reviews. Clearing them in one pull request costs one build and one
gate.

## 2. Goals

1. **tmux.** Queued AI commands run inside tmux by default; a Settings switch falls back to
   never typing into a full-screen program, with a message that says what to do.
2. **No conversation cap.** A conversation is limited by the model's context window, not by
   a count of 64 messages. Near the context limit, the oldest turns stop being sent to the
   model; they stay readable in the panel, below a divider that says so.
3. **Header.** The AI panel header no longer shows the session name; the status starts at
   the left edge; hovering shows the full status.
4. **Saving the reasoning.** A Settings choice says whether Save AI Chat includes the
   model's thinking: Yes, No or Ask (default), where Ask asks at each save.
5. **Fixes and polish** (section 6.5).

## 3. Non-goals

- Running AI batches in a background tab (per-session dispatcher) and the AI command origin
  marker. Each needs its own spec (notes' Open list).
- The AI changing Nutshell's settings when asked: added to the Open list on 2026-12-05,
  needs its own spec.
- Thinking row clicks: the maintainer chose to leave the row's click behaviour as it is.
  (Its second flagged behaviour, Save leaving the reasoning out, is replaced by 6.4.)
- Live rounds on other providers, the harness cases and the Windows hand checks of earlier
  builds: not code.
- Voice items: held back by the maintainer.
- Summarising old turns instead of leaving them out (considered and not chosen, 6.2).

## 4. Anti-goals

- The AI must never type a command into a program that is not a shell prompt because of
  this change, except in the rare case 6.1 names, which the Settings switch turns off.
- Leaving old turns out of a request must never split a tool call from its result or leave
  out the system message.
- With the AI assistant off, none of this runs and no new menu item appears (CLAUDE.md,
  "Optional features").

## 5. Approaches

**tmux** (maintainer's choice, 2026-12-05: "option a by default, however, include a param in
settings to use option b if option a is giving the user issues"):

- A. On the alternate screen, send when the cursor row looks like a shell prompt with
  nothing after the cursor (chosen as the default).
- B. Never send on the alternate screen; explain the stall (chosen as the switch's off
  state).
- C. A per-session opt-in switch for A (not chosen).

**Conversation cap** (maintainer's choice: "No message cap"):

- Grow the message list; stop sending the oldest turns near the context limit (chosen).
  Within it, the old turns either stay in the panel below a divider (chosen, my call: the
  maintainer was asked and answered another question instead; it keeps the history readable
  and in Save, and renumbers nothing) or are removed from the panel and the list (not
  chosen: every index into the conversation would have to be renumbered).
- Summarise old turns with an extra model request (not chosen: costs a request and is
  harder to get right).
- Raise the fixed cap to 512 (not chosen: the wall moves, it stays).

**Header**: the maintainer's own direction (section 6.3); no alternatives were drawn.

## 6. Design

### 6.1 tmux: typing at a prompt inside a full-screen program

Today `ai_chat_dispatch_tick()` (`src/ui/ai_chat_dispatch.c:1043`; its readiness test at :1102) sends only when
`term_at_prompt()` is true, and `term_cursor_row_text()` (`src/term/buffer.c:951`) returns 0
whenever `alt_screen_active` is set. tmux enters the alternate screen (`?1049h`) when it
attaches, so nothing is sent until tmux exits.

- **New setting** `ai_fullscreen_typing` (int, 1 = on, default **on**), saved in the config
  like every setting, with its load and save code in `src/config/loader.c`. It is read only
  while the AI assistant is on.
- **On (default):** on the alternate screen, the dispatcher's readiness test reads the
  cursor row the same way as on the main screen and applies the same prompt test,
  including the existing rule that nothing non-blank follows the cursor on that row. A
  tmux pane with a shell prompt passes; a tmux status bar or a split pane's neighbour on
  the same row fails (something follows the cursor); vim, less and htop normally fail.
  The main-screen behaviour is unchanged.
- **The rare case** the anti-goal names: a full-screen program whose cursor row happens to
  look exactly like a prompt with nothing after it receives the command as keystrokes. The
  switch exists for that.
- **Off:** the alternate screen never counts as a prompt, as today.
- **The stall message.** When the dispatcher has a command ready and has been blocked for
  3 s on the alternate screen, the panel adds one status row, once per wait:
  - switch off: "A full-screen program (tmux, vim...) is open, so the AI won't type into
    it. Leave the program, press Stop, or turn on \"Let the AI type at a prompt inside
    full-screen programs\" in Settings > AI." (maintainer, 2026-12-05: "when off, the panel
    should ask you to leave or press stop, or to enable option A in the settings.")
  - switch on: "Waiting for a shell prompt inside the full-screen program. Leave the
    program or press Stop." (my call: an unexplained wait was the original complaint.)
- **Settings > AI**: a checkbox "Let the AI type at a prompt inside full-screen programs
  (tmux)", disabled with the other AI controls while the assistant is off. Its tooltip
  (maintainer: "be sure to provide instruction on how to use this setting and why its there
  at hover") says, in plain words: what it does (lets queued AI commands run at a shell
  prompt inside tmux and similar programs); why it can be turned off (a program such as vim
  can show a line that looks like a prompt, and the AI would then type into that program);
  how to tell (AI commands appearing inside vim, less or another program instead of at the
  shell); what off does (the AI waits and asks you to leave the program).
- **Upgrade.** A config without the field gets it at the first launch, with the shared
  notice naming it and its value (CLAUDE.md, "New settings are written at launch").
  The selftest and harness configs gain the field (MEMORY.md: a missing field makes the
  notice appear at every launch and `make selftest-wine` time out).
- Debug log: the existing `dispatch.stall` event gains the switch's value.

### 6.2 No conversation cap

- **Storage.** `AiConversation.messages` stops being a fixed array of `AI_MAX_MESSAGES` (64)
  messages with 16 KB inline content each (about 1 MB, embedded by value in three structs
  and memcpy'd by `ai_conv_take`). It becomes a growable list. `ai_conv_init`, `_reset`,
  `_take`, `_copy` and `_add` keep their meanings; nothing holds a pointer into the list
  across an add. `thinking_history` (`src/ui/ai_chat_internal.h`) grows with it.
- **Every count against `AI_MAX_MESSAGES` goes**: the room checks in `ai_conv_guard.c` and
  `ai_agentic.c`, the "conversation full" rows and step results (`AGENTIC_STEP_FULL`,
  `RUNCMD_ROUND_FULL`, `RUNCMD_ROW_FULL` and the texts in `ai_chat_dispatch.c`,
  `ai_chat_stream.c`, `ai_chat_send.c`), and the fixed arrays in `chat_rebuild.c`.
- **Stop sending the oldest turns near the context limit.** The conversation gains a
  marker, the index of the first message sent after the system message. Messages before it
  stay in the list, in the panel and in Save AI Chat, but are not sent. No message is ever
  removed, so no index anywhere changes. `ai_conv_compact()` (`src/core/ai_prompt.h:801`,
  no caller in the product) is removed rather than kept as a second mechanism.
  - **When.** Before every request launched from the UI thread (a user send, a continue, a
    tool or `[EXEC]` round the panel launches). The stream thread's own tool rounds
    (`ai_chat_stream.c:482`, on its copy of the conversation) do not move the marker; the
    85 % threshold leaves room for them, and the next UI launch moves it if needed.
  - **The test.** The conversation's estimate of the tokens that would be sent
    (`ai_context_estimate_tokens_ex` over the sent part) is scaled by the ratio of the
    provider's reported input tokens to the estimate at the last reply of this conversation,
    when that ratio is above 1 (stored on the conversation, so each session has its own).
    If the scaled estimate is over **85 %** of `ai_model_context_limit(model)`, the marker
    moves forward a turn at a time until it is under **70 %**. A model with no known limit
    uses **128,000** tokens (my call: no model in use today has less).
  - **Turns.** A turn starts at a user message that is not a `nutshell_note` and runs to the
    next one. The marker only ever lands on a turn start, so a tool call is never sent
    without its results (checked with `ai_conv_tool_pairs_well_formed` on the sent part).
    The system message is always sent; the newest turn is always sent.
  - **The divider.** Where the marker sits, the panel shows a status row: "Earlier messages
    are no longer sent to the AI (context limit)." It moves when the marker moves, and
    `chat_rebuild_replay` draws it from the marker, so it survives a rebuild. Save AI Chat
    writes the same line at that point.
- If one turn alone is over the limit, the marker stays and the request goes as today; the
  provider's own error, if any, shows as today.

### 6.3 Header

Maintainer, 2026-12-05: "remove the session name, the tab has that, it duplicated. the
green dot and status should start at the left most end taking up the space that removing
the session name left, and a hover should show the entire status, untruncated. the rest is
ok for now."

- The header (`ai_chat_paint_header`, `src/ui/ai_chat_view.c`; geometry
  `src/core/ai_header_layout.c`) no longer draws the session name.
- The dot and status text start at the header's left padding and may use the width up to
  the icon cluster.
- Hovering anywhere over the status shows a tooltip with the whole status text, never
  truncated. It updates when the status changes while it is shown. With no status, no
  tooltip.
- Everything else (the status's colours, the dot, the icons, the bottom strip) is unchanged.
- The undocked panel's window title still names the session (unchanged), so the name is not
  lost when the panel is undocked.

### 6.4 Saving the reasoning

Maintainer, 2026-12-05: "when saving the AI chat, the reasoning shouldnt be included, this
should be dropdown param in the settings, with yes, no, and ask. default is ask, which will
present a popup when saving asking whether the thiking/reasoning should be saved as well."

- **New setting** `ai_save_reasoning`: `ask` (default), `yes` or `no`, saved in the config
  with its load and save code, and added at the first launch with the upgrade notice like
  6.1's field.
- **Settings > AI**: a dropdown "Include thinking when saving a chat" with Ask each time,
  Yes and No, disabled with the other AI controls while the assistant is off.
- **File > Save AI Chat...** (`ai_build_save_text`): with `yes` the saved text includes each
  reply's thinking; with `no` it leaves it out; with `ask`, before the file dialog, a dialog
  asks "Include the AI's thinking in the saved chat?" with two buttons, "Include thinking"
  and "Leave it out"; closing it cancels the save. When the conversation has no thinking at
  all, nothing is asked. The dialog is themed, owned by the panel, and is not a new
  `MessageBox` (the message-box gate in `tests/test_ui_tokens.c` stays as it is): the
  builder uses the shared notice dialog's two buttons, or a small themed dialog of the same
  kind if the notice dialog cannot return which button was pressed.
- The thinking is written as today's open-row Save writes it.

### 6.5 Fixes and polish

Each is small; the survey of 2026-12-05 located them.

1. **Continue notes after a rebuild.** `chat_rebuild_replay` (`chat_rebuild.c:268-273`) stops
   appending a row for a `nutshell_note` user message; live they add no row either. Check
   that turn grouping (`chat_turn.c`) still works.
2. **Finished batches after a tab switch.** The survey found settled command rows are
   rebuilt from the run log (`append_record_rows`). Prove it with a test first. Fix what
   remains: a reply whose batch was recorded with `reply_msg` -1 falls back to inline
   `[EXEC]` text; and the run log's 16-record limit must not drop records of batches still
   in the conversation.
3. **Duplicate "session ended" rows.** One row per ended session: drop the tick's own row
   (`ai_chat_dispatch.c:1050-1052`) or the result path's (`RUNCMD_ROW_SESSION_GONE`), and
   check `ai_chat.c:261`.
4. **A failed `[EXEC]` continue launch** leaves a second approved batch waiting
   (`ai_chat_dispatch.c:1356-1392`): the failure settles the batch.
5. **Folding a batch broken by other rows** (commands plus a web fetch, or prose between
   commands): `chat_msg_fold_refresh` (`chat_msg.c:553-590`) folds the batch's own rows even
   when they are not adjacent.
6. **Tool-gate paint leftovers:** the status dot's size comes from one helper
   (`ai_chat_header_dot_w` and `ai_chat_view.c:517`); the rounds note leaves no spare row;
   one "web_fetch is off" row per round (`ai_chat_stream.c:729` and `:770`); the font left
   selected in a header paint path, if the builder finds it still there.
7. **Panel selection:** Shift+arrow keys extend the selection by a character (left/right) or
   a line (up/down); selection boundaries never split a combining mark or an emoji
   sequence; dragging past the Thinking box's edge scrolls the box; highlighted lines meet
   with no gap.
8. **Unicode message box.** The input box is created as a Unicode EDIT (`CreateWindowW`),
   and every read, write and paste of its text uses the wide calls and `CF_UNICODETEXT`, so
   any character can be typed, pasted or dictated.
9. **"Why this level" in the command details popup.** The popup already has a "Why:" line;
   make sure every level, not only the sensitive ones, passes the classifier's reason.
10. **A keyboard path to the approval level.** A **View > AI Approval** submenu lists Read,
    Unknown, Write and Critical as a radio group and Auto-approve as a check, wired to the
    existing commands (4030-4033, 4015). Alt opens it, so there is no new shortcut. It acts
    on the AI panel's level, as the status strip does, and shows its state. It is absent
    while the AI assistant is off and greyed while the panel is closed (my call).

## 7. Tests

- Native: tmux readiness on the alternate screen (prompt row passes; status bar, split pane
  and vim-like rows fail; switch off always fails); the stall message once per wait; the
  two config fields' load, save and upgrade; a conversation of 200 messages; the send marker
  (turn boundaries, tool pairs, the system message, the newest turn, the 85/70 % thresholds,
  the scaling by the reported ratio, the 128k fallback, the divider's place and its replay,
  Save writing the divider line); the rewritten tests that assumed the cap; the save text
  with and without thinking; replay without `nutshell_note` rows; the run-log match for settled
  rows; one "session ended" row; folding across other rows; the reason for every level.
- `wintest`: what Wine can show of the header layout without the name, the tooltip text, the
  Shift+arrow selection, the Unicode input box, the View > AI Approval submenu (absent with
  the assistant off, greyed with the panel closed) and the Ask dialog's two answers.
- `make selftest-wine` with the new field in its configs.
- Windows test log (`docs/test-log/vX.Y.Z-ai-assistant-batch.md`), only what no automated
  suite reaches (CLAUDE.md, 2026-12-05): the AI running queued commands inside a real tmux,
  and the stall message with the switch off; typing and pasting non-Latin text in the
  message box (and an IME if available); the header's look and its tooltip on Windows 11; a
  long conversation reaching the drop note on a real provider (optional: costs credits).

## 8. Known limits, accepted

- Inside tmux, `run_command`'s capture on the alternate screen returns the whole visible
  screen (`run_command.c:429`): the status bar, other panes and only the last screenful of a
  long output reach the model. Accepted for this pull request; a follow-up goes on the Open
  list.

## 9. Left to the builder

- The growable list's storage, and whether the stream thread's copy carries the unsent
  part.
- The exact wording of the setting's tooltip, within 6.1's four points.
- Where the marker step is called, as long as it runs before every UI-launched request.
- How the readiness test is shared between the main and alternate screens.
- The submenu's placement within View.
- The version: one above both `main`'s and the branch's last build, at build time.
