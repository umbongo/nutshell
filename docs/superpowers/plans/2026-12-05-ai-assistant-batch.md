# AI Assistant Batch Implementation Plan

*The command level called Unknown here is called Sensitive since v1.3.57. `CMD_MASK_SENSITIVE` is now `CMD_MASK_SECRETS`.*

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Queued AI commands run at a shell prompt inside tmux (with a Settings switch to fall back), a conversation is limited by the model's context window instead of 64 messages, the panel header loses the session name, Save AI Chat asks about the thinking, and the review leftovers of spec 6.5 are fixed.

**Architecture:** The conversation's message array becomes a growable heap array; a send marker (`sent_from`) on the conversation says which old turns are no longer sent, and every builder and estimate skips them, so no message is ever removed or renumbered. The pure decisions (the marker step, the alternate-screen stall message, the save-thinking plan, the approval submenu's items, grapheme boundaries) go in `src/core` where `make test` reaches them; the Win32 halves stay in `src/ui`, with small linkable files where `wintest` can show them.

**Tech Stack:** C11, Win32 (MinGW cross-compile), the repo's `test_framework.h` native tests, the `wintest` harness under Wine, `make selftest-wine`.

**Spec:** `docs/superpowers/specs/2026-12-05-ai-assistant-batch-design.md` (read it; this plan argues from it and does not repeat it). Code locations: `.superpowers/sdd/2026-12-05-ai-assistant-batch/survey-notes.md` (line numbers are main at 2de38cd).

**Decomposition:** the suggested eight tasks, with one change: the header's two paint leftovers of spec 6.5 item 6 (the dot size helper and the font left selected) move into Task 5, which rewrites the same paint code; Task 6 keeps item 6's rounds note and `web_fetch` rows. Tasks run in order, one implementer at a time.

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only; run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once, after the final review.
- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Explicit casts between `size_t` and `int`; no local named like a parameter (`msg` in a WndProc).
- `src/ui/*.c` is not in the native build. Logic that needs a test goes in `src/core` (or `src/term`, `src/config`).
- Every new native test is declared and called in `tests/runner.c`; every new `wintest` test in `tests/win_runner.c`. A new `tests/*_win.c` file goes into `WIN_ONLY_TESTS`, and any `src/ui` file it needs into `WIN_TEST_SRCS` (Makefile).
- Keep each file's line endings. CRLF files this plan touches: `src/core/ai_prompt.c`, `src/core/ai_prompt.h`, `src/config/loader.c`, `src/term/buffer.c`, `src/ui/ai_chat.h`, `tests/test_ai_chat.c`, `tests/test_ai_context.c`, `tests/test_settings.c`, `Makefile`. Check any other with `file`. Before every commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone.
- Design system: no `RGB(` literal in `src/ui`; sizes through `ns_scale()` and the `ns_type.h` grid; fonts through `ns_font()`; every notice through the shared notice dialog; no new `MessageBox` (the gate in `tests/test_ui_tokens.c` is unchanged).
- With the AI assistant off none of this runs: the dispatcher, the marker step and the Save dialog exist only with the panel, the two new Settings controls are disabled with the other AI controls, and View > AI Approval is not created.
- `automaton` has 4 cores and 7 GB: never a plain `make -j`; use `make -j3` or none. One Wine run at a time (`wintest` and `selftest-wine` share the prefix).
- Values from the spec, used verbatim by the tasks: **85 %** and **70 %**, **128,000** tokens, **3 s**, `ai_fullscreen_typing` (default on), `ai_save_reasoning` (`ask` default, `yes`, `no`); every user-visible text is the spec's word for word (the one deviation is named in Task 3).
- **The task check**, run at every task's Step 4: `make test 2>&1 | tail -1` (0 failed; record the baseline count on the branch before Task 1), `make test SAN=1 2>&1 | tail -1` (0 failed, no leak), `make lint-gate` (exit 0), then `make -j3 release 2>&1 | grep -E "error|warning"` (no output) followed at once by `git restore build/win/nutshell.exe`. **Step 2** of every task runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **A pointer into `conv->messages` held across an add that reallocates** (`turn` pointers in `run_command.c`, `ai_chat.c`, `ai_chat_stream.c`): a use-after-free the old fixed array never had. Test in Task 1 (`test_conv_growth_keeps_open_turn_valid`, under `make test SAN=1`).
2. **A long conversation on a 1M-token model**: 85 % of its context is about 3.4 MB of text, but the request body is a fixed 512 KB (`AI_BODY_MAX`, `ai_stream.c:13`): the builder would return 0 and every request fail first. The marker also keeps the body estimate under 85 % of `AI_BODY_MAX`. Test in Task 2 (`test_send_window_body_budget`).
3. **Save AI Chat of a conversation over 512 KB**: today's save buffer is `malloc(AI_BODY_MAX)` and the text is cut silently. The save text becomes a heap string of any length. Test in Task 1 (`test_save_text_larger_than_body_max`).
4. **The terminal snapshot's question falling into the unsent part**: the data block goes on the message at `snapshot_msg`; if that message were unsent the request would carry no terminal text. The newest turn starts at the last message the user typed, so it is always sent. Test in Task 2 (`test_send_window_snapshot_turn_always_sent`).
5. **A full-screen program that exits mid-wait, then another opens**: the stall message must reset when the dispatcher leaves the alternate screen or sends, so the next wait gets its own message and a stale one never repeats. Test in Task 3 (`test_alt_stall_resets_after_leaving_alt_screen`).

---

### Task 1: Growable conversation storage; every cap removed

**Files:**
- Modify: `src/core/ai_prompt.h`, `src/core/ai_prompt.c` (CRLF): `AiConversation`, `ai_conv_init/_reset/_take/_copy/_add`, `ai_build_save_text`, the append at :956
- Modify: `src/core/ai_agentic.h`, `src/core/ai_agentic.c` (:107, :345, :426-459)
- Modify: `src/core/ai_conv_guard.h`, `src/core/ai_conv_guard.c` (:171-220, :289)
- Modify: `src/core/run_command.h`, `src/core/run_command.c` (`runcmd_round_plan`, `runcmd_finish_relaunches`, `RUNCMD_ROW_FULL` at :833)
- Modify: `src/core/chat_rebuild.h`, `src/core/chat_rebuild.c` (:257-259, :349-355)
- Modify: `src/ui/ai_chat_internal.h`, `src/ui/ai_chat_view.c`, `src/ui/ai_chat.c` (Save :851, thinking store :1712, demo :2994), `src/ui/ai_chat_dispatch.c`, `src/ui/ai_chat_stream.c`, `src/ui/ai_chat_send.c` (every caller of what is removed)
- Test: the cap-assuming files of the survey notes (`test_ai_conv_guard.c`, `test_agentic_loop.c`, `test_run_command.c`, `test_cmd_run_log.c`, `test_ai_prompt.c`, `test_chat_rebuild.c`, `test_ai_agentic_cap.c`, `test_voice_conv.c`), `tests/runner.c`

**Interfaces:**
- Consumes: nothing from other tasks.
- Produces:

