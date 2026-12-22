#ifndef NUTSHELL_AI_CHAT_H
#define NUTSHELL_AI_CHAT_H

#ifdef _WIN32
#include <windows.h>
#include "term.h"
#include "session_io.h"
#include "ai_prompt.h"
#include "chat_approval.h"
#include "voice_ptt.h"
#include "voice_conv.h"
#include "ai_settings_tool.h"
#include "ai_settings_decide.h"
#include "ai_settings_text.h"

/* Initialize the AI assist window class. Call once at startup. */
void ai_chat_init(HINSTANCE hInstance);

/* Show the AI assist window. If already open, brings to front.
 * api_key, provider, custom_url, custom_model, font_name, ai_font, colour_scheme copied.
 * paste_delay_ms: inter-command delay when executing batched commands.
 * session_notes, system_notes: optional AI context notes (may be NULL).
 * initial_state: per-session AI state (may be NULL for fresh conversation). */
HWND ai_chat_show(HWND parent, const char *api_key, const char *provider,
                  const char *custom_url, const char *custom_model,
                  int paste_delay_ms, const char *font_name,
                  const char *ai_font,
                  const char *colour_scheme,
                  const char *session_notes, const char *system_notes,
                  AiSessionState *initial_state,
                  const char *session_name,
                  int docked);

/* Switch the AI chat to a different session's conversation.
 * Saves the current conversation, loads the new one, rebuilds the display.
 * If busy with an API call, the switch is deferred until the call completes.
 * session_name: profile name shown in the undocked window's title (may be
 * NULL; the panel header shows none). */
void ai_chat_switch_session(HWND hwnd,
                            AiSessionState *new_state,
                            Terminal *term, SessionIo *io,
                            const char *session_notes,
                            const char *system_notes,
                            const char *session_name);

/* Notify the chat window that a session is being closed.
 * Clears any internal pointers to the dying session's state. */
void ai_chat_notify_session_closed(HWND hwnd, AiSessionState *state);

/* Answer every tool card of `state` CANCELLED (the stream waiting on it
 * stops waiting) and remove those batches. window.c calls it before it frees
 * a session's batch set. A no-op when the panel is gone: its streams went
 * with it. */
void ai_chat_cancel_tool_batches_for(HWND hwnd, AiSessionState *state);

/* Update the active session's terminal/transport pointers (without switching
 * conversation). Pass io = NULL when the session has no live transport --
 * window.c does this BEFORE closing a transport, so the panel never holds a
 * freed ctx. */
void ai_chat_set_session(HWND hwnd, Terminal *term, SessionIo *io);

/* Name the shell a local session is running ("PowerShell", "Git bash",
 * "MSYS2", "cmd", "custom" -- local_shell_spec_name()), so the system prompt can
 * say which one it is rather than list the possibilities (spec
 * 2026-09-22-local-shell-design.md section 6). Pass NULL for an SSH session
 * or when there is no session: the prompt then keeps its SSH wording, which
 * the session kind on the SessionIo already decides. window.c sets this
 * beside every ai_chat_set_session()/ai_chat_switch_session() call, so the
 * two can never disagree. */
void ai_chat_set_shell_name(HWND hwnd, const char *shell_name);

/* Force the empty/no-key/no-session state (an AiPanelStateId from
 * src/core/ai_panel_states.h), overriding the usual decision from
 * active_io/api_key. -1 clears the override and returns to the
 * normal decision. --ui-demo only: the demo session has no transport, so
 * without this every demo state would otherwise read as
 * AI_STATE_NO_SESSION whenever its conversation happens to be empty. */
void ai_chat_force_state(HWND hwnd, int state_id);

/* Update the API key, provider, and custom URL/model (e.g. after settings change). */
void ai_chat_update_key(HWND hwnd, const char *api_key, const char *provider,
                        const char *custom_url, const char *custom_model);

