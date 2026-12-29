# AI Settings Tool Implementation Plan

*The command level called Unknown here is called Sensitive since v1.3.57.*

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The AI assistant reads Nutshell's own settings with `get_settings` and changes them with `change_settings`, applied and saved at once as Settings > Save does, with a card for every change that widens what the AI may do, Undo on every change, and a "Let the AI change settings" switch the AI can never touch.

**Architecture:** Every rule is pure code in `src/core`, natively tested: the allow-list table and value checks (`ai_settings.c`), the parse/decide/plan rules (`ai_settings_decide.c`), the snapshot, `get_settings` and tool registration (`ai_settings_tool.c`), and the card, result and Undo texts and the Undo log (`ai_settings_text.c`). The Win32 side only moves data: `window.c` owns `g_config` and exposes a host table to the AI panel, the stream thread hands a parsed request to the panel through the existing decision slot, and the chat list paints the card and the Undo row.

**Tech Stack:** C11, Win32 (MinGW cross-compile), the repo's `test_framework.h` native tests (`make test`), `wintest` under Wine, `make selftest-wine`.

**Spec:** `docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md`, approved by the maintainer by merging PR #141 on 2026-12-05, binding. "Spec §N" means: read that section and use its values and words. Section 10 holds the maintainer's decisions. Line numbers below are `main` at `d54d99f` (v1.3.23) and only help find the code.

## Global Constraints

Every implementer's brief carries this section (it is short) beside its own task section; the tasks rely on it and do not repeat it.

- **No task bumps the version or builds the release exe.** Do not run `make release` or `make` with no target. A Win32 file is compile-checked on its own with the MinGW flags: `make src/ui/<file>.o` (the `.o` is gitignored; delete it afterwards). Link errors between UI files surface at the one build after the final review, which also bumps the version (`src/ui/resource.h`, README `**Version**:`), builds, runs `make selftest-wine` and writes the Windows test log. That is the main session's job, outside these tasks.
- Both compilers use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Cast between `size_t`/`int`/`DWORD` explicitly; no local shadows a parameter; `#include <stdio.h>` wherever `snprintf` is used.
- `src/ui/*.c` is not in the native build. Every rule goes in `src/core` (or `src/config`). New `src/core/*.c` and `tests/*.c` files are picked up by the Makefile's wildcards. Every new native test function is declared and called in `tests/runner.c`.
- `wintest` links an explicit list (`WIN_TEST_SRCS`, Makefile ~line 292-350). It links `ai_prompt.c`, `ai_tools.c`, `chat_rebuild.c`, `cmd_batch.c`, `chat_approval.c` and `chat_listview.c`, but not `ai_chat*.c`, `window.c`, `settings.c`, `ai_stream.c`, `app_font.c` or `src/config/loader.c` (which must never join it: `tests/test_notice_dlg_win.c` stubs `config_setting_keys()`). So: no `src/core/ai_settings*.c` file calls a `loader.c` function at run time (`config_setting_keys()` and `settings_validate()` are called only from tests and from `window.c`); and a new core file called from a wintest-linked file goes on that list.
- Design system (CLAUDE.md "Design system rules"): no `RGB(` literal, no `MulDiv(x, dpi, 96)`, no `CreateFont`, no new `MessageBox` call site (the msgbox gate counts call sites per file).
- Secrets: no `ai_settings*` table, struct or text ever holds or names a key, password, `*_enc_preserved` blob or `tts_api_key_for` (spec §4, §6.5).
- **Line endings.** Keep each file's. CRLF among the files this plan touches: `Makefile`, `src/config/loader.c`, `src/core/ai_prompt.c`, `src/core/app_font.c`, `src/core/app_font.h`, `src/ui/ai_chat.h`. Everything else named here is LF; check any other with `file`. Before each commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone. Commit messages end with a `Models:` line and the `Co-Authored-By:` trailer (CLAUDE.md "Git commits").
- Every brief that runs `wintest` uses `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest`, in the foreground with the Bash `timeout` at 600000.

## Rulings that differ from the spec's wording (planner, 2026-12-12)

The code moved since the spec (v1.3.13 then, v1.3.23 now). Each task repeats the ruling it needs.

1. **New setting since the spec: `alt_screen_wheel`** ("nothing"/"arrows", Settings > Terminal, added v1.3.11): allow-listed, tier **B both ways** (wheel turns become arrow keys in full-screen programs; it gives the AI nothing).
2. **Auto-connect was not removed in v1.3.18**: it gained a security warning (review M1: a crafted config "can connect a profile, possibly a local one with a custom shell command, at launch"). By spec §6.3's own rule ("removes a user safeguard" is C), `auto_connect` on is **C** (widening words: "connects a saved session at every launch, without asking"), off is **A**; `auto_connect_session` is **C both ways** (it picks what auto-connect runs). Stricter than the spec's B/B.
3. **Rate limit.** `agentic_check_rate_limit` limits only `web_search` today; `read_debug_log` counts in its own context. The 4-per-message limit on `change_settings` is added to `AgenticState` beside the search counter.
4. **Card size.** An approval entry's note is `CMD_NOTE_MAX` (256) and `AiToolDecideMsg.detail` is 1024: too small for spec §6.6's details. A settings card carries its plan (heap) on its `CmdBatch`, and its details go into the chat item's note (heap, any length), not through `chat_approval_add_tool()`'s note.
5. **Result size.** The tool result is Nutshell's own `tool_note` (`AI_TOOL_PART_NOTE_MAX`, 512 bytes). The result text is built to fit; past that it ends "...and N more: call get_settings to see the current values."
6. **Order on the decision slot.** The UI answers the slot first (claims it, as `ai_chat_tool_card_answer` already does, decision 20), and only if its answer won does it apply, write the result and snapshot into the stream, then set a `settings_done` flag the thread waits for. This replaces spec §6.6 step 4's "write before answering", which races with the thread's own EXPIRED.
7. **Panel to main window.** `window.c` installs a host function table on the panel (same UI thread, direct calls) instead of a window message. The panel still never holds a `Settings` copy: `window.c` builds the plan against `g_config->settings` and applies it.
8. **What `wintest` cannot reach.** It does not link the panel, `window.c` or `settings.c`, so spec §7's wintest items about the apply function, the Settings-open refusal, re-registration and the strip are proven by native tests of the core pieces, and by the final build's `make selftest-wine` and the Windows hand checks. `wintest` covers the card and row painting in `chat_listview.c`.

## Review Focus

1. **A setting changed in Settings while a card is up**: Apply must re-read live values; an item whose live value no longer equals the card's old value is "not applied: the setting changed while the card was up" (Task 3, `test_ais_plan_recheck_stale_item`).
2. **The model sends a value as the wrong JSON type** (`"14"` for an int, `1` for a bool, a number for an enum): refused per item with the valid values, never coerced (Task 3, `test_ais_parse_wrong_types`).
3. **A relative request on an int at its bound** ("bigger" at 20): an out-of-range value is refused with the range, not clamped silently, and "already set" is reported when the value is unchanged (Task 2 `test_ais_check_ranges`, Task 3 `test_ais_decide_already_set`).
4. **The tab switches or the panel is rebuilt between the change and Undo**: Undo still finds its record by call id and restores only keys still holding the value the change set (Task 5 `test_ais_undo_plan_skips_changed`, Task 8 rebuild step).
5. **A reply in flight when the user turns the switch off or opens Settings**: the call is refused whole with the spec's words, nothing applies (Task 3 `test_ais_plan_switch_off_refuses_all`, `test_ais_plan_settings_open_refuses_all`).

---

## Task 1: The "Let the AI change settings" switch in the config

**Files:**
- Modify: `src/config/config.h` (the `Settings` struct, after `ai_tool_auto_rounds` ~line 79)
- Modify: `src/config/loader.c` (CRLF): `k_setting_keys` (~line 567), `settings_validate` (~line 615), `config_default_settings` (~line 690-720), the JSON load (~line 911, beside `ai_fullscreen_typing`), the save (~line 1434)
- Modify: `src/core/settings_help.h` (enum: `SH_AI_SETTINGS_TOOL` right after `SH_AI_TOOL_ROUNDS`), `src/core/settings_help.c` (the entry, beside `SH_AI_FULLSCREEN_TYPING` ~line 349)
- Modify: `tests/selftest/nutshell-ai-off.config`, `nutshell-ai-on.config`, `nutshell-voice-ai.config`, `nutshell-voice-conv.config`, `nutshell-voice-on.config`
- Modify: `tests/integration/NutshellIT.psm1` (~line 733, beside `ai_web_fetch_enabled = $false`), `tests/integration/Run-Integration.ps1` (~line 190, the same table)
- Test: `tests/test_config.c`, `tests/test_settings_help.c`, `tests/test_notice.c`, `tests/runner.c`

