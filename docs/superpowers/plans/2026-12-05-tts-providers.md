# More Text-to-Speech Providers, Phase 1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** With Speech set to AI speech, the Voice page's Speech provider list offers Mistral, Alibaba Qwen (international), Azure AI Speech, ElevenLabs, Google Cloud TTS, Google Gemini, MiniMax (international), OpenAI, SiliconFlow and Custom. Every built-in provider has an editable Base URL filled with its default, and Play sample speaks in the chosen provider's voice.

**Architecture:** Every request and reply rule is pure code in `src/core`, where the native suite reaches it:
- the provider table, base normalising, the key binding and target resolution stay in `voice_aispeech.c`;
- bodies, headers, the auth line and the reply readers go in a new `voice_ais_shapes.c` (spec §6).

`src/ui/voice_aispeech_win.c`'s `ais_fetch()` stays one function. It takes the auth line, headers, content type, decoder mode and reader from core, and opens every request through `voice_net_open(VNK_TTS)`. Settings only shows the rules: `voice_speech_enables()` is driven by the table entry, and `voice_ais_save_normalise()` decides what Save stores.

**Tech Stack:** C11, Win32 (MinGW cross-compile), WinHTTP, the repo's `test_framework.h` native tests, `wintest` under Wine with `tests/http_loopback_win.c`, `make selftest-wine`, libFuzzer targets.

**Spec:** `docs/superpowers/specs/2026-12-05-tts-providers-design.md`, approved by the maintainer by merging PR #146 on 2026-12-05, and binding. This plan argues from it and does not repeat it. "Spec §N" below means: read that section and use its values verbatim. The provider table (spec §5) is the source of every id, label, default base, suffix, seed, style flag and audio format. Line numbers are `main` at `52e0b8a`, and they are only there to help find the code.

**Decomposition:** two parts, one pull request each (spec §13). One implementer works at a time, in task order.
- **Part A** (PR 1): the table, the base field, keys, Settings, the OpenAI group, Azure and ElevenLabs.
- **Part B** (PR 2): the WHOLE-JSON readers (Google, Gemini, MiniMax) and Qwen's SSE; then the model and voice list Refresh, which is also the key check (B6 core, B7 UI; spec `docs/superpowers/specs/2026-12-06-voice-model-refresh-design.md`, approved by the maintainer 2026-12-06 and binding for those two tasks, cited as "refresh spec §N").

The spec's suggested "groundwork" is split three ways **(call: planner)**:
- A1, the setting and its notice: config only, and gated by its own review.
- A2, the table, bases, binding and key sharing: core only.
- The transport pieces each go to the first provider that needs them. The content-type parameter goes with Azure (A5). The PCM16 decoder mode goes with ElevenLabs (A6). The per-provider chunk limit goes with Qwen (B5). That way each piece is first proven end to end through the loopback.

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only. Run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once per part, after that part's final review and its fix wave.
- Both builds use `-Werror`. MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`:
  - Cast explicitly between `size_t`, `long`, `int` and `DWORD`.
  - No local may share a parameter's name.
  - Print a `size_t` as `%llu` with an `(unsigned long long)` cast.
- `src/ui/*.c` is not in the native build. All request, reply, key and Settings-rule logic goes in `src/core` or `src/config`. The Makefile's wildcards pick up new `src/core/*.c` and `tests/*.c` files for `make test`.
- **`wintest` links an explicit list.** `WIN_TEST_SRCS` is in the Makefile (CRLF), and its AI-speech line is `:328`. A new `src/core` file that `voice_aispeech.c` or `voice_aispeech_win.c` calls goes on that line: `src/core/voice_ais_shapes.c` (A2), `src/core/hex.c` (B4), and `src/core/voice_lists.c` with `src/ui/voice_lists_win.c` (B7).
- Every new native test is declared and called in `tests/runner.c`. Every new `wintest` case goes in the existing `tests/test_voice_aispeech_win.c` and is called from `tests/win_runner.c`; B6's `ai_http_get_ex` cases go beside `ai_http_post_ct_ex`'s in the existing `tests/test_voice_net_win.c`. This plan adds no `tests/*_win.c` file, so `WIN_ONLY_TESTS` is unchanged.
- **Line endings.** Keep each file's line endings. The CRLF files this plan touches are `src/config/loader.c`, `src/ui/ai_http_win.c`, `src/core/ai_http.h`, `tests/test_ai_http.c` and `Makefile`. Every other file it touches is LF; check any file not named here with `file`. Before every commit, `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path, and read every `??` line of `git status --short`. Never use `git add -u` alone.
  - Fixtures go under `tests/fixtures/voice_tts/`, named `provisional_*` (spec §11).
  - Fuzz seeds go under `tests/fuzz/corpus/aisreply/` (B6's list parser: `tests/fuzz/corpus/voicelist/`).
- Design system: no `RGB(` literal, no `CreateFont`, no new `MessageBox`. The new Base URL row is `make_label2` + `make_edit2` + `add_ctrl`, like the Custom row, and it reuses the existing clear-text hint.
- **Secrets.** `secure_zero()` every buffer that held:
  - a key or an auth header line;
  - a body or SSML;
  - a reply buffer or decoded audio.

  Debug log lines carry only provider ids, shape names, byte counts, HTTP statuses and provider codes. They never carry a URL, header, body, voice, reply string or Qwen `url` (spec §10).
- **Optional features and anti-goals (spec §2).** Every speech request opens through `voice_net_open(VNK_TTS)`, and every list request (B7) through `voice_net_open(VNK_LIST)`, and nowhere else. No new DLL, thread, timer or window, with one exception (refresh spec §6): B7's two Settings-only list workers, one per block, on the `FetchModelsCtx` pattern, started only by a ↻ click and cancelled and joined when Settings closes. No URL found in a reply is ever fetched. A key goes only in the header the table names, never in a URL.
- `automaton` has 4 cores and 7 GB, so never run a plain `make -j`. Run one Wine job at a time (`wintest` and `selftest-wine` share the prefix); check `pgrep -a wine` first.
- **Values from the spec, used verbatim:**
  - Spec §5's table: ids, labels, default bases, suffixes, model and voice seeds (in order), the style column, the requested audio.
  - Header names: `Authorization: Bearer `, `x-goog-api-key: `, `Ocp-Apim-Subscription-Key: `, `xi-api-key: `, `X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm`, `X-DashScope-SSE: enable`.
  - Content types: `application/ssml+xml` for Azure, `application/json` for every other shape.
  - Qwen `max_chunk` is 600. Every sample rate is 24000.
  - The resolve and failure texts of spec §8, word for word.
  - The notice line "Voice: speech base URL — the provider's default".
- **Seeds are checked on the day** (spec §13). Each provider task checks its seeds against the provider's page listed in the spec's Sources. A seed that cannot be found is dropped, and the commit body names it. No seed is invented.
- **The task check**, run at every task's Step 4:
  - `make test 2>&1 | tail -1`: 0 failed. Record the baseline count on the branch before A1, and again before B2.
  - `make test SAN=1 2>&1 | tail -1`: 0 failed, no leak.
  - `make lint-gate`: exit 0.
  - `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"`: 0 failed. `wintest` links `voice_config.c`, `notice.c`, `settings_help.c` and the speech files.
  - `make -j3 release 2>&1 | grep -E "error|warning"`: no output. Follow it at once with `git restore build/win/nutshell.exe`.
- **Step 2** of every task runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"`. It expects a build failure or the new cases failing. For a wintest-only case, it runs `xvfb-run -a make wintest 2>&1 | grep -E "FAIL|error|Tests Run"`.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Where this meets `feat/ai-assistant-batch` (PR #145, open)

That branch shares several files with this one. Before each task's commit, and before each final review, run `git fetch origin && git log --oneline HEAD..origin/main`. If #145 has merged, run `git rebase origin/main` and then rerun the task check.

| Shared | That branch | This plan | Rule |
|---|---|---|---|
| `src/config/loader.c` `k_setting_keys`, `tests/test_config.c:3491` | adds `ai_fullscreen_typing`, `ai_save_reasoning` (71 → 73) | adds `voice_tts_base` after `voice_tts_url` | the count assertion is main's count plus one at rebase time (72, or 74 after #145); positional otherwise |
| `src/ui/resource.h` | `IDC_AI_SAVE_REASONING 3130`, `IDC_AI_FULLSCREEN_TYPING 3132` | `IDC_VOICE_TTS_BASE 3133` **(call: planner)** | no clash |
| `src/core/settings_help.[ch]`, `tests/test_settings_help.c`, `src/core/notice.c` | two AI entries | `SH_VOICE_TTS_BASE`, voice help texts | positional |
| `tests/selftest/*.config`, `tests/integration/NutshellIT.psm1` | two keys each | `voice_tts_base` each | keep both |
| `tests/runner.c` (309-line reorganisation), `tests/win_runner.c`, `Makefile`, `tests/test_ai_http.c` | new tests and sources | new tests; `WIN_TEST_SRCS` additions; the `_ct` stream test | re-declare this plan's tests in that branch's layout |

## Code map (main at 52e0b8a)

- `src/core/voice_aispeech.h`: the provider and target structs are at `:19-41`; the failure hr values at `:96-100`.
- `src/core/voice_aispeech.c`:
  - seeds and the table, `:23-33`;
  - `base_unreadable`, `:82`;
  - `voice_ais_binding`, `:109`;
  - `voice_ais_key_shared`, `:126`;
  - `voice_ais_resolve`, `:170-224` (Mistral's fixed URL is at `:213`);
  - `voice_ais_body`, `:256-307`;
  - `voice_ais_failure_reason_for` and its Mistral 3xx exception, `:330-372`;
  - Mistral SSE, `:513`.
- `src/core/voice_stt.c:70`: `voice_base_url_normalise`. It is case-sensitive about the scheme and strips `/audio/speech` and `/audio/transcriptions`. `voice_stt_resolve` is at `:172`; built-in speech-to-text bases are fixed there.
- `src/ui/voice_aispeech_win.c`:
  - `AisFetch` and `fetch_feed`, `:329-380`;
  - `fetch_stream_cb`, `:403`;
  - `ais_fetch`, `:420-490` (headers at `:433-437`, decoder init at `:450`, the post at `:457`);
  - the chunker call, `:591`.
- `src/core/ai_http.h:115`: `ai_http_post_stream_ex`, which has a `_ct` sibling, `ai_http_post_ct_ex`, at `:59`. In `src/ui/ai_http_win.c`: the fixed JSON content type is at `:409-411`, `content_type_ok` at `:91`, and the two `post_stream_ex` definitions at `:746` and `:824`.
- `src/core/voice_wavstream.h:41`: `VoiceWavRaw`; its init is at `voice_wavstream.c:15`. `src/core/voice_speak.h:16-17,28`: the chunk limits and `voice_speak_chunks`.
- `src/core/voice_config.[ch]`:
  - `voice_speech_enables` and its struct, `.c:237-251`;
  - the defaults, `.c:288-299`;
  - `voice_settings_digest`, `.c:360-391`.
- `src/config/config.h:111-119`: the speech fields. `src/config/loader.c`:
  - the `CK` speech rows, `:594-599`;
  - load, `:1069-1091`;
  - save, `:1480-1496`.
- `src/core/notice.c:279-283`: an upgrade line's value is its help entry's `default_text`.
- `src/core/settings_help.c:627-683`: the speech entries. The ids are at `settings_help.h:32-33`. `tests/test_settings_help.c` has the skip list for help ids that `settings.c` does not name yet (`:698-705`) and its per-page duplicate-label check (`:154-159`).
- `src/ui/settings.c`:
  - `voice_ais_page_provider` and `voice_ais_seed`, `:1135-1168`;
  - `voice_speech_apply`, `:1203-1256`;
  - `voice_page_read`, `:2161`;
  - the speech save, `:2283-2328`;
  - row creation, `:3303-3375`;
  - the provider combo's `CBN_SELCHANGE`, `:3959-3963`.

  The `IDC_VOICE_TTS_*` ids are at `src/ui/resource.h:147-152`.
- Tests:
  - `tests/test_voice_aispeech.c:43` asserts two providers; that assertion is deleted.
  - The redirect wording is asserted at `:760-884`.
  - The loopback's modes are in `tests/http_loopback_win.h:19-40`.
  - The real-fetch cases start at `tests/test_voice_aispeech_win.c:755`, with `vr_target` at `:771`.
  - Each selftest config has `voice_tts_url` at `:76`, and `tests/test_selftest_configs.c:127` checks it.
  - The harness config is at `tests/integration/NutshellIT.psm1:751`.
- `src/core/json_scan.c:147` accepts only `"[0]"` as an array index. `Makefile:241` holds `FUZZ_TARGETS`.

## Review Focus

1. **Upgrading with a saved speech key.** A Mistral key bound as `mistral`, and a Custom key bound as `custom <base as voice_base_url_normalise gives it>`, must both still be sent after the upgrade, without a prompt. Custom keeps its old normalisation, so the new canonical form (explicit port, lower case) must never reach a Custom binding. Test in A2: `test_vais_binding_pre_upgrade`.
2. **A pasted full endpoint.** Three cases must resolve to the provider's base plus one suffix, not a doubled path:
   - Azure's `…/cognitiveservices/v1`;
   - OpenAI's `…/v1/audio/speech`;
   - ElevenLabs' `…/v1/text-to-speech/<id>/stream?output_format=pcm_24000`.

   Tests in A2 (`test_vais_base_strips_suffix`) and A6 (`test_vais_eleven_pasted_endpoint`).
3. **An edited base moves both the privacy line and the key.** After the base is edited to another host:
   - the privacy line names the edited host;
   - a key saved for the default host is not sent there, and the key row asks again;
   - an STT or chat key is not shared across hosts.

   Test in A2: `test_vais_edited_base_host_and_key`.
4. **Clearing the Base URL box, or retyping the default** with a trailing slash, in upper case or with `:443`, and saving. Save stores `""`, the default follows, and the key is not asked for again. Test in A2: `test_vais_save_normalise_base`.
5. **A WHOLE-JSON reply whose audio string is present but empty, or decodes to a bare WAV header.** The chunk fails as "the speech stream was broken" (`VOICE_AIS_HR_STREAM`), never as a silent success that skips the chunk's text. Test in B2: `test_vais_whole_empty_audio_fails`.

---

## Part A — pull request 1

### Task A1: The `voice_tts_base` setting and its upgrade notice

**Files:**
- Modify: `src/config/config.h` (the field, after `voice_tts_url`)
- Modify: `src/config/loader.c` (CRLF: `CK` row after `voice_tts_url`, load, save)
- Modify: `src/core/voice_config.c` (default `""`; `voice_settings_digest` hashes it after `voice_tts_url`)
- Modify: `src/core/settings_help.h`, `src/core/settings_help.c` (`SH_VOICE_TTS_BASE`, after `SH_VOICE_TTS_URL`; Custom's entry relabelled)
- Modify: `tests/selftest/*.config` (all five), `tests/integration/NutshellIT.psm1:751`
- Modify: `docs/superpowers/specs/2026-12-05-ai-settings-tool-design.md:386` (the endpoints exclusion row gains `voice_tts_base` beside `voice_tts_url`; spec §7.1)
- Test: `tests/test_config.c`, `tests/test_notice.c`, `tests/test_voice_config.c`, `tests/test_settings_help.c`, `tests/test_selftest_configs.c`, `tests/runner.c`

**Interfaces:**
- Produces:

```c
/* config.h, Settings, after voice_tts_url */
char voice_tts_base[CFG_STR_MAX];    /* base URL for the selected built-in provider; "" = its default */
/* settings_help.h */
SH_VOICE_TTS_BASE                    /* label "Speech base URL:", default_text "the provider's default" */
```

Rules:
- The `CK` row is `CK("voice_tts_base", NULL, NULL, SH_VOICE_TTS_BASE, "Voice: speech base URL")`. With `notice.c`'s existing rule, its upgrade line reads "Voice: speech base URL — the provider's default" (spec §9).
- **Two help entries (call: planner).** `voice_tts_base` gets its own help id, not a shared `SH_VOICE_TTS_URL` (spec §13 left this open). The notice takes the value from the entry's `default_text`, and Custom's is "none". Labels must be unique on a page (`test_settings_help_labels_and_pages`), so:
  - `SH_VOICE_TTS_BASE` takes "Speech base URL:";
  - `SH_VOICE_TTS_URL` becomes "Custom server URL:", with its text heading changed to match. Its `CK` label "Voice: speech URL" is unchanged.
- **`SH_VOICE_TTS_BASE` text, ≤ 700 bytes (call: planner).** Help is static, so it describes the box rather than listing ten defaults:

  "Speech base URL:\n\nWhere the speech provider's requests go. The box starts with the selected provider's own address. Change it for another region, a China or international endpoint, or a proxy. A pasted full endpoint is trimmed to its base. Choosing another provider puts its default back. For Azure, replace eastus with your resource's region. The text of each spoken reply and the speech key go to this address. An http:// address is not encrypted.\nDefault: the provider's default."
- `SH_VOICE_TTS_BASE` joins the skip list in `test_settings_help` until A3 names it in `settings.c`. The test helper's current-value switch gains a case giving `voice_tts_base`, or "the provider's default" when empty.
- `CFG_KEYS_MAX` (96) is unchanged.

- [ ] **Step 1: Write the failing tests.**
  - `test_config.c`:
    - `test_config_voice_tts_base_roundtrip`: save `"https://uksouth.tts.speech.microsoft.com"` and load it back equal. A default config saves `"voice_tts_base": ""`.
    - `test_config_voice_tts_base_kept_at_load`: a hand-written file with provider `mistral` and `"voice_tts_base": "https://eu.example.com/v1"` loads that base unchanged. Nothing resets it at load (spec §7.1).
    - `test_config_voice_tts_base_missing_reported`: a file without the key loads `""`, and its index appears in `ConfigLoadReport.missing`.
    - In the key-order test, the count becomes main's count plus one, and `voice_tts_base` follows `voice_tts_url`.
  - `test_notice.c`: `test_notice_upgrade_voice_tts_base_line`. A report missing only `voice_tts_base`, with the voice switch present, gives exactly one item: label "Voice: speech base URL", value "the provider's default".
  - `test_voice_config.c`:
    - `test_voice_default_tts_base_empty`.
    - `test_voice_digest_covers_tts_base`: the digests differ when only `voice_tts_base` differs.
  - `test_selftest_configs.c`: each of the five configs loads with `missing_count == 0` and `voice_tts_base` equal to `""`.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the field, the `CK` row, load and save, the default, the digest, the two help entries, the five selftest configs (`"voice_tts_base": ""` after `voice_tts_url`), the harness config (`voice_tts_base = ""` after `voice_tts_url = ""`) and the settings-tool spec row.

- [ ] **Step 4: Run** the task check, then `make selftest-wine 2>&1 | tail -3`. It must not stall on a notice.

- [ ] **Step 5: Commit** by path:

```
feat(voice): the speech base URL setting and its upgrade notice line

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task A2: Provider table members, bases, the key binding and key sharing