```c
/* ai_prompt.h */
#define AI_CONV_INITIAL_CAP 16
typedef struct {
    char model[64];
    AiMessage *messages;   /* heap, msg_cap slots; NULL while msg_cap is 0 */
    int msg_count;
    int msg_cap;
    char *snapshot; size_t snapshot_len; int snapshot_msg;   /* unchanged */
} AiConversation;
int  ai_conv_reserve(AiConversation *conv, int more);   /* 0, or -1 out of memory (conv unchanged) */
void ai_conv_set_realloc_for_test(void *(*re)(void *, size_t));   /* NULL restores realloc */
char *ai_build_save_text(const AiConversation *conv, char *const *thinking, int n_thinking,
                         int include_thinking, size_t *len_out);  /* heap, caller frees; NULL on OOM */

/* ai_conv_guard.h: keep_free and result 2 go */
int ai_conv_add_user_note(AiConversation *conv, AiNoteQueue *q, int defer, const char *text); /* 0, 1, -1 */
int ai_conv_flush_notes(AiConversation *conv, AiNoteQueue *q);

/* ai_agentic.h */
typedef enum { AGENTIC_STEP_GO, AGENTIC_STEP_NOTE, AGENTIC_STEP_FAIL } AgenticStep;
/* agentic_turn_step: 0 GO, anything else FAIL. agentic_results_step: 0 GO, >0 NOTE, <0 FAIL. */

/* run_command.h */
RunCmdRound runcmd_round_plan(int run_command, const AiToolCall *calls, int n_calls);  /* LOOP or STOP */
int runcmd_finish_relaunches(RunCmdCause c, int displayed, int busy, int stored);

/* chat_rebuild.h */
void chat_rebuild_replay(ChatMsgList *list, const AiConversation *conv,
                         char *const *thinking, int n_thinking,
                         const CmdRunLog *rlog, const CmdBatchSet *batches);

/* src/ui (ai_chat_internal.h, ai_chat_view.c) */
/* AiChatData: char **thinking_history; int thinking_cap; */
int ai_chat_thinking_set(AiChatData *d, int idx, const char *text);  /* grows to idx + 1; 0 or -1 */
```

Removed outright: `AI_MAX_MESSAGES`, `agentic_room_for_tool_round`, `agentic_room_for_finish`, `agentic_full_row`, `AGENTIC_STEP_FULL`, `RUNCMD_ROUND_FULL`, `RUNCMD_ROW_FULL`, `ai_conv_room_for_send`, the `keep_free` argument of `runcmd_store_results` and `runcmd_cause_keep_free` if nothing else uses it, and every "conversation full" text.

