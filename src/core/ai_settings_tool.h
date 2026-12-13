/* src/core/ai_settings_tool.h -- the AI's two settings tools: the snapshot,
 * get_settings and the registration of get_settings and change_settings.
 *
 * The snapshot is built from the allow list only (ai_settings.h): it has no
 * field a secret or a never-list value could go in, so nothing it renders can
 * leak one. change_settings is registered as TOOL_WRITE with a stub execute
 * that always fails: the panel intercepts the call and decides it itself (a
 * card per change that widens what the AI may do). The stub runs only if that
 * intercept is ever missed.
 *
 * Pure and portable: no windows.h, no call into src/config/loader.c.
 * Spec: docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md (6.1, 6.7, 6.8).
 */
#ifndef NUTSHELL_AI_SETTINGS_TOOL_H
#define NUTSHELL_AI_SETTINGS_TOOL_H

#include "ai_settings.h"
#include "ai_tools.h"
#include <stddef.h>

#define AIS_ENTRY_MAX 64

#define AIS_TOOL_GET    "get_settings"
#define AIS_TOOL_CHANGE "change_settings"

typedef struct {
    int valid;
    AiSettingValue values[AIS_ENTRY_MAX];  /* index = the entry's index in ai_settings_entries() */
    char provider[64];                     /* the configured AI provider, for the model list only */
} AiSettingsSnapshot;

/* Copy the allow-listed values out of s; `live` is session_approval's value
 * (the displayed session's policy, which Settings does not hold). */
void ai_settings_snapshot_take(const Settings *s, CmdPolicy live, AiSettingsSnapshot *out);

/* Render the snapshot as text for the model, heap-allocated in *out (NUL
 * terminated, *len its length). With `key`: that one setting, with its
 * Settings tooltip. Otherwise `group` (appearance, terminal, logging,
 * startup, ai, web, voice, debug or all; NULL means all). Every rendering
 * of a group ends with the section of settings the AI cannot change.
 * Returns 0, or -1 for an unknown group or key (*out then holds the text
 * naming the valid ones, or, for a never-list key, why it is not reachable).
 * Returns -1 with *out NULL only when out of memory. */
int ai_settings_render(const AiSettingsSnapshot *snap, const char *group, const char *key,
                       char **out, size_t *len);

/* The Settings label of a never-list key, or NULL for a key not on the list. */
const char *ai_settings_never_label(const char *key);

/* get_settings. tool_data is an AiSettingsSnapshot *. Input {"group": ...} or
 * {"key": ...}; none means every group. 0 ok; -1 with the text in result_buf. */
int ai_settings_get_execute(const char *input_json, void *tool_data, volatile int *cancel_flag,
                            char **result_buf, size_t *result_len, int *was_truncated);

/* Always fails: "Not applied: the change did not reach the panel." */
int ai_settings_change_stub_execute(const char *input_json, void *tool_data,
                                    volatile int *cancel_flag, char **result_buf,
                                    size_t *result_len, int *was_truncated);

/* The one decision "register the settings tools?": 1 only while the AI
 * assistant is on, the "Let the AI change settings" switch is on and the main
 * window has given the panel its host; else 0 (no tool name reaches the
 * registry, a request body or the prompt). */
int ai_settings_tools_wanted(int ai_enabled, int switch_enabled, int host_present);

/* ai_settings_tools_register() when ai_settings_tools_wanted(); returns 1 when
 * registered, 0 when not wanted (nothing added), -1 on a NULL argument or no room. */
int ai_settings_tools_sync(AiToolRegistry *reg, AiSettingsSnapshot *snap, int ai_enabled,
                           int switch_enabled, int host_present);

/* Add get_settings (TOOL_SAFE, tool_data = snap) and change_settings
 * (TOOL_WRITE). 0 ok, -1 NULL argument or no room (nothing is left half added). */
int ai_settings_tools_register(AiToolRegistry *reg, AiSettingsSnapshot *snap);

#endif