**Files:**
- Create: `src/core/voice_ais_shapes.h`, `src/core/voice_ais_shapes.c`. `voice_ais_body` and its `Out` helpers move here from `voice_aispeech.c`, and `voice_ais_auth_line` and `voice_ais_shape_headers` are new.
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (table members, base normalising, binding, sharing, resolve, `voice_ais_set_provider`, `voice_ais_save_normalise`, redirect wording)
- Modify: `src/ui/voice_aispeech_win.c` (`ais_fetch` builds its auth line and headers from core; same bytes as today for Mistral and Custom)
- Modify: `Makefile` (CRLF): `src/core/voice_ais_shapes.c` on the `WIN_TEST_SRCS` speech line
- Test: `tests/test_voice_aispeech.c`, `tests/test_voice_ais_shapes.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes: A1's `Settings.voice_tts_base`; `voice_base_url_normalise` (`voice_stt.h`); `voice_stt_resolve`.
- Produces:

```c
/* voice_aispeech.h */
typedef enum { VAIS_AUTH_BEARER = 0, VAIS_AUTH_GOOG, VAIS_AUTH_AZURE, VAIS_AUTH_XI } VoiceAisAuth;
#define VAIS_F_RATE_24K    1u   /* OPENAI body adds "sample_rate":24000 (SiliconFlow) */
#define VAIS_F_MODEL_VOICE 2u   /* a voice without ':' is sent as "<model>:<voice>" (SiliconFlow) */
typedef struct {
    const char *id, *label, *base;
    const char *suffix;               /* appended to the base; "{voice}" is replaced by the voice */
    const char *const *models;        /* NULL-terminated seeds; [0] is a built-in's default; Custom has none */
    const char *const *voices;
    VoiceAisShape shape;
    VoiceAisAuth auth;
    int needs_key;                    /* every built-in 1, Custom 0 */
    int has_model;                    /* the AI speech model row shows */
    int style;                        /* the style box is enabled for this entry (spec §5) */
    unsigned flags;                   /* VAIS_F_* */
} VoiceAisProvider;
/* VoiceAisTarget gains: */
VoiceAisAuth auth;
unsigned flags;
/* style[] and send_instructions now apply to any entry with style (spec §6.1) */

/* Lower-cases the scheme and host, trims, strips "/audio/speech", "/audio/transcriptions" and
 * `suffix`, then strips trailing '/'. For a suffix with "{voice}" or "?", the fixed part up to
 * the first '{' or '?' is stripped together with everything after it. With canon, the default
 * port is made explicit (":443" https, ":80" http; an empty "h:" port too). 1, or 0 when the
 * result is not http(s) with a host, or does not fit. */
int  voice_ais_base_normalise(const char *in, const char *suffix, int canon, char *out, size_t cap);
/* 1 when two http(s) URLs have the same canonical scheme, host and port. */
int  voice_ais_same_origin(const char *url_a, const char *url_b);
/* Sets voice_tts_provider to a known id. When it changed: voice_tts_base, voice_ai_voice and
 * voice_ai_tts_model become "", and voice_ai_style is kept. 1 when changed; 0 for the same id,
 * an unknown id or NULL (nothing touched). The one setter product code other than the
 * Settings page uses (the AI settings tool, once it exists, spec §7.1). */
int  voice_ais_set_provider(Settings *s, const char *id);
/* For a built-in provider: voice_tts_base becomes "" when blank or canonically equal to the
 * default; otherwise its normalised (canon = 0) form, or the raw text when that fails, so that
 * resolve reports it. voice_ai_voice and voice_ai_tts_model equal to voices[0] or models[0]
 * become "". Custom and unknown ids: untouched. */
void voice_ais_save_normalise(Settings *s);

/* voice_ais_shapes.h */
char *voice_ais_body(const VoiceAisTarget *t, const char *text, size_t len, size_t *out_len);  /* moved, contract unchanged */
/* "<header>: <key>" for the auth (Bearer: "Authorization: Bearer <key>"), heap, *cap_out the
 * allocation (for secure_zero). NULL for a NULL or empty key, or one with a byte < 0x20 or
 * 0x7F (no header injection). */
char *voice_ais_auth_line(VoiceAisAuth auth, const char *key, size_t *cap_out);
/* The shape's extra headers (static strings, never a key), NULL-terminated into out; returns
 * the count. Mistral: "Accept: text/event-stream". OPENAI: none. */
size_t voice_ais_shape_headers(VoiceAisShape shape, const char **out, size_t cap);
```

Rules:
- **The table** keeps Mistral first and Custom last (spec §5 "Order"). In this task it still holds only those two, with their new members:
  - Mistral: suffix `/audio/speech`, `VAIS_AUTH_BEARER`, needs_key 1, has_model 1, style 0, flags 0.
  - Custom: base `""`, suffix `/audio/speech`, Bearer, needs_key 0, has_model 1, style 1.
- **`voice_ais_resolve` for a built-in:**
  1. The base is `voice_tts_base`, or `p->base` when that is blank.
  2. `voice_ais_base_normalise(canon = 0)` runs, then `base_unreadable()`. Either failing gives "The speech Base URL is not valid".
  3. The URL is base + suffix (A6 adds `{voice}`); a URL that does not fit `t->url` is "The speech Base URL is not valid".
  4. `host` comes from that base.
  5. The model is the field, or `models[0]` when `has_model`, else `""`. The voice is the field or `voices[0]`.
  6. Style is copied, and `send_instructions = 1`, only when `p->style` and a style is typed. A4 adds the OpenAI `gpt-` rule.
  7. "The speech Base URL is too long" now covers every provider: when the binding does not fit, an own key is in use and one is typed.
- **Custom's resolve is unchanged.** `voice_tts_url` is never read for a built-in, so an old Custom URL in a Mistral config is ignored.
- **`voice_ais_binding`:**
  - Custom stays `custom <voice_base_url_normalise(voice_tts_url)>`, byte for byte as today (Review Focus 1).
  - A built-in is `<id>` when the canonical base equals the canonical default. Otherwise it is `<id> <canonical base>`.
  - It is `""` when it does not fit, never a cut binding.
- **`voice_ais_key_shared`:**
  - The ids must match, as today.
  - A built-in also needs `voice_ais_same_origin(<its resolved base>, st.url)` (spec §7.2, host not base).
  - Custom keeps its whole-base comparison.
  - The rule applies to Mistral too.
- **`voice_ais_failure_reason_for`:** the 3xx text always ends ": check the Base URL". The `provider` parameter stays in the signature but no longer changes the text **(call: planner: callers are untouched)**.
- **`ais_fetch`:**
  - The auth line comes from `voice_ais_auth_line(t->auth, key, &cap)`. A non-empty key that it refuses returns `VOICE_AIS_HR_RESOLVE` **(call: planner)**.
  - Then come the shape headers, then NULL. The `hdrs` array is sized for one auth line, three shape headers and the NULL.
  - The bytes on the wire are unchanged for Mistral and Custom; the existing wintest cases prove it.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_aispeech.c`:
    - Delete the `ASSERT_EQ(n, (size_t)2)` at `:43`.
    - `test_vais_table_well_formed` iterates the table and checks:
      - ids are unique and at most 15 bytes;
      - `[0]` is `mistral` and the last entry is `custom`;
      - the labels in between are in ascending `strcmp` order;
      - every suffix starts with `/`;
      - every built-in has a non-empty base, `voices[0]`, and `models[0]` when `has_model`;
      - Custom's base is `""`.
    - `test_vais_base_canon`: these `canon = 1` inputs, with suffix `/audio/speech`, all give `"https://api.mistral.ai:443/v1"`:
      - `"https://api.mistral.ai/v1"`;
      - `" HTTPS://API.Mistral.AI/v1/ "`;
      - `"https://api.mistral.ai:443/v1"`;
      - `"https://api.mistral.ai:/v1"`;
      - `"https://api.mistral.ai/v1/audio/speech"`.

      With `canon = 0`, the second gives `"https://api.mistral.ai/v1"`. `"http://h/x"` gives `"http://h:80/x"`. `"ftp://h"`, `""` and `"https://"` give 0. The path keeps its case.
    - `test_vais_base_strips_suffix` (Review Focus 2):
      - suffix `/cognitiveservices/v1` on `"https://uksouth.tts.speech.microsoft.com/cognitiveservices/v1/"` gives `"https://uksouth.tts.speech.microsoft.com"`;
      - suffix `/text-to-speech/{voice}/stream?output_format=pcm_24000` on `"https://api.elevenlabs.io/v1/text-to-speech/abc/stream?output_format=pcm_24000"` gives `"https://api.elevenlabs.io/v1"`.
    - `test_vais_binding_pre_upgrade` (Review Focus 1):
      - Mistral with `voice_tts_base ""` and `tts_api_key_for "mistral"`: `voice_ais_key()` returns the key.
      - Custom with `voice_tts_url "http://127.0.0.1:8880/v1/"` binds exactly as `"custom http://127.0.0.1:8880/v1"`, and a key bound that way is returned.
    - `test_vais_binding_default_forms`: Mistral bases of `"https://api.mistral.ai/v1/"`, `"HTTPS://API.MISTRAL.AI/v1"` and `"https://api.mistral.ai:443/v1"` each bind as `"mistral"` (spec §11, one row each).
    - `test_vais_edited_base_host_and_key` (Review Focus 3):
      - Mistral with base `"https://eu.example.com/v1"` resolves the URL `"https://eu.example.com/v1/audio/speech"`, host `"eu.example.com"`, binding `"mistral https://eu.example.com:443/v1"`.
      - A key saved as `"mistral"` gives `voice_ais_key() == ""`, and resolve fails with "Enter a speech API key".
      - With the speech-to-text provider Mistral and an STT key, `voice_ais_key_shared()` is `VAIS_KEY_OWN`.
      - With the base back to `""`, it shares (`VAIS_KEY_STT`).
    - `test_vais_old_custom_url_ignored_for_mistral`: provider `mistral` with `voice_tts_url "http://10.0.0.5:8880/v1"` resolves to `https://api.mistral.ai/v1/audio/speech`, host `api.mistral.ai`.
    - `test_vais_bad_base`:
      - Mistral base `"https://h/v1?x=1"` gives "The speech Base URL is not valid".
      - `"http://127.0.0.1:9/v1"` resolves; plain http is allowed.
    - `test_vais_set_provider`:
      - Base, voice and model set, provider changed from `mistral` to `custom`: returns 1, the three are `""`, and the style is kept.
      - The same id returns 0 and changes nothing.
      - `"nope"` returns 0 and changes nothing.
    - `test_vais_save_normalise_base` (Review Focus 4): for Mistral, `""`, `"  "`, `"https://api.mistral.ai/v1/"`, `"HTTPS://api.mistral.ai:443/v1"` and `"https://api.mistral.ai/v1/audio/speech"` store `""`. `"https://eu.example.com/v1/"` stores `"https://eu.example.com/v1"`. `"not a url"` is stored as typed. A voice or model equal to the seed `[0]` is stored as `""`. Custom is untouched.
    - Edit the redirect assertions at `:760-884` so that Mistral too gets ": check the Base URL".
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_auth_line`:
      - `BEARER, "k1"` gives `"Authorization: Bearer k1"`.
      - `GOOG` gives `"x-goog-api-key: k1"`.
      - `AZURE` gives `"Ocp-Apim-Subscription-Key: k1"`.
      - `XI` gives `"xi-api-key: k1"`.
      - `cap_out` is at least `strlen + 1`.
    - `test_vais_auth_line_refuses`: NULL, `""`, `"a\r\nX: y"`, `"a\tb"` and `"a\x7f"` each give NULL.
    - `test_vais_shape_headers`: Mistral gives one header, `"Accept: text/event-stream"`. OPENAI gives 0.
    - Every existing body test still passes from its new home. They stay in `test_voice_aispeech.c`, which now includes `voice_ais_shapes.h`.

- [ ] **Step 2: Run** the Step 2 command.

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check. The existing wintest cases `test_voice_ais_custom_wav_done`, `test_voice_ais_custom_no_key` and `test_voice_ais_mistral_sse` must still pass: same headers on the wire.

- [ ] **Step 5: Commit** by path:

```
feat(voice): per-provider speech bases, canonical key binding and host-checked key sharing

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task A3: The Voice page follows the table