Rules:
- Growth doubles from `AI_CONV_INITIAL_CAP`, through the test hook's realloc. Every in-place append (`ai_conv_add`, `agentic_add_assistant_tool_msg_ex`, `agentic_add_tool_results`, the direct appends in `ai_conv_guard.c`, `ai_prompt.c:956`) calls `ai_conv_reserve(conv, 1)` before it takes `&conv->messages[conv->msg_count]`.
- `ai_conv_reset` frees the array (msg_cap 0); `ai_conv_take` moves the pointer; `ai_conv_copy` allocates exactly `src->msg_count` slots (or `AI_CONV_INITIAL_CAP` when that is larger).
- Audit every `AiMessage *` or `const AiMessage *` taken from `conv->messages` and used after a call that may append (the survey's pointer hazards: `ai_chat_dispatch.c:181`, `ai_chat.c:111,240,249`, `ai_chat_stream.c:705`, `run_command.c:164-190`). Read what you need into locals, or keep an index, before the call.
- Where an append can now fail only for memory: the stream's turn and results FAIL paths post "[tool loop stopped: out of memory]" (the existing text); `ai_chat_stream.c:987` becomes "[reply not stored: Nutshell ran out of memory]"; a store returning -1 maps to `RUNCMD_ROW_STORE_FAILED`. The "full" branches at `ai_chat_dispatch.c:52-54,278` and `ai_chat_send.c:648-651` are deleted.
- Save passes `include_thinking` exactly as today's handler computes it (Task 4 replaces that) and writes the returned string whole.

- [ ] **Step 1: Write the failing tests** (new cases in the files named above):
  - `test_conv_grows_past_64`: 1 system + 199 `ai_conv_add` calls all return 0; `msg_count == 200`; `ai_msg_content(&conv.messages[150])` equals what was added; `ai_conv_copy` gives 200 equal messages; `ai_conv_take` leaves src with `msg_count 0`, `messages == NULL`; `ai_conv_reset` leaves `msg_cap 0`.
  - `test_conv_growth_keeps_open_turn_valid`: add messages until an assistant tool turn with 2 calls lands in the last slot (`msg_count == msg_cap`); `agentic_add_tool_results(&conv, conv.messages[conv.msg_count - 1].tool_calls, res, 2)` returns 0 (it grows); the new TOOL turn's part ids equal the calls' ids; `ai_conv_tool_pairs_well_formed` is 1. Clean under `SAN=1`.
  - `test_conv_add_oom_leaves_conv_intact`: with a realloc hook that fails, the add at `msg_count == msg_cap` returns -1, `msg_count` unchanged, earlier contents intact.
  - `test_agentic_round_past_64_messages`: at 80 messages, `agentic_add_assistant_tool_msg_ex` returns 0 and `agentic_results_step(agentic_add_tool_results(...)) == AGENTIC_STEP_GO`.
  - `test_user_note_door_past_64`: at 100 messages and no open call, `ai_conv_add_user_note(&conv, &q, 0, "note")` returns 0 and the last message is a USER turn with `nutshell_note == 1`.
  - `test_runcmd_round_plan_no_room_arg`: a reply with a run_command call and `run_command 1` gives `RUNCMD_ROUND_STOP`; with `run_command 0`, `RUNCMD_ROUND_LOOP`.
  - `test_save_text_larger_than_body_max`: 40 messages of 16,000 chars each (alternating user and assistant); `len_out > AI_BODY_MAX`, `strlen(result) == *len_out`, and the last message's content appears in full.
  - `test_chat_rebuild_replay_200_messages`: a 200-message conversation with thinking at index 151 (`n_thinking 200`): the list has a Thinking row for message 151, and one user row per user message.
  - Rewrite every existing case that asserted a full conversation (survey list) to assert the new behaviour or delete it when it tested only the cap; say which in the commit body.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above in core, then the `src/ui` callers.

- [ ] **Step 4: Run** the task check, and `grep -rn "AI_MAX_MESSAGES\|onversation full" src/` (no output).

- [ ] **Step 5: Commit** the changed files:

```
feat(ai): grow the conversation instead of capping it at 64 messages

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 2: The send marker, its divider and Save line

**Files:**
- Create: `src/core/ai_send_window.h`, `src/core/ai_send_window.c`, `tests/test_send_window.c`
- Modify: `src/core/ai_prompt.h`, `src/core/ai_prompt.c` (CRLF): fields, `ai_conv_copy/_take/_reset`, `build_body_core` (:1339), `ai_body_refuses_cut_reasoning` (:1220), `ai_tool_wire_bytes` (:729), `ai_context_estimate_tokens` (:762), `ai_build_save_text`; remove `ai_conv_compact` (:801, :930)
- Modify: `src/core/ai_conv_guard.c` (`ai_conv_tool_pairs_well_formed`), `src/core/run_command.c` (`runcmd_request_estimate` :857), `src/core/chat_rebuild.c` (`chat_rebuild_replay`)
- Modify: `src/ui/ai_chat_send.c` (`ai_chat_launch_stream_thread` :120), `src/ui/ai_chat_stream.c` (:39, :367), `src/ui/ai_chat.c` (`WM_AI_RESPONSE` :1683)
- Test: `tests/test_send_window.c`, `tests/test_ai_context.c` (CRLF; delete the `ai_conv_compact` cases), `tests/test_chat_rebuild.c`, `tests/test_ai_prompt.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 1's growable `AiConversation`, `ai_build_save_text(..., n_thinking, include_thinking, &len)`, `chat_rebuild_replay(..., thinking, n_thinking, ...)`.
- Produces:

```c
/* ai_prompt.h: two fields on AiConversation, copied by ai_conv_copy and ai_conv_take,
 * cleared by ai_conv_init and ai_conv_reset */
int sent_from;      /* index of the first message sent after messages[0]; 0 or 1 = all */
int input_ratio_pm; /* provider input tokens per 1000 estimated, at the last reply; 0 = unknown */
int  ai_conv_sent_start(const AiConversation *conv);  /* 1 when sent_from <= 1, else min(sent_from, msg_count) */
void ai_conv_record_input_ratio(AiConversation *conv, int reported_input_tokens, int estimated_tokens);
     /* stores reported * 1000 / estimated when both > 0; otherwise leaves it */

/* ai_send_window.h */
#define AI_SEND_HIGH_PCT 85
#define AI_SEND_LOW_PCT  70
#define AI_CONTEXT_LIMIT_FALLBACK 128000
#define AI_SEND_DIVIDER_TEXT "Earlier messages are no longer sent to the AI (context limit)."
typedef struct {
    int context_limit;     /* ai_model_context_limit(model); 0 = unknown, uses 128,000 */
    size_t snapshot_len;   /* the frozen snapshot the request carries */
    const char *provider;  /* for runcmd_request_estimate */
    size_t tools_json_len; /* the tools array the request offers */
    size_t body_max;       /* AI_BODY_MAX in the product */
} AiSendBudget;
int ai_conv_is_turn_start(const AiConversation *conv, int i);  /* USER, not nutshell_note, i >= 1 */
int ai_send_scaled_tokens(const AiConversation *conv, size_t snapshot_len);
     /* ai_context_estimate_tokens_ex over the sent part, times input_ratio_pm / 1000 when that is above 1000 */
int ai_send_window_advance(AiConversation *conv, const AiSendBudget *b);  /* 1 when sent_from moved */
```

Rules:
- Every reader of what is sent skips messages `1 .. ai_conv_sent_start(conv) - 1`: `build_body_core` (message 0 is always emitted, top-level for Anthropic), `ai_body_refuses_cut_reasoning`, `ai_tool_wire_bytes`, `ai_context_estimate_tokens` (so the meter counts what is sent), `runcmd_request_estimate`, `ai_conv_tool_pairs_well_formed`. Indices (`snapshot_msg`, `frame->snapshot_at`, `reply_msg`) stay absolute.
- The body rule is a planning call beyond the spec: the request body is a fixed `AI_BODY_MAX` (512 KB), which a long conversation on a large-context model passes long before 85 % of its tokens (Review Focus 2). Both rules use the same 85/70 % thresholds.
- `ai_send_window_advance`: over = scaled tokens `> limit * 85 / 100` or `runcmd_request_estimate(...) > body_max * 85 / 100` (strictly greater). When not over, return 0. When the system message plus the newest turn alone is already over 100 % of the limit, leave the marker and return 0 (spec: "the marker stays"). Otherwise move `sent_from` to the next turn start, one turn at a time, until both are under 70 % (`< limit * 70 / 100` and `< body_max * 70 / 100`) or it reaches the newest turn's start, which it never passes. It never moves backwards and never lands on a message that is not a turn start; the sent part passes `ai_conv_tool_pairs_well_formed`.
- Launch (`ai_chat_launch_stream_thread`, the one path every UI-launched request takes): before the conversation is copied for the stream, call `ai_send_window_advance` on the owner's conversation with `{ d->context_limit, snapshot len (ai_conv_has_snapshot ? snapshot_len : 0), d->provider, the tools JSON length, AI_BODY_MAX }`. When it returns 1: `DLOG(DLOG_AI, DLOG_INFO, 0, "ai.send_window", "from=%d to=%d tokens=%d limit=%d", ...)` and `ai_chat_rebuild_display(d)` (the live view and a rebuild then show the divider identically; transient status rows go as on a tab switch, my call). The stream thread's own rounds never call it.
- The stream thread records `ai_context_estimate_tokens_ex(&s->conv, snapshot_len)` just before each HTTP request and returns the last one in its response message beside `input_tokens` (`int sent_estimate`). `WM_AI_RESPONSE`, once `d->conv` holds the reply, calls `ai_conv_record_input_ratio(&d->conv, rmsg->input_tokens, rmsg->sent_estimate)`.
- `chat_rebuild_replay` appends one `CHAT_ITEM_STATUS` row with `AI_SEND_DIVIDER_TEXT` immediately before the rows of message `sent_from` when `ai_conv_sent_start(conv) > 1`. `ai_build_save_text` writes `AI_SEND_DIVIDER_TEXT "\n\n"` at the same place.

- [ ] **Step 1: Write the failing tests** in `tests/test_send_window.c`, with a helper `make_conv(turns, chars)`: a 400-char system message (100 tokens), then per turn a user and an assistant message of `chars` chars each. With `chars` 4000 a turn is 2,000 tokens. Unless a case says otherwise the budget is `{ limit, 0, "openai", 0, 64 MiB }`, so only the token rule acts.
  - `test_send_window_moves_to_under_70`: 5 turns (10,100 tokens), limit 10,000 → returns 1, `sent_from == 5` (8,100 is not under 7,000; 6,100 is).
  - `test_send_window_under_85_no_move`: 4 turns (8,100), limit 10,000 → returns 0, `ai_conv_sent_start == 1`.
  - `test_send_window_threshold_is_strictly_over_85`: 4 turns of `chars` 4200 (8,500 tokens), limit 10,000 → 0; append 4 chars to the last message (8,501) → 1.
  - `test_send_window_ratio_scales`: 4 turns (8,100), limit 10,000, `ai_conv_record_input_ratio(&c, 9720, 8100)` (1.2) → 1 and `sent_from == 5` (7,320 then 4,920).
  - `test_send_window_ratio_below_one_ignored`: 4 turns, limit 9,000, ratio from (4050, 8100) → 1 and `sent_from == 3` (8,100 > 7,650; 6,100 < 6,300); a scaled 4,050 would not have moved.
  - `test_send_window_fallback_128k`: 30 turns of `chars` 8000 (120,100 tokens), limit 0 → `sent_from == 17` (over 108,800; under 89,600 after 8 turns).
  - `test_send_window_body_budget`: limit 1,000,000, `body_max` 100,000, 12 turns of 4000 chars → 1 and `sent_from == 9` (96,400 bytes > 85,000; 64,400 < 70,000 after 4 turns). With 10 turns → 0.
  - `test_send_window_skips_notes_and_tool_pairs`: system, U1, A1(2 tool calls), TOOL(2 parts), A1', NOTE(user, `nutshell_note 1`), A, U2, A2, U3, A3, with sizes that force a move past U1: `sent_from` is a USER index with `nutshell_note == 0` (U2's), never the NOTE's or the TOOL's; `ai_conv_tool_pairs_well_formed(&c) == 1`.
  - `test_send_window_newest_turn_kept`: 2 turns, the older 40 % and the newest 60 % of limit 10,000 (total 100 % + system) → `sent_from` is the newest turn's start. A newest turn alone at 110 % → returns 0, marker unchanged.
  - `test_send_window_snapshot_turn_always_sent`: after a move, freeze a snapshot on the last user message (`ai_conv_freeze_snapshot`) and build with `ai_build_request_body_frame` (`snapshot_at = snapshot_msg + 1`): the body contains the snapshot text.
  - `test_body_skips_unsent_keeps_system`: `sent_from` 5 on 5 turns; for providers "openai" and "anthropic" the body contains the system text and message 5's text and not message 1's; `ai_context_estimate_tokens` equals 100 + 3 × 2,000.
  - `test_conv_copy_take_carry_marker`: copy and take keep `sent_from` and `input_ratio_pm`; reset clears both.
  - In `tests/test_chat_rebuild.c`: `test_chat_rebuild_divider_at_marker` (the divider row sits after message 4's rows and before message 5's user row; exactly one) and `test_chat_rebuild_no_divider_without_marker`.
  - In `tests/test_ai_prompt.c`: `test_save_text_writes_divider_line` (the text holds `"\nEarlier messages are no longer sent to the AI (context limit).\n\n--- You ---\n"` before message 5's content, and message 1's content still appears).

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above; delete `ai_conv_compact` and its tests.

- [ ] **Step 4: Run** the task check.

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
feat(ai): stop sending the oldest turns near the context limit

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 3: tmux: typing at a prompt on the alternate screen