**Interfaces:**
- Produces: `int ai_settings_tool_enabled;` in `Settings` (1 = on); config key `"ai_settings_tool_enabled"` (JSON bool); `SH_AI_SETTINGS_TOOL` on `SETTINGS_PAGE_AI_BEHAVIOUR`. Later tasks read `s->ai_settings_tool_enabled`.
- Does not touch: `src/ui/` (the Settings checkbox is Task 6), `src/core/notice.c` (the notice reads `default_text`).

Spec §6.8 is the source. The switch is on by default, and on when the file lacks it. It is not an optional feature in CLAUDE.md's sense (no DLL, destination or device), so it is **not** listed by the first-run notice; the upgrade notice names it through the existing missing-key report.

- [ ] **Step 1: Write the failing tests**, following `test_config_fullscreen_typing_*` (`tests/test_config.c` ~3427-3470):
  - `test_config_settings_tool_default_on`: `config_default_settings()` gives 1; `settings_validate()` turns 7 into 1 and -1 into 1, 0 stays 0.
  - `test_config_settings_tool_roundtrip`: save with 0, the file has `"ai_settings_tool_enabled": false`; reload gives 0; the same with 1 and `true`.
  - `test_config_settings_tool_missing_reported_on`: a saved file with the key line dropped (`cfg_drop_key_line`) loads as 1, and `cfg_report_has_missing(&rep, "ai_settings_tool_enabled")` is 1.
  - In `test_config_keys_match_saved_file`: the count goes from 75 to 76, and `keys[cfg_key_index("ai_tool_auto_rounds") + 1].key` is `"ai_settings_tool_enabled"`.
  - `test_settings_help_settings_tool_entry` (`tests/test_settings_help.c`): page `SETTINGS_PAGE_AI_BEHAVIOUR`, kind `SH_KIND_SETTING`, label exactly `"Let the AI change settings"`, `default_text` `"on"`, and `text` equal to `"Let the AI change settings\n\nLets the AI assistant read and change Nutshell's settings when you ask it to. Changes that let it do more always ask you first. Off: the assistant is not offered the settings tools at all.\nDefault: on"` (match the table's existing "heading \n\n body \n Default:" form; if the neighbours' layout differs, follow theirs and say so). Add `SH_AI_SETTINGS_TOOL` to the test's id-name list (~line 93) and to its per-id default checks (the `flag =` switch ~line 315).
  - `test_notice_upgrade_settings_tool_line` (`tests/test_notice.c`, after `test_notice_upgrade_voice_tts_base_line` ~186): one missing key `ai_settings_tool_enabled` gives one item, label `"Let the AI change settings"`, value `"on"`.
  - `test_selftest_configs_complete` already fails until the five selftest configs and `NutshellIT.psm1` carry the key: run it to see it fail.
- [ ] **Step 2: Run `make test`**; expected: the new tests and `test_selftest_configs_complete` fail.
- [ ] **Step 3: Implement.** The field after `ai_tool_auto_rounds`; `CK("ai_settings_tool_enabled", NULL, NULL, SH_AI_SETTINGS_TOOL, NULL)` right after `ai_tool_auto_rounds`'s line; validate to 0/1; default 1; load with `json_obj_bool(jset, "ai_settings_tool_enabled", s->ai_settings_tool_enabled)` (the default already set means a missing key loads as 1); save beside `ai_tool_auto_rounds` in the same order as the table. Selftest configs: `"ai_settings_tool_enabled": true` after `"ai_tool_auto_rounds"`. `NutshellIT.psm1`: `ai_settings_tool_enabled = $true` beside `ai_web_fetch_enabled`; `Run-Integration.ps1`'s table the same.
- [ ] **Step 4: Run `make test`**; expected: all pass, 0 failed (baseline on automaton: 5,117 run, 3 skipped, plus the new tests).
- [ ] **Step 5: Commit** `feat(config): the "Let the AI change settings" switch, on by default`.

---

## Task 2: The allow-list table, the never list and value checks (core)