**Files:**
- Modify: `src/core/voice_config.h`, `src/core/voice_config.c` (`voice_speech_enables` takes the entry)
- Modify: `src/ui/resource.h` (`IDC_VOICE_TTS_BASE 3133`)
- Modify: `src/ui/settings.c` (the Base URL row, seeding, apply, `voice_page_read`, save, `CBN_SELCHANGE`, `EN_CHANGE`)
- Modify: `src/core/settings_help.c` (Voice texts below)
- Test: `tests/test_voice_config.c`, `tests/test_settings_help.c` (drop the A1 skip), `tests/runner.c`

**Interfaces:**
- Consumes: A2's `VoiceAisProvider`, `voice_ais_provider_find`, `voice_ais_save_normalise`, `voice_ais_binding`; A1's `SH_VOICE_TTS_BASE`.
- Produces:

```c
/* voice_config.h (includes voice_aispeech.h) */
typedef struct { int speech, ai_rows, url, base, key, model, style, style_on, uk_line, privacy; } VoiceSpeechEnables;
/* p: the page's provider entry, NULL for an unknown id (R38). url: Custom's row (Custom only).
 * base: the built-in Base URL row (any built-in). model: has_model, or 1 for NULL. style: the
 * style row shows (= ai_rows). style_on: it is enabled (p->style; 0 for NULL). Never reads a
 * model name (spec §9). */
void voice_speech_enables(int speech_enabled, int engine, const VoiceAisProvider *p,
                          int key_shared, int uk_voice_installed, VoiceSpeechEnables *out);
```

Rules:
- **Two URL rows in one place (call: planner).** The Custom row (`IDC_VOICE_TTS_URL`, `SH_VOICE_TTS_URL`, `voice_tts_url`) and the new built-in row (`IDC_VOICE_TTS_BASE`, `SH_VOICE_TTS_BASE`, `voice_tts_base`) are created one after the other and are never shown together. Each field keeps its own control, and today's Custom save path stays as it is.
  - The new row is created after the Custom row, with `EM_SETLIMITTEXT` of `CFG_STR_MAX - 1`.
  - The clear-text hint shows when the visible row's text is `http://` (`voice_url_is_cleartext` on whichever row shows).
- **`voice_ais_seed(d, voice_txt, model_txt, base_txt)`:**
  - It gains `base_txt`. NULL means a provider change.
  - Every built-in fills its voice, model and base with its seeds `[0]` and `p->base` when the text is NULL or `""`. Custom fills `""`, as today.
  - The creation call passes the saved fields. `CBN_SELCHANGE` passes NULLs, which reseeds the model, voice and base (spec §7.1).
- **`voice_speech_apply`:**
  - Rows: provider, `url`, `base`, warn, key, voice, `model`, style (shown by `style`), privacy, uk.
  - `EnableWindow` on the style edit follows `style_on`, which greys it out but keeps it visible (spec §9).
  - `EN_CHANGE` on `IDC_VOICE_TTS_BASE` calls `voice_enable_sync`, as Custom's does, so the binding, key and privacy line follow the typed base.
- **`voice_page_read`** reads `IDC_VOICE_TTS_BASE` into `voice_tts_base`, raw.
- **Save:** `voice_ais_save_normalise(s)` replaces the Mistral-only block at `:2299-2307`, and runs after the voice, model and base are read. It stays before the key binding is computed.
- **Help texts, each ≤ 700 bytes:**
  - `SH_VOICE_TTS_PROVIDER`: "Speech provider:\n\nWho turns the reply text into speech. Each provider needs its own account and key; the Base URL, voice and model rows fill with the chosen provider's defaults. Custom is any OpenAI-compatible /audio/speech server, for example Kokoro on your network. Shown when Speech is AI speech.\nDefault: Mistral." It names no provider list, so later tasks leave it alone **(call: planner)**.
  - `SH_VOICE_AI_VOICE`: "AI voice:\n\nThe voice the speech provider reads replies in. The list holds the provider's voices, its default first; you can type another. Where voice names start with a locale (en-GB-…, zh-CN-…), the voice also chooses the language. ElevenLabs takes a voice ID, not a name. Custom needs one, such as bf_emma on a Kokoro server.\nDefault: the provider's default (for Mistral, Mary, British English)."
  - `SH_VOICE_AI_MODEL`: add "Hidden where the voice name already chooses the model." before the Default line.
  - `SH_VOICE_AI_STYLE`: "Accent and style:\n\nFor Custom and OpenAI, what you type here is sent as instructions, for example a calm British accent. OpenAI reads it only with its gpt- models (such as gpt-4o-mini-tts) and not with tts-1. Greyed for other providers. Leave it empty to send none.\nDefault: none."
  - `default_text` values are unchanged.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_config.c`: rewrite `test_voice_speech_enables` for the new signature, and add these:
    - `test_voice_speech_enables_per_entry`: iterating `voice_ais_providers()` with AI on:
      - `url == (id is custom)`;
      - `base == !url`;
      - `model == has_model`;
      - `style == 1`;
      - `style_on == p->style`;
      - `key == !key_shared`.
    - `test_voice_speech_enables_unknown`: NULL gives `ai_rows` 1, `url` 0, `base` 0, `model` 1, `style_on` 0.
    - `test_voice_speech_enables_off`: Windows speech gives every AI row 0; speech disabled gives all 0.
  - `tests/test_settings_help.c`:
    - Remove `SH_VOICE_TTS_BASE` from the skip list.
    - Assert that `SH_VOICE_AI_STYLE`'s text contains "gpt-" and that `SH_VOICE_TTS_BASE`'s contains "eastus".

- [ ] **Step 2: Run** the Step 2 command.

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, then `make selftest-wine 2>&1 | tail -3`. The rows are existing controls, and the test log covers how they look.

- [ ] **Step 5: Commit** by path:

```
feat(voice): a Base URL row for every speech provider; rows follow the provider entry

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task A4: The OpenAI group — OpenAI and SiliconFlow

**Files:**
- Modify: `src/core/voice_aispeech.c` (two table rows; the `gpt-` rule in resolve)
- Modify: `src/core/voice_ais_shapes.c` (OPENAI body: `sample_rate`, the `<model>:` voice prefix)
- Test: `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`

**Interfaces:**
- Consumes: A2's table members, `VAIS_F_RATE_24K`, `VAIS_F_MODEL_VOICE`, `voice_ais_body`.
- Produces: the rows `openai` and `siliconflow` (spec §5, verbatim). `openai` is Bearer, has_model 1, style 1, flags 0. `siliconflow` is Bearer, has_model 1, style 0, with flags `VAIS_F_RATE_24K | VAIS_F_MODEL_VOICE`.

Rules:
- **Resolve, OpenAI.** `send_instructions` is 1 only when a style is typed and the model starts with `gpt-` (spec §6.1). For any other model the style is silently dropped.
- **SiliconFlow style.** `style` is 0, so nothing is sent (spec §6.1).
- **OPENAI body field order:** `model`, `voice`, `input`, `response_format`, then `sample_rate` (only with `VAIS_F_RATE_24K`), then `instructions` **(call: planner)**.
- **The voice with `VAIS_F_MODEL_VOICE`:** `"<model>:<voice>"` when the voice has no `:`, and the voice as typed otherwise. It is composed in the body, never stored in `t->voice`.
- The `[`→`(`, `]`→`)` mapping applies, as today.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_ais_shapes.c` defines `k_nasty = "He said \"hi\" \\ \x01\t & <b> 'q' [x] caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD"` (used by every later shape test too).
    - `test_vais_body_openai_gpt_style`: an OpenAI target with model `gpt-4o-mini-tts`, voice `marin`, style `calm`, text `Hello.` gives exactly `{"model":"gpt-4o-mini-tts","voice":"marin","input":"Hello.","response_format":"wav","instructions":"calm"}`.
    - `test_vais_resolve_openai_tts1_no_instructions`: resolving `openai` with model `tts-1` and style `calm` gives `send_instructions == 0`, and the body has no `instructions`.
    - `test_vais_body_siliconflow`: model `FunAudioLLM/CosyVoice2-0.5B`, voice `anna` gives `{"model":"FunAudioLLM/CosyVoice2-0.5B","voice":"FunAudioLLM/CosyVoice2-0.5B:anna","input":"Hello.","response_format":"wav","sample_rate":24000}`. Voice `speech:my-voice:abc` is sent as typed.
    - `test_vais_resolve_siliconflow_no_style`: a typed style gives `send_instructions == 0`.
    - `test_vais_body_openai_nasty`: the `input` value for `k_nasty` is `He said \"hi\" \\ \u0001\t & <b> 'q' (x) café 你好`, written with `json_escape_string`'s escapes (assert the exact bytes).
  - `tests/test_voice_aispeech.c`:
    - `test_vais_openai_defaults`: an empty voice and model resolve to `marin` and `gpt-4o-mini-tts`, URL `https://api.openai.com/v1/audio/speech`.
    - `test_vais_openai_shares_stt_key`: speech-to-text OpenAI shares at the default base. With the base edited to `https://proxy.example.com/v1`, it does not.

- [ ] **Step 2: Run** the Step 2 command.

- [ ] **Step 3: Implement.** Check the seeds against the Sources pages first (Global Constraints).

- [ ] **Step 4: Run** the task check.

- [ ] **Step 5: Commit** by path:

```
feat(voice): OpenAI and SiliconFlow speech providers

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task A5: Azure AI Speech, and the content-type parameter

**Files:**
- Modify: `src/core/ai_http.h` (CRLF), `src/ui/ai_http_win.c` (CRLF): `ai_http_post_stream_ct_ex`
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (the `azure` row, `VAIS_SHAPE_AZURE`, the locale in resolve, 415 fatal)
- Modify: `src/core/voice_ais_shapes.h`, `src/core/voice_ais_shapes.c` (SSML body, Azure headers, content type, `voice_ais_voice_locale`)
- Modify: `src/ui/voice_aispeech_win.c` (posts through the `_ct` twin with the shape's content type)
- Test: `tests/test_ai_http.c` (CRLF), `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/runner.c`

**Interfaces:**
- Consumes: A2's `voice_ais_shape_headers`, `voice_ais_auth_line`, `VAIS_AUTH_AZURE`.
- Produces:

```c
/* ai_http.h: ai_http_post_stream_ex with a content type; _ex becomes a wrapper passing
 * "application/json". content_type_ok() applies; a refused one fails before anything is
 * sent with the error "Invalid content type". */