**Files:**
- Modify: `src/term/term.h`, `src/term/buffer.c` (CRLF; `term_cursor_row_text` :951)
- Create: `src/core/dispatch_alt_stall.h`, `src/core/dispatch_alt_stall.c`, `tests/test_dispatch_alt_stall.c`
- Modify: `src/config/config.h`, `src/config/loader.c` (CRLF; key table after `ai_thinking_mode`, defaults :691, validate :627, load :879, save)
- Modify: `src/core/settings_help.h`, `src/core/settings_help.c` (new `SH_AI_FULLSCREEN_TYPING`)
- Modify: `src/ui/resource.h` (`IDC_AI_FULLSCREEN_TYPING 3129`), `src/ui/settings.c`, `src/ui/ai_chat.h`, `src/ui/ai_chat.c`, `src/ui/ai_chat_internal.h`, `src/ui/ai_chat_dispatch.c` (:1017, :1102-1120, :1204), `src/ui/window.c` (:2486, :2559)
- Modify: the five `tests/selftest/*.config`; `tests/integration/NutshellIT.psm1` (:733)
- Test: `tests/test_term.c`, `tests/test_dispatch_alt_stall.c`, `tests/test_config.c`, `tests/test_settings_help.c` (`SH_COUNT` 78 → 79), `tests/test_notice.c`, `tests/runner.c`

**Interfaces:**
- Consumes: nothing from Tasks 1-2.
- Produces:

```c
/* term.h: allow_alt 1 reads the alternate screen's cursor row like the main screen's;
 * the existing three are the _ex forms with 0 */
int term_at_prompt_ex(const Terminal *term, int allow_alt);
int term_at_unambiguous_prompt_ex(const Terminal *term, int allow_alt);
int term_at_continuation_prompt_ex(const Terminal *term, int allow_alt);

/* config.h, Settings */
int ai_fullscreen_typing;   /* "ai_fullscreen_typing" (JSON bool): 1 = on (default) */

/* dispatch_alt_stall.h */
#define DISPATCH_ALT_STALL_MS 3000u
#define DISPATCH_ALT_STALL_OFF_TEXT "A full-screen program (tmux, vim...) is open, so the AI won't type into it. Leave the program, press Stop, or turn on \"Let the AI type at a prompt inside full-screen programs\" in Settings > AI Assistant > Behaviour."
#define DISPATCH_ALT_STALL_ON_TEXT  "Waiting for a shell prompt inside the full-screen program. Leave the program or press Stop."
typedef struct { unsigned long long since_ms; int waiting; int shown; } DispatchAltStall;
void dispatch_alt_stall_reset(DispatchAltStall *s);
const char *dispatch_alt_stall_step(DispatchAltStall *s, int blocked_on_alt,
                                    int fullscreen_typing, unsigned long long now_ms);

/* ai_chat.h */
void ai_chat_set_fullscreen_typing(HWND hwnd, int on);
```