/* Update tool configuration (search provider, fetch enabled, etc.).
 * Call after settings change and on initial window creation.
 * search_provider: "none", "duckduckgo-api", "duckduckgo-html", or "custom".
 * search_url: custom endpoint URL (only used when search_provider="custom").
 * max_search_results: 1-20, 0 uses default (7).
 * web_fetch_enabled: 1 to enable, 0 to disable (at once, replies already
 * running included).
 * settings_tool_enabled: 1 to offer get_settings and change_settings (the
 * "Let the AI change settings" switch; the AI assistant must be on too, which
 * the panel's existence already means), 0 to offer neither. */
void ai_chat_update_tools(HWND hwnd,
                          const char *search_provider,
                          const char *search_url,
                          int max_search_results,
                          int web_fetch_enabled,
                          int settings_tool_enabled);

/* The main window's side of the settings tools: plain functions called on the
 * UI thread, so the panel never holds a copy of Settings (it holds secrets).
 * The panel keeps a copy of this table; ctx goes back to every call. */
typedef struct AiSettingsHost {
    /* Fill the model-facing snapshot (allow-listed values only); live is the
     * displayed session's policy. */
    void (*snapshot)(AiSettingsSnapshot *out, CmdPolicy live, void *ctx);
    /* Build the plan for a parsed request against the live Settings (fills the
     * environment checks: fonts, profiles, AI speech, provider). Returns what
     * ai_settings_plan_build returns. */
    int  (*plan)(const AiSettingsRequest *req, const AiSettingsCtx *c, AiSettingsPlan *out, void *ctx);
    /* Re-read the live values before applying a card's plan (the setting may
     * have changed while the card was up); `c` is the context as it is now
     * (switch, Settings open, session serial, live policy). Returns what
     * ai_settings_plan_recheck_ctx returns. */
    int  (*recheck)(AiSettingsPlan *p, const AiSettingsCtx *c, void *ctx);
    /* Write the plan, run Save's apply, save the file. 1 applied and saved,
     * 0 applied but not saved. */
    int  (*apply)(AiSettingsPlan *p, void *ctx);
    /* Undo: build the plan from a record against the live Settings. `live` is the
     * policy of the session whose log holds the record (the displayed one). */
    int  (*undo_plan)(const AiSettingsUndoRec *r, CmdPolicy live,
                      AiSettingsUndoPlan *out, void *ctx);
    /* Undo: write it, run Save's apply, save. 1 saved, 0 not saved. */
    int  (*undo_apply)(const AiSettingsUndoPlan *u, void *ctx);
    /* 1 while the Settings dialog is open. */
    int  (*settings_open)(void *ctx);
    /* 1 while the AI assistant is on (Undo is refused when it is not). */
    int  (*ai_enabled)(void *ctx);
    /* "<profile> (<host>)" of the displayed session, "" when none. */
    void (*session_label)(char *out, size_t cap, void *ctx);
    /* The configured AI provider id. */
    void (*provider)(char *out, size_t cap, void *ctx);
    void *ctx;
} AiSettingsHost;

/* Install (a copy of) the host table on the panel; NULL removes it. */
void ai_chat_set_settings_host(HWND hwnd, const AiSettingsHost *host);

/* Update session-specific and system-wide AI notes.
 * Either may be NULL to leave unchanged. */
void ai_chat_update_notes(HWND hwnd, const char *session_notes,
                          const char *system_notes);

/* Update the colour scheme / theme of an open AI chat window. */
void ai_chat_set_theme(HWND hwnd, const char *colour_scheme);

/* Re-fetch the chrome fonts this window keeps cached across paints
 * (currently just hFont, the FONT_BODY role for buttons/labels) from
 * ns_font(). Call after ns_font_flush() runs elsewhere (a font-setting
 * change or WM_DPICHANGED) so this window never draws with a stale,
 * already-deleted handle. A no-op if the window is not open. */
void ai_chat_refresh_fonts(HWND hwnd);

/* Set the saved Thinking-display pref (a ThinkPref, thinking_mode.h) on the
 * panel and its list view: every Thinking row re-lays out in the mode the
 * pref gives. Never saves; the caller owns the config. A no-op if the
 * window is not open. */
void ai_chat_set_thinking_pref(HWND hwnd, int pref);

/* Enable or disable markdown rendering in the AI chat list view. */
void ai_chat_set_markdown(HWND hwnd, int enabled);