int ai_http_post_stream_ct_ex(void *session, const char *url, const char * const *headers,
                              const char *content_type, const char *body, size_t body_len,
                              int recv_ms, AiStreamCallback cb, void *userdata,
                              int *status_out, char *error, size_t error_size, AiNetCancel *nc);
/* voice_aispeech.h */
typedef enum { VAIS_SHAPE_OPENAI = 0, VAIS_SHAPE_MISTRAL, VAIS_SHAPE_AZURE, VAIS_SHAPE_ELEVEN } VoiceAisShape;
/* VoiceAisTarget gains: */ char lang[16];
/* voice_ais_shapes.h */
/* The locale of a voice name: the first two '-' parts when part 1 is 2-3 ASCII letters,
 * part 2 is 2-4 ASCII letters or digits and a non-empty third part follows ("en-GB",
 * "cmn-CN", "zh-CN"). 1 and out, else 0. */
int voice_ais_voice_locale(const char *voice, char *out, size_t cap);
const char *voice_ais_shape_content_type(VoiceAisShape shape);  /* "application/ssml+xml" for Azure, else "application/json" */
```

`VAIS_SHAPE_ELEVEN` is declared here so that the enum is edited once in Part A. A6 uses it.

Rules:
- **The row:** `azure`, per spec §5 verbatim: `VAIS_AUTH_AZURE`, has_model 0, style 0. Its models list is `NULL`, and resolve sets `t->model` to `""`.
- **Resolve:** `t->lang` is `voice_ais_voice_locale(voice)`, or `"en-US"` when that returns 0 (spec §6.4).
- **The SSML body:** `<speak version='1.0' xml:lang='L'><voice name='V'>TEXT</voice></speak>`.
  - TEXT and V escape `&`→`&amp;`, `<`→`&lt;`, `>`→`&gt;`, `'`→`&apos;` and `"`→`&quot;`.
  - In TEXT, `[`/`]` map to `(`/`)`.
  - **(call: planner)** A byte below 0x20 other than tab, LF or CR becomes a space, because XML 1.0 forbids it and Azure would answer 400.
  - The spoken text is never changed: the caller's offsets refer to the source text (spec §6.4).
- **Headers:** Azure's shape headers are `X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm`. Its content type is `application/ssml+xml`. WinHTTP's session `User-Agent` stays.
- **415** joins `voice_ais_failure_fatal()`. Its reason is the default "the speech provider returned HTTP 415".
- **`ai_http_win.c`:** the `L"Content-Type: application/json\r\n"` at `:409-411` comes from the parameter, converted to wide characters. There is exactly one Content-Type header.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_ai_http.c` (CRLF):
    - `test_ai_http_post_stream_ct_ex_no_session`: a NULL session gives -1 and "No session".
    - On the non-Windows stub, `"text/plain\r\nX: y"` is refused as the content type.
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_azure`: voice `en-GB-SoniaNeural`, lang `en-GB`, text `Hello.` gives exactly `<speak version='1.0' xml:lang='en-GB'><voice name='en-GB-SoniaNeural'>Hello.</voice></speak>`.
    - `test_vais_body_azure_nasty`: the TEXT for `k_nasty` is `He said &quot;hi&quot; \   &amp; &lt;b&gt; &apos;q&apos; (x) café 你好`. The `\x01` becomes a space and the tab is kept; assert the exact bytes.
    - `test_vais_body_azure_voice_escaped`: a voice `a'b` gives `name='a&apos;b'`.
    - `test_vais_voice_locale`:
      - `en-GB-SoniaNeural` gives `en-GB`;
      - `en-GB-Ada:DragonHDLatestNeural` gives `en-GB`;
      - `cmn-CN-Wavenet-A` gives `cmn-CN`;
      - `zh-CN-XiaoxiaoNeural` gives `zh-CN`;
      - `Kore`, `en-GB`, `e-GB-X`, `english-GB-X` and `""` give 0.
    - `test_vais_shape_headers_azure`, and `test_vais_content_type` for each shape.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_azure_resolve`: the default gives URL `https://eastus.tts.speech.microsoft.com/cognitiveservices/v1`, voice `en-GB-SoniaNeural`, lang `en-GB`, `model ""`. Voice `MyVoice` gives lang `en-US`.
    - `test_vais_azure_region_edit_asks_key`: a key bound with base `https://uksouth.tts.speech.microsoft.com` is not returned once the base is `https://westeurope.tts.speech.microsoft.com` (spec §7.2).
    - `test_vais_415_fatal`.
  - `tests/test_voice_aispeech_win.c`, `test_voice_ais_azure_wav` (the RAW WAV reader case, spec §11):
    - `HLS_WAV`, with an `azure` target and key `VR_KEY`.
    - The reply ends with `VTT_DONE` and frames > 0.
    - The request head contains `POST /cognitiveservices/v1`, `Ocp-Apim-Subscription-Key: test-key-0000`, `Content-Type: application/ssml+xml` and `X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm`.
    - The head does not contain `Authorization` or `application/json`.
    - The body starts with `<speak version='1.0'`.
    - `vr_target` gains a provider-id parameter, and existing callers pass `"custom"` or `"mistral"`.

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check Azure's seeds against the language-support page first.

- [ ] **Step 4: Run** the task check.

- [ ] **Step 5: Commit** by path:

```
feat(voice): Azure AI Speech, with SSML and a content type per request

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task A6: ElevenLabs, and the raw PCM16 decoder mode

**Files:**
- Modify: `src/core/voice_wavstream.h`, `src/core/voice_wavstream.c` (`VWS_RAW_S16_MONO`)
- Modify: `src/core/voice_aispeech.c` (the `elevenlabs` row; voice-ID check and `{voice}` in resolve)
- Modify: `src/core/voice_ais_shapes.h`, `src/core/voice_ais_shapes.c` (ELEVEN body, `voice_ais_shape_decoder`)
- Modify: `src/ui/voice_aispeech_win.c` (decoder mode from the shape; `AIS_MISTRAL_RAW` stays Mistral's)
- Modify: `tests/http_loopback_win.h`, `tests/http_loopback_win.c` (`HLS_PCM16`)
- Test: `tests/test_voice_wavstream.c`, `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/runner.c`

**Interfaces:**
- Consumes: A5's `VAIS_SHAPE_ELEVEN`; A2's `VAIS_AUTH_XI`, `voice_ais_base_normalise`.
- Produces:

```c
/* voice_wavstream.h */
typedef enum { VWS_RAW_NONE = 0, VWS_RAW_F32_MONO, VWS_RAW_S16_MONO } VoiceWavRaw;  /* S16: 24 kHz mono LE, no header */
/* voice_ais_shapes.h */
VoiceWavRaw voice_ais_shape_decoder(VoiceAisShape shape);   /* ELEVEN (QWEN from B5): VWS_RAW_S16_MONO; else VWS_RAW_NONE.
                                                             voice_ais_shapes.h includes voice_wavstream.h */
/* http_loopback_win.h */
HLS_PCM16   /* 200 application/octet-stream: the HlAudio samples as raw 16-bit LE PCM, no header, same writes */
```

Rules:
- **The row:** `elevenlabs`, per spec §5 verbatim: suffix `/text-to-speech/{voice}/stream?output_format=pcm_24000`, `VAIS_AUTH_XI`, has_model 1, style 0.
- **Resolve:** a voice that is not 1 to 63 of `[A-Za-z0-9_-]` gives "Enter an ElevenLabs voice ID" (spec §6.5). `{voice}` in the suffix is then replaced by the voice.
- **The ELEVEN body:** `{"text":…,"model_id":…}`, with the bracket mapping.
- **The decoder.** `VWS_RAW_S16_MONO` starts in `VWS_DATA`. It carries an odd byte across feeds, keeps the `RIFF????WAVE` window error, and counts one frame per 2 bytes. `voice_wavs_finish_ok` fails on a half frame.
- **`ais_fetch`** initialises the decoder with `t->shape == VAIS_SHAPE_MISTRAL ? AIS_MISTRAL_RAW : voice_ais_shape_decoder(t->shape)`.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_wavstream.c`:
    - `test_wavs_s16_odd_feeds`: 10 samples fed 1, 3, 5, 11 bytes at a time give the same 10 samples, and `finish_ok` is 1.
    - `test_wavs_s16_half_frame`: 7 bytes give 3 samples, and `finish_ok` is 0.
    - `test_wavs_s16_riff_window`: `RIFF????WAVE` inside the data, split across two feeds, gives `VWS_ERROR` "second WAV header".
    - `test_wavs_s16_frames`: 48000 bytes give `voice_wavs_frames == 24000`, and `voice_ais_frames_over(24000, 0, 24000) == 0`.
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_eleven`: `{"text":"Hello.","model_id":"eleven_flash_v2_5"}`.
    - `test_vais_body_eleven_nasty`: same escapes as OpenAI's `input`.
    - `test_vais_shape_decoder`.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_eleven_resolve`: the default gives URL `https://api.elevenlabs.io/v1/text-to-speech/6WwXjDDEMyNmFG95zycZ/stream?output_format=pcm_24000`.
    - `test_vais_eleven_voice_refused`: `a/b`, `a?b`, `a b`, `a%2F` and a 64-character ID each give "Enter an ElevenLabs voice ID".
    - `test_vais_eleven_pasted_endpoint` (Review Focus 2): base `"https://api.elevenlabs.io/v1/text-to-speech/XYZ/stream?output_format=pcm_24000"` resolves to the default URL with the configured voice. Saving it with `voice_ais_save_normalise` stores `""`.
  - `tests/test_voice_aispeech_win.c`, `test_voice_ais_eleven_pcm16` (the RAW PCM16 reader case):
    - `HLS_PCM16` with 0.25 s and an `elevenlabs` target.
    - `VTT_DONE`, with frames equal to 6000.
    - The head contains `POST /v1/text-to-speech/` + voice + `/stream?output_format=pcm_24000`, and `xi-api-key: test-key-0000`.
    - The head has no `Authorization`.
    - The body is `{"text":`… with `"model_id":`.

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check the three Infinity voice IDs and the models first.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3` (`fuzz_wavstream` reaches the decoder).

- [ ] **Step 5: Commit** by path:

```
feat(voice): ElevenLabs speech, raw 16-bit PCM streamed at 24 kHz

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

## After Part A

The main session runs these steps, in order. Each task above was reviewed by **claude-opus-5-5**: a fresh agent per task, given that task's diff. The maintainer sees each review's findings before a fixer is dispatched (CLAUDE.md).

1. **Final review.** **claude-fable-5-2** reviews the whole branch diff against `main`. Not Opus, which reviewed the tasks. Its effort is set explicitly, and it gets the diff, the spec and this plan's Review Focus. The maintainer sees its findings. Then comes one fix wave by `claude-sonnet-5-5`, followed by the task check.
2. **Once, after that fix wave:**
   - **Version.** Run `git fetch origin`. The version is one above both `main`'s `APP_VERSION` and this branch's last build at that moment; the patch never passes 99.
     - Bump `APP_VERSION` and `APP_VERSION_BINARY` in `src/ui/resource.h`, and README's `**Version**:` line.
     - Run `make clean && make release` (on `automaton` only).
     - Run `make test`, `make test SAN=1`, `make lint-gate`, `make fuzz-run`, `xvfb-run -a make wintest` and `make selftest-wine`.
     - Commit `build/win/nutshell.exe` with the bump.
   - **Test log.** Write `docs/test-log/vX.Y.Z-tts-providers-a.md` in `docs/test-log/README.md`'s format. List only what no automated suite reaches (spec §11, G5):
     - **The first real call for each Part A provider:** OpenAI, SiliconFlow, Azure and ElevenLabs. For each: Play sample, then one spoken reply. Note the voice, the language and any clicks between chunks.
       - OpenAI: "unsupported audio format" would mean its WAV rate is not 24 kHz. Note that the row works until 2027-01-06. Also note whether a style is heard with `gpt-4o-mini-tts`.
       - Azure: the maintainer's own region, edited into the Base URL, plus one Mandarin voice (`zh-CN-XiaoxiaoNeural`).
       - ElevenLabs: whether an Infinity voice ID must first be added to My Voices.
       - SiliconFlow: one CosyVoice voice in English and in Mandarin.
     - **Mistral after the upgrade:** the saved key still works without a prompt, and the upgrade notice shows the one base URL line.
     - **The Voice page's look across providers:**
       - the Base URL row sits where Custom's was;
       - the model row is hidden for Azure;
       - the style box is greyed for Azure, ElevenLabs and SiliconFlow;
       - switching provider reseeds the voice, model and base.
     - **The clear-text warning** on an edited `http://` base.

     The bodies, headers, bindings and readers are proven by the native and wintest suites and get no check.
   - **Notes.** Edit the Open list in `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`:
     - add "remove the OpenAI speech row after 2027-01-06" (spec §12 Q1, §13);
     - add "TTS providers Part B (Google, Gemini, MiniMax, Qwen)";
     - point to the Windows checks in the new test log.
   - **README** **(call: planner)**. It describes no AI speech today. Add one sentence after the speech-to-text sentence of the Voice paragraph (`:26`): "Spoken replies can use a Windows voice or an AI speech provider (Mistral, Azure AI Speech, ElevenLabs, OpenAI, SiliconFlow or a custom OpenAI-compatible server), each with its own editable base URL." Then run `make test` (`tests/test_shortcuts.c` reads README).
