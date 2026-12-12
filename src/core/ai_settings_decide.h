/* src/core/ai_settings_decide.h -- parse a change_settings call, decide each
 * change's tier and the plan for the call.
 *
 * Pure and portable: no windows.h, no call into src/config/loader.c. Where a
 * rule is unclear the stricter outcome is chosen (ask, or refuse). Spec:
 * docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md (6.1, 6.3, 6.4).
 */
#ifndef NUTSHELL_AI_SETTINGS_DECIDE_H
#define NUTSHELL_AI_SETTINGS_DECIDE_H

#include "ai_settings.h"
#include "cmd_policy.h"
#include <stddef.h>

#define AIS_CHANGES_MAX 8
#define AIS_NOTE_MAX 200

typedef enum { AIS_APPLY, AIS_ASK, AIS_ASK_WIDENS, AIS_REFUSE, AIS_ALREADY } AiSettingsDecision;

typedef struct {
    char key[64];
    AiSettingValue value;
    int invalid;
    char err[160];
} AiSettingsReqItem;

typedef struct {
    int n;
    AiSettingsReqItem items[AIS_CHANGES_MAX];
    char note[AIS_NOTE_MAX + 1];
} AiSettingsRequest;

/* 0 ok; -1 the whole call is refused, with the reason in `err`. Model input is
 * untrusted: nothing here trusts a type, a length or a count. */
int ai_settings_parse(const char *input_json, AiSettingsRequest *out, char *err, size_t cap);

/* The tier of changing `e` from old_v to new_v (both may be NULL for a type
 * with no direction). Where a type has no direction the stricter of the two
 * tiers is used. */
AiSettingTier ai_settings_tier_for(const AiSettingEntry *e, const AiSettingValue *old_v,
                                   const AiSettingValue *new_v);

/* One change. `policy` is the displayed session's live policy, `attended` 1
 * when a person is in the loop. `*reason` (may be NULL) is set to a static
 * string for REFUSE, ALREADY and ASK_WIDENS, else NULL. */
AiSettingsDecision ai_settings_decide(const AiSettingEntry *e, const AiSettingValue *old_v,
                                      const AiSettingValue *new_v, CmdPolicy policy, int attended,
                                      int displayed, int enabled, int settings_open,
                                      const char **reason);

typedef enum {
    AIS_OUT_APPLIED, AIS_OUT_ALREADY, AIS_OUT_REFUSED, AIS_OUT_PENDING, AIS_OUT_NOT_APPLIED
} AiSettingsOutcome;

typedef struct {
    char key[64];
    const AiSettingEntry *e;
    AiSettingValue old_v, new_v;
    AiSettingTier tier;
    AiSettingsOutcome outcome;
    char reason[160];
    int model_unknown;
} AiSettingsPlanItem;

typedef struct AiSettingsPlan {
    int n;
    AiSettingsPlanItem items[AIS_CHANGES_MAX];
    int needs_card;
    AiSettingTier tone;
    int refused_all;
    char refused_all_reason[160];
    char note[AIS_NOTE_MAX + 1];
} AiSettingsPlan;

typedef struct {
    CmdPolicy live;
    int attended, displayed, enabled, settings_open;
} AiSettingsCtx;

/* Returns the number of items left to apply or ask (outcome PENDING). */
int ai_settings_plan_build(const AiSettingsRequest *req, const Settings *cur,
                           const AiSettingsCtx *ctx, const AiSettingsEnv *env,
                           AiSettingsPlan *out);

/* At Apply: a PENDING item whose live value no longer equals old_v becomes
 * NOT_APPLIED ("the setting changed while the card was up"). Returns the
 * items still PENDING. */
int ai_settings_plan_recheck(AiSettingsPlan *plan, const Settings *cur, CmdPolicy live);

/* Writes every PENDING non-live item into `s` through ai_settings_apply_checked()
 * (the value is checked again against `env`) and marks it APPLIED, or
 * NOT_APPLIED with the reason when the check now fails. The live item stays
 * PENDING for the caller. */
void ai_settings_plan_write(AiSettingsPlan *plan, Settings *s, const AiSettingsEnv *env);

#endif