/* Set the configured command policy for new sessions
 * (settings.ai_policy_default). Only seeds a session whose policy has never
 * been set (fresh AiSessionState, or the panel's initial session) -- a
 * session the user has already changed via the status line keeps its own
 * choice across this call and across chat_approval_reset(). Call whenever
 * the setting itself changes, and once right after the panel is created. */
void ai_chat_set_policy_default(HWND hwnd, CmdPolicy policy);

/* The View > AI Approval menu's view of the panel: the active session's
 * approval policy. Returns 1 when the panel answered (`*out` set), else 0. */
int ai_chat_get_policy(HWND panel, CmdPolicy *out);

/* Put the approval level on `stop` (0..3) exactly as clicking that stop does
 * (the Critical-with-Auto confirmation included). */
void ai_chat_set_level(HWND panel, int stop);

/* Toggle Auto-approve exactly as its button does. */
void ai_chat_toggle_auto(HWND panel);

/* Set how many terminal lines are sent to the AI as context (1-50000). */
void ai_chat_set_context_lines(HWND hwnd, int lines);

/* Set how long a tool approval card waits before it expires, in seconds
 * (settings.ai_tool_timeout_sec, 15-3600, or 0 for never). Applies to streams launched
 * after the call: a waiting card keeps the value its stream started with. */
void ai_chat_set_tool_timeout(HWND hwnd, int seconds);

/* Set the automatic tool rounds before a tool call asks on a card again
 * (settings.ai_tool_auto_rounds, 1-20). Applies to streams launched after the
 * call: a stream keeps the value it started with. */
void ai_chat_set_tool_rounds(HWND hwnd, int rounds);

/* The setting "Commands as tool calls" (settings.ai_runcmd_mode: AI_RUNCMD_AUTO
 * 0, AI_RUNCMD_ON 1, AI_RUNCMD_OFF 2; anything else is Automatic). Applies to
 * requests launched after the call; a run_command batch that is open when it
 * changes finishes as it was built. */
void ai_chat_set_runcmd_mode(HWND hwnd, int mode);

/* The setting "Let the AI type at a prompt in full-screen programs"
 * (settings.ai_fullscreen_typing, 0 or 1): whether the dispatcher counts a
 * shell prompt on the alternate screen (tmux) as ready. Read at every tick. */
void ai_chat_set_fullscreen_typing(HWND hwnd, int on);

/* The setting "Thinking in saved chats" (settings.ai_save_reasoning,
 * AI_SAVE_REASONING_*): read when Save AI Chat is pressed. */
void ai_chat_set_save_reasoning(HWND hwnd, int pref);

/* --ui-demo only: layer the canned approval queue(s) and small activity
 * flourishes onto a conversation already loaded via ai_chat_show()'s
 * initial_state or ai_chat_switch_session() (see ui_demo_build() in
 * src/core/ui_demo.h, which builds the conversation/approval queues this
 * expects). Builds a real CmdBatch per non-empty queue in the demo
 * session's own batch set (see src/core/cmd_batch.h) so the cards get
 * real ids, exactly like a live reply's.
 * state: the requested demo state name ("chat", "approval", "executing",
 *   "tool", "error", "empty", "batches", "all") -- drives the flourishes
 *   plain AiConversation/ApprovalQueue data can't express on their own:
 *   the executing command's activity dot, and the HTTP-error [Retry] link.
 * approval: entries for the state's (first) batch card; NULL/empty is
 *   fine for states with no commands.
 * approval2: entries for a second, independent batch card -- only
 *   "batches" (and "all") populate this; NULL/empty elsewhere.
 * No-op if hwnd isn't a live, open AI chat window. */
void ai_chat_apply_demo_extras(HWND hwnd, const char *state,
                               const ApprovalQueue *approval,
                               const ApprovalQueue *approval2);

/* Close and destroy the AI assist window. Every AI reply in flight is
 * aborted; its thread frees its own state when it notices. */
void ai_chat_close(HWND hwnd);

/* A message not sent yet: the box's text and selection, and the image waiting
 * to go with it. Docking and undocking build a new panel, and carry it over. */
