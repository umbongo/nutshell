/* src/core/ui_demo.h */
#ifndef NUTSHELL_UI_DEMO_H
#define NUTSHELL_UI_DEMO_H

#include <stddef.h>
#include "ai_prompt.h"
#include "chat_approval.h"
#include "cmd_policy.h"
#include "cmd_run_log.h"
#include "term.h"

/* Canned content for --ui-demo (Design-System Foundation, spec section 5,
 * "Verification harness"). Every state is built from the real
 * AiConversation / AiMessage / ApprovalQueue structures the AI panel
 * already renders, so the gallery cannot drift from production behaviour.
 *
 * Recognised states: "chat", "approval", "executing", "tool", "error",
 * "empty", "nokey", "nosession", "batches", "all" (the union of the other
 * eight -- "nokey" and "nosession" carry no conversation/approval content
 * of their own, same as "empty", so "all" is unaffected by their
 * addition). See docs/superpowers/specs/
 * 2026-09-09-pending-command-batches.md for "batches": two independent
 * pending command cards from two separate assistant replies, with a user
 * turn in between so the transcript shows the interleaving.
 *
 * "thinking-compact" and "thinking-open" (2026-11-12) and "thinking-extended"
 * (2026-11-21) are "thinking" shown in the other three Thinking modes (see
 * ui_demo_thinking_pref()).
 * "local" (spec 2026-09-22-local-shell-design.md section 5) and "thinking"
 * (2026-09-24, the 50-line scrollable Thinking box) are each a real state
 * but not part of "all": "local" only swaps the terminal transcript, and
 * "thinking" is "chat" with a much longer reasoning block attached, which
 * "all" doesn't need a second copy of. "cmddetail" (2026-10-13) builds the
 * same content as "approval" (every row with an assistant note, plus one
 * ~110 character pending command that the card truncates); the win32 side
 * then opens the command details popup on that long row. Also not part of
 * "all". "settings-debug" (2026-10-18) builds an empty conversation; the
 * win32 side opens Settings on the Debugging page over it, with debugging
 * ticked in memory only (nothing is saved). Also not part of "all": the
 * Settings window is modal and is not an AI panel state.
 *
 * "policy-auto" and "policy-compact" (2026-10-18, auto-approve button) reuse
 * "executing" and "approval"; the win32 side seeds the tab's policy from
 * ui_demo_policy() and, for "policy-compact", docks the panel at
 * ui_demo_panel_width_px(). Neither is part of "all".
 *
 * "ansi" (2026-10-19, light-theme ANSI contrast) swaps the terminal
 * transcript for 17 palette swatch lines (indices 0-15, then dim bright
 * white) and docks the panel at ui_demo_panel_width_px(); the conversation
 * is the system message only. Not part of "all".
 *
 * "origin" (2026-12-12, the AI command marker, spec 2026-12-05-ai-command-
 * marker-design.md section 10) swaps the terminal transcript for SSH-style
 * lines in which three commands count as sent by the assistant: two on
 * adjacent rows, then, after a line the user typed, one long enough to wrap.
 * The conversation is the system message only. Not part of "all". Feed the
 * transcript with ui_demo_feed_terminal(), which stamps and seals them.
 *
 * "shortcuts" (2026-10-20, keyboard cheat sheet) builds an empty
 * conversation; the win32 side opens Help > Keyboard Shortcuts over it.
 * Not part of "all": the sheet is modal, like Settings in "settings-debug".
 *
 * "notice-info" and "notice-warning" (2026-11-23, the themed notice dialog)
 * build an empty conversation; the win32 side opens the notice dialog
 * (src/ui/notice_dlg.c) over it, the upgrade sample and the invalid-config
 * sample. Not part of "all": the dialog is modal.
 *
 * "notice-log-failed" (2026-12-29) is the same for the notice of a session log
 * that cannot be written.
 *
 * "voice-recording" and "voice-transcribing" (2026-11-23, voice input) build
 * an empty conversation; the win32 side shows the mic button in that state
 * with the cue, with no audio thread and no COM. "settings-voice" opens
 * Settings on the Voice page (voice and AI ticked in memory only). None is
 * part of "all": it keeps its pinned shape, and the settings page is modal.
 * "voice-read-aloud" (2026-11-28) builds "chat" then "tool" (two finished
 * replies); the win32 side shows the Read aloud button under each, the first
 * idle and the second reading, with no speech engine. Not part of "all".
 *
 * "header-status" (2026-11-24) builds "executing"'s content, and the win32
 * side puts the long note ui_demo_header_status() returns into the panel
 * header after the session name, beside the Executing dot. "all" shows the
 * same note (it adds nothing to the conversation, so "all" keeps its pinned
 * shape).
 *
 * "runlist" (2026-11-11, the command list, spec 2026-11-05-run-command-tool
 * decision 21) builds a conversation of two replies; `approval` holds the
 * live batch under the second one (ran, running, queued, queued) and
 * ui_demo_run_log() the recorded one under the first (unfinished, not run,
 * denied). Not part of "all", which keeps its pinned shape. */

/* Build the canned conversation, approval queue(s) and terminal text for
 * one demo state.
 *
 * conv, approval and approval2 are reset (re-initialised) before filling;
 * any may be NULL to skip it. term_text/term_cap may be NULL/0 to skip
 * building the terminal transcript. conv always gets exactly one
 * AI_ROLE_SYSTEM message at index 0 (mirroring a real conversation), even
 * for "empty".
 *
 * approval2 holds a second, independent batch's entries -- only
 * "batches" and "all" populate it (the union states' pending-batches
 * portion); every other state leaves it at count == 0, same as an empty
 * `approval`.
 *
 * Returns 0 on success, -1 if `state` is not recognised (nothing is
 * written in that case). */
