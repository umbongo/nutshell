/* src/core/ai_settings.h -- which settings the AI may read and change.
 *
 * The allow list (one entry per reachable setting, with its type, range or
 * values, tier per direction and the words for the model) and the never list
 * (every other config key, with the reason and the Settings page where the
 * user changes it). A native test requires every key of
 * config_setting_keys() to be in exactly one of the two, so a new config field
 * fails `make test` until someone decides its tier.
 *
 * Pure and portable: no windows.h, and no call into src/config/loader.c at
 * run time (wintest does not link it). Spec:
 * docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md (6.2 to 6.5).
 */
#ifndef NUTSHELL_AI_SETTINGS_H
#define NUTSHELL_AI_SETTINGS_H

#include "../config/config.h"
#include "cmd_policy.h"
#include "dlog_types.h"
#include <stddef.h>

/* Ordered: a higher value is stricter. */
typedef enum { AIS_TIER_A, AIS_TIER_B, AIS_TIER_C, AIS_TIER_N } AiSettingTier;

typedef enum {
    AIS_T_BOOL, AIS_T_INT, AIS_T_ENUM, AIS_T_FONT, AIS_T_THEME, AIS_T_PROFILE,
    AIS_T_POLICY, AIS_T_MODEL, AIS_T_LEVELS, AIS_T_LOGFMT
} AiSettingType;

#define AIS_VALUE_STR_MAX CFG_STR_MAX

/* A value of one setting. Bool and int: `i`. Enum: `i` is the index into the
 * entry's tokens, or -1 when the stored value is none of them (the search
 * provider "custom", a push-to-talk "Other" key). A value read from Settings
 * keeps that stored value exactly so Undo can put it back: `s` holds a stored
 * string, `raw_i` a stored int, and `has_raw` is 1. A value from the model has
 * has_raw 0 and is never accepted with i < 0.
 * Font, theme, profile, model, log format: `s`. Policy: `p`, with has_level /
 * has_auto saying which parts a parsed value carries. Debug levels: `levels`
 * for the categories in `levels_mask` (bit n = category n). A value read from
 * Settings has every part set. */
typedef struct {
    int i;
    int has_raw, raw_i;
    char s[AIS_VALUE_STR_MAX];
    CmdPolicy p;
    int has_level, has_auto;
    unsigned char levels[DLOG_CAT_COUNT];
    unsigned levels_mask;
} AiSettingValue;

#define AIS_LEVELS_ALL ((1u << DLOG_CAT_COUNT) - 1u)
#define AIS_CHOICES_MAX 16
/* AiSettingEntry.discrete */
#define AIS_D_FONT_SIZE   1
#define AIS_D_VOICE_SPEED 2

typedef struct AiSettingEntry {
    const char *key;            /* the config key (or "session_approval") */
    int sh_id;                  /* SettingsHelpId, SH_NONE (-1) when there is none */
    const char *own_label;      /* the label when sh_id is SH_NONE, else NULL */
    const char *group;          /* appearance terminal logging startup ai web voice debug */
    AiSettingType type;
    int min, max;               /* INT */
    int zero_means_never;       /* INT: 0 is also valid */
    int never_is_c;             /* INT: setting it to 0 (never) is tier C whatever the old value */
    int discrete;               /* INT: only the values ai_settings_choices() lists */
    const char *const *tokens;       /* ENUM: config words */
    const char *const *token_labels; /* ENUM: Settings labels */
    int n_tokens;
    AiSettingTier tier_up, tier_down;
    const AiSettingTier *tier_to;    /* ENUM: tier per target token, or NULL */
    const char *widens;         /* tier C: what the change widens */
    const char *desc;           /* one line for the model */
    const char *shows;          /* when it takes effect, or NULL */
    int live;                   /* 1 only for session_approval: not in Settings */
    size_t off;                 /* offset in Settings */
    size_t width;               /* 4 int, 1 unsigned char, 0 a string of `cap` bytes */
    size_t cap;
} AiSettingEntry;

const AiSettingEntry *ai_settings_entries(size_t *n);
/* The allow list, session_approval included; NULL for any other key. */
const AiSettingEntry *ai_settings_find(const char *key);

typedef struct { const char *key; const char *reason; const char *where; } AiSettingNever;
const AiSettingNever *ai_settings_never(size_t *n);
const AiSettingNever *ai_settings_never_find(const char *key);

/* The Settings label, trailing ':' dropped. */
const char *ai_settings_label(const AiSettingEntry *e);

/* Read from Settings (the live entry reads as an empty value). */
void ai_settings_get(const AiSettingEntry *e, const Settings *s, AiSettingValue *out);
int ai_settings_value_equal(const AiSettingEntry *e, const AiSettingValue *a, const AiSettingValue *b);

/* For people: "on", "14", the enum label, "Onyx Light", "Write, Auto-approve on",
 * "ai: debug, ssh: info". Returns the length; 0 for an empty text. */
int ai_settings_value_text(const AiSettingEntry *e, const AiSettingValue *v, char *out, size_t cap);

/* The index of an enum's config word (exact), or -1. */
int ai_settings_enum_parse(const AiSettingEntry *e, const char *token);

typedef struct {
    int (*font_installed)(const char *face, void *ctx);
    int (*profile_exists)(const char *name, void *ctx);
    int ai_speech_ready;
    const char *provider;
    void *ctx;
} AiSettingsEnv;

/* The values a discrete setting takes; returns how many. */
int ai_settings_choices(const AiSettingEntry *e, int out[AIS_CHOICES_MAX]);

/* 1 ok; 0 refused, with the reason and the valid values in `err`. A check that
 * needs the environment (font, profile, AI speech) refuses when `env` or its
 * callback is NULL. */
int ai_settings_check(const AiSettingEntry *e, const AiSettingValue *v, const AiSettingsEnv *env,
                      char *err, size_t cap);

/* The only way to write a value the model supplied: runs ai_settings_check()
 * and writes only when it passes (1); else returns 0 with the reason in `err`
 * and Settings untouched. A font is stored with the spelling of Nutshell's
 * list. Refuses the live entry, which is not in Settings. */
int ai_settings_apply_checked(const AiSettingEntry *e, Settings *s, const AiSettingValue *v,
                              const AiSettingsEnv *env, char *err, size_t cap);

/* Writes back a value captured by ai_settings_get() (Undo), exactly, with no
 * check: a stored value outside the token list is written as it was. Never
 * for a value from the model. Ignores the live entry. */
void ai_settings_restore(const AiSettingEntry *e, Settings *s, const AiSettingValue *v);

int ai_settings_model_name_ok(const char *name);
/* 1 known to the provider, 0 not in its list, -1 the provider has no list. */
int ai_settings_model_known(const char *provider, const char *name);
int ai_settings_log_format_ok(const char *fmt);

/* Model-supplied text for a refusal message: printable ASCII only (anything
 * else, and the quote and backslash, become '?'), at most AIS_ECHO_MAX
 * characters. `out` is always terminated; cap 0 does nothing. */
#define AIS_ECHO_MAX 40
void ai_settings_echo(const char *in, char *out, size_t cap);

#endif