3. **The gate.** Push, then run `gh pr create --draft`. The body says the change has two parts and this is Part A. It carries the `Models:` line: `claude-opus-5-5 (spec, plan, task reviews, orchestration); claude-sonnet-5-5 (implementation, fixes); claude-fable-5-2 (final review)`. Then CLAUDE.md's flow: `gh pr ready N`, then `gh pr checks N --watch` until every check is green (CodeQL included), then `gh pr merge N --merge --auto`. Tell the maintainer what went in, then ask about a retrospective (CLAUDE.md).

---

## Part B — pull request 2

### Task B1: Start Part B from main

**Files:**
- Modify: `docs/superpowers/plans/2026-12-05-tts-providers.md` (Part B's Interfaces, only if Part A's review renamed something they consume)

**Interfaces:**
- Consumes: what Part A merged.
  - From `voice_aispeech.h`: `VoiceAisProvider`, `VoiceAisTarget` (with `auth`, `flags`, `lang`) and `VoiceAisShape`.
  - From `voice_ais_shapes.h`: `voice_ais_body`, `voice_ais_auth_line`, `voice_ais_shape_headers`, `voice_ais_shape_content_type`, `voice_ais_shape_decoder` and `voice_ais_voice_locale`.
  - `VWS_RAW_S16_MONO` and `ai_http_post_stream_ct_ex`.
- Produces: branch `feat/tts-providers-b` at `origin/main`, and a recorded baseline.

- [ ] **Step 1:** In `/home/thomas/nutshell-wt/tts-providers`, run `git fetch origin && git switch -c feat/tts-providers-b origin/main`. GitHub deleted `feat/tts-providers` on merge.
- [ ] **Step 2:** `grep -n` each name in the Consumes line above in `src/core/voice_aispeech.h`, `src/core/voice_ais_shapes.h`, `src/core/voice_wavstream.h` and `src/core/ai_http.h`. Expected: every name is found. A renamed one is corrected in Part B's tasks, and the correction is committed as `docs: TTS providers plan, Part B names after Part A`.
- [ ] **Step 3:** Rerun the `feat/ai-assistant-batch` check (the table near the top) against the new base.
- [ ] **Step 4: Run** the task check, and record the `make test` count as Part B's baseline.
- [ ] **Step 5: Commit** only if Step 2 changed the plan.

---

### Task B2: The WHOLE-JSON reader, and Google Cloud TTS

**Files:**
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (the `google` row, `VAIS_SHAPE_GOOGLE`, the Google voice check)
- Modify: `src/core/voice_ais_shapes.h`, `src/core/voice_ais_shapes.c` (reader kind, `VoiceAisWhole`, Google body and extraction, shape names)
- Modify: `src/ui/voice_aispeech_win.c` (dispatch by reader; the `voice.speech_reply` log line)
- Modify: `tests/http_loopback_win.h`, `tests/http_loopback_win.c` (`HLS_JSON`)
- Create: `tests/fixtures/voice_tts/provisional_google.json`, `tests/fuzz/fuzz_aisreply.c`, `tests/fuzz/corpus/aisreply/*` (2-4 seeds from the fixture)
- Modify: `Makefile` (CRLF: `aisreply` in `FUZZ_TARGETS`)
- Test: `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/runner.c`

**Interfaces:**
- Consumes: B1's list.
- Produces:

```c
/* voice_aispeech.h: VoiceAisShape gains VAIS_SHAPE_GOOGLE (B3 adds GEMINI, B4 MINIMAX, B5 QWEN, each appended) */
/* voice_ais_shapes.h */
typedef enum { VAIS_READ_RAW = 0, VAIS_READ_SSE, VAIS_READ_WHOLE } VoiceAisRead;
VoiceAisRead voice_ais_shape_reader(VoiceAisShape shape);   /* MISTRAL: SSE; GOOGLE: WHOLE; the rest RAW */
const char  *voice_ais_shape_name(VoiceAisShape shape);     /* "openai" "mistral" "azure" "eleven" "google" "gemini" "minimax" "qwen" */
#define VOICE_AIS_WHOLE_CAP_B64 19265536u   /* 4 * ceil(2 * VOICE_AIS_MAX_FRAMES / 3) + 65536 (spec §6) */
#define VOICE_AIS_WHOLE_CAP_HEX 28865536u   /* 4 * VOICE_AIS_MAX_FRAMES + 65536 */
size_t voice_ais_whole_cap(VoiceAisShape shape);            /* MINIMAX: HEX; other WHOLE shapes: B64; else 0 */
typedef struct { VoiceAisShape shape; unsigned char *buf; size_t len, cap, limit; int over; } VoiceAisWhole;
void voice_ais_whole_init(VoiceAisWhole *w, VoiceAisShape shape, size_t limit);  /* limit 0: the shape's cap */
/* 1 when the body has passed the limit: stop reading (w->over set, nothing more kept). */
int  voice_ais_whole_feed(VoiceAisWhole *w, const char *data, size_t len);
/* At the end of the body: decoded audio (heap; the caller secure_zero()s and frees), *len its
 * size, *hr 0; or NULL with *hr VOICE_AIS_HR_STREAM (over the limit, no audio string, an empty
 * or undecodable one). B4 adds MiniMax's code classes. */
unsigned char *voice_ais_whole_audio(VoiceAisWhole *w, size_t *len, long *hr);
void voice_ais_whole_free(VoiceAisWhole *w);                /* secure_zero, free, re-init */
/* http_loopback_win.h */
HLS_JSON    /* 200 application/json; the body is the file at HlAudio.sse_file, in the usual writes */
```

Rules:
- **The row:** `google`, per spec §5 verbatim: `VAIS_AUTH_GOOG`, has_model 0, style 0, models `NULL`. It is inserted in label order.
- **Resolve:** `t->lang` comes from `voice_ais_voice_locale(voice)`. A 0 gives "Enter a Google voice name such as en-GB-Neural2-A" (spec §6.2).
- **The body** is spec §6.2's, field for field: `{"input":{"text":…},"voice":{"languageCode":…,"name":…},"audioConfig":{"audioEncoding":"LINEAR16","sampleRateHertz":24000}}`, with the bracket mapping. The key goes only in `x-goog-api-key`, never as `?key=`.
- **The buffer** grows by doubling up to `limit`. Each growth allocates a new block, copies, swaps it into the field and only then wipes and frees the old one through a local. This is the CodeQL-safe form in MEMORY.md.
- **Google extraction:** `json_scan_path_string(buf, len, {"audioContent", NULL}, limit, …)`, then `base64_decode`. A string that is absent, empty or not base64 gives `VOICE_AIS_HR_STREAM`. The decoded bytes are a WAV, fed to the WAV decoder.
- **`ais_fetch`:**
  - **RAW:** as today.
  - **SSE:** Mistral, as today.
  - **WHOLE:** the stream callback feeds `voice_ais_whole_feed`, and returns 1 on over. When the post returns 0, it takes `voice_ais_whole_audio`, logs `voice.speech_reply shape=<voice_ais_shape_name> bytes=<buffered length>`, and then calls `fetch_feed` on the audio. Its `hr` decides the chunk, as a decoder failure does.
  - The reply buffer and the audio are wiped.
- **`fuzz_aisreply`** feeds the input to `voice_ais_whole_feed` for every WHOLE shape, using a small limit, then calls `voice_ais_whole_audio`, frees, and repeats.
- **The fixture** `provisional_google.json` is `{"audioContent":"<base64 of a 0.05 s 24 kHz mono 16-bit WAV>"}`, a form written from Google's synthesize reference.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_google`: voice `en-GB-Neural2-A`, lang `en-GB` gives exactly `{"input":{"text":"Hello."},"voice":{"languageCode":"en-GB","name":"en-GB-Neural2-A"},"audioConfig":{"audioEncoding":"LINEAR16","sampleRateHertz":24000}}`.
    - `test_vais_body_google_nasty`.
    - `test_vais_whole_google_fixture`: the fixture, fed in 1-byte and in 4,095-byte pieces, gives a WAV that the decoder takes to `finish_ok` with 1,200 frames.
    - `test_vais_whole_cap`: with a limit of 1,000, a 1,000-byte feed returns 0, and one more byte returns 1 with `over`. `voice_ais_whole_audio` then gives `VOICE_AIS_HR_STREAM`. 999 bytes plus 1 is still 0.
    - `test_vais_whole_cap_values`: `VOICE_AIS_WHOLE_CAP_B64 == 19265536`, `VOICE_AIS_WHOLE_CAP_HEX == 28865536`, and `voice_ais_whole_cap(VAIS_SHAPE_GOOGLE) == VOICE_AIS_WHOLE_CAP_B64`.
    - `test_vais_whole_empty_audio_fails` (Review Focus 5):
      - `{"audioContent":""}`, `{}`, `{"audioContent":"@@@"}` and `{"error":{"code":400}}` each give NULL and `VOICE_AIS_HR_STREAM`.
      - `{"audioContent":"<base64 of a 44-byte header, no data>"}` decodes, and the decoder's `finish_ok` is 0, which `ais_fetch` treats as `VOICE_AIS_HR_STREAM`.
    - `test_vais_shape_reader_and_name`: iterate every shape. Google has no shape headers, and its content type is `application/json`.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_google_resolve`: the default gives URL `https://texttospeech.googleapis.com/v1/text:synthesize`, lang `en-GB`, auth `VAIS_AUTH_GOOG`.
    - `test_vais_google_voice_refused`: `Kore` gives the Google resolve error.
  - `tests/test_voice_aispeech_win.c`, `test_voice_ais_google_whole_b64` (the WHOLE-JSON base64 case):
    - `HLS_JSON` with the fixture and a `google` target.
    - `VTT_DONE`, with frames equal to 1,200.
    - The head contains `POST /v1/text:synthesize` and `x-goog-api-key: test-key-0000`.
    - The head contains neither `key=` in the request line nor `Authorization`.

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check Google's seed voice names against the Chirp 3 HD and voice-list pages first. The spec marks them unverified.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3`.

- [ ] **Step 5: Commit** by path:

```
feat(voice): Google Cloud TTS, read as one JSON reply

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task B3: Google Gemini

**Files:**
- Modify: `src/core/json_scan.h`, `src/core/json_scan.c` (any `"[N]"` index)
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (the `gemini` row, `VAIS_SHAPE_GEMINI`)
- Modify: `src/core/voice_ais_shapes.c` (Gemini body, `<`/`>` mapping, the `steps` walk)
- Modify: `src/core/settings_help.c` (`SH_VOICE_AI_STYLE`: "For Custom, OpenAI and Gemini, …")
- Modify: `tests/fuzz/fuzz_aisreply.c` (GEMINI shape)
- Create: `tests/fixtures/voice_tts/provisional_gemini.json`
- Test: `tests/test_json_scan.c`, `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/runner.c`

**Interfaces:**
- Consumes: B2's `VoiceAisWhole`, `voice_ais_whole_audio`, `VAIS_READ_WHOLE`.
- Produces: `json_scan_path_string` accepts `"[N]"` for any decimal N from 0 to 65535, selecting the element at that index. `"[0]"` behaves as before.

Rules:
- **The row:** `gemini`, per spec §5 verbatim: `VAIS_AUTH_GOOG`, has_model 1, style 1, WHOLE reader with the B64 cap.
- **The body** is spec §6.3's, field for field. When `send_instructions` is set, the text item ends with `,"annotations":[{"type":"speech_metadata","style":…}]`.
- **Text mapping:** `<`→`(` and `>`→`)` apply to Gemini only, byte for byte, together with the bracket rule (spec §6.3).
- **Extraction:** walk `i` from 0 while `{"steps","[i]","type"}` is found, up to 64. The first step whose type is `model_output` is searched over `j` from 0 while `{"steps","[i]","content","[j]","type"}` is found, up to 64, for the first `audio` item. Its `data` is base64-decoded. No match gives `VOICE_AIS_HR_STREAM`.
- **The fixture:**
  - It is written from Google's speech-generation page (spec §6.3, unverified).
  - `steps[0]` has type `user_input`.
  - `steps[1]` has type `model_output`, and its content holds `[0]` a `text` item and `[1]` an `audio` item with `mime_type` `audio/wav` and `data` set to the base64 of a 0.05 s WAV.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_json_scan.c`:
    - `test_json_scan_index_n`: `{"a":[{"x":"0"},{"x":"1"},{"x":"2"}]}` gives `{"a","[2]","x"}` → `"2"`. `"[3]"` is not found. `"[01]"`, `"[]"`, `"[-1]"` and `"[65536]"` are not found.
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_gemini`: model `gemini-3.8-flash-tts`, voice `Kore` gives exactly `{"model":"gemini-3.8-flash-tts","input":[{"type":"user_input","content":[{"type":"text","text":"Hello."}]}],"response_format":{"type":"audio","mime_type":"audio/wav"},"generation_config":{"speech_config":[{"voice":"Kore"}]}}`.
    - `test_vais_body_gemini_style`: with style `calm`, the text item is `{"type":"text","text":"Hello.","annotations":[{"type":"speech_metadata","style":"calm"}]}`.
    - `test_vais_body_gemini_angles`: `a <sigh> [b]` is sent as `a (sigh) (b)`. The OpenAI body for the same text keeps `<sigh>`.
    - `test_vais_body_gemini_nasty`: `k_nasty`'s text value has `json_escape_string`'s escapes, with `<b>` sent as `(b)`.
    - `test_vais_whole_gemini_fixture`: audio from `steps[1].content[1]`, decoded to 1,200 frames.
    - `test_vais_whole_gemini_no_audio`: a `model_output` with only text gives `VOICE_AIS_HR_STREAM`.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_gemini_resolve`: URL `https://generativelanguage.googleapis.com/v1beta/interactions`, auth GOOG, a typed style sets `send_instructions`.
    - `test_vais_gemini_shares_across_bases`: speech-to-text using the AI assistant on Gemini gives `VAIS_KEY_CHAT` for Gemini speech (spec §7.2: same host, different base).