typedef struct {
    WCHAR        *text;         /* heap, NULL when the box is empty */
    DWORD         sel_start, sel_end;
    AiAttachment *attachment;   /* heap, NULL without one */
} AiChatDraft;

/* Fill `out` from the panel, which gives up its image but keeps its text: for
 * a panel about to close. All NULL without a panel. */
void ai_chat_take_draft(HWND hwnd, AiChatDraft *out);

/* Put `draft` in the panel's box and free what it holds, panel or not. */
void ai_chat_put_draft(HWND hwnd, AiChatDraft *draft);

/* Scroll the box so that its caret is in view. */
void ai_chat_show_caret(HWND hwnd);

/* 1 while the panel's command dispatcher is running a batch (Settings asks
 * before the AI switch is turned off then); 0 for no panel. */
int ai_chat_dispatch_running(HWND hwnd);

/* Edit > Copy: when the panel's message list has keyboard focus and a
 * selection, copy the selection's visible text and return 1; otherwise
 * return 0 (copy the terminal's selection instead). */
int ai_chat_copy_selection(HWND hwnd);

/* After ai_chat_close() (turning the assistant off, or exit): wait up to ms
 * for the AI stream threads to finish, pumping this thread's sent messages.
 * Every stream's cancel token was fired when the panel orphaned it, so the
 * blocked requests are already closed and the threads return at once; the
 * wait only covers their last steps. Closes the finished threads' handles and
 * returns how many are still running. Such a thread owns nothing the app
 * frees (its stream is an orphan that frees itself), so carrying on is safe. */
/* Precondition: the caller has orphaned the streams first (ai_chat_close does);
 * the join only waits and fires no token itself. */
int ai_chat_join_streams(DWORD ms);

/* Returns non-zero if the AI chat has saveable conversation content. */
int ai_chat_has_content(HWND hwnd);

/* Where keyboard focus sits relative to the AI panel `panel`: "ai_input" (the
 * message box), "ai_list" (the chat list), "ai_panel" (the panel itself or any
 * other child), or NULL when `focus` is not the panel or one of its
 * descendants. Used to hand focus back to the terminal when the panel hides,
 * and to name the focus owner in the debug log. */
const char *ai_chat_focus_role(HWND panel, HWND focus);

/* Bump the active session's user-idle tick.  Called from any UI
 * surface (chat input, etc.) that should count as user activity. */
void session_mark_user_active(void);

/* ---- Voice input (voice_win.c drives these; ai_chat_voice.c implements) ---- */

/* 1 while the assistant is busy: a reply streaming, a dispatch running or a
 * command/tool card unfinished in the active session. 1 too when `panel` is
 * not a live panel. */
int  ai_chat_voice_busy(HWND panel);

/* The active session, its session_gen and the conversation generation. */
void ai_chat_voice_binding(HWND panel, VoiceBinding *out);

/* Create (on) or destroy (off) the mic button and relayout the composer. A
 * second call with on set only refreshes the tooltip. */
void ai_chat_voice_attach(HWND panel, int on);

typedef enum { AIV_IDLE = 0, AIV_RECORDING, AIV_TRANSCRIBING } AiVoiceUi;

/* The button's look, its pulse and the cue painted in an empty input. */
void ai_chat_voice_set_ui(HWND panel, AiVoiceUi st, const char *cue_utf8);

/* is_error: a status row in the chat; else a few seconds of text in the
 * status line. */
void ai_chat_voice_status(HWND panel, const char *text_utf8, int is_error);

/* Runs voice_deliver against the box and acts: with auto_send off (the
 * default) an empty box is FILLed and a draft gets the words APPENDed, both
 * with the caret at the end and the focus in the box; nothing is sent. With
 * auto_send on, SEND goes the chips' way (SetWindowText +
 * ai_chat_send_user_message). Nothing heard says "Didn't catch that". A busy
 * panel turns SEND into FILL, with a status note. force_send: after the words
 * are in (FILL or APPEND too), send the box, the same busy rule applying. */
/* Returns 1 when the box was sent. */
int  ai_chat_voice_deliver(HWND panel, const char *transcript_utf8, int auto_send, int force_send);

