/* src/core/ai_settings_text.h -- the words of a settings change (the card, the
 * result for the model, the "Settings changed" and Undo rows) and the Undo log.
 *
 * Pure and portable: no windows.h, no call into src/config/loader.c.
 *
 * Every text shows the values as Nutshell reads them (ai_settings_value_text of
 * the plan's old and new values), never the model's wording. Text the model
 * supplied (a key it named, the `note`) is cleaned to printable ASCII, and the
 * note sits on its own line after Nutshell's closing line, labelled as the AI's
 * and in quotes, so it cannot pose as Nutshell's own text. The note never goes
 * back to the model.
 *
 * Spec: docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md (6.4.1, 6.6).
 */
#ifndef NUTSHELL_AI_SETTINGS_TEXT_H
#define NUTSHELL_AI_SETTINGS_TEXT_H

#include "ai_settings_decide.h"
#include "ai_tools.h"
#include "tool_decision.h"
#include <stddef.h>

#define AIS_CARD_DETAIL_MAX 2048

/* "Change settings: Font Size 10 -> 14, Colour Scheme Onyx Synapse -> Onyx Light":
 * every change in one line (the card itself shows one row per change). Only the
 * items still PENDING (the ones the card asks about). An approval
 * change reads "raise approval to Write" or "turn on Auto-approve at Write".
 * Returns the length. */
int ai_settings_card_row(const AiSettingsPlan *p, char *out, size_t cap);

/* The PENDING items in the order the card lists them, one approval row each:
 * a policy item that widens (tier C), any other tier C item, the other policy
 * items, then the rest; each group in the model's order. Fills idx[] with plan
 * item indexes; returns how many (row k of the card is plan item idx[k]). */
int ai_settings_card_items(const AiSettingsPlan *p, int idx[AIS_CHANGES_MAX]);

/* Row k of the card: that one change, "Font Size 10 -> 14" or "raise approval
 * to Write". 0 (and "") when k is out of range. Cut on a character boundary
 * with "..." when it does not fit. */
int ai_settings_card_item_row(const AiSettingsPlan *p, int k, char *out, size_t cap);

/* The details of row k: that item's lines. Row 0 also carries what the card as
 * a whole adds (the Session line, the way back for a widening policy and the
 * AI's note last). 0 (and "") when k is out of range. */
int ai_settings_card_item_detail(const AiSettingsPlan *p, int k, const char *provider,
                                 const char *session_label, char *out, size_t cap);

/* "This lets the AI run anything without asking:" when a pending policy item
 * would be Critical with Auto-approve on; "This lets the AI do more:" for any
 * other card holding a tier C item; NULL for a tier B card. */
const char *ai_settings_card_opening(const AiSettingsPlan *p);

/* The details: one line per fact (spec 6.6), the closing line, then the AI's
 * note last. `session_approval_for_new` is kept for the plan's signature and is
 * not used: an ai_policy_default item always reads "for new sessions", a
 * session_approval item "this session". `provider` names the model's provider;
 * `session_label` is "prod (10.0.0.5)" for the Session line. Either may be
 * NULL. Returns the length; never more than cap - 1. */
int ai_settings_card_detail(const AiSettingsPlan *p, int session_approval_for_new,
                            const char *provider, const char *session_label,
                            char *out, size_t cap);

/* What the model gets back (its tool_note): each item once. Fits `cap`; when
 * the items do not, it ends "...and N more: call get_settings to see the
 * current values." and is cut only between items. Returns the length. */
int ai_settings_result_note(const AiSettingsPlan *p, char *out, size_t cap);

/* The result for the model when a call ended without applying anything because
 * of the decision `d` (NOT_APPROVED, TOO_MANY, EXPIRED, CANCELLED, anything
 * else): "Not applied: " and why, naming the keys the call asked about (cleaned,
 * never their values). Fits `cap`. Returns the length. */
int ai_settings_not_applied_note(const AiSettingsRequest *req, ToolDecision d, char *out, size_t cap);

/* "Settings changed: Font Size 10 -> 14" for the APPLIED items; 0 (and "") when
 * none. */
int ai_settings_changed_row(const AiSettingsPlan *p, char *out, size_t cap);

/* "Not changed: AI provider (only you can change it, in Settings > ...)" for
 * the REFUSED items; 0 (and "") when nothing was refused. */
int ai_settings_refused_line(const AiSettingsPlan *p, char *out, size_t cap);

/* ---- The Undo log ---------------------------------------------------------- */

#define AIS_UNDO_RECS_MAX 16

typedef struct {
    char call_id[AI_TOOL_ID_MAX];
    int n;
    struct { char key[64]; AiSettingValue old_v, new_v; } items[AIS_CHANGES_MAX];
    int used;   /* set by the caller after it has applied the Undo */
    unsigned session_gen;   /* the plan's session generation: the live session item is
                             * restored only while that same session is displayed */
    char done_text[400];    /* the row's words after Undo (set by the caller with `used`),
                             * so a rebuilt row says what Undo did */
} AiSettingsUndoRec;