- [ ] **Step 2: Run** the Step 2 command.

- [ ] **Step 3: Implement.** Check the two 3.8 model ids and the four voices first.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3` (`fuzz_json` covers `json_scan`).

- [ ] **Step 5: Commit** by path:

```
feat(voice): Google Gemini speech through the Interactions API

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task B4: MiniMax, hex audio and provider error codes

**Files:**
- Create: `src/core/hex.h`, `src/core/hex.c`, `tests/test_hex.c`
- Modify: `src/core/json_scan.h`, `src/core/json_scan.c` (`json_scan_path_number`)
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (the `minimax` row, `VAIS_SHAPE_MINIMAX`, code classes in `voice_ais_failure_fatal` and the reason)
- Modify: `src/core/voice_ais_shapes.c` (MiniMax body and extraction)
- Modify: `src/ui/voice_aispeech_win.c` (the `voice.speech_error code=<n>` line)
- Modify: `Makefile` (CRLF: `src/core/hex.c` on the `WIN_TEST_SRCS` speech line)
- Modify: `tests/fuzz/fuzz_aisreply.c` (MINIMAX shape)
- Create: `tests/fixtures/voice_tts/provisional_minimax.json`, `tests/fixtures/voice_tts/provisional_minimax_error.json`
- Test: `tests/test_hex.c`, `tests/test_json_scan.c`, `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/runner.c`

**Interfaces:**
- Consumes: B2's `VoiceAisWhole`, `VOICE_AIS_WHOLE_CAP_HEX`.
- Produces:

```c
/* hex.h */
/* Decodes an even-length hex string (either case) into dst. The byte count, or (size_t)-1 for an
 * odd length, a non-hex byte, or cap too small (dst is then wiped). */
size_t hex_decode(const char *src, size_t len, unsigned char *dst, size_t cap);
/* json_scan.h: the number at path (an integer that fits a long). 1 and *out, else 0. */
int json_scan_path_number(const char *json, size_t len, const char *const *path, long *out);
/* voice_aispeech.h: a provider's own error code inside a 200 reply (spec §8) */
#define VOICE_AIS_HR_CODE_KEY(n)  (-100000L - (long)(n))   /* refused the key: fatal */
#define VOICE_AIS_HR_CODE_REQ(n)  (-200000L - (long)(n))   /* refused the request: fatal */
#define VOICE_AIS_HR_CODE_BUSY(n) (-300000L - (long)(n))   /* rate limit or server error: passing */
typedef enum { VAIS_CODE_KEY = 0, VAIS_CODE_REQ, VAIS_CODE_BUSY } VoiceAisCodeClass;
VoiceAisCodeClass voice_ais_minimax_class(long code);
/* The provider code inside a CODE_* hr, or -1 for any other hr. */
long voice_ais_hr_code(long hr);
```

Rules:
- **The row:** `minimax`, per spec §5 verbatim: Bearer, has_model 1, style 0, the HEX cap.
- **The body** is spec §6.5's, field for field: `{"model":…,"text":…,"stream":false,"output_format":"hex","voice_setting":{"voice_id":…},"audio_setting":{"format":"wav","sample_rate":24000,"channel":1}}`. `"url"` is never sent.
- **Extraction:**
  1. Read `{"base_resp","status_code"}` with `json_scan_path_number`.
  2. If it is present and not 0, the hr is the code's class: `VOICE_AIS_HR_CODE_KEY`, `VOICE_AIS_HR_CODE_REQ` or `VOICE_AIS_HR_CODE_BUSY` of that code. Codes above 99999 are clamped to 99999.
  3. Otherwise read `{"data","audio"}` and `hex_decode` it. An odd length, a non-hex byte or an empty string gives `VOICE_AIS_HR_STREAM`.
- **`voice_ais_minimax_class`.** It follows MiniMax's error-code table on the day (`platform.minimax.io/docs/api-reference/speech-t2a-http`, spec §8). The planner's reading, which the builder confirms or corrects from the page:
  - KEY: 1004 (authentication), 1008 (insufficient balance), 2049 (invalid API key);
  - BUSY: 1000, 1001, 1002, 1013, 1039;
  - REQ: everything else (1026, 2013 and the rest).

  A code the page classes differently follows the page, and the commit body lists the final sets.
- **Fatal:** `voice_ais_failure_fatal` is 1 for CODE_KEY and CODE_REQ, and 0 for CODE_BUSY.
- **Reasons, exact:**
  - CODE_KEY: "the speech provider refused the key (code N)";
  - CODE_REQ: "the speech provider refused the request (code N)";
  - CODE_BUSY: "the speech provider could not answer (code N)" **(call: planner: the spec gives no wording for a passing code)**.
- **`ais_fetch`** logs `voice.speech_error code=<voice_ais_hr_code(hr)>` when the code is 0 or more. It logs only the code, never the error message.
- **The fixtures** are written from MiniMax's reference:
  - `provisional_minimax.json` is `{"data":{"audio":"<hex of a 0.05 s WAV>","status":2},"extra_info":{…},"trace_id":"…","base_resp":{"status_code":0,"status_msg":"success"}}`;
  - `provisional_minimax_error.json` is `{"base_resp":{"status_code":1004,"status_msg":"…"}}`.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_hex.c`:
    - `test_hex_decode`: `"00ff7F"` gives `{0x00,0xFF,0x7F}`, 3.
    - `test_hex_decode_bad`: `"abc"`, `"0g"` and a cap of 1 for `"0000"` each give `(size_t)-1`. `""` gives 0.
  - `tests/test_json_scan.c`:
    - `test_json_scan_number`: `{"base_resp":{"status_code":1004}}` gives 1004. `0` gives 0. `"1004"` (a string), `1.5`, `1e3` and an absent path each give 0.
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_minimax`: model `speech-2.8-turbo`, voice `English_Graceful_Lady` gives exactly the spec body with `"text":"Hello."`.
    - `test_vais_body_minimax_nasty`.
    - `test_vais_whole_minimax_fixture`: 1,200 frames.
    - `test_vais_whole_minimax_hex_bad`: odd-length `data.audio`, a `zz` byte, and `""` each give `VOICE_AIS_HR_STREAM`.
    - `test_vais_whole_minimax_code`: the error fixture gives `VOICE_AIS_HR_CODE_KEY(1004)`. Status 1002 gives `CODE_BUSY(1002)`. Status 2013 gives `CODE_REQ(2013)`.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_code_hr`: fatal is 1, 1, 0 for KEY, REQ, BUSY. The three reasons are exact. `voice_ais_hr_code` round-trips, and gives -1 for 401 and for `VOICE_AIS_HR_NET`.
    - `test_vais_minimax_resolve`: URL `https://api.minimax.io/v1/t2a_v2`, Bearer.
  - `tests/test_voice_aispeech_win.c`:
    - `test_voice_ais_minimax_whole_hex`: `HLS_JSON` with the fixture gives `VTT_DONE` with 1,200 frames, and `Authorization: Bearer test-key-0000`.
    - `test_voice_ais_minimax_code_fatal`: the error fixture gives `VTT_ERROR` with hr `VOICE_AIS_HR_CODE_KEY(1004)` (spec §11).

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check the models, the four voice ids and the error-code table first.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3`.

- [ ] **Step 5: Commit** by path:

```
feat(voice): MiniMax speech, hex audio and its error codes

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task B5: Alibaba Qwen3-TTS over SSE, and the per-provider chunk limit

