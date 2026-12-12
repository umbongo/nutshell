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

/* "Change settings: Font Size 10 -> 14, Colour Scheme Onyx Synapse -> Onyx Light".
 * Only the items still PENDING (the ones the card asks about). An approval
 * change reads "raise approval to Write" or "turn on Auto-approve at Write".
 * Returns the length. */
int ai_settings_card_row(const AiSettingsPlan *p, char *out, size_t cap);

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
} AiSettingsUndoRec;

typedef struct AiSettingsUndoLog {
    int n;
    AiSettingsUndoRec recs[AIS_UNDO_RECS_MAX];
} AiSettingsUndoLog;

/* Records the APPLIED items of `p` (a policy item the caller applied live is
 * recorded too, once it is marked APPLIED). Returns how many items were
 * recorded; 0 records nothing. A 17th record drops the oldest. */
int ai_settings_undo_record(AiSettingsUndoLog *log, const char *call_id, const AiSettingsPlan *p);
AiSettingsUndoRec *ai_settings_undo_find(AiSettingsUndoLog *log, const char *call_id);

typedef struct {
    int n;
    struct {
        char key[64];
        AiSettingValue from;   /* what the setting holds now (the change's value) */
        AiSettingValue to;     /* what Undo puts back */
        int skip;              /* changed since: left as it is */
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

/* `cur` is the live Settings, `live` the displayed session's policy. Returns
 * the number of items to restore (not skipped); a record already `used` gives
 * 0 items. */
int ai_settings_undo_plan(const AiSettingsUndoRec *r, const Settings *cur, CmdPolicy live,
                          AiSettingsUndoPlan *out);

/* "Undone: Font Size 14 -> 10", plus "; Colour Scheme changed since, left as
 * it is" for each skipped item. */
int ai_settings_undo_row(const AiSettingsUndoPlan *u, char *out, size_t cap);

/* The confirmation text for an Undo that widens ("This lets the AI do more:"
 * and one line per widening item, with its widening words); 0 when none. */
int ai_settings_undo_widen_text(const AiSettingsUndoPlan *u, char *out, size_t cap);

/* Writes every non-skipped, non-live item back into `s` (ai_settings_restore).
 * Returns how many it wrote. The live item is the caller's. */
int ai_settings_undo_write(const AiSettingsUndoPlan *u, Settings *s);

#endif