typedef struct AiSettingsUndoLog {
    int n;
    AiSettingsUndoRec recs[AIS_UNDO_RECS_MAX];
} AiSettingsUndoLog;

/* Records the APPLIED items of `p` (a policy item the caller applied live is
 * recorded too, once it is marked APPLIED) under `call_id`, with the plan's
 * session generation. Returns how many items were recorded; 0 records nothing.
 * A record with the same call id replaces the earlier one (it is not left
 * stranded, and it starts unused). A 17th record drops the oldest. */
int ai_settings_undo_record(AiSettingsUndoLog *log, const char *call_id, const AiSettingsPlan *p);
AiSettingsUndoRec *ai_settings_undo_find(AiSettingsUndoLog *log, const char *call_id);

/* The row of a record, as a rebuilt display shows it: "Settings changed: Font
 * Size 10 -> 14" while unused; once `used`, done_text (when set). Returns the
 * length. */
int ai_settings_undo_rec_text(const AiSettingsUndoRec *r, char *out, size_t cap);

typedef struct {
    int n;
    struct {
        char key[64];
        AiSettingValue from;   /* what the setting holds now (the change's value) */
        AiSettingValue to;     /* what Undo puts back */
        int skip;              /* left as it is: changed since, or other_session */
        int other_session;     /* the live approval item of another session (the displayed
                                * session is not the one the record belongs to) */
        int widens;            /* restoring it widens what the AI may do (reverse tier C) */
    } items[AIS_CHANGES_MAX];
    /* 1 when an item would move a policy (either entry) into Critical with
     * Auto-approve on (cmd_policy_needs_confirm). */
    int needs_confirm;
    /* 1 when a non-skipped item would itself widen what the AI may do (its own
     * tier in the reverse direction is C): Undo then asks the way the forward
     * change did; it never applies silently. */
    int widens;
    /* 1 when the record holds session_approval and that item is not skipped:
     * the live session policy is the caller's to restore, to `live_to`. The
     * item stays in `items` (key "session_approval"). */
    int has_live;
    CmdPolicy live_to;
} AiSettingsUndoPlan;

/* `cur` is the live Settings, `live` the displayed session's policy,
 * `session_gen` the displayed session's generation: a record made under another
 * one leaves the live session item alone (it is skipped and named, never
 * restored from `live`). Returns the number of items to restore (not skipped);
 * a record already `used` gives 0 items. */
int ai_settings_undo_plan(const AiSettingsUndoRec *r, const Settings *cur, CmdPolicy live,
                          unsigned session_gen, AiSettingsUndoPlan *out);

/* "Undone: Font Size 14 -> 10", plus "; Colour Scheme changed since, left as
 * it is" for each skipped item (an item of another session's approval reads
 * "; Approval (this session) belongs to another session, left as it is"). */
int ai_settings_undo_row(const AiSettingsUndoPlan *u, char *out, size_t cap);

/* The confirmation text for an Undo that widens ("This lets the AI do more:"
 * and one line per widening item, with its widening words); 0 when none. */
int ai_settings_undo_widen_text(const AiSettingsUndoPlan *u, char *out, size_t cap);

/* Writes every non-skipped, non-live item back into `s` (ai_settings_restore).
 * Returns how many it wrote. The live item is the caller's. */
int ai_settings_undo_write(const AiSettingsUndoPlan *u, Settings *s);

/* ---- When Undo does nothing, and why --------------------------------------------- */

typedef enum {
    AIS_UNDO_OK = 0,
    AIS_UNDO_SETTINGS_OPEN,   /* the Settings window is open */
    AIS_UNDO_SWITCH_OFF,      /* "Let the AI change settings" is off */
    AIS_UNDO_AI_OFF,          /* the AI assistant is off */
    AIS_UNDO_GONE,            /* no record (a restart, or the 17th change dropped it) */
    AIS_UNDO_DECLINED,        /* the user said No to the confirmation */
    AIS_UNDO_NOT_SAVED,       /* restored, but the config file could not be written */
    AIS_UNDO_MOVED            /* the session or the values changed while the question was up */
} AiSettingsUndoStatus;

/* The first reason an Undo click is refused, in this order: the AI assistant
 * off, the switch off, the Settings window open, no record. AIS_UNDO_OK when
 * none holds. */
AiSettingsUndoStatus ai_settings_undo_gate(int settings_open, int switch_on, int ai_enabled,
                                           int has_record);

/* The status row's words for a refusal or an outcome ("" for AIS_UNDO_OK). */
const char *ai_settings_undo_status_text(AiSettingsUndoStatus s);

#endif