**Files:**
- Modify: `src/core/voice_speak.h`, `src/core/voice_speak.c` (`voice_speak_chunks_max`)
- Modify: `src/core/voice_aispeech.h`, `src/core/voice_aispeech.c` (the `qwen` row, `VAIS_SHAPE_QWEN`, `max_chunk`, Qwen events)
- Modify: `src/core/voice_ais_shapes.c` (Qwen body, header, reader kind SSE, decoder S16)
- Modify: `src/ui/voice_aispeech_win.c` (the chunker uses `t->max_chunk`; SSE lines go to the shape's parser; end-of-body rule)
- Modify: `tests/fuzz/fuzz_aisreply.c` (Qwen lines through `sse_line_feed`)
- Create: `tests/fixtures/voice_tts/provisional_qwen.sse`, `tests/fixtures/voice_tts/provisional_qwen_error.sse`
- Test: `tests/test_voice_speak.c`, `tests/test_voice_ais_shapes.c`, `tests/test_voice_aispeech.c`, `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/runner.c`

**Interfaces:**
- Consumes: A6's `VWS_RAW_S16_MONO`; B2's `voice_ais_shape_reader`; Mistral's `VoiceAisSse`, `VoiceAisEv` and `sse_line`.
- Produces:

```c
/* voice_speak.h: voice_speak_chunks with later chunks capped at chunk_max bytes (0: VOICE_SPEAK_CHUNK_MAX);
 * the first chunk's limit is min(VOICE_SPEAK_FIRST_CHUNK, chunk_max). Same splitting rules. */
size_t voice_speak_chunks_max(const char *text, size_t from, size_t *starts, size_t *lens,
                              size_t max, size_t chunk_max);
/* voice_aispeech.h: VoiceAisProvider and VoiceAisTarget gain */
size_t max_chunk;   /* largest chunk in bytes; 0 = the chunker's 1,000; only qwen sets 600 */
/* Qwen's stream, one SSE line at a time. Same contract as voice_ais_sse_line: fills *ev,
 * 1 when the stream is over. */
int voice_ais_qwen_line(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev);
```

Rules:
- **The row:** `qwen`, per spec §5 verbatim: Bearer, has_model 1, style 0, `max_chunk` 600, SSE reader, decoder `VWS_RAW_S16_MONO`.
- **Request:**
  - The body is `{"model":…,"input":{"text":…,"voice":…}}`, with the bracket mapping.
  - The shape header is `X-DashScope-SSE: enable` and nothing else **(call: planner: no Accept header, which the spec does not name)**.
- **Events** (spec §6.5). Each `data:` line is JSON, read with `json_scan`, because the base64 may pass 8,191 bytes:
  - an `error` event name, or a non-empty top-level `code`, is `VAIS_EV_ERROR`;
  - a non-empty `output.audio.data` is `VAIS_EV_AUDIO`, base64-decoded;
  - `output.finish_reason` equal to `stop` is `VAIS_EV_DONE` (after any audio on the same line);
  - anything else, including the final event's `output.audio.url`, is ignored. That URL is never copied, logged or fetched.

  An `ev.event` name for the log is only ever an event name.
- **`ais_fetch` for Qwen:**
  - The stream succeeds on DONE, or at the end of the body once audio has been seen (`audio_seen`).
  - An error event, or no audio at all, is `VOICE_AIS_HR_STREAM`, which is passing (spec §8).
- **The chunker call at `:591`** becomes `voice_speak_chunks_max(..., t->max_chunk)`.
- **The fixtures** are written from Alibaba's Qwen-TTS API page:
  - `provisional_qwen.sse` holds three audio events (base64 of raw 24 kHz 16-bit mono PCM, 400 samples each). A final event carries `"url":"http://dashscope-result-example.oss-cn-beijing.aliyuncs.com/x.wav"`, empty `data` and `finish_reason` `stop`.
  - `provisional_qwen_error.sse` holds one audio event, then an event with `"code":"InternalError"`.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_speak.c`:
    - `test_speak_chunks_max_600`: a 3,000-byte English text of sentences gives chunks of at most 600 bytes, with the first at most 200, covering the text.
    - `test_speak_chunks_max_mandarin`: 2,000 bytes of 3-byte characters with `。` sentence ends give chunks of at most 600 bytes, none ending inside a UTF-8 sequence.
    - `test_speak_chunks_max_zero_is_default`: 0 gives the same chunks as `voice_speak_chunks`.
  - `tests/test_voice_aispeech.c`:
    - `test_vais_qwen_events_fixture`: the fixture's lines through `sse_line_feed` give 3 AUDIO events (800 bytes each), then DONE. No event carries the URL text, and `ev.event` never contains `http`.
    - `test_vais_qwen_error_event`: the error fixture gives AUDIO, then ERROR.
    - `test_vais_qwen_split_reads`: the fixture fed 1 byte at a time gives the same events.
    - `test_vais_qwen_resolve`: URL `https://dashscope-intl.aliyuncs.com/api/v1/services/aigc/multimodal-generation/generation`, `max_chunk == 600`. Every other provider has 0 (iterate).
  - `tests/test_voice_ais_shapes.c`:
    - `test_vais_body_qwen`: model `qwen3-tts-flash`, voice `Cherry` gives exactly `{"model":"qwen3-tts-flash","input":{"text":"Hello.","voice":"Cherry"}}`.
    - `test_vais_body_qwen_nasty`.
    - `test_vais_shape_headers_qwen`.
  - `tests/test_voice_aispeech_win.c`, `test_voice_ais_qwen_sse` (the Qwen SSE case):
    - `HLS_SSE` with `sse_file` set to the fixture.
    - `VTT_DONE`, with frames equal to 1,200.
    - The head contains `Authorization: Bearer test-key-0000` and `X-DashScope-SSE: enable`.
    - After the end, `hl_requests(h) == 1`: no second request after the `url` event (spec §11).

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check the model and the four voices first.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3`.

- [ ] **Step 5: Commit** by path:

```
feat(voice): Alibaba Qwen3-TTS over SSE, in chunks of at most 600 bytes

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task B6: Refresh the model and voice lists, and check the key — the core

B6 is the first of two tasks for the list Refresh (refresh spec, approved 2026-12-06). It is split because one task would be too large for one implementer: **B6** is the pure core, the GET helper, their tests and the fuzz target; **B7** is the UI (the buttons, the status lines, the workers, the help entries, the AI page fixes and their `wintest` cases). B6 adds no caller to `settings.c`.

**Files:**
- Create: `src/core/voice_lists.h`, `src/core/voice_lists.c`, `tests/test_voice_lists.c`
- Create: `tests/fuzz/fuzz_voicelist.c`, and seeds in `tests/fuzz/corpus/voicelist/` (one per fixture below, copied)
- Create, in `tests/fixtures/voice_tts/`, each written from the provider's documented example (refresh spec Sources): `provisional_list_mistral_models.json`, `provisional_list_mistral_voices.json`, `provisional_list_azure_voices.json` (at least 30 voices, over 4 KB, one `Deprecated`), `provisional_list_eleven_models.json`, `provisional_list_eleven_voices.json` (`has_more` true with a `next_page_token`), `provisional_list_google_voices.json`, `provisional_list_gemini_models.json` (the native list: TTS, chat, image and embedding models, a `-preview`), `provisional_list_gemini_voices.json`, `provisional_list_minimax_voices.json`, `provisional_list_qwen_models.json` (one model with `offline_time`), `provisional_list_openai_models.json` (tts, transcribe, realtime, whisper and chat ids), `provisional_list_groq_models.json` (one `active:false`), `provisional_list_siliconflow_audio.json`, `provisional_list_siliconflow_stt.json`, `provisional_list_siliconflow_voices.json`
- Modify: `src/core/ai_http.h`, `src/ui/ai_http_win.c` (both CRLF: `ai_http_get_ex`, its stub, and the redirect-policy seam's comment)
- Modify: `Makefile` (CRLF: `voicelist` on `FUZZ_TARGETS`; the fuzz binaries link `libnutshell.a`, which picks up `voice_lists.c`)
- Test: `tests/test_voice_lists.c`, `tests/test_ai_http.c` (CRLF), `tests/test_voice_net_win.c`, `tests/runner.c`, `tests/win_runner.c`

**Interfaces:**
- Consumes: `voice_ais_providers`, `voice_ais_provider_find`, `voice_ais_resolve`'s `VoiceAisTarget`, `voice_ais_base_normalise`, `voice_ais_same_origin`, `voice_ais_minimax_class` (B4), `voice_stt_providers`, `voice_stt_resolve`'s `SttTarget`, `json_parse` and its accessors.
- Produces:

```c
/* ai_http.h: ai_http_get on a session the caller owns (a HINTERNET as void *); never opens or
 * closes it. Timeouts resolve 10 s, connect 10 s, send 10 s, receive recv_ms, set on the session
 * (a refusal is an error). It never follows a redirect: a 3xx is -1 with status_code set and
 * "Redirect refused (HTTP n)"; a refusal of that policy fails before anything is sent ("WinHTTP
 * redirect policy refused: n"). A body over max_body bytes (0: no cap) stops the read: -1,
 * status_code kept, body NULL, "Reply too large". A NULL session fails with "No session". Off
 * Windows it fails as ai_http_post_ct_ex's stub does. */
int ai_http_get_ex(void *session, const char *url, const char * const *headers,
                   size_t max_body, int recv_ms, AiHttpResponse *resp, AiNetCancel *nc);

/* voice_lists.h */
#define VL_MAX_PAGES   10
#define VL_MAX_ENTRIES 2000
#define VL_MAX_REPLY   (4u * 1024u * 1024u)
#define VOICE_LIST_BUSY       "Checking the key\xE2\x80\xA6"
#define VOICE_LIST_SAVE_FIRST "Save with voice on to check the key."

typedef enum { VL_ROW_TTS_MODEL = 0, VL_ROW_TTS_VOICE, VL_ROW_STT_MODEL, VL_ROW_STT_LIVE,
               VL_ROW_COUNT } VoiceListRow;
typedef enum { VL_NONE = 0, VL_FETCH, VL_MERGE } VoiceListCan;
/* provider: a VoiceAisProvider id for the TTS rows, an SttProvider id for the STT rows. */
VoiceListCan voice_list_can(VoiceListRow row, const char *provider);

typedef struct {
    VoiceListRow row;      /* the row whose request is sent; VL_ROW_STT_MODEL's reply also fills VL_ROW_STT_LIVE */
    char provider[16];
    char base[512];        /* the base the target was built from: no trailing '/', no endpoint suffix */
    char target_url[512];  /* the resolved speech or transcription URL; a list URL must share its origin */
    char host[256];        /* host[:port], for the status line */
    char lang[16];         /* the page's language id, for voice order ("" none) */
} VoiceListAsk;
/* From a resolved target and the Settings it came from (the page copy): 1 and *a, or 0 when the
 * row has no list for that provider or the base does not fit. */
int voice_list_ask_tts(const Settings *s, const VoiceAisTarget *t, VoiceListRow row, VoiceListAsk *a);
int voice_list_ask_stt(const Settings *s, const SttTarget *t, VoiceListAsk *a);

typedef struct {
    char url[1024];
    int  post;             /* 1: POST with body as application/json (MiniMax get_voice) */
    const char *body;      /* static; NULL for a GET */
    const char *auth;      /* the header prefix the key follows ("Authorization: Bearer ", ...) */
} VoiceListReq;
int voice_list_passes(const VoiceListAsk *a);   /* 2 for SiliconFlow's model row, else 1 */
/* 1 and *r for pass `pass` with the previous reply's cursor (NULL or "" for the first page); 0 when
 * the row has no list, the URL does not fit, the cursor is over 512 bytes, or the URL is not on
 * target_url's origin. The cursor is percent-encoded (everything outside RFC 3986 unreserved). */
int voice_list_plan(const VoiceListAsk *a, int pass, const char *cursor, VoiceListReq *r);

typedef struct {
    char id[CFG_STR_MAX];
    char name[65];         /* ElevenLabs' display name, cut on a UTF-8 boundary; "" otherwise */
    char locale[16];       /* Azure Locale, Google's first languageCodes entry */
    long long created;     /* unix seconds, 0 unknown (Qwen: published_time) */
    long long gone_at;     /* deprecation, shutdown_date or offline_time in unix seconds; 0 none */
    unsigned caps;         /* VL_CAP_* read from the reply */
} VoiceListEntry;
#define VL_CAP_SPEECH     1u   /* Mistral audio_speech, ElevenLabs can_do_text_to_speech */
#define VL_CAP_STT        2u   /* Mistral audio_transcription */
#define VL_CAP_LIVE       4u   /* Mistral audio_transcription_realtime */
#define VL_CAP_GENERATE   8u   /* Gemini supportedGenerationMethods holds generateContent */
#define VL_CAP_INACTIVE  16u   /* Groq active:false */
#define VL_CAP_DEPRECATED 32u  /* Azure Status Deprecated */
typedef struct { VoiceListEntry *e; size_t n, cap; } VoiceList;
void voice_list_free(VoiceList *l);   /* wipes, frees, zeroes */

/* Appends one reply's entries (at most VL_MAX_ENTRIES in all): 1 and the next page's cursor in
 * cursor ("" at the end), or 0 with nothing appended when the body is over VL_MAX_REPLY or not the
 * row's shape. Empty, control-character, over-long and duplicate ids are skipped. */
int voice_list_parse(const VoiceListAsk *a, int pass, const char *body, size_t len,
                     VoiceList *l, char *cursor, size_t cursor_cap);
/* Filters and orders `in` for `row` into `out` (refresh spec §4); sub is SiliconFlow's second pass
 * (its ids are removed) or NULL. Returns out->n. */
size_t voice_list_finish(const VoiceListAsk *a, VoiceListRow row, const VoiceList *in,
                         const VoiceList *sub, long long now, VoiceList *out);
/* The combo's strings, as consecutive NUL-terminated strings in buf: the fetched entries when
 * l->n > 0, else the seeds; SiliconFlow's voice row: the seeds, then fetched ids not among them.
 * An ElevenLabs voice is "Name · id" (U+00B7 between spaces), else the id. Returns the count;
 * strings that would not fit are left out. */
size_t voice_list_merge(const VoiceListAsk *a, VoiceListRow row, const VoiceList *l,
                        const char *const *seeds, char *buf, size_t cap);
/* The id to save for a shown string: the text after the last " · ", else the text. 0 when it does not fit. */
int voice_list_value(const char *shown, char *out, size_t cap);

typedef enum { VLR_NA = 0, VLR_OK, VLR_KEY, VLR_REFUSED, VLR_NOLIST, VLR_BUSY, VLR_NET, VLR_BAD,
               VLR_CANCELLED } VoiceListOutcome;
typedef struct {
    VoiceListOutcome o;
    int    status;         /* HTTP status, 0 for none */
    long   code;           /* MiniMax base_resp code, -1 none */
    size_t count;          /* VLR_OK: entries kept (set by the caller after finish) */
    char   detail[128];    /* VLR_KEY/VLR_REFUSED: the provider's message; VLR_NET: the transport error */
} VoiceListResult;
/* One reply. rc, status and error as ai_http_get_ex or ai_http_post_ct_ex left them; body may be NULL. */
void voice_list_classify(const char *provider, int rc, int status, const char *error,
                         const char *body, size_t len, int cancelled, VoiceListResult *r);
/* The block's status line (refresh spec §7, word for word). a->row picks the block; res is indexed
 * by VoiceListRow, rows outside the block or not fetched are VLR_NA. A block with no result
 * other than VLR_NA or VLR_CANCELLED gives "". */
void voice_list_status(const VoiceListAsk *a, const VoiceListResult res[VL_ROW_COUNT],
                       char *out, size_t cap);
```

Rules:
- **The tables are refresh spec §3**, verbatim: every endpoint, query, header and filter. Paging parameters: Mistral `page_token` (reply `next_page_token`), ElevenLabs `next_page_token`, Gemini `pageToken`, Qwen `page_no` (the cursor is the next page number); the rest are one page.
- **Auth prefixes** are the provider's speech or transcription header from spec §5, except Gemini's speech-to-text list, which uses `x-goog-api-key: ` (refresh spec §3.2). `voice_list_plan` never takes the key.
- **Base:** `voice_list_ask_tts` uses the typed `voice_tts_base` normalised as `voice_ais_resolve` does (`voice_ais_base_normalise`), else the provider's default; Custom uses its normalised URL. `voice_list_ask_stt` uses the provider's base, Custom's normalised URL, or, with `key_from_chat`, that chat provider's speech-to-text base. `{origin}` is the base's scheme, host and port.
- **Order, filters and drops** are refresh spec §4. Dates are read as ISO 8601 (`YYYY-MM-DD`, optionally with a time and `Z`) or unix seconds, whichever the field holds; a date that does not parse counts as none.
- **Classify** (refresh spec §7): 401 and 403 are `VLR_KEY`; a 4xx whose body's `code` is `InvalidApiKey` is `VLR_KEY`; 404, 405 and a 3xx are `VLR_NOLIST`; 429 and 5xx are `VLR_BUSY`; another 4xx is `VLR_REFUSED`; rc -1 with status 0 is `VLR_NET` (the error copied); `cancelled` wins over all of them. A MiniMax 2xx whose `base_resp.status_code` is not 0: 1004 and 2049 `VLR_KEY`, `voice_ais_minimax_class` BUSY `VLR_BUSY`, else `VLR_REFUSED`, with `code` set. The message rule is refresh spec §7's.
- **Status:** the first `VLR_KEY` row wins; else any `VLR_OK` row gives the "Key works" line, with the failed row's sentence after it; else the first row's failure. Counts are pluralised ("1 model", "2 models"). A message ending in `.` gets no second one.
- **Secrets:** `voice_list_free` and every scratch copy of a reply are wiped with `secure_zero()`. Nothing in `voice_lists.c` logs.
- **`ai_http_get_ex`** shares `ai_http_get_impl`'s request code but takes the caller's session, sets `WINHTTP_OPTION_REDIRECT_POLICY_NEVER` on the request as `ai_http_post_ct_ex` does, and checks the running total against `max_body` before each `realloc`. `ai_http_get` stays until B7 moves its one caller.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_voice_lists.c`:
    - `test_vlist_can`: every provider of both tables against refresh spec §3 (greyed ones `VL_NONE`, SiliconFlow's voice row `VL_MERGE`, the Live row only for OpenAI and Mistral).
    - `test_vlist_plan_urls`: each fetch row's exact URL, method, body and auth prefix with the default bases (Mistral voices `https://api.mistral.ai/v2/audio/voices?type=all&page_size=100`; MiniMax `POST https://api.minimax.io/v1/get_voice` with `{"voice_type":"all"}`; Gemini speech-to-text `https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000` with `x-goog-api-key: `).
    - `test_vlist_plan_edited_base`: an Azure base in another region, and a Mistral base edited to `https://eu.example.com/v1` giving `https://eu.example.com/v2/audio/voices?...`.
    - `test_vlist_plan_no_key_in_url`: for every provider and row, no URL holds `key=`, and every auth prefix ends in `": "` or `"Bearer "`.
    - `test_vlist_plan_cross_origin`: a target URL on another host or port than the base gives 0.
    - `test_vlist_plan_cursor`: `a b/c&d` is `a%20b%2Fc%26d` under each paging parameter; a 513-byte cursor gives 0.
    - `test_vlist_ask`: default and edited TTS bases, Custom's URL, and a speech-to-text ask with `key_from_chat` and chat provider `openai`.
    - `test_vlist_parse_fixtures`: each fixture's entry count, and the cursor of the ElevenLabs voices fixture.
    - `test_vlist_parse_bad`: not JSON, an empty body, a wrong-typed list and a body over `VL_MAX_REPLY` give 0 with nothing appended.
    - `test_vlist_parse_ids`: empty, missing, numeric, duplicate, over-long and CR/LF ids are skipped.
    - `test_vlist_entry_cap`: 2,500 generated entries keep 2,000.
    - `test_vlist_finish_openai`: the TTS row keeps only `tts` ids; the STT row `transcribe` and `whisper` ids without `live` or `realtime`; the Live row the rest of the transcribe ids; a passed `shutdown_date` dropped; newest `created` first.
    - `test_vlist_finish_mistral`: each capability; a passed `deprecation` dropped, a future one last.
    - `test_vlist_finish_groq`, `test_vlist_finish_qwen`, `test_vlist_finish_siliconflow_subtract`.
    - `test_vlist_finish_gemini`: the TTS row keeps `tts` ids; the STT row drops `tts`, `image` and `embedding` and non-`generateContent` models; `gemini-3.8-flash` before `gemini-2.5-flash` before `gemini-2.5-flash-preview`.
    - `test_vlist_finish_voice_locale`: with `en-GB`, Azure gives `en-GB` voices, then other `en-*`, then the rest by name; `Deprecated` dropped. The same for Google.
    - `test_vlist_merge`: fetched entries replace the seeds; none fetched gives the seeds; SiliconFlow puts the seeds first and drops a duplicate; ElevenLabs gives `Rachel · 21m00Tcm4TlvDq8ikWAM`, and a 100-byte name is cut on a UTF-8 boundary.
    - `test_vlist_value`: `Rachel · 21m00Tcm4TlvDq8ikWAM` gives the id; `Kore` gives `Kore`; `a · b · c` gives `c`; a small `cap` gives 0.
    - `test_vlist_classify`: every class above, MiniMax 1004, 2049, 1002 and 2013, DashScope `InvalidApiKey`, a cancel; the message from each shape, control characters removed and cut to 120 bytes on a UTF-8 boundary.
    - `test_vlist_status_lines`: each row of refresh spec §7's table word for word, both blocks, the partial-failure sentence, the singular counts, and "" for an all-`VLR_NA` result.
  - `tests/test_ai_http.c` (CRLF): `test_ai_http_get_ex_stub`: NULL `resp` gives -1; otherwise the stub's error.
  - `tests/test_voice_net_win.c`, beside `test_ai_stream_ex_no_redirect`:
    - `test_ai_get_ex_reads_body`: `HLS_JSON` with the OpenAI models fixture gives rc 0, status 200, the file's bytes, and a head with `GET ` and the caller's header.
    - `test_ai_get_ex_no_redirect`: `HLS_302` gives -1, status 302, "Redirect refused (HTTP 302)", and `hl_requests(h) == 1`.
    - `test_ai_get_ex_policy_refused`: with `ai_http_test_fail_redirect_policy(1)`, -1 with "WinHTTP redirect policy refused", and `hl_requests(h) == 0`.
    - `test_ai_get_ex_body_cap`: the Azure voices fixture with `max_body` 4096 gives -1, "Reply too large", body NULL.
    - `test_ai_get_ex_no_session`: NULL session gives "No session".

- [ ] **Step 2: Run** the Step 2 command, plus the wintest form.

- [ ] **Step 3: Implement.** Check each endpoint, query and field name against its Source first. A field that cannot be found there is left out and named in the commit body; none is invented.

- [ ] **Step 4: Run** the task check, then `make fuzz-run 2>&1 | tail -3` (it must list `voicelist`).

- [ ] **Step 5: Commit** by path:

```
feat(voice): model and voice lists, read and checked in core, and a GET that never follows a redirect

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task B7: The ↻ buttons and status lines on Settings > Voice, and the AI page's Refresh fixes

**Files:**
- Create: `src/ui/voice_lists_win.h`, `src/ui/voice_lists_win.c`
- Modify: `src/ui/voice_net_win.h`, `src/ui/voice_net_win.c` (`VNK_LIST`)
- Modify: `src/ui/settings.c` (four buttons, two status lines, the two list workers, the enable and cancel rules, `voice_list_value` on the AI voice row; the AI page's `fetch_models_thread` and `WM_AI_MODELS_DONE`)
- Modify: `src/ui/resource.h` (`IDC_VOICE_AI_MODEL_REFRESH 3135`, `IDC_VOICE_AI_VOICE_REFRESH 3136`, `IDC_VOICE_MODEL_REFRESH 3137`, `IDC_VOICE_LIVE_REFRESH 3138`; if `main` or B5 took one, the next free)
- Modify: `src/core/ai_http.h`, `src/ui/ai_http_win.c` (CRLF: remove `ai_http_get` and its stub)
- Modify: `src/core/settings_help.h`, `src/core/settings_help.c` (four `SH_VOICE_*_REFRESH` entries; `SH_AI_REFRESH`'s text says the current model is kept and a redirect is refused)
- Modify: `Makefile` (CRLF: `src/core/voice_lists.c` and `src/ui/voice_lists_win.c` on the `WIN_TEST_SRCS` speech line)
- Modify: `tests/integration/cases/50-window.ps1`, `tests/integration/README.md` (`settings_help_tool_count`: 107 tools become 111, one tip per button through `page_track`; the Voice page's 23 become 27)
- Test: `tests/test_voice_aispeech_win.c`, `tests/win_runner.c`, `tests/test_settings_help.c` (only if a count there moves)

**Interfaces:**
- Consumes: all of B6's `voice_lists.h`, and `ai_http_get_ex`.
- Produces:

```c
/* voice_net_win.h: VoiceNetKind gains */
VNK_LIST = 4   /* a Settings list fetch (voice_lists_fetch): GETs through ai_http_get_ex */
/* voice_lists_win.h: one block's fetch, on the calling worker thread. A session from
 * voice_net_open(VNK_LIST); NULL: every asked row VLR_NET with the gate's text, nothing sent, -1.
 * For each ask in order, each pass, each page up to VL_MAX_PAGES: voice_list_plan, then
 * ai_http_get_ex(session, url, hdrs, VL_MAX_REPLY, 30000, ...) or, for a POST,
 * ai_http_post_ct_ex(session, ..., "application/json", body, len, 10000, 30000, ...);
 * voice_list_classify; voice_list_parse. The first VLR_KEY or a cancel ends the block. Then
 * voice_list_finish into out[row] (the STT ask fills VL_ROW_STT_MODEL and, when voice_list_can
 * says so, VL_ROW_STT_LIVE) and res[row].count. The auth header is sent only with a non-empty key.
 * Returns 0, or -1 when the gate refused. */
int voice_lists_fetch(const VoiceListAsk *asks, size_t n, const char *key, long long now,
                      VoiceList out[VL_ROW_COUNT], VoiceListResult res[VL_ROW_COUNT],
                      AiNetCancel *nc);
```

Rules:
- **The rules are refresh spec §5 to §8**: button only (D2), the enable rule, a click fetches the whole block, cancel on any change to the block, the status wording, the help texts.
- **The worker context** follows `FetchModelsCtx` (`settings.c:472`): a `WorkerLife`, an `AiNetCancel`, the `HWND`, the block, the asks, a copy of the key, and the results. `SettingsDlgData` gains `VoiceListCtx *vlist[2]` and one `ThreadJoinList vlist_thread`. The result comes back as `WM_VOICE_LIST_DONE` (`WM_USER + 201`); a context that is no longer `d->vlist[block]` is released unread. `WM_DESTROY` fires, joins (1,000 ms, as for `d->models`) and releases both.
- **The key** is Play sample's (`voice_page_copy`, `voice_ais_resolve`, `voice_ais_key`) for the speech block, and `voice_stt_resolve` with `key_from_chat ? ai_api_key : stt_api_key` for the other. A resolve failure sends nothing and puts its text in the status line. The page copy and every key copy are wiped.
- **Rows.** The ↻ is each combo's `hExtra`, width 26, like `IDC_AI_REFRESH` (`settings.c:2897`), drawn by the same owner-draw branch (`:1854`). The status lines are `make_hint` rows placed as refresh spec §7 says, shown and hidden with their block in `voice_rows_apply` and `voice_speech_apply`. `voice_enable_sync` enables the buttons last, after its loop, by refresh spec §6's rule.
- **Filling a combo** uses `voice_list_merge` and then restores the edit text read before (refresh spec §4); the wide API is used for the strings, which are UTF-8.
- **ElevenLabs pick (D3).** `CBN_SELCHANGE` on `IDC_VOICE_AI_VOICE` posts `WM_VOICE_LIST_PICK` (`WM_USER + 202`), whose handler sets the edit text to `voice_list_value()` of the picked string (the combo writes the item's text into the edit after the notification, so it cannot be done inside it). `voice_page_read` and `voice_page_copy` pass the AI voice through `voice_list_value()` too.
- **The AI page (D4, refresh spec §8):** `fetch_models_thread` opens `ns_winhttp_open(NULL)`, calls `ai_http_get_ex(session, url, hdrs, VL_MAX_REPLY, 120000, ...)` and closes the session; a NULL session is an "Error:" result with `ns_winhttp_failure_text`. `WM_AI_MODELS_DONE` restores the old edit text instead of selecting item 0. Then `ai_http_get` has no caller and is removed with its stub.
- **Logging:** `voice_lists_fetch` logs one `voice.list kind=<tts_model|tts_voice|stt> provider=<id> status=<n> count=<n> pages=<n>` line per row, and nothing else; every header line and reply body is wiped.
- **Design system:** no `RGB(`, `CreateFont` or `MessageBox`; the status lines are never a notice.

- [ ] **Step 1: Write the failing tests** in `tests/test_voice_aispeech_win.c` (the loopback; the asks built with `voice_list_ask_tts` and `voice_list_ask_stt` from a Settings whose base points at `http://127.0.0.1:<port>/v1`):
  - `test_voice_lists_fetch_200`: Custom, TTS model row, `HLS_JSON` with the OpenAI models fixture: `VLR_OK`, the fixture's id count, a head with `GET /v1/models` and `Authorization: Bearer test-key-0000`.
  - `test_voice_lists_fetch_no_key`: the same with key `""`: no `Authorization` in the head.
  - `test_voice_lists_fetch_401_stops`: Mistral, both rows, `HLS_401`: the model row `VLR_KEY` with status 401, the voice row `VLR_NA`, `hl_requests(h) == 1`.
  - `test_voice_lists_fetch_302`: `HLS_302`: `VLR_NOLIST` with status 302, `hl_requests(h) == 1`.
  - `test_voice_lists_fetch_page_cap`: ElevenLabs voices on `HLS_JSON` with the voices fixture (always `has_more`): `hl_requests(h) == 10`, and the count is one page's (duplicates dropped).
  - `test_voice_lists_fetch_gate_off`: voice gate off: -1, `voice_net_open_count()` unchanged, `hl_requests(h) == 0`.
  - `test_voice_lists_fetch_cancel`: `HLS_HANG`, the cancel fired from another thread after 100 ms: `VLR_CANCELLED` within 5 s. It takes the same Wine skip as the other WinHTTP-abort cases.

- [ ] **Step 2: Run** the wintest form of the Step 2 command.

- [ ] **Step 3: Implement.** The look of the buttons and status lines is a Windows test-log check (After Part B), not this task's.

- [ ] **Step 4: Run** the task check, then `make selftest-wine` (an idle launch must still print `voice-net-opens: 0`).

- [ ] **Step 5: Commit** by path:

```
feat(voice): ↻ refresh the speech and speech-to-text lists, which also checks the key

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

## After Part B

Same order and roles as "After Part A": claude-opus-5-5 reviews each task, then **claude-fable-5-2** gives the final whole-branch review with its effort set explicitly. The maintainer sees all findings before the one fix wave by `claude-sonnet-5-5`.

1. **Once, after the fix wave:** the version, the build and the six checks exactly as in After Part A step 2, with a version one above `main`'s and this branch's last build at that moment.
2. **Test log.** Write `docs/test-log/vX.Y.Z-tts-providers-b.md` with only what automation cannot reach (spec §11):
   - **Google Cloud TTS:** whether a plain API key is accepted at all (spec §6.2: a refusal means the row is removed in a follow-up, without OAuth). Also one WaveNet and one Chirp 3 HD voice, and one `cmn-CN` voice.
   - **Gemini:** that a reply is heard at all, since the reply JSON is unverified. Whether a typed style is audible.
   - **MiniMax:** one English and one Mandarin voice. A wrong key gives "refused the key (code N)"; note N.
   - **Qwen:** that the pitch and speed sound right (the PCM rate is unverified). One Mandarin reply. One reply longer than 600 characters, with no gap or click at the chunk joins.

   For each provider, note whether playback starts noticeably late (WHOLE-JSON: spec §6).

   **The list Refresh (B6, B7; refresh spec §12, D6).** The first real call of each unproven endpoint; for each, note the status line word for word:
   - **Google Cloud TTS voices with an API key:** ↻ on AI voice. A list, or "Key refused (HTTP n)" with the message; a refusal means the row is greyed in a follow-up.
   - **Gemini voices:** ↻ on AI voice. A list appears; note any seed voice missing from it.
   - **Qwen model list** on `dashscope-intl`: ↻ on AI speech model. A list with `qwen3-tts-flash` in it, or the status.
   - **SiliconFlow `type=audio`:** ↻ on AI speech model. Only speech models are listed, no speech-to-text model.
   - **The buttons and status lines at 100% and 200%:** the four ↻ sit beside their combos like the AI page's, and the two status lines wrap inside the page.
   - **Closing Settings while a list loads** on a slow network (or a throttled one): the window closes at once, and nothing is left running.
   - **The AI page's Refresh** with a model typed that the provider does not list: the typed model stays after the refresh.
3. **Notes:** close "TTS providers Part B" in the Open list. Add any provider whose first real call fails as a follow-up, to be fixed or removed from `k_providers[]` (spec §13), and any list endpoint whose first call fails, to be fixed or greyed (refresh spec §12). Point to the new test log.
4. **README:** add Alibaba Qwen, Google Cloud TTS, Google Gemini and MiniMax to Part A's sentence, in the table's label order. Then run `make test`.
5. **The gate:** as in After Part A step 3. The PR body says this is Part B of two. Then ask the maintainer about a retrospective.