/* ---- Live dictation: the controller writes the words into the box as they arrive ---- */

/* The box's end position in the control's OWN units (what EM_SETSEL/EM_GETSEL count:
 * the box is an ANSI EDIT, so these are not UTF-16 units) and whether a space must
 * separate a new word from the draft: *need_sep (may be NULL) is 1 when the box is
 * non-empty and does not end in whitespace. 0 and *need_sep 0 for a missing panel.
 * The selection and caret are left as they were (saved and restored around the
 * measurement): nothing visibly changes until the first update writes. */
size_t ai_chat_voice_live_begin(HWND panel, int *need_sep);

/* The box's length in the control's own units, without touching the caret or the
 * selection: 0 means empty. A batch recording reads only this. */
size_t ai_chat_voice_box_chars(HWND panel);

/* 1 when the box holds anything but whitespace (what a Send would send). */
int  ai_chat_voice_box_has_text(HWND panel);

/* Replace [from, end) of the box (control units, from ai_chat_voice_live_begin or a
 * previous replace) with the UTF-8 text: EM_SETSEL(from, -1) then EM_REPLACESEL(FALSE)
 * (no undo entry), the caret ends at the end. Returns the box's new end in control
 * units. Characters outside the ANSI code page become '?' in this box, as typing does.
 * Not blocked by the typing lock. */
size_t ai_chat_voice_live_replace(HWND panel, size_t from, const char *text_utf8);

/* While on, the input swallows typing, paste, cut, clear and undo (see
 * voice_typing_swallows); Ctrl+C, arrows and Enter (which sends) still work. */
void ai_chat_voice_lock_typing(HWND panel, int on);

/* Send the box now (ai_chat_send_user_message) unless the assistant is busy: then
 * 0 and a status note that the words stay in the box. 1 when the send was started. */
int  ai_chat_voice_send_box(HWND panel);

/* ---- Conversation mode (voice_win.c's controller drives these) ---- */

/* Send the box as a turn: voice_turn 1 keeps the Auto-approve round count (a typed
 * send resets it). Never sets focus, never posts; VSS_* says what happened. */
VoiceSendStatus ai_chat_voice_send_turn(HWND panel, int voice_turn);

/* The conversation's message count: the glue takes it just before a send. */
unsigned ai_chat_voice_msg_count(HWND panel);

/* The displayed text (commands removed, as the chat shows it) of the last assistant
 * message with index >= since, malloc'd into *text (the caller secure_zero()s and
 * frees). Returns 1 when it has non-whitespace prose. *is_error is 1 when the turn
 * ended in an error reply. */
int  ai_chat_voice_reply(HWND panel, unsigned since, char **text, int *is_error);

/* 1 when nothing streams, no dispatch runs and no card waits for the user. */
int  ai_chat_voice_idle(HWND panel);

/* Exactly what the Stop branch of the Send/Stop button does (no voice_on_chat_stop). */
void ai_chat_voice_cancel_work(HWND panel);

/* The Send button shows Stop (1) or Send (0) while the chat is idle. */
void ai_chat_voice_send_caption(HWND panel, int stop);

/* The mic button's pulse follows the microphone level during a conversation: frac 0..1
 * (voice_meter_frac of the peak) sets how deep the pulse swings; the pulse itself is the
 * existing ns_motion cycle. A frac below 0 or a call with the mic idle clears it (the dictation swing). */
void ai_chat_voice_set_level(HWND panel, double frac);

/* ---- Read aloud (voice_read_win.c drives these) ---- */

/* The speakable text of the turn whose button row is item_id (chat_turn_text over the
 * panel's list, the chat's busy flag as the tail rule), malloc'd (the caller secure_zero()s
 * and frees); NULL with no panel or when the row carries no button now. */
char *ai_chat_voice_turn_text(HWND panel, int item_id);

/* The buttons under finished turns: on shows them, reading_id is the row whose glyph is
 * Stop (0 none), disabled dims them (a recording). A NULL panel does nothing. */
void ai_chat_voice_read_view(HWND panel, int on, int reading_id, int disabled);

#endif /* _WIN32 */
#endif /* NUTSHELL_AI_CHAT_H */