int ui_demo_build(const char *state, AiConversation *conv,
                  ApprovalQueue *approval, ApprovalQueue *approval2,
                  char *term_text, size_t term_cap);

/* Fill `log` with the demo state's recorded batches, for the panel's replay.
 * "runlist" gets one record under the first reply of `conv` (built by
 * ui_demo_build("runlist", ...)) -- three rows, recorded with batch_ending 1,
 * so they read "unfinished", "not run" and "denied". Any other state, NULL
 * arguments, or a conv that is not that state's records nothing. `log` must
 * be initialised (cmd_run_log_init()); the caller frees it. */
void ui_demo_run_log(const char *state, CmdRunLog *log, const AiConversation *conv);

/* 1 if `state` is a recognised demo state name, 0 otherwise (including
 * NULL). */
int ui_demo_state_valid(const char *state);

/* 1 for "voice-recording" and "voice-transcribing", the demo states that put
 * the mic button in a look over the empty-state panel (window_demo.c opens the
 * voice gate's demo override for them, ai_chat.c forces the empty state); 0
 * for every other state, "voice-read-aloud" and NULL included. */
int ui_demo_is_voice_input_state(const char *state);

/* 1 if `state`'s canned reply is long enough that the AI chat panel's
 * initial scroll-to-bottom would push the Thinking disclosure off the top
 * of the thread, so ai_chat_apply_demo_extras() (src/ui/ai_chat.c) should
 * scroll back to the top after loading it; 0 (including for NULL) if the
 * state should keep the bottom scroll instead. */
int ui_demo_scrolls_to_top(const char *state);

/* 1 for "thinking", "thinking-compact", "thinking-extended" and "thinking-open": "chat"'s turns
 * with the long reasoning block (ui_demo_thinking_text_long()), each shown in
 * one Thinking mode. Not part of "all". 0 otherwise, NULL included. */
int ui_demo_is_thinking_state(const char *state);

/* The ThinkPref (thinking_mode.h) the demo window takes for `state`, set in
 * memory only (never saved): "thinking" collapsed, "thinking-compact"
 * compact, "thinking-extended" extended (25 lines), "thinking-open" open, and "chat" / "all" open (their selection
 * crosses the Thinking body). -1 for every other state and NULL: the saved
 * pref applies. */
int ui_demo_thinking_pref(const char *state);

/* One command the "origin" demo marks as sent by the AI assistant, as offsets
 * into the transcript ui_demo_build() writes: stamp_off is where the command's
 * echo starts (the cursor sits after a prompt), seal_off the end of the prompt
 * that follows its output (where the dispatcher would see the prompt). cmd is
 * the exact text echoed at stamp_off. */
typedef struct {
    size_t stamp_off;
    size_t seal_off;
    const char *cmd;
} UiDemoOriginMark;

/* The count and table of marks for "origin" (*out, when not NULL, receives
 * the table); 0 and *out NULL for every other state and for NULL. */
int ui_demo_origin_marks(const char *state, const UiDemoOriginMark **out);

/* Feed `text` (the transcript ui_demo_build() wrote for `state`) to `t` with
 * term_process. For "origin" it stops at each stamp_off to call
 * term_origin_stamp(t, cmd) and at each seal_off to call
 * term_origin_seal(t), as the real dispatcher does. NULL arguments do
 * nothing. */
void ui_demo_feed_terminal(Terminal *t, const char *state, const char *text);

/* Every recognised state name, in a stable order ending with "all".
 * *count receives the array length. Never returns NULL. */
const char *const *ui_demo_states(int *count);

/* The status note the demo shows in the panel header (the text the real
 * panel puts there for "Still transcribing the last recording..."): long,
 * to show the header's room, for "header-status" and "all"; NULL for every
 * other state and for NULL. */
const char *ui_demo_header_status(const char *state);

/* The policy the demo tab starts with: Write with Auto-approve on for
 * "policy-auto", Write with it off for every other state and for NULL --
 * so the gallery shows tinted, solid and blocked cells. Always clamped. */
CmdPolicy ui_demo_policy(const char *state);

/* Docked panel width in device pixels for `state` at `dpi`, or 0 for "use
 * the normal default". "policy-compact" and "ansi" have one:
 * ns_scale(260, dpi), narrow enough for the status line's compact labels
 * and wide enough a terminal for the swatch lines. */
int ui_demo_panel_width_px(const char *state, int dpi);

/* The canned "thinking" block for the chat state's assistant reply.
 * Not part of AiMessage -- ai_chat.c keeps thinking text in a side table
 * keyed by message index, outside AiConversation -- so callers that want
 * to show it must set it there themselves after loading the conversation
 * this module built. */
const char *ui_demo_thinking_text(void);

/* The "thinking" state's much longer reasoning block -- well over
 * THINKING_MAX_LINES (ai_panel_layout.h) lines wrapped at a typical panel
 * width, so the expanded Thinking box hits its 50-line cap and scrolls.
 * Same side-table caveat as ui_demo_thinking_text() above. */
const char *ui_demo_thinking_text_long(void);

/* The character selection the "chat" state shows (spec 2026-10-18 section
 * 6), as byte offsets: *user_off into the user turn's text (the start of
 * "disk"), *reply_off into the assistant reply's text (just after "Want
 * me" in its last line). The win32 side resolves the two items and selects
 * from the first to the second; the reply's Thinking body, which "chat"
 * shows expanded, lies between them. */
void ui_demo_chat_selection(int *user_off, int *reply_off);

#endif /* NUTSHELL_UI_DEMO_H */