Rules:
- `term_cursor_row_text` gains `allow_alt`; with 0 it keeps its `alt_screen_active` guard, with 1 it skips only that guard (the alternate screen's rows are in `term->lines` while it is active, so the rest of the function is unchanged, the nothing-after-the-cursor rule included).
- `dispatch_alt_stall_step`: `blocked_on_alt` 0 resets (`waiting 0`, `shown 0`) and returns NULL. On the first blocked call it records `since_ms`; once `now_ms - since_ms >= 3000` and not yet shown it sets `shown` and returns the OFF text when `fullscreen_typing` is 0, else the ON text; NULL otherwise.
- The dispatcher reads `d->fullscreen_typing` (pushed by `ai_chat_set_fullscreen_typing` from `window.c` at panel creation and after a Settings save, as `ai_runcmd_mode` is) and calls the three `_ex` forms with it at :1104, :1115 and :1204. In the not-ready branch, `blocked_on_alt` is "a command is ready to send and `d->active_term->alt_screen_active`"; a returned text is appended as one `CHAT_ITEM_STATUS` row. Start, cancel, finish and a send reset the tracker. The `dispatch.stall` event adds `fullscreen_typing=%d`.
- Config: default 1 in `config_default_settings`; loaded with `json_obj_bool`; saved as `true`/`false`; key `"ai_fullscreen_typing"` in `k_setting_keys` after `"ai_thinking_mode"` with `SH_AI_FULLSCREEN_TYPING`. The help entry's label is the checkbox text, its default text `"on"` (the upgrade notice reads it), its tooltip covers spec 6.1's four points in plain words (what it does, why it can be turned off, how to tell, what off does). Page `SETTINGS_PAGE_AI_BEHAVIOUR`.
- Settings: checkbox "Let the AI type at a prompt inside full-screen programs (tmux)" (`IDC_AI_FULLSCREEN_TYPING`), its tooltip from the help entry, disabled with the other AI controls while the assistant is off.
- The OFF text names the real page: the spec says "Settings > AI", but the page is "AI Assistant > Behaviour" (`src/core/settings_layout.c:81`), so the sentence ends "in Settings > AI Assistant > Behaviour." (planning call; the rest of both texts is the spec's, word for word).
- The five selftest configs gain `"ai_fullscreen_typing": true,` after `"ai_thinking_mode"`; `NutshellIT.psm1` gains `ai_fullscreen_typing = $true` beside `ai_thinking_mode`.

- [ ] **Step 1: Write the failing tests:**
  - `tests/test_term.c`, feeding bytes through the parser: `test_term_alt_prompt_row_passes` (`"\x1b[?1049h"` then `"user@host:~$ "` → `term_at_prompt_ex(t, 1) == 1`, `term_at_prompt_ex(t, 0) == 0`, `term_at_prompt(t) == 0`); `test_term_alt_status_bar_row_fails` (`"\x1b[?1049h"`, `"$ "`, `"\x1b[1;40H[0] 0:bash"`, `"\x1b[1;3H"`: the cursor sits after `$ ` with text further right on its row → `_ex(t, 1) == 0`); `test_term_alt_split_pane_neighbour_fails` (`"$ "` at column 0 and `"│ top - 10:00"` at column 41 of the cursor's row → 0); `test_term_alt_vim_row_fails` (on the alternate screen, a cursor after `"~"`, after `"int main(void) {"` and after `"-- INSERT --"` → 0 each); `test_term_main_screen_unchanged` (`"$ "` → `_ex(t, 0) == _ex(t, 1) == 1`).
  - `tests/test_dispatch_alt_stall.c`: `test_alt_stall_waits_3s` (blocked at 0 and 2,999 ms → NULL; at 3,000 → the ON text with fullscreen 1); `test_alt_stall_off_text` (fullscreen 0 at 3,000 → `DISPATCH_ALT_STALL_OFF_TEXT`, `strcmp` against the literal above); `test_alt_stall_once_per_wait` (calls at 3,000, 5,000, 60,000 → text, NULL, NULL); `test_alt_stall_resets_after_leaving_alt_screen` (text at 3,000; `blocked_on_alt 0` at 4,000; blocked again at 5,000 → NULL until 8,000, then text again).
  - `tests/test_config.c`: `test_config_fullscreen_typing_default_on` (defaults → 1); `test_config_fullscreen_typing_roundtrip` (save with 0, load → 0; the saved file holds `"ai_fullscreen_typing": false`); `test_config_fullscreen_typing_missing_is_reported` (a file without the key loads 1 and `rep.missing` names `"ai_fullscreen_typing"`); the existing key-table-vs-saved-file test passes with the new key.
  - `tests/test_notice.c`: `test_notice_upgrade_fullscreen_typing_item` (a report missing only that key → one item whose label is the checkbox text and value `"on"`).
  - `tests/test_settings_help.c`: `SH_COUNT` 79 and the name table extended.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, with `make selftest-wine` (PASS, no upgrade notice in any mode: the configs carry the field) between the release build and the restore; then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed).

- [ ] **Step 5: Commit**:

```
feat(ai): run queued commands at a prompt inside tmux, with a switch

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 4: Saving the reasoning: setting, dropdown and the Ask dialog

**Files:**
- Modify: `src/core/ai_prompt.h`, `src/core/ai_prompt.c` (CRLF): the enum beside `AI_RUNCMD_*` (:404), the plan helpers
- Modify: `src/core/notice.h`, `src/core/notice.c`: `ok_label`, the Ask notice
- Modify: `src/ui/notice_dlg.h`, `src/ui/notice_dlg.c`: `notice_dlg_ask`, the OK button's label
- Modify: `src/config/config.h`, `src/config/loader.c` (CRLF), `src/core/settings_help.h`, `src/core/settings_help.c` (`SH_AI_SAVE_REASONING`)
- Modify: `src/ui/resource.h` (`IDC_AI_SAVE_REASONING 3130`), `src/ui/settings.c`, `src/ui/ai_chat.h`, `src/ui/ai_chat.c` (Save handler :851), `src/ui/ai_chat_internal.h`, `src/ui/window.c`
- Modify: the five `tests/selftest/*.config`, `tests/integration/NutshellIT.psm1`
- Test: `tests/test_ai_prompt.c`, `tests/test_notice.c`, `tests/test_config.c`, `tests/test_settings_help.c` (79 → 80), `tests/test_notice_dlg_win.c`, `tests/runner.c`, `tests/win_runner.c`

**Interfaces:**
- Consumes: Task 1's `ai_build_save_text(conv, thinking, n_thinking, include_thinking, &len)` and `AiChatData.thinking_history` / `thinking_cap`; Task 3's pattern for a setting (key table, help entry, selftest configs).
- Produces:

```c
/* ai_prompt.h */
enum { AI_SAVE_REASONING_ASK = 0, AI_SAVE_REASONING_YES = 1, AI_SAVE_REASONING_NO = 2 };
typedef enum { AI_SAVE_THINKING_OMIT, AI_SAVE_THINKING_INCLUDE, AI_SAVE_THINKING_ASK } AiSaveThinking;
int ai_thinking_any(const AiConversation *conv, char *const *thinking, int n_thinking);
    /* 1 when an assistant message in [1, msg_count) has a non-empty entry */
AiSaveThinking ai_save_thinking_plan(int pref, int has_thinking);

/* config.h, Settings */
int ai_save_reasoning;   /* "ai_save_reasoning": "ask" (default) / "yes" / "no" */

/* notice.h: Notice gains */
char ok_label[48];       /* "" = "OK" */
void notice_save_thinking_ask(Notice *n);

/* notice_dlg.h */
int notice_dlg_ask(HWND owner, const Notice *n, const ThemeColors *theme);
    /* 1 action button, 0 the OK button (Enter on it included), -1 Escape, the close box or WM_QUIT */

/* ai_chat.h */
void ai_chat_set_save_reasoning(HWND hwnd, int pref);
```

Rules:
- `ai_save_thinking_plan`: no thinking → OMIT whatever the pref; YES → INCLUDE; NO → OMIT; ASK → ASK.
- `notice_save_thinking_ask`: tone INFO, title "Save AI Chat", opening "Include the AI's thinking in the saved chat?", action "Include thinking", `ok_label` "Leave it out", `action_page` -1, no items, no closing.
- `notice_dlg_show` keeps its contract (returns 1 only for the action) and is built on the same code; `ok_label` labels the OK button in both.
- Save: plan from `d->save_reasoning` and `ai_thinking_any`; ASK shows `notice_dlg_ask(hwnd, &n, theme)` before the file dialog: 1 include, 0 leave out, -1 return without saving. The `think_mode_effective` expression is gone from the Save path.
- Config: default ASK; load maps "yes"/"no", anything else to ASK; save writes "ask"/"yes"/"no"; key after `"ai_fullscreen_typing"`. Help entry label "Include thinking when saving a chat", default text "Ask each time", tooltip in the help style naming the three choices. Combo `IDC_AI_SAVE_REASONING` items "Ask each time", "Yes", "No" (index = enum), AI Behaviour page, disabled while the assistant is off. Selftest configs gain `"ai_save_reasoning": "ask",`; `NutshellIT.psm1` gains `ai_save_reasoning = "ask"`.

- [ ] **Step 1: Write the failing tests:**
  - `tests/test_ai_prompt.c`: `test_save_thinking_plan` (YES+1 → INCLUDE, NO+1 → OMIT, ASK+1 → ASK, ASK+0 → OMIT, YES+0 → OMIT); `test_thinking_any` (all NULL → 0; `""` at an assistant index → 0; `"t"` at an assistant index → 1; an entry past `msg_count` → 0); `test_save_text_with_and_without_thinking` (thinking "T1" at the assistant index: include 1 → contains `"--- Thinking ---\nT1\n\n--- AI ---\n"`; include 0 → no `"--- Thinking ---"`).
  - `tests/test_notice.c`: `test_notice_save_thinking_ask_text` (the five fields above, by `strcmp`); `test_notice_plain_text_unchanged_by_ok_label`.
  - `tests/test_config.c`: `test_config_save_reasoning_default_ask`, `test_config_save_reasoning_roundtrip` (each of the three survives save and load; the file holds `"ai_save_reasoning": "no"` for NO), `test_config_save_reasoning_invalid_is_ask` (`"maybe"` → ASK), `test_config_save_reasoning_missing_is_reported`.
  - `tests/test_notice.c`: `test_notice_upgrade_save_reasoning_item` (value "Ask each time").
  - `tests/test_notice_dlg_win.c` (wintest, driving the dialog with posted messages as its existing cases do): `test_notice_dlg_ask_action_win` → 1; `test_notice_dlg_ask_ok_win` → 0 and the OK button's text reads "Leave it out"; `test_notice_dlg_ask_escape_win` → -1; `test_notice_dlg_show_escape_still_zero_win` → 0.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, with `make selftest-wine` (PASS) before the restore; then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed).

- [ ] **Step 5: Commit**:

```
feat(ai): choose whether Save AI Chat includes the thinking

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 5: The header without the session name

**Files:**
- Modify: `src/core/ai_header_layout.h`, `src/core/ai_header_layout.c`
- Modify: `src/ui/ai_chat_view.c` (:224-366 measure, label, tip; :483-575 paint), `src/ui/ai_chat.c` (:349 label creation, :465, :477-510 tooltip, :566-596 `TTN_GETDISPINFO`, :2603, :2810), `src/ui/ai_chat_internal.h` (`hSessionLabel`, `tooltip_buf`)
- Test: `tests/test_ai_header_layout.c`, `tests/runner.c`

**Interfaces:**
- Consumes: nothing from earlier tasks.
- Produces (later tasks touch none of it):

```c
typedef struct { NsRect header; int pad, gap, buttons_w, btn_h, status_w, min_status_w; } AiHeaderMeasure;
typedef struct { NsRect buttons; NsRect status; int status_shown; int status_clipped; } AiHeaderLayout;
void ai_header_layout(const AiHeaderMeasure *m, AiHeaderLayout *out);   /* same name, no name fields */
```

Rules:
- `buttons.x = header.x + header.w - pad - buttons_w`. The status starts at `header.x + pad` with its natural width, narrowed to end at `buttons.x - gap` (`status_clipped 1`), dropped when that slot is under `min_status_w`. No overlap.
- `hSessionLabel` and `ai_chat_header_place_label` go; `d->session_name` stays for the undocked window's title.
- The status dot's width comes from `ai_chat_header_dot_w(d)` in both the measure and the paint (`ai_chat_view.c:517` today repeats `ns_scale(6, ...)`), and the paint restores every GDI object it selects (check `old_f` at :512/:575 and any other path out of the function).
- Tooltip: the header tool covers the status slot (empty rect when no status, so no tooltip). The `TTN_GETDISPINFOA` branch converts the whole status, sized from `MultiByteToWideChar`'s own count rather than a fixed `wbuf[300]`, into a `tooltip_buf` large enough for the longest status text; `TTM_SETMAXTIPWIDTH` lets a long status wrap. When the picked status text changes (`ai_chat_header_invalidate` or wherever the header text is recomputed), send `TTM_UPDATE` so an open tip shows the new text.
- Colours, the dot, the icons and the bottom strip are unchanged.

- [ ] **Step 1: Rewrite the tests** in `tests/test_ai_header_layout.c` (the name-based cases go):
  - `test_ai_header_layout_status_starts_at_left_pad`: header `{0,0,400,28}`, pad 8, gap 6, buttons_w 120, btn_h 24, status_w 100, min_status_w 30 → `buttons.x == 272`, `status.x == 8`, `status.w == 100`, `status_shown 1`, `status_clipped 0`.
  - `test_ai_header_layout_long_status_runs_to_buttons`: status_w 1000 → `status.x == 8`, `status.x + status.w == 266`, `status_clipped 1`.
  - `test_ai_header_layout_narrow_drops_status`: header w 170 (`buttons.x` 42, slot 28) → `status_shown 0`, `status.w == 0`.
  - `test_ai_header_layout_no_status`: status_w 0 → `status_shown 0`.
  - `test_ai_header_layout_never_overlaps`: header w from 0 to 600 step 7 with status_w 250: status and buttons never intersect and both stay inside the header.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the layout, then the `src/ui` changes above. `wintest` does not link `ai_chat_view.c`; the look and the tooltip on Windows 11 are for the test log (spec section 7).

- [ ] **Step 4: Run** the task check, and `grep -n "hSessionLabel" src/ui/*.c src/ui/*.h` (no output).

- [ ] **Step 5: Commit**:

```
feat(ai): header status from the left edge, no session name

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 6: Fixes 1-6 of spec 6.5

**Files:**
- Modify: `src/core/chat_rebuild.c` (:140-157, :268-273), `src/core/cmd_run_log.h`, `src/core/cmd_run_log.c`, `src/core/chat_msg.c` (:553-590), `src/core/run_command.h`, `src/core/run_command.c`
- Modify: `src/ui/ai_chat_dispatch.c` (:1050-1052, :1356-1392, :543-546), `src/ui/ai_chat_send.c` (`ai_chat_send_continue_message` :770), `src/ui/ai_chat_stream.c` (:729, :770), `src/ui/chat_listview.c` (status row height, if the spare row is there)
- Test: `tests/test_chat_rebuild.c`, `tests/test_chat_turn.c`, `tests/test_cmd_run_log.c`, `tests/test_chat_msg.c`, `tests/test_run_command.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 1's `chat_rebuild_replay(..., thinking, n_thinking, ...)`.
- Produces:

```c
/* cmd_run_log.h: CMD_RUN_LOG_MAX goes */
typedef struct { CmdRunRecord **rec; int count; int cap; } CmdRunLog;
/* run_command.h */
RunCmdStatusRow runcmd_cancel_cause_row(RunCmdCause c, int no_card);
/* src/ui: ai_chat_send_continue_message keeps its parameters and returns int (was void): 0 launched, -1 failed */
```

Rules:
1. `chat_rebuild_replay` appends no row for a USER message with `nutshell_note` set (live adds none either); turn grouping in `chat_turn.c` must still group the reply that follows with its question.
2. The run log grows like the conversation (records are dropped only by `cmd_run_log_forget` and `cmd_run_log_free`). A record with `reply_msg` -1 is matched by its reply hash to the newest assistant turn whose `cmd_run_log_reply_hash` equals it and that no other record claims, so its reply draws settled rows instead of inline `[EXEC]` text.
3. One "session ended" row per ended session: the tick's row ("[session ended -- remaining commands cancelled]") is the one; the cancel's store uses `runcmd_cancel_cause_row(RUNCMD_CAUSE_SESSION_ENDED, 0) == RUNCMD_ROW_NONE` for a card's batch. Every other cause keeps the row it has today: move today's inline choice of `cause_row` into `runcmd_cancel_cause_row` unchanged. `ai_chat.c:261` (a reply arriving after the session ended, no batch) is a separate moment with one row; leave it.
4. When the tick's tail launches an `[EXEC]` continue and `ai_chat_send_continue_message` returns -1, the batch is settled (removed and recorded as the other settle paths do), so no second approved batch is left waiting.
5. `chat_msg_fold_refresh` folds a finished batch's own rows (matched by batch id) when other rows sit between them, instead of requiring one contiguous run.
6. The rounds note is one status row with nothing spare after it: reproduce with a tool round reaching the round cap (or by reading `chat_msg_append` at `ai_chat_dispatch.c:543` and the status-row height in `chat_listview.c`), fix the cause, and say in the commit what it was; if it cannot be reproduced, say so. "web_fetch is off" is posted at most once per tool round: a per-round flag in the stream thread shared by the two sites, cleared when `agentic.loop_iter` advances.

- [ ] **Step 1: Write the failing tests:**
  - `test_chat_rebuild_skips_nutshell_note_rows`: system, U1, A1, NOTE(`nutshell_note 1`, "continue"), A2 → user rows: exactly one ("U1"); no row text "continue".
  - `test_chat_turn_groups_after_note_skip` (`tests/test_chat_turn.c`): after that replay, A2's rows are in U1's turn.
  - `test_chat_rebuild_settled_rows_from_run_log`: a recorded non-tool batch keyed to A1 (`reply_msg` 2, its hash) → its command rows appear after A1's text as settled rows (batch id -1); this proves today's behaviour and should pass at once.
  - `test_chat_rebuild_record_without_reply_msg_matches_hash`: the same record with `reply_msg` -1 → the same rows, and A1's inline `[EXEC]` text is not drawn.
  - `test_cmd_run_log_keeps_40_records` (`tests/test_cmd_run_log.c`): 40 records, each still matched at rebuild; replaces the 16-record cases at :507-512.
  - `test_runcmd_cancel_cause_row_session_ended`: `runcmd_cancel_cause_row(RUNCMD_CAUSE_SESSION_ENDED, 0) == RUNCMD_ROW_NONE`; every other cause equals what today's inline code chose (table-driven).
  - `test_chat_msg_fold_batch_split_by_fetch_row` and `test_chat_msg_fold_batch_split_by_prose` (`tests/test_chat_msg.c`): a finished batch of 3 command rows with a status row (or an AI prose row) after the first → all 3 folded, the other row untouched.

- [ ] **Step 2: Run** the Step 2 command. Expected: the new cases FAIL except `test_chat_rebuild_settled_rows_from_run_log`.

- [ ] **Step 3: Implement** rules 1-6.

- [ ] **Step 4: Run** the task check, then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed; the list view is linked there).

- [ ] **Step 5: Commit**:

```
fix(ai): rebuild, session-end, continue and folding leftovers

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 7: Panel selection and the Unicode message box

**Files:**
- Create: `src/core/grapheme.h`, `src/core/grapheme.c`, `tests/test_grapheme.c`
- Modify: `src/core/chat_copy.h`, `src/core/chat_copy.c`
- Modify: `src/ui/chat_listview.c` (`WM_KEYDOWN` :5061, hit-test to `ChatSelPos`, drag, Thinking scroll :4945-4963, highlight paint)
- Create: `src/ui/ai_input_text.h`, `src/ui/ai_input_text.c`, `tests/test_ai_input_text_win.c`
- Modify: `src/ui/ai_chat.c` (:391, :759, :846, :2085), `src/ui/ai_chat_input.c` (:110, :265), `src/ui/ai_chat_send.c` (:577-590, :670), `src/ui/ai_chat_voice.c` (:220-323, reuse the helpers), `src/ui/window.c` (`pump_dispatch` :1315, the main loop :7022)
- Modify: `Makefile` (CRLF): `tests/test_ai_input_text_win.c` into `WIN_ONLY_TESTS`, `src/ui/ai_input_text.c` and `src/core/grapheme.c` into `WIN_TEST_SRCS`
- Test: `tests/test_grapheme.c`, `tests/test_chat_copy.c` (or the file that tests `chat_copy`), `tests/test_chat_select_win.c`, `tests/test_ai_input_text_win.c`, `tests/runner.c`, `tests/win_runner.c`

**Interfaces:**
- Consumes: nothing from earlier tasks.
- Produces:

```c
/* grapheme.h: byte offsets into UTF-8; a cluster is a base code point plus any combining
 * marks (selection_is_combining), U+FE0E/U+FE0F, U+1F3FB..1F3FF, U+E0020..E007F, and
 * U+200D with the code point after it; two regional indicators (U+1F1E6..1F1FF) pair; CR LF is one */
size_t grapheme_next(const char *s, size_t len, size_t off);   /* start of the next cluster, or len */
size_t grapheme_prev(const char *s, size_t len, size_t off);   /* start of the previous cluster, or 0 */
size_t grapheme_floor(const char *s, size_t len, size_t off);  /* start of the cluster holding off */

/* chat_copy.h */
ChatSelPos chat_sel_step_char(const ChatMsgList *list, ChatSelPos p, int dir);
    /* one cluster forward (+1) or back (-1); past a part's end it moves to the next part's start
     * (back: the previous part's end), across items; at either end of the list p is returned */

/* ai_input_text.h (Win32) */
char *ai_input_get_utf8(HWND edit);                       /* heap, CR LF as LF; NULL on OOM */
int   ai_input_set_utf8(HWND edit, const char *utf8);     /* LF written as CR LF; 0 or -1 */
int   ai_input_replace_sel_utf8(HWND edit, const char *utf8);
int   ai_input_paste(HWND edit);                          /* CF_UNICODETEXT; 0 or -1 */
```

Rules:
- Every `ChatSelPos` the list view makes from a hit-test passes through `grapheme_floor` on its part's text, anchor and focus alike.
- Shift+Left/Right move `sel_focus` by `chat_sel_step_char`; Shift+Up/Down hit-test at the focus's x on the line above or below (line pitch from the painted runs). They act only when a selection exists (no caret in a read-only list; my call). The list scrolls to keep the focus visible.
- Dragging above or below the Thinking box's visible rect changes `thinking_scroll_y` by `selection_autoscroll_step()` per drag event, as the list itself does at its own edges.
- A selected line's highlight fills from its line top to the next line's top, so consecutive lines meet with no gap.
- The message box is `CreateWindowW(L"EDIT", L"", ...)`. Every read, write and paste of its text goes through `ai_input_text.h` (`input_text_utf8` moves there as `ai_input_get_utf8`; every `SetWindowText(d->hInput, ...)` becomes `ai_input_set_utf8`; the paste at `ai_chat_input.c:110` becomes `ai_input_paste`).
- Typed characters reach a Unicode window intact only through a wide message loop: `pump_dispatch` and the main loop in `window.c` use `GetMessageW`, `PeekMessageW` where they remove messages, and `DispatchMessageW`. An ANSI window still receives code-page characters, as today.

- [ ] **Step 1: Write the failing tests:**
  - `tests/test_grapheme.c`: `test_grapheme_ascii` (`"abc"`: next(0) 1, prev(3) 2); `test_grapheme_combining` (`"e\xCC\x81x"`: next(0) 3, floor(1) 0, floor(2) 0); `test_grapheme_zwj_family` (`👨‍👩‍👧` as one cluster: next(0) == its full length, 18); `test_grapheme_skin_tone` (`👋🏽`, 8 bytes, one cluster); `test_grapheme_flags` (`🇬🇧🇫🇷`: next(0) 8, next(8) 16, floor(4) 0); `test_grapheme_vs16` (`❤️`, 6 bytes, one cluster); `test_grapheme_crlf` (`"a\r\nb"`: next(1) 3); `test_grapheme_invalid_utf8` (a lone `0x80` byte is a cluster of 1; nothing reads past `len`).
  - `test_chat_sel_step_char_*` in the `chat_copy` test file: within a part (`"héllo"`: from off 1 forward → off 3); across parts and items (end of item A → start of item B); at the list's ends unchanged; never lands inside `👋🏽`.
  - `tests/test_chat_select_win.c` (wintest): `test_chat_select_shift_right_extends_one_cluster_win` (select "ab" in "ab👋🏽c" by drag, set VK_SHIFT down with `SetKeyboardState`, post VK_RIGHT → the copied selection is "ab👋🏽"); `test_chat_select_shift_down_extends_a_line_win` (two-line item: the selection grows to the second line); `test_chat_select_highlight_lines_meet_win` (paint a two-line selection into a memory DC: a pixel column inside the selection holds no background-coloured pixel between the two bands).
  - `tests/test_ai_input_text_win.c` (wintest, a hidden `CreateWindowW(L"EDIT")`): `test_ai_input_set_get_roundtrip_win` ("Привет 你好 👋🏽\nnext" set and read back byte-equal; `GetWindowTextW` shows `\r\n`); `test_ai_input_paste_unicode_win` (put CF_UNICODETEXT "Ж日" on the clipboard, `ai_input_paste`, read back "Ж日"); `test_ai_input_wm_char_wide_pump_win` (`PostMessageW(edit, WM_CHAR, 0x0416, 0)`, pumped with `PeekMessageW`/`DispatchMessageW` → the text reads "Ж").

- [ ] **Step 2: Run** the Step 2 command, and `xvfb-run -a make wintest 2>&1 | grep -E "FAIL|error|^Tests Run"` (the new wintest cases fail or do not build).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check plus `make fuzz-run` (exit 0), with `make selftest-wine` (PASS: the pump change runs at every launch) before the restore; then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed).

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
feat(ai): Shift+arrow selection, whole clusters, a Unicode message box

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 8: The "Why" line for every level; View > AI Approval

**Files:**
- Modify: `src/core/chat_approval.c` (:60-70)
- Create: `src/core/ai_approval_menu.h`, `src/core/ai_approval_menu.c`, `tests/test_ai_approval_menu.c`
- Create: `src/ui/ai_approval_menu_win.h`, `src/ui/ai_approval_menu_win.c`, `tests/test_ai_approval_menu_win.c`
- Modify: `src/ui/resource.h` (`IDM_VIEW_AI_LEVEL_BASE 2023` for 2023..2026, `IDM_VIEW_AI_AUTO 2027`), `src/ui/window.c` (View menu :3614, `WM_INITMENUPOPUP` :5029, `WM_COMMAND` near :5125), `src/ui/ai_chat.h`, `src/ui/ai_chat.c`
- Modify: `Makefile` (CRLF): the new `_win` test into `WIN_ONLY_TESTS`, `src/ui/ai_approval_menu_win.c` and `src/core/ai_approval_menu.c` into `WIN_TEST_SRCS`
- Test: `tests/test_chat_approval.c`, `tests/test_ai_approval_menu.c`, `tests/test_ai_approval_menu_win.c`, `tests/runner.c`, `tests/win_runner.c`

**Interfaces:**
- Consumes: nothing from earlier tasks.
- Produces:

```c
/* ai_approval_menu.h */
#define AI_APPROVAL_MENU_ITEMS 5
typedef struct { int stop; /* 0..3, -1 = Auto-approve */ const char *label; int checked; int enabled; } AiApprovalMenuItem;
int ai_approval_menu_build(int gate_on, int panel_open, CmdPolicy policy,
                           AiApprovalMenuItem out[AI_APPROVAL_MENU_ITEMS]);  /* 0 when gate off, else 5 */

/* ai_approval_menu_win.h */
HMENU ai_approval_menu_create(const AiApprovalMenuItem *items, int n);   /* NULL when n == 0 */
void  ai_approval_menu_sync(HMENU sub, const AiApprovalMenuItem *items, int n);
     /* ids IDM_VIEW_AI_LEVEL_BASE + stop and IDM_VIEW_AI_AUTO; stops a radio group, Auto a check */

/* ai_chat.h */
int  ai_chat_get_policy(HWND panel, CmdPolicy *out);   /* 1 when the panel answered */
void ai_chat_set_level(HWND panel, int stop);          /* sends IDC_CHAT_POLICY_ALLOW_BASE + stop */
void ai_chat_toggle_auto(HWND panel);                  /* sends IDC_CHAT_AUTOAPPROVE */
```

Rules:
- `chat_approval.c` keeps the classifier's reason for every level: the sensitive phrase when `CMD_MASK_SENSITIVE` is set (as today), else the class reason. Check that `e->reason` holds the longest class reason uncut; if not, size it to hold it.
- Items in order Read, Unknown, Write, Critical (`cmd_policy_stop_label(0..3)`), then "Auto-approve". A stop is checked when `policy.allowed == stop`; Auto-approve when `cmd_policy_auto_on(policy)`. All enabled only when `panel_open`.
- `window.c`: when `ai_gate_on()`, an "AI Approval" submenu after "Undock AI Assist"; none otherwise (the menu is rebuilt when the switch changes, as today). `WM_INITMENUPOPUP` rebuilds the items from `ai_chat_get_policy(g_hwndAiChat, ...)` (panel open = the panel exists and is visible) and calls `ai_approval_menu_sync`. `WM_COMMAND` for 2023..2027 checks `ai_gate_on()` and the panel, then calls `ai_chat_set_level` or `ai_chat_toggle_auto`. No shortcut is added; Alt reaches it through the menu bar.

- [ ] **Step 1: Write the failing tests:**
  - `tests/test_chat_approval.c`: `test_chat_approval_reason_every_level`: on `CMD_PLATFORM_LINUX`, `ls` (READ), `frobnicate-xyz` (UNKNOWN), `touch /tmp/x` (WRITE), `rm -rf /` (CRITICAL): each entry's `reason` is non-empty and equals the reason `cmd_classify_mask_session_ex` gives for that command; `cat ~/.ssh/id_rsa` still gets "reads credentials".
  - `tests/test_ai_approval_menu.c`: `test_ai_approval_menu_gate_off` (returns 0); `test_ai_approval_menu_panel_closed` (5 items, all `enabled 0`); `test_ai_approval_menu_state` (`allowed` = WRITE with auto on → only item 2 of the stops checked, labels "Read", "Unknown", "Write", "Critical", "Auto-approve", item 4 checked and `stop == -1`).
  - `tests/test_ai_approval_menu_win.c` (wintest): `test_ai_approval_menu_absent_win` (n 0 → NULL); `test_ai_approval_menu_greyed_win` (panel closed → every item `MFS_GRAYED`); `test_ai_approval_menu_radio_win` (Write checked with `MFT_RADIOCHECK`, Auto-approve `MFS_CHECKED`; after `ai_approval_menu_sync` with Read, only Read checked).

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, with `make selftest-wine` (PASS) before the restore; then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed).

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
feat(ai): a reason for every level and View > AI Approval

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

### Task 9: Typed characters reach the host as UTF-8

Added by the maintainer on 2026-12-05 ("proceed with all 3"), after the wide-characters survey found it: the main window class is ANSI and `key_on_char` (`src/ui/window.c` ~:4643) sends `(unsigned char)wParam`, one byte, so a typed é, ü, CJK character or IME text reaches the host as a code-page byte, not UTF-8. Paste is unaffected. Task 7 switches the message loop to the wide calls; this task builds on that.

**Files:**
- Create: `src/core/utf16_input.h`, `src/core/utf16_input.c`, `tests/test_utf16_input.c`
- Modify: `src/ui/window.c` (main window class to `RegisterClassExW`/`CreateWindowExW` if Task 7 did not; `WM_CHAR` and `WM_IME_CHAR` through the new decoder; `key_on_char`), `Makefile` (new core source), `tests/runner.c`
- Test: `tests/test_utf16_input.c`; a wintest case in an existing `*_win.c` file if one already posts `WM_CHAR` to the main window, else none

**Interfaces:**
- Consumes: Task 7's wide message loop.
- Produces:

```c
typedef struct { uint16_t high; } Utf16Input;      /* pending high surrogate, 0 if none */
/* Feed one UTF-16 unit; writes 0..4 UTF-8 bytes to out and returns the count.
 * A high surrogate is held until its low half; a lone low half, or a high half followed by
 * anything but a low half, yields U+FFFD (EF BF BD) for the broken unit. */
size_t utf16_input_feed(Utf16Input *st, uint16_t unit, unsigned char out[8]);
void   utf16_input_reset(Utf16Input *st);
```

- [ ] **Step 1: Write the failing tests** `test_utf16_input_ascii` ('a' -> 1 byte 0x61), `test_utf16_input_latin1` (U+00E9 -> C3 A9), `test_utf16_input_cjk` (U+4E2D -> E4 B8 AD), `test_utf16_input_surrogate_pair` (D83D then DE00 -> 0 bytes, then F0 9F 98 80), `test_utf16_input_lone_low` (DE00 -> EF BF BD), `test_utf16_input_high_then_ascii` (D83D then 'a' -> EF BF BD 61), `test_utf16_input_control_bytes_unchanged` (0x03, 0x0D, 0x1B pass through as one byte each).
- [ ] **Step 2: Run them; expect a build failure.**
- [ ] **Step 3: Implement `utf16_input_feed`/`utf16_input_reset`; route `WM_CHAR` (and `WM_IME_CHAR`, which carries one UTF-16 unit on a Unicode window) through one per-window `Utf16Input`.** Every existing rule in `key_on_char` is kept for units below 0x80 (Ctrl+V 0x16 swallow, the Ctrl+Shift+C 0x03 swallow, Ctrl+Space to NUL, the Alt one-shot as an ESC prefix); a code point of 0x80 or above is sent as its UTF-8 bytes through the same send path the paste uses for text (one write per character, never split). Check that the queued-character removal by scan code (`window.c` ~:4132) still matches on a wide window, and that `DefWindowProcW` is used wherever the class became wide. Local ConPTY sessions get the same UTF-8 (ConPTY's input is UTF-8).
- [ ] **Step 4: The task check** (Global Constraints), plus `xvfb-run -a make wintest` and `make selftest-wine`.
- [ ] **Step 5: Commit** `fix(input): typed characters reach the host as UTF-8` with the Global Constraints trailer. The Windows test log gets: type é, ü, ß and a CJK character with an IME into an SSH bash and into the local shell; `printf '%s' "é" | xxd` style echo shows `c3 a9`.

---

## After the last task

Each task is reviewed by claude-opus-5-5; the branch then gets one final whole-branch review by claude-fable-5-2, its findings are shown to the maintainer, and one fix wave follows. Then, once: bump the version to one above both `main`'s and the branch's last build at that moment (`src/ui/resource.h` `APP_VERSION` and `APP_VERSION_BINARY`, README's `**Version**:` line; the patch never passes 99), `make clean && make release`, commit `build/win/nutshell.exe`; write `docs/test-log/vX.Y.Z-ai-assistant-batch.md` with only what automation cannot reach (spec section 7: queued commands inside a real tmux and the stall message with the switch off; typing and pasting non-Latin text in the message box, and an IME if available; the header's look and its tooltip on Windows 11; optionally, a long conversation reaching the divider on a real provider); update the notes' Open list (`docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`), closing the items this pull request settles and adding the tmux `run_command` capture follow-up of spec section 8; update README for what a user sees (the two settings, View > AI Approval, the header without the name, the Save question, no conversation cap); run `make test`, `make test SAN=1`, `make lint-gate`, `xvfb-run -a make wintest` and `make selftest-wine`; and drive the pull request through the gate (`feature-workflow`).