**Files:**
- Create: `src/core/ai_settings.h`, `src/core/ai_settings.c`
- Modify: `src/core/app_font.h`, `src/core/app_font.c` (both CRLF): the terminal font list moves here
- Modify: `src/ui/settings.c` (~line 100-113 `k_fonts` and its two users ~3075, ~3103): use the core list
- Test: `tests/test_ai_settings.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes: `Settings` (`src/config/config.h`) including Task 1's `ai_settings_tool_enabled`; `settings_help_get()`; `cmd_policy_*` (`src/core/cmd_policy.h`); `ui_theme_name()`/`NUM_UI_THEMES`; `ai_provider_models()` (`src/core/ai_prompt.h`); `dlog_cat_name/dlog_cat_from_name/dlog_level_name/dlog_level_from_name` (`src/core/dlog_types.h`); `app_font_snap_size()`.
- Produces (`src/core/ai_settings.h`; layouts are the implementer's, names and meanings are fixed):
  - `typedef enum { AIS_TIER_A, AIS_TIER_B, AIS_TIER_C, AIS_TIER_N } AiSettingTier;` (ordered: a higher value is stricter)
  - `typedef enum { AIS_T_BOOL, AIS_T_INT, AIS_T_ENUM, AIS_T_FONT, AIS_T_THEME, AIS_T_PROFILE, AIS_T_POLICY, AIS_T_MODEL, AIS_T_LEVELS, AIS_T_LOGFMT } AiSettingType;`
  - `#define AIS_VALUE_STR_MAX CFG_STR_MAX`
  - `typedef struct { int i; char s[AIS_VALUE_STR_MAX]; CmdPolicy p; int has_level, has_auto; unsigned char levels[DLOG_CAT_COUNT]; unsigned levels_mask; } AiSettingValue;` (`has_level`/`has_auto` and `levels_mask` say which parts a parsed value carries; a value read from `Settings` has them all set)
  - `typedef struct AiSettingEntry AiSettingEntry;` with at least: `key`, `sh_id`, `label` (own label when `sh_id` is `SH_NONE`, else NULL), `group` ("appearance", "terminal", "logging", "startup", "ai", "web", "voice", "debug"), `type`, `min`, `max`, `zero_means_never`, enum `tokens`/`token_labels`/`n_tokens`, `tier_up`, `tier_down`, an optional per-target tier array for enums, `widens` (words for tier C), `desc` (one line for the model), `shows` (when it takes effect, or NULL), `live` (1 only for `session_approval`).
  - `const AiSettingEntry *ai_settings_entries(size_t *n);` `const AiSettingEntry *ai_settings_find(const char *key);` (allow list, `session_approval` included; NULL otherwise)
  - `typedef struct { const char *key; const char *reason; const char *where; } AiSettingNever;` `const AiSettingNever *ai_settings_never(size_t *n);` `const AiSettingNever *ai_settings_never_find(const char *key);`
  - `const char *ai_settings_label(const AiSettingEntry *e);` (the Settings label, trailing ':' dropped)
  - `void ai_settings_get(const AiSettingEntry *e, const Settings *s, AiSettingValue *out);` `void ai_settings_set(const AiSettingEntry *e, Settings *s, const AiSettingValue *v);` (not for the live entry)
  - `int ai_settings_value_equal(const AiSettingEntry *e, const AiSettingValue *a, const AiSettingValue *b);`
  - `int ai_settings_value_text(const AiSettingEntry *e, const AiSettingValue *v, char *out, size_t cap);` (for people: "on"/"off", "14", the enum label, "Onyx Light", "Write, Auto-approve on", "ai: debug, ssh: info"; 0 for "" output)
  - `typedef struct { int (*font_installed)(const char *face, void *ctx); int (*profile_exists)(const char *name, void *ctx); int ai_speech_ready; const char *provider; void *ctx; } AiSettingsEnv;`
  - `int ai_settings_check(const AiSettingEntry *e, const AiSettingValue *v, const AiSettingsEnv *env, char *err, size_t cap);` 1 ok, 0 refused with the reason and the valid values in `err`
  - `int ai_settings_model_name_ok(const char *name);` `int ai_settings_model_known(const char *provider, const char *name);` (1 known, 0 not in a list, -1 the provider has no list)
  - `int ai_settings_log_format_ok(const char *fmt);`
  - In `app_font.h`: `const char *const *app_font_faces(int *count);` and `int app_font_face_known(const char *name);` (exact match, case-insensitive like the dialog's `_stricmp`).
- Does not touch: the decision rules (Task 3), the snapshot and tools (Task 4).

**What the table holds.** Spec §6.2 for the fields, §6.4's tables for every key's values and tiers, §6.4.1 for the model name, §6.5 for the never list. Rulings (planner):
- **Allow list, 46 config keys plus `session_approval`:** appearance `colour_scheme` A/A, `font` A/A, `font_size` A/A (6-20, must be one of `k_app_font_sizes`; snapping is not done for the AI: 15 is refused with the list), `ai_font` A/A (shows "after the panel is undocked or docked again"), `markdown_render_enabled` A/A, `ai_thinking_mode` A/A; terminal `scrollback_lines` B/B (shows "in tabs opened from now on"), `paste_delay_ms` B/B, `paste_confirm` up B / down **C** ("removes the guard against a pasted multi-line command"), `clear_erases_scrollback` B/B, **`alt_screen_wheel` B/B** (tokens `nothing`/`arrows`, labels "Do nothing"/"Send arrow keys"), `ssh_user_idle_timeout_mins` B/B; startup `open_session_manager_at_start` B/B, **`auto_connect` up C ("connects a saved session at every launch, without asking") / down A**, **`auto_connect_session` C/C** (type profile; widening words "chooses which saved session connects at launch"); logging and debug exactly as spec §6.4's "Logging and debugging" table (`debug_levels`, `debug_recorder_level` B/B); AI behaviour as spec's table (`ai_fullscreen_typing` up C / down A, `ai_save_reasoning` B/B, `ai_policy_default` and `session_approval` policy type, up C / down A); model `ai_custom_model` C/C; web as spec's table (`ai_search_provider` tokens `none`, `duckduckgo-api`, `duckduckgo-html` only; per-target tiers: to `none` A, from `none` or from `custom` to a built-in C, between the two built-ins B); voice as spec's table.
- **Never list, 30 keys**, each with reason and where (spec §6.5's wording): `ai_api_key`, `stt_api_key`, `tts_api_key` ("a secret"); `ai_enabled`; `ai_settings_tool_enabled` ("only you decide whether the AI may change settings", where "Settings > AI Assistant > Behaviour"); `ai_provider`, `ai_custom_url`, `ai_search_url`, `voice_stt_use_ai`, `voice_stt_provider`, `voice_stt_url`, `voice_stt_model`, `voice_stt_live_model`, `voice_tts_provider`, `voice_tts_url`, `voice_tts_base`, `voice_ai_tts_model` (endpoints and providers); `ai_system_notes`; `log_dir`, `debug_log_dir`; `host_key_verification`; `voice_input_device`, `voice_input_device_name`, `voice_windows_voice`, `voice_windows_voice_name`, `voice_ai_voice`, `voice_ai_style`, `voice_stt_language`; `foreground_colour`, `background_colour`. The `where` strings use the Settings page names from `settings_layout.c` (e.g. "Settings > AI Assistant > Provider").
- **Debug levels value**: an object of category name to level name, any subset (`{"ai":"debug"}`); `levels_mask` marks the given ones.
- **Log format**: 1-63 bytes of `%`, ASCII letters, digits, `-`, `_`, `.`, space; no `..` (spec §6.4).
- **Model name**: spec §6.4.1 shape exactly (1-63 bytes; `A-Za-z0-9-_.:/@`; not starting `-`, `/`, `.`; no `..`).
- **Env checks in `ai_settings_check`**: font and `ai_font` need `app_font_face_known()` and `env->font_installed`; `auto_connect_session` needs `env->profile_exists`; `voice_speech_engine` "ai" needs `env->ai_speech_ready` (else "AI speech is not set up: choose a provider and key in Settings > Voice"); theme only by an exact `ui_theme_name(i)` (do not use `ui_theme_find`, which returns 0 for an unknown name).

- [ ] **Step 1: Write the failing tests** in `tests/test_ai_settings.c`:
  - `test_ais_complete`: every key of `config_setting_keys()` is in exactly one of `ai_settings_find()` and `ai_settings_never_find()`; every allow and never key (except `session_approval`) is a config key; `session_approval` is the only entry with `live` set and no config key has that name; counts 47 and 30.
  - `test_ais_never_has_secrets_and_switches`: `ai_api_key`, `stt_api_key`, `tts_api_key`, `ai_enabled`, `ai_settings_tool_enabled`, `ai_provider`, `ai_custom_url`, `ai_system_notes` are in the never list; `ai_custom_model` is allowed with tier C up and down.
  - `test_ais_labels_match_config_keys`: for an entry with `sh_id` `SH_NONE`, its own label equals the config key table's label.
  - `test_ais_ranges_match_settings_help`: for every int entry with a `sh_id`, `min`/`max` equal `settings_help_get(sh_id)`'s, and `zero_means_never` equals `SH_F_ZERO_MEANS_NEVER`; for each, a `Settings` from `config_default_settings()` with the value set to min and to max survives `settings_validate()` unchanged.
  - `test_ais_get_set_roundtrip`: for every non-live entry, `ai_settings_get` then `ai_settings_set` on a second default `Settings` then `ai_settings_get` gives an equal value.
  - `test_ais_check_ranges`: `font_size` 14 ok, 15 refused and `err` names "6, 8, 10, 12, 14, 16, 18, 20"; `scrollback_lines` 99 and 50001 refused; `ai_tool_timeout_sec` 0 ok, 14 refused, 15 ok; `voice_mic_gain_db` -13 refused.
  - `test_ais_check_enums`: each enum accepts exactly its config tokens; `colour_scheme` "light" refused, "Onyx Light" ok; `ai_search_provider` "custom" refused; `voice_speech_engine` "ai" refused with `ai_speech_ready` 0 and accepted with 1.
  - `test_ais_check_env`: a font not in the list refused; in the list but `font_installed` returns 0 refused; `auto_connect_session` refused when `profile_exists` returns 0.
  - `test_ais_log_format`: `"%Y-%m-%d_%H%M%S"` ok; with `\`, `/`, `:` or `..` refused; empty refused.
  - `test_ais_model_name`: every name in `ai_provider_models(p)` for deepseek, openai, anthropic, moonshot, gemini passes; `llama3:8b`, `org/model`, `name@v1` pass; empty, 64 bytes, leading `-`, `/` or `.`, `a..b`, a space, `"`, `\`, `?`, `#`, `\x01` refused. `ai_settings_model_known("openai", <first listed>)` is 1, `("openai","gpt-unknown-9")` is 0, `("custom","x")` is -1.
  - `test_app_font_faces`: 11 faces, "Consolas" known, "consolas" known, "Comic Sans" not.
- [ ] **Step 2: Run `make test`**; expected: link failure or the new tests fail.
- [ ] **Step 3: Implement** `ai_settings.c` and the font list move (`settings.c` keeps its `font_is_installed()` Win32 check and loops over `app_font_faces()`).
- [ ] **Step 4: Run `make test`** (all pass) and `make src/ui/settings.o` (compiles clean); delete the `.o`.
- [ ] **Step 5: Commit** `feat(ai): the settings tool's allow list, never list and value checks`.

---

## Task 3: Parse, decide and plan (core)

**Files:**
- Create: `src/core/ai_settings_decide.h`, `src/core/ai_settings_decide.c`
- Test: `tests/test_ai_settings_decide.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes (Task 2, `src/core/ai_settings.h`): `AiSettingTier`, `AiSettingValue`, `AiSettingEntry`, `ai_settings_find`, `ai_settings_never_find`, `ai_settings_get`, `ai_settings_set`, `ai_settings_value_equal`, `ai_settings_check`, `AiSettingsEnv`, `ai_settings_model_known`. `tool_gate_decide()` (`src/core/tool_decision.h`), `cmd_policy_*`, `json_parse`/`json_obj_get`/`json_free`.
- Produces:
  - `#define AIS_CHANGES_MAX 8`, `#define AIS_NOTE_MAX 200`
  - `typedef enum { AIS_APPLY, AIS_ASK, AIS_ASK_WIDENS, AIS_REFUSE, AIS_ALREADY } AiSettingsDecision;`
  - `typedef struct { char key[64]; AiSettingValue value; int invalid; char err[160]; } AiSettingsReqItem;`
  - `typedef struct { int n; AiSettingsReqItem items[AIS_CHANGES_MAX]; char note[AIS_NOTE_MAX + 1]; } AiSettingsRequest;`
  - `int ai_settings_parse(const char *input_json, AiSettingsRequest *out, char *err, size_t cap);` 0 ok, -1 the whole call is refused
  - `AiSettingTier ai_settings_tier_for(const AiSettingEntry *e, const AiSettingValue *old_v, const AiSettingValue *new_v);`
  - `AiSettingsDecision ai_settings_decide(const AiSettingEntry *e, const AiSettingValue *old_v, const AiSettingValue *new_v, CmdPolicy policy, int attended, int displayed, int enabled, int settings_open, const char **reason);`
  - `typedef enum { AIS_OUT_APPLIED, AIS_OUT_ALREADY, AIS_OUT_REFUSED, AIS_OUT_PENDING, AIS_OUT_NOT_APPLIED } AiSettingsOutcome;`
  - `typedef struct { char key[64]; const AiSettingEntry *e; AiSettingValue old_v, new_v; AiSettingTier tier; AiSettingsOutcome outcome; char reason[160]; int model_unknown; } AiSettingsPlanItem;`
  - `typedef struct AiSettingsPlan { int n; AiSettingsPlanItem items[AIS_CHANGES_MAX]; int needs_card; AiSettingTier tone; int refused_all; char refused_all_reason[160]; char note[AIS_NOTE_MAX + 1]; } AiSettingsPlan;` (the struct tag is fixed: `cmd_batch.h` forward-declares it in Task 7)
  - `typedef struct { CmdPolicy live; int attended, displayed, enabled, settings_open; } AiSettingsCtx;`
  - `int ai_settings_plan_build(const AiSettingsRequest *req, const Settings *cur, const AiSettingsCtx *ctx, const AiSettingsEnv *env, AiSettingsPlan *out);` returns the number of items left to apply or ask
  - `int ai_settings_plan_recheck(AiSettingsPlan *plan, const Settings *cur, CmdPolicy live);` (at Apply: an item whose live value no longer equals `old_v` becomes `AIS_OUT_NOT_APPLIED`, reason "the setting changed while the card was up"; returns items still to apply)
  - `void ai_settings_plan_write(AiSettingsPlan *plan, Settings *s);` writes every `AIS_OUT_PENDING` non-live item into `s` and marks it `AIS_OUT_APPLIED`; the policy entry `ai_policy_default` is written through `cmd_policy_set_allowed()` then `cmd_policy_set_auto()` on a copy (spec §6.4). The live item is left `PENDING` for the caller.
- Does not touch: any text for people (Task 5), threads, the panel.

Spec §6.1 ("change_settings" input), §6.3 (the tiers and the seven rules, verbatim), §6.4 (direction for the policy entries), §6.4.1 (model). Rulings (planner):
- **Parse**: the input is an object with `changes` (array, 1-8 items, each `{key, value}`) and optional `note` (string; controls and bidi characters removed, cut to 200 bytes on a UTF-8 boundary). Refused whole (-1): not an object, `changes` missing or not an array, empty, more than 8, a key twice, an item without a string `key`. Refused per item (`invalid`, with the valid values): a value of the wrong JSON type (never coerced: `"14"` for an int, `1` for a bool, a number for an enum), a string with `\u0000`, a policy object that is empty, has a member other than `level`/`auto_approve`, an unknown level name (names are `cmd_policy_stop_name()`'s, `"none"` refused) or a non-boolean `auto_approve`. Unknown keys parse fine and are refused by the plan as N.
- **Policy merge**: an omitted `level` or `auto_approve` keeps the live value (for `session_approval` `ctx->live`; for `ai_policy_default` the `Settings` value), done in `plan_build`.
- **Direction** (rule 3): an int up or bool on uses `tier_up`; down/off `tier_down`; an enum the per-target tier when the entry has one, else `tier_up`; a policy is up when the level rises **or** Auto-approve turns on; the model is C both ways; debug levels are up when any category's level rises.
- **Rules in order inside `ai_settings_decide`**: switch off (`enabled` 0) → REFUSE "Changing settings is turned off (Settings > AI Assistant > Behaviour)."; settings open → REFUSE "The Settings window is open: make the change there, or close it and ask again."; N → REFUSE with where; equal values → ALREADY; `session_approval` and not displayed → REFUSE "Switch to that tab and ask again."; not displayed → ASK (or ASK_WIDENS for C); C → ASK_WIDENS; B → APPLY when `tool_gate_decide(TOOL_UNKNOWN, policy, attended) == TOOL_GATE_RUN`, else ASK; A → APPLY.
- **One decision per call** (rule 5): in `plan_build`, invalid and refused items are dropped and listed; if any left item is ASK or ASK_WIDENS, every left item (A included) becomes `PENDING` with `needs_card` 1 and `tone` the highest tier left. Switch off or Settings open refuses the whole call (`refused_all`).
- `model_unknown` is 1 when `ai_settings_model_known(env->provider, new)` is 0.

- [ ] **Step 1: Write the failing tests** in `tests/test_ai_settings_decide.c`:
  - `test_ais_parse_ok`: two changes and a note parse; the note's control characters are gone.
  - `test_ais_parse_refused_whole`: missing `changes`, `changes` not an array, empty, 9 changes, a duplicate key, not an object, each return -1 with a reason.
  - `test_ais_parse_wrong_types`: `{"key":"font_size","value":"14"}`, `{"key":"paste_confirm","value":1}`, `{"key":"colour_scheme","value":3}`, a `\u0000` inside a font string: each item `invalid`, the call still 0.
  - `test_ais_parse_policy`: `{"level":"write"}` ok with `has_auto` 0; `{"auto_approve":true}` ok; `{}`, `{"level":"bogus"}`, `{"level":"none"}`, `{"auto_approve":"yes"}`, `{"level":"read","x":1}` invalid.
  - `test_ais_decide_tiers`: A applies at every policy; C asks-widens under `{critical, critical}` (Critical with Auto-approve) and unattended; B applies only where `tool_gate_decide(TOOL_UNKNOWN, ...)` runs (Auto-approve on at Unknown and not attended), else asks.
  - `test_ais_decide_direction`: `logging_enabled` on C, off B; `ai_max_context_lines` up C, down A; `ai_web_fetch_enabled` on C, off A; `ai_search_provider` none→duckduckgo-api C, duckduckgo-api→duckduckgo-html B, →none A, custom→duckduckgo-api C; `auto_connect` on C, off A; `auto_connect_session` C both ways; `alt_screen_wheel` B both ways; `ai_custom_model` C both ways.
  - `test_ais_decide_policy`: for both `ai_policy_default` and `session_approval`: raised level C; Auto-approve on C; lower level with Auto-approve turned on C; lower level, Auto-approve unchanged or off, A; all of it also with the current policy Critical with Auto-approve.
  - `test_ais_decide_background`: not displayed: an A change asks; `session_approval` refused with "Switch to that tab".
  - `test_ais_decide_already_set`: equal value gives ALREADY.
  - `test_ais_decide_never`: every never key, `ai_settings_tool_enabled` with true and false included, refuses whatever the value, at every policy.
  - `test_ais_plan_mixed_takes_highest`: font_size (A) + logging_enabled on (C) gives `needs_card`, `tone` C, both `PENDING`; font_size alone applies (`needs_card` 0).
  - `test_ais_plan_drops_refused`: an unknown key, `ai_provider` and an invalid value are refused with reasons; the rest go on.
  - `test_ais_plan_switch_off_refuses_all` and `test_ais_plan_settings_open_refuses_all`: `refused_all` with the spec's words, nothing `PENDING`.
  - `test_ais_plan_recheck_stale_item`: build with font_size 10→14 and logging on; change `cur.font_size` to 12; recheck marks font_size `NOT_APPLIED` with "the setting changed while the card was up", logging still `PENDING`.
  - `test_ais_plan_write`: after write, `Settings` holds the new values, the items read `APPLIED`; `ai_policy_default` written through the policy setters (`cmd_policy_auto_on` matches); the live item stays `PENDING`; the model item has `model_unknown` set for an unlisted name.
- [ ] **Step 2: Run `make test`**; expected: the new tests fail.
- [ ] **Step 3: Implement** `ai_settings_decide.c`.
- [ ] **Step 4: Run `make test`**; expected: all pass.
- [ ] **Step 5: Commit** `feat(ai): parse, decide and plan a settings change`.

---

## Task 4: The snapshot, `get_settings`, registration and the stream's fields (core)

**Files:**
- Create: `src/core/ai_settings_tool.h`, `src/core/ai_settings_tool.c`
- Modify: `src/core/ai_tools.h`, `src/core/ai_tools.c` (the prompt note, beside `ai_debug_tool_prompt_note` ~line 1101)
- Modify: `src/core/ai_prompt.c` (CRLF; `ai_build_system_prompt_ex` ~line 301 and the debug note ~line 665)
- Modify: `src/core/ai_agentic.h`, `src/core/ai_agentic.c` (`AgenticState`, `agentic_check_rate_limit`, `agentic_record_tool_call`)
- Modify: `src/core/ai_stream.h`, `src/core/ai_stream.c` (fields, `ai_stream_copy_tools`, two helpers)
- Modify: `src/ui/ai_chat_send.c` (~line 285: the one `ai_stream_copy_tools` call passes `NULL` for the new argument; Task 6 wires it)
- Test: `tests/test_ai_settings_tool.c` (new), `tests/test_ai_stream.c` (existing calls of `ai_stream_copy_tools`), `tests/runner.c`

**Interfaces:**
- Consumes (Task 2): `ai_settings_entries`, `ai_settings_get`, `ai_settings_value_text`, `ai_settings_label`, `ai_settings_never`, `ai_settings_model_known`; `settings_help_get(sh_id)->text`; `ai_provider_models()`; `ai_tools_register`, `ai_tools_find`, `ai_tools_serialize_anthropic/openai`.
- Produces:
  - `#define AIS_ENTRY_MAX 64`
  - `typedef struct { int valid; AiSettingValue values[AIS_ENTRY_MAX]; char provider[64]; } AiSettingsSnapshot;` (index = the entry's index in `ai_settings_entries()`)
  - `void ai_settings_snapshot_take(const Settings *s, CmdPolicy live, AiSettingsSnapshot *out);`
  - `int ai_settings_render(const AiSettingsSnapshot *snap, const char *group, const char *key, char **out, size_t *len);` (heap; 0 ok, -1 unknown group or key, with a text saying the valid ones)
  - `int ai_settings_get_execute(const char *input_json, void *tool_data, volatile int *cancel_flag, char **result_buf, size_t *result_len, int *was_truncated);` (`tool_data` is an `AiSettingsSnapshot *`)
  - `int ai_settings_change_stub_execute(...)` same signature: always fails with "Not applied: the change did not reach the panel." (runs only if the panel's intercept is ever missed; the call is `TOOL_WRITE`, so a card asked first)
  - `#define AIS_TOOL_GET "get_settings"`, `#define AIS_TOOL_CHANGE "change_settings"`
  - `int ai_settings_tools_register(AiToolRegistry *reg, AiSettingsSnapshot *snap);` adds both (get `TOOL_SAFE`, change `TOOL_WRITE`); 0 ok, -1 full or NULL
  - `const char *ai_settings_tool_prompt_note(void);` (in `ai_tools.c`, so `wintest`, which links `ai_prompt.c` and `ai_tools.c`, needs no new source)
  - `#define AI_TOOL_SETTINGS_CHANGE_MAX 4` (in `ai_agentic.h` or `ai_tools.h`)
  - On `AiStream`: `AiSettingsSnapshot settings_snap; char settings_result[AI_TOOL_PART_NOTE_MAX]; volatile int settings_done;`
  - `void ai_stream_copy_tools(AiStream *s, const AiToolRegistry *reg, unsigned gen, const WebSearchContext *search, const WebFetchContext *fetch, const DebugLogToolContext *debug, const AiSettingsSnapshot *settings);` (a tool whose `tool_data == settings` is rebound to `&s->settings_snap`, which gets a copy; NULL leaves it out)
  - `void ai_stream_settings_done_set(AiStream *s);` `int ai_stream_settings_done(const AiStream *s);` (`__atomic` store/load, sequentially consistent, like `tool_decision.c`)
- Does not touch: the panel's registration (`ai_chat_register_tools`) or the decide path (Tasks 6, 7).

Spec §6.1 (both tools, input and output), §6.7 (the prompt note, verbatim), §6.8 (registration only with the switch on). Rulings (planner):
- `get_settings` input: `{"group": ...}` with spec §6.1's groups (default `all`) or `{"key": "<config key>"}`; the key form adds the entry's `settings_help` tooltip text. Output lines: key, label, current value, type with allowed values or range, the tier in words per direction ("applies at once", "asks unless Auto-approve", "always asks"), the description, and `shows` when set. For `ai_custom_model`, the known list of the snapshot's provider. A closing "Not changeable by you" section lists every never key by label with `where`. The result is data (content), as any tool's.
- Tool descriptions and schemas are short (each schema under `AI_TOOL_SCHEMA_MAX` 2048, description under 512): `change_settings`'s schema names `changes` (array of `{key, value}`, `maxItems` 8) and `note`.
- The prompt note is added by `ai_build_system_prompt_ex` when the registry it is given holds `get_settings` (`ai_tools_find`), no new parameter.
- Rate limit: `agentic_check_rate_limit` refuses the fifth `change_settings` of one stream with "Settings change limit reached (4 per message). Ask the user to send a new message if more changes are needed."; `agentic_record_tool_call` counts it.

- [ ] **Step 1: Write the failing tests** in `tests/test_ai_settings_tool.c`:
  - `test_ais_snapshot_no_secret`: a default `Settings` with every secret field (`ai_api_key`, `stt_api_key`, `tts_api_key`, `tts_api_key_for`, the three `*_enc_preserved`) and `ai_system_notes`, `ai_custom_url`, `voice_tts_url`, `log_dir` filled with the sentinel `"SENTINEL-7f3a"`: `memmem` over the whole `AiSettingsSnapshot` finds no sentinel; `ai_settings_render` for every group and for every entry key one at a time finds none either.
  - `test_ais_render_groups`: `group "appearance"` lists `font_size` with its value; `group "bogus"` returns -1 naming the groups; `key "font_size"` includes the Font Size tooltip text; `key "ai_api_key"` is refused and points to the never section; `all` ends with the never section listing "AI provider".
  - `test_ais_render_model_list`: with provider "openai" the `ai_custom_model` line carries the openai list; with "custom" it says any name of the right shape.
  - `test_ais_register_both`: registers two tools, get SAFE with `tool_data == snap`, change WRITE; `ai_tools_validate_schemas()` passes; with web_search, web_fetch, read_debug_log and run_command also registered the count is 6, within `AI_TOOL_MAX`.
  - `test_ais_change_stub_refuses`: the stub returns failure with its text.
  - `test_ais_switch_off_absent`: a registry built without `ai_settings_tools_register` serialised for "anthropic", "openai", "deepseek", "gemini" and "custom" holds neither tool name; `ai_build_system_prompt_ex` with that registry does not contain the prompt note; with the tools registered both names appear and the note does.
  - `test_ais_rate_limit`: four `change_settings` pass, the fifth is refused with the text; `web_search`'s limit is unchanged.
  - In `tests/test_ai_stream.c`: `test_ai_stream_copy_tools_settings`: a registry from `ai_settings_tools_register(&reg, &panel_snap)` copied into a stream rebinds `get_settings`'s `tool_data` to `&s->settings_snap` holding a copy; `ai_stream_settings_done` is 0 on a new stream and 1 after `_set`.
- [ ] **Step 2: Run `make test`**; expected: the new tests fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `make test`** (all pass), `make src/ui/ai_chat_send.o` (clean; delete the `.o`), and `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest` (it links `ai_prompt.c` and `ai_tools.c`; expected: passes as before, 312 run, 8 skipped after PR #138, plus any added since).
- [ ] **Step 5: Commit** `feat(ai): get_settings, the settings snapshot and tool registration`.

---

## Task 5: Card, result and Undo texts, and the Undo log (core)

**Files:**
- Create: `src/core/ai_settings_text.h`, `src/core/ai_settings_text.c`
- Test: `tests/test_ai_settings_text.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes (Tasks 2, 3): `AiSettingsPlan`, `AiSettingsPlanItem`, `AiSettingsOutcome`, `AiSettingTier`, `ai_settings_label`, `ai_settings_value_text`, `ai_settings_get`, `ai_settings_value_equal`, `ai_settings_find`; `cmd_policy_stop_label`, `cmd_policy_needs_confirm`, `cmd_policy_auto_on`; `AI_TOOL_PART_NOTE_MAX`.
- Produces:
  - `#define AIS_CARD_DETAIL_MAX 2048`
  - `int ai_settings_card_row(const AiSettingsPlan *p, char *out, size_t cap);`
  - `const char *ai_settings_card_opening(const AiSettingsPlan *p);` ("This lets the AI run anything without asking:", "This lets the AI do more:", or NULL for a tier B card)
  - `int ai_settings_card_detail(const AiSettingsPlan *p, int session_approval_for_new, const char *provider, const char *session_label, char *out, size_t cap);`
  - `int ai_settings_result_note(const AiSettingsPlan *p, char *out, size_t cap);` (fits `cap`, normally `AI_TOOL_PART_NOTE_MAX`)
  - `int ai_settings_changed_row(const AiSettingsPlan *p, char *out, size_t cap);` ("Settings changed: Font size 10 -> 14")
  - `int ai_settings_refused_line(const AiSettingsPlan *p, char *out, size_t cap);` ("Not changed: AI provider (only you can change it, in Settings > AI Assistant > Provider)"; 0 when nothing was refused)
  - `#define AIS_UNDO_RECS_MAX 16`
  - `typedef struct { char call_id[AI_TOOL_ID_MAX]; int n; struct { char key[64]; AiSettingValue old_v, new_v; } items[AIS_CHANGES_MAX]; int used; } AiSettingsUndoRec;`
  - `typedef struct AiSettingsUndoLog { int n; AiSettingsUndoRec recs[AIS_UNDO_RECS_MAX]; } AiSettingsUndoLog;` (oldest dropped when full)
  - `int ai_settings_undo_record(AiSettingsUndoLog *log, const char *call_id, const AiSettingsPlan *p);` (records only `APPLIED` items)
  - `AiSettingsUndoRec *ai_settings_undo_find(AiSettingsUndoLog *log, const char *call_id);`
  - `typedef struct { int n; struct { char key[64]; AiSettingValue to; int skip; } items[AIS_CHANGES_MAX]; int needs_confirm; int has_live; } AiSettingsUndoPlan;`
  - `int ai_settings_undo_plan(const AiSettingsUndoRec *r, const Settings *cur, CmdPolicy live, AiSettingsUndoPlan *out);` (returns items to restore)
  - `int ai_settings_undo_row(const AiSettingsUndoPlan *u, char *out, size_t cap);` ("Undone: Font size 14 -> 10", plus "; Colour Scheme changed since, left as it is")
  - `int ai_settings_undo_write(const AiSettingsUndoPlan *u, Settings *s);` writes every non-skipped, non-live item back into `s` (`ai_policy_default` through the policy setters); returns how many it wrote. The live item is the caller's.
- Does not touch: threads, the panel, the list view.

Spec §6.6 is the source of every word: "The card", "The approval card's words" (each line and its condition, verbatim facts; wording may be polished, no fact dropped), the model card's details and the not-in-the-list line (§6.4.1), "What the user sees", "Undo", "What the model gets back". Rulings (planner):
- The AI's note goes last in the details, labelled "The AI's note: ".
- The result note names each item once: "Applied: font_size 10 -> 14." / "Already set: ..." / "Refused: ai_provider (only the user can change it, in Settings > AI Assistant > Provider)." / "Not applied: the user did not approve." (or "the card expired", "the reply was stopped", "the setting changed while the card was up"), plus the `shows` words for an applied item. Past `cap` it ends "...and N more: call get_settings to see the current values." and is never cut mid-word.
- An `ai_policy_default` item in the details says "for new sessions"; a `session_approval` item says "this session" and adds the line "Session: <session_label>".
- Undo `needs_confirm` is 1 when an item would move a policy (either entry) into Critical with Auto-approve on (`cmd_policy_needs_confirm(current, target)`); `has_live` is 1 when the record holds `session_approval`. An item whose current value no longer equals the record's `new_v` is `skip`. A record already `used` gives 0 items.

- [ ] **Step 1: Write the failing tests** in `tests/test_ai_settings_text.c` (build plans with Task 3's `ai_settings_plan_build`):
  - `test_ais_text_row_and_detail`: font_size 10→14 and colour_scheme "Onyx Synapse"→"Onyx Light": row is "Change settings: Font size 10 -> 14, Colour Scheme Onyx Synapse -> Onyx Light"; details have one line per change and the AI's note last.
  - `test_ais_text_widening_words`: a C item's details carry its `widens` words; the opening is "This lets the AI do more:"; a B-only card has NULL opening.
  - `test_ais_text_approval_lines`: one test per spec §6.6 condition: level up with Auto-approve off gives "Approval level Read -> Write, this session" and "each one still waits for your approval"; Auto-approve on gives "Auto-approve on at Write" and "Anything above Write is blocked"; Critical with Auto-approve gives the opening "This lets the AI run anything without asking:" and "including ones that can destroy data"; `session_approval` adds "Session: prod (10.0.0.5)"; the last line before the note is always "You can lower it again with Undo or on the status strip. Approve only if you asked for this in your own words."; each line is absent when its condition does not hold.
  - `test_ais_text_model_card`: "AI model gpt-4o -> gpt-5 (openai). Every later message, with the terminal text, goes to this model."; the "Not in Nutshell's list of openai models: check the spelling." line only when `model_unknown`.
  - `test_ais_text_result_outcomes`: one result per outcome (applied with `shows`, already set, refused with where, each not-applied reason).
  - `test_ais_text_result_fits`: 8 applied changes with long profile names fit in 512 bytes and end with the "...and N more" line.
  - `test_ais_text_changed_and_refused_rows`.
  - `test_ais_undo_record_find`: records only applied items; the 17th record drops the oldest; find by call id.
  - `test_ais_undo_plan_skips_changed`: a key changed since is `skip` and the row says it was left as it is.
  - `test_ais_undo_plan_confirm`: undoing a lowering from Critical-with-Auto-approve back to it sets `needs_confirm`; undoing a raise does not.
  - `test_ais_undo_used_once`: a `used` record plans nothing.
  - `test_ais_undo_write`: after a font_size and an `ai_policy_default` change, `ai_settings_undo_write` restores both into a `Settings`, skips a skipped item and leaves a `session_approval` item alone.
- [ ] **Step 2: Run `make test`**; expected: the new tests fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `make test`**; expected: all pass.
- [ ] **Step 5: Commit** `feat(ai): card, result and Undo texts for settings changes`.

---

## Task 6: The host, the shared apply function, the switch in Settings and registration (Win32)

**Files:**
- Modify: `src/ui/window.c`: the tail of `on_settings_clicked_page()` (~2599-2709) becomes a function; `create_ai_chat()` (~2733); the host functions
- Modify: `src/ui/settings.c` (the checkbox on the AI Behaviour page, beside `IDC_AI_FULLSCREEN_TYPING` ~3374 and its read-back ~4760; `settings_dlg_is_open()` beside `s_open` ~4987), `src/ui/settings_dlg.h`
- Modify: `src/ui/ai_chat.h` (CRLF), `src/ui/ai_chat.c` (`ai_chat_update_tools` ~2595), `src/ui/ai_chat_internal.h` (`AiChatData` fields; `ai_chat_register_tools` prototype ~652), `src/ui/ai_chat_send.c` (`ai_chat_register_tools` ~41; the launch ~285)
- Modify: the resource id header where `IDC_AI_FULLSCREEN_TYPING` is defined (a new `IDC_AI_SETTINGS_TOOL`)
- Test: `tests/test_ai_settings_tool.c` only if a core helper is added; otherwise this task is verified by compile checks and `make test`.

**Interfaces:**
- Consumes: Task 5's `AiSettingsUndoRec`, `AiSettingsUndoPlan`, `ai_settings_undo_plan`, `ai_settings_undo_write`; Task 1's `ai_settings_tool_enabled` and `SH_AI_SETTINGS_TOOL`; Task 3's `AiSettingsRequest`, `AiSettingsCtx`, `AiSettingsPlan`, `ai_settings_plan_build`, `ai_settings_plan_recheck`, `ai_settings_plan_write`, `AiSettingsEnv`; Task 4's `AiSettingsSnapshot`, `ai_settings_snapshot_take`, `ai_settings_tools_register`, the new `ai_stream_copy_tools` argument.
- Produces:
  - In `settings_dlg.h`: `int settings_dlg_is_open(void);`
  - In `window.c`: `static void apply_settings_now(HWND parent, int ai_was_enabled);` holding everything Save's caller ran after the dialog closed (dlog_configure, `apply_terminal_settings` per tab, `ai_feature_on/off`, `voice_feature_apply`, theme, menu, renderer, fonts, the panel's setters, `send_size_why`, repaints). `on_settings_clicked_page()` calls it, so Save behaves exactly as before.
  - In `ai_chat.h`: 
    ```c
    typedef struct AiSettingsHost {
        void (*snapshot)(AiSettingsSnapshot *out, CmdPolicy live, void *ctx);
        int  (*plan)(const AiSettingsRequest *req, const AiSettingsCtx *c, AiSettingsPlan *out, void *ctx);
        int  (*recheck)(AiSettingsPlan *p, CmdPolicy live, void *ctx);
        int  (*apply)(AiSettingsPlan *p, void *ctx);     /* 1 applied and saved, 0 applied but not saved */
        int  (*undo_plan)(const AiSettingsUndoRec *r, CmdPolicy live, AiSettingsUndoPlan *out, void *ctx);
        int  (*undo_apply)(const AiSettingsUndoPlan *u, void *ctx);   /* 1 saved, 0 not saved */
        int  (*settings_open)(void *ctx);
        void (*session_label)(char *out, size_t cap, void *ctx);
        void (*provider)(char *out, size_t cap, void *ctx);
        void *ctx;
    } AiSettingsHost;
    void ai_chat_set_settings_host(HWND hwnd, const AiSettingsHost *host);
    ```
    (the panel keeps a copy; Task 8's Undo uses `undo_plan`/`undo_apply`)
  - `ai_chat_update_tools(HWND, const char *search_provider, const char *search_url, int max_search_results, int web_fetch_enabled, int settings_tool_enabled)`; `ai_chat_register_tools(AiChatData *d, ..., int web_fetch_enabled, int settings_tool_enabled)`; `AiChatData` gains `int settings_tool_enabled; AiSettingsSnapshot settings_snap; AiSettingsHost settings_host; int has_settings_host;`.
- Does not touch: the stream thread and the decide handler (Task 7), the list view (Task 8).

Spec §6.6 "Applying", "Saving"; §6.8 "Where", "How it gates the two tools". Rulings (planner):
- **The shared function takes `ai_was_enabled`, not a `Settings` copy**: that is all the tail reads of the old settings today, and a copy would duplicate the secrets. `ai_enabled` is never reachable by the tool, so the tool path passes the current value.
- **The host lives in `window.c`** (static functions, `ctx` unused): `plan` fills an `AiSettingsEnv` (`font_installed` with the same `EnumFontFamiliesEx` check `settings.c` uses; move that helper to a shared place in `src/ui` if needed, no copy; `profile_exists` via `config_find_profile_by_name`; `ai_speech_ready` = `voice_ais_resolve(&g_config->settings, &t, NULL, 0)`; `provider` = `ai_provider`) and calls `ai_settings_plan_build(req, &g_config->settings, ctx, &env, out)`. `apply` calls `ai_settings_plan_write(p, &g_config->settings)`, `settings_validate(&g_config->settings)`, `apply_settings_now(parent, g_config->settings.ai_enabled)`, then `config_save(g_config, active_config_path())`; a failed save returns 0 and keeps the change (no notice; spec §6.6 "Saving"). `undo_plan` is `ai_settings_undo_plan(r, &g_config->settings, live, out)`; `undo_apply` is `ai_settings_undo_write` then the same validate, `apply_settings_now`, save. `settings_open` is `settings_dlg_is_open()`. `session_label` is "<profile name> (<host>)" of `g_active_session`. Installed on the panel in `create_ai_chat()` after `ai_chat_show`.
- **Registration**: `ai_chat_register_tools` adds `ai_settings_tools_register(&d->tool_registry, &d->settings_snap)` after the web tools when `settings_tool_enabled` is 1; nothing otherwise. Every `ai_chat_update_tools` caller passes `g_config->settings.ai_settings_tool_enabled`, so Save re-registers at once (no restart).
- **Snapshot at launch**: in the launch (~285), when `use_tools` and the registry holds `get_settings`, call `host.snapshot(&d->settings_snap, d->approval_q.policy, ctx)` and pass `&d->settings_snap` to `ai_stream_copy_tools`.
- **The checkbox**: `make_check2(nd, IDC_AI_SETTINGS_TOOL, SH_AI_SETTINGS_TOOL)` on `SETTINGS_PAGE_AI_BEHAVIOUR` below the tool timeout and rounds (spec §6.8); Save reads it back like `ai_fullscreen_typing`. If the page's layout needs one more row (`settings_layout.c`), add it there with its test.

- [ ] **Step 1: Write the failing test** only for any core helper this task adds (e.g. if the env is built in core); otherwise skip to Step 3 and say so in the report.
- [ ] **Step 2: Run `make test`**.
- [ ] **Step 3: Implement** the refactor first (Save unchanged in behaviour), then the switch, the host, registration and the launch snapshot.
- [ ] **Step 4: Verify**: `make test` (all pass); `make src/ui/window.o src/ui/settings.o src/ui/ai_chat.o src/ui/ai_chat_send.o` (each compiles clean; delete the `.o` files). Read the diff of `on_settings_clicked_page` once more: every line of the old tail is in `apply_settings_now`, in the same order.
- [ ] **Step 5: Commit** `feat(ai): the settings host, the shared Save apply and the switch in Settings`.

---

## Task 7: `change_settings` from the stream to an applied change (Win32)

**Files:**
- Modify: `src/ui/ai_chat_stream.c` (the tool loop ~742-860: after the rate-limit check, before the generic `asks` path; `stream_post_tool_decide` ~60)
- Modify: `src/ui/ai_chat_internal.h` (`AI_TOOL_DECIDE_SETTINGS` beside `AI_TOOL_DECIDE_ASK` ~520; `AiToolDecideMsg` gains `AiSettingsRequest *settings` (heap, the receiver frees); exported policy helpers)
- Modify: `src/ui/ai_chat_dispatch.c` (`ai_chat_on_tool_decide` ~436; `ai_chat_tool_card_answer` ~399 for Apply/Don't apply on a settings card)
- Modify: `src/ui/ai_chat_status.c` (`apply_policy_change` ~36 becomes `ai_chat_apply_policy_change`, non-static; the `MessageBoxA` in `ai_chat_request_policy_change` moves into `int ai_chat_confirm_critical_auto(HWND hwnd)`, same single call site)
- Modify: `src/core/cmd_batch.h`, `src/core/cmd_batch.c` (`CmdBatch` gains `struct AiSettingsPlan *settings_plan;`, freed by `cmd_batch_release`)
- Modify: `src/core/ai_prompt.h` (`AiSessionState` gains `struct AiSettingsUndoLog *settings_undo;`, heap, NULL until the first change; freed wherever `cmd_run_log_free(&...run_log)` is called)
- Test: `tests/test_cmd_batch.c` (release frees the plan), native tests for any logic moved to core

**Interfaces:**
- Consumes: Task 3's parse/plan types; Task 4's `AI_TOOL_SETTINGS_CHANGE_MAX` limit, `AiStream.settings_result`, `settings_snap`, `ai_stream_settings_done_set/_done`, `AIS_TOOL_CHANGE`; Task 5's `ai_settings_card_row`, `ai_settings_card_detail`, `ai_settings_card_opening`, `ai_settings_result_note`, `ai_settings_changed_row`, `ai_settings_refused_line`, `ai_settings_undo_record`; Task 6's `AiSettingsHost` (`d->settings_host`), `d->settings_tool_enabled`.
- Produces: `void ai_chat_apply_policy_change(AiChatData *d, CmdPolicy next);` `int ai_chat_confirm_critical_auto(HWND hwnd);` (1 = Yes); a settings card is a tool `CmdBatch` with `settings_plan` non-NULL; the chat row after a change is a `CHAT_ITEM_STATUS` with the changed-row text (Task 8 turns it into a row with Undo).
- Does not touch: `chat_listview.c` (Task 8).

Spec §6.6 "Threads", "Applying", "Saving", "What the model gets back"; §6.3 rules; §6.4 (approval changes applied by the code the existing controls use; `session_gen` and the policy-unchanged checks); §6.10 (debug log). Rulings (planner):
- **Stream thread**, for a call named `change_settings` that the stream's registry holds: count it against the rate limit (Task 4); `ai_settings_parse()`; a whole-call refusal returns at once with that reason as the result note, no post; otherwise publish the slot, post `AI_TOOL_DECIDE_SETTINGS` with the heap request (a failed post frees it and answers NOT_APPROVED), then poll exactly as `stream_ask_tool` does. On `RUN` or `APPROVED`, wait (poll every `AI_TOOL_DECIDE_POLL_MS`, stop early on abort) for `ai_stream_settings_done()`, then the result is `tool_note = s->settings_result`, `content` NULL, not an error. On `NOT_APPROVED`, `EXPIRED`, `CANCELLED`, `TOO_MANY` the result note is "Not applied: " plus why, built from the parsed request without values. The generic card path is never taken for it.
- **Panel, `AI_TOOL_DECIDE_SETTINGS`**: find the stream and owner as the ASK path does; `displayed`, `attended` (`!displayed || capped`) and the live policy as there; `ctx.enabled = d->settings_tool_enabled`, `ctx.settings_open = host.settings_open()`; no host (`has_settings_host` 0) refuses whole. Build the plan through `host.plan`.
  - No item left, or none needs a card: **claim first** with `tool_decision_answer(..., TOOL_DECISION_RUN)`; only if that returns `RUN` apply (`host.apply`, then the live item, below), record Undo (`ai_settings_undo_record` on the owner's log, by call id), write `ai_settings_result_note` into `stream->settings_result`, refresh `stream->settings_snap` with `host.snapshot`, then `ai_stream_settings_done_set(stream)`; append the changed row and, if any, the refused line; count a B item that ran without a card with `ai_tool_rounds_ran_unattended` as the ASK path does.
  - A card: a tool `CmdBatch` as the ASK path builds it, with `settings_plan` (heap copy) set, the row from `ai_settings_card_row`, the item note from `ai_settings_card_detail` (any length; not through `chat_approval_add_tool`'s 256-byte note: pass `""` there and set the item's note with `chat_msg_set_note`).
  - **Apply** on that card: in `ai_chat_tool_card_answer`, when `batch->settings_plan` is set, claim the slot with APPROVED first; only on a won claim: `host.recheck(plan, live)`, apply, the live item, Undo record, result, snapshot, done flag, rows. **Don't apply**: answer NOT_APPROVED; the thread builds the note.
  - **The live item** (`session_approval`): applied with `ai_chat_apply_policy_change(d, next)` (the card is the confirmation: no message box), only if `d->session_gen` equals the value saved when the card went up and `d->approval_q.policy` equals the plan's `old_v.p`; otherwise its outcome is NOT_APPLIED "the session changed while the card was up". Save `session_gen` on the batch when the card is posted (add a field to `CmdBatch` beside `settings_plan`).
  - The host's `apply` re-enters the panel through `apply_settings_now` (the panel's setters): call it after the handler has finished with its batch and item pointers, and re-read `d` from the window afterwards as `ai_chat_request_policy_change` does.
- **Debug log** (spec §6.10): `ai.settings_change` at Info with stream, keys, each tier, the decision and the outcome; values only at Debug.

- [ ] **Step 1: Write the failing test**: `test_cmd_batch_release_frees_settings_plan` (`tests/test_cmd_batch.c`): a batch with a heap `settings_plan` released through `cmd_batch_release` (run under `make test SAN=1` to see no leak). Add a native test for any rule you move into core while writing this task.
- [ ] **Step 2: Run `make test`**; expected: the new test fails to compile (no field).
- [ ] **Step 3: Implement** in this order: the core fields; `ai_chat_status.c`'s two exports (the msgbox gate count for that file must stay the same); the stream thread; the panel handler; the card answer.
- [ ] **Step 4: Verify**: `make test` and `make test SAN=1` (all pass; `test_ui_tokens_msgbox_gate` passes unchanged); `make src/ui/ai_chat_stream.o src/ui/ai_chat_dispatch.o src/ui/ai_chat_status.o src/ui/ai_chat.o` (clean; delete the `.o` files); `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest` (it links `cmd_batch.c`; passes as before).
- [ ] **Step 5: Commit** `feat(ai): change_settings applies through the panel, with a card when it widens`.

---

## Task 8: The card's look, the Undo row and Undo (Win32)

**Files:**
- Modify: `src/core/chat_msg.h`, `src/core/chat_msg.c` (item flags: `u.cmd.settings` (a settings card row) and `u.cmd.settings_tone` (an `AiSettingTier`); a status item's `undo_call_id` and `undo_state` (0 none, 1 Undo shown, 2 undone))
- Modify: `src/ui/chat_listview.c` (the card header ~3060, footer ~3121-3156: labels and tone; the status row's Undo button and hit-testing, `ns_hover` ids), `src/ui/chat_listview.h` (a notification for an Undo click, like the card's)
- Modify: `src/ui/ai_chat.c` / `src/ui/ai_chat_dispatch.c` (handle the Undo click), `src/ui/ai_chat_view.c` or the rebuild path that replays tool cards (re-create the Undo row by call id after a tab switch or panel rebuild)
- Test: `tests/test_chat_msg.c` (the new fields), `tests/test_chat_select_win.c` or a new case in the existing list-view wintest file (painting), `tests/win_runner.c`

**Interfaces:**
- Consumes: Task 5's `ai_settings_undo_find`, `ai_settings_undo_row`, `AiSettingsUndoPlan` (the host's `undo_plan`/`undo_apply` wrap `ai_settings_undo_plan`/`ai_settings_undo_write`); Task 7's settings card batch (`settings_plan`), the owner's `settings_undo` log, `ai_chat_apply_policy_change`, `ai_chat_confirm_critical_auto`, `ai_chat_request_policy_change`; Task 6's host (`plan`, `apply`).
- Produces: the finished UI. Nothing later depends on it.
- Does not touch: the core decision rules.

Spec §6.6 "The card", "What the user sees", "Undo"; CLAUDE.md design-system rules. Rulings (planner):
- **The card**: a settings card's header reads "settings change" (not "tool call"); the footer buttons read "Don't apply" (ghost) and "Apply" (primary, `tok->success` as Run is today); tone C paints the header and border with `ns_tokens()->warning` and shows `ai_settings_card_opening()` as the first details line; tone B is the ordinary card. Its settled chip reads "applied" / "not applied" from the slot outcome. All colours from tokens, sizes from `ns_type.h`, hover through `ns_hover`. `chat_listview.c` receives only strings and flags on the item and calls no `ai_settings*` function, so `WIN_TEST_SRCS` needs no new source (if one becomes necessary, add it to the AI line, ~345).
- **The row**: "Settings changed: ..." with an **Undo** button at its right; after Undo the button goes and the text becomes `ai_settings_undo_row()`; the refused line is a second status row without a button.
- **Undo click**: find the owner's record by call id; `d->settings_host.undo_plan(rec, live policy, &u, ctx)`. If `u.needs_confirm`, ask with `ai_chat_confirm_critical_auto()` (the existing message box, no new call site) and stop on No. Non-live items go through `d->settings_host.undo_apply(&u, ctx)` with no card (Undo is the user's own click); the live item goes through `ai_chat_request_policy_change()`, and only while the same session is displayed, else the row says "Switch to that tab to undo the approval change". Mark the record `used`. Debug log `ai.settings_undo` as `ai.settings_change`.
- **Survives a tab switch and a panel rebuild, not a restart**: the record lives on the session (`AiSessionState.settings_undo`); the rebuild re-creates the row under its reply by call id, with the button only while the record is unused.

- [ ] **Step 1: Write the failing tests**: `test_chat_msg_settings_flags` (setters and defaults; a non-command item is untouched); a wintest case `test_clv_settings_card_paint` that lays out and paints a settings card in tone B and tone C and an Undo row into a memory DC under two themes and asserts the hit-test ids for Apply, Don't apply and Undo resolve to the painted rectangles.
- [ ] **Step 2: Run `make test` and wintest**; expected: the new tests fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Verify**: `make test` (all pass, the three design-system gates in `tests/test_ui_tokens.c` included); `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest` (all pass); `make src/ui/chat_listview.o src/ui/ai_chat.o src/ui/ai_chat_dispatch.o src/ui/ai_chat_view.o` (clean; delete the `.o` files).
- [ ] **Step 5: Commit** `feat(ai): the settings card's look, the Undo row and Undo`.

---

## Task 9: README

**Files:**
- Modify: `README.md` (the AI assistant's settings list, beside "Let the AI type at a prompt inside full-screen programs" ~line 258; the Tool Calls section)

**Interfaces:** none. Can run at any time after Task 1; it touches no code.

- [ ] **Step 1**: Add the switch to the Behaviour settings list: "**Let the AI change settings** — on (default): ...", using `SH_AI_SETTINGS_TOOL`'s tooltip words.
- [ ] **Step 2**: Add a short "Changing settings" subsection to Tool Calls: what the AI can change, that look-and-feel changes apply at once with Undo, that a change letting the AI do more always asks on a card (approval level, Auto-approve, the model, web access, logging, voice, auto-connect), and what it can never change (keys, providers and URLs, its own instructions, the AI switch and this switch). Plain words, no tier letters. Do not touch the `<!-- shortcuts:begin -->` block or the `**Version**:` line.
- [ ] **Step 3**: `make test` (the README shortcut test still passes).
- [ ] **Step 4: Commit** `docs: the AI settings tool in the README`.

---

## After the tasks (main session, not a task)

The final whole-branch review and its fix wave, then once: bump the version (one above `main`'s), `make clean && make release`, `make test`, `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest`, `make selftest-wine` (all five selftest configs carry the new key, so no upgrade notice blocks it), and write `docs/test-log/vX.Y.Z-ai-settings-tool.md` from the section below.

## Windows hand checks

Only what no suite reaches (spec §7, last paragraph):

1. **A real provider uses the tools** (Anthropic and one OpenAI-format provider): "make the font bigger" applies at once with an Undo row; "switch to the light theme" the same; "turn on session logging" shows the warning card; "turn on auto-approve" shows the approval card; "switch to <a model>" shows the model card. Note any request where the model guessed instead of calling `get_settings`.
2. **How the cards and the Undo row look** on Windows 11 in the four themes: the warning tone of a widening card, the ordinary tone, the Critical-with-Auto-approve wording read on screen, Undo after a theme change.
3. **A wrong model name**: approve a misspelt model; the next message fails with the provider's error; Undo brings the old model back and the next message works.
4. **Voice through the tool**: "turn on voice" starts nothing until Apply; after Apply the microphone button appears without a restart.
5. **The switch**: untick "Let the AI change settings", Save; ask for a font change: the assistant says it cannot, and no card or row appears.
