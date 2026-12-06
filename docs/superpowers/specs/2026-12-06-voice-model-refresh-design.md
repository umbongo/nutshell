# Refresh the voice model and voice lists, and check the key — design

**Status**: Approved by the maintainer 2026-12-06. Written by claude-opus-5-5 from the
draft `.superpowers/sdd/2026-12-06-tts-providers-b/model-refresh-design.md` and the
maintainer's decisions of the same day (§1), which override the draft where they differ.
Provider facts were read on 2026-12-06 (Sources). What could not be checked is marked
**provisional**, and §12 lists it.

It extends the TTS providers design (`2026-12-05-tts-providers-design.md`), whose
anti-goals (§2), key rules (§7) and resolve texts (§8) it keeps. It is built as Tasks B6
and B7 of the TTS providers plan (`docs/superpowers/plans/2026-12-05-tts-providers.md`).

## 1. Decisions (maintainer, 2026-12-06)

- **D1. Where.** Part B of TTS providers, after B5 (Qwen), on the same branch and pull
  request. The plan splits it in two tasks: B6 the core and the GET helper, B7 the UI.
- **D2. Button only.** Nothing fetches by itself. The seeds show until ↻ is clicked, and a
  ↻ click is the only thing that sends a list request. The draft's automatic triggers (on
  showing the page, on a key, base, provider or tick change) are dropped.
- **D3. ElevenLabs voices** are shown as `Name · id`. Picking one saves only the id
  (`voice_list_value()`).
- **D4. The AI assistant page's Refresh** gets both fixes in this work:
  - it never follows a redirect with a key: it moves to the new `ai_http_get_ex()` on a
    session the caller owns, with `WINHTTP_OPTION_REDIRECT_POLICY_NEVER`;
  - it keeps the current model when that model is not in the fetched list (no reset to
    item 0).
- **D5. Goals.**
  - "Always have the latest model available": filter by the capability or kind the
    provider documents, or by its documented naming, never by an allow-list alone; newest
    first wherever the API gives a date or a version.
  - "Use the same function to test if the api key works": the list call is the key check,
    and its result goes in the block's status line.
- **D6. Unproven endpoints** become first-real-call checks in the Windows test log: Google
  Cloud voices with an API key, Gemini voices, the Qwen list host, SiliconFlow's
  `type=audio`.
- The new workers are accepted (the draft's §6 question): two Settings-only workers, below.

## 2. Goals and anti-goals

- Four rows of Settings > Voice get a ↻ button: **AI speech model**, **AI voice**,
  **Speech-to-text model** and **Live model**. A click fetches that block's lists with the
  key on the page and says in the block's status line whether the key works.
- Anti-goals, kept from the TTS spec: a key never goes in a URL; a key never follows a
  redirect; no URL read from a reply is ever fetched; nothing reaches the network while
  voice or the AI assistant is off; an idle launch sends no request (`voice-net-opens: 0`).
- Not a goal: a config field. A fetched list lasts for the Settings window only.

## 3. What each provider offers

✓ is a working fetch. **Greyed**: the button shows but is disabled for that provider, and
its help says why. **Merge**: the fetched entries are added after the seeds. `{base}` is the
base the target was built from (the edited Base URL or the default, normalised, without the
endpoint suffix). `{origin}` is its scheme, host and port. The auth header is the one the
provider's speech or transcription request sends, except where marked.

### 3.1 AI speech block: model row and voice row

| Provider | AI speech model | AI voice |
|---|---|---|
| Mistral | ✓ `GET {base}/models`: `capabilities.audio_speech` true [M1] | ✓ `GET {origin}/v2/audio/voices?type=all&page_size=100`, paged with `page_token` / `next_page_token` [M2] |
| Azure | (no model row) | ✓ `GET {base}/cognitiveservices/voices/list`, `Ocp-Apim-Subscription-Key` [A1] |
| ElevenLabs | ✓ `GET {base}/models`: `can_do_text_to_speech` true [E1] | ✓ `GET {origin}/v2/voices?page_size=100`, `has_more` and `next_page_token` [E2] |
| Google Cloud TTS | (no model row) | ✓ **provisional** `GET {base}/voices` with `x-goog-api-key` [G1] |
| Gemini | ✓ `GET {base}/models?pageSize=1000`: ids containing `tts` [G2][G3] | ✓ **provisional** `GET {base}/voices`, `x-goog-api-key` [G3] |
| MiniMax | **greyed**: no model list is documented [X1] | ✓ `POST {base}/get_voice`, body `{"voice_type":"all"}`: system, cloned and designed voices [X1] |
| Qwen | ✓ **provisional** `GET {base}/models?capabilities=TTS&page_size=100` [Q1] | **greyed**: system voices have no list |
| OpenAI | ✓ `GET {base}/models`: ids containing `tts` [O1] | **greyed**: no voice list [O1] |
| SiliconFlow | ✓ **provisional** `GET {base}/models?type=audio`, minus `?type=audio&sub_type=speech-to-text` (two requests) [S1] | merge: `GET {base}/audio/voice/list`, the account's uploaded voices (`uri`) [S2] |
| Custom | ✓ `GET {base}/models`, unfiltered | **greyed**: no standard endpoint |

### 3.2 Speech-to-text block: model row and Live row

One request fills both rows of this block (they share one key).

| Provider | Speech-to-text model | Live model |
|---|---|---|
| OpenAI | ✓ `GET {base}/models`: ids containing `transcribe` or starting `whisper`, and containing neither `live` nor `realtime` [O1] | ✓ the same reply: ids containing `transcribe` and also `live` or `realtime` |
| Groq | ✓ `GET {base}/models`: ids containing `whisper`; `active:false` dropped [R1] | (row not shown) |
| Mistral | ✓ `GET {base}/models`: `capabilities.audio_transcription` [M1] | ✓ the same reply: `capabilities.audio_transcription_realtime` [M1] |
| Gemini | ✓ `GET {origin}/v1beta/models?pageSize=1000` (the native list on the same host) with **`x-goog-api-key`**: `supportedGenerationMethods` holds `generateContent`, the id starts `gemini-` and holds none of `tts`, `image`, `embedding` [G2] | (row not shown) |
| Custom | ✓ `GET {base}/models`, unfiltered | (row not shown) |
| Use current AI assistant | that provider's rule above, with the AI assistant's key | ✓ when that provider is OpenAI or Mistral |

The Gemini exception: the transcription request uses Bearer on the OpenAI-compatible path,
but the native list's documented header is `x-goog-api-key`; both are Google's headers on
the same origin, so the key still goes only where Google documents it.

## 4. Filtering, order, merging

- **Newest first (D5):**
  - OpenAI, Groq, SiliconFlow and Mistral: by `created`, newest first.
  - Mistral: a model whose `deprecation` date has passed is dropped; one with a future date
    goes last. OpenAI: a model whose `shutdown_date` has passed is dropped.
  - Qwen: by `published_time`, newest first; a model with
    `inference_offline_info.offline_time` set is dropped.
  - Gemini: no date, so by the version in the id (`gemini-3.8` before `gemini-2.5`), a
    stable model before its `-preview`.
  - ElevenLabs and Custom: the API's order.
  - "Now" is a parameter, so the pure functions are testable. Dates are ISO 8601 or unix
    seconds, as each API gives them.
- **Voices:**
  - Azure and Google: the page's Language first (the exact locale, then the same primary
    language), then the rest by name. Azure `Status` `Deprecated` is dropped.
  - Mistral, ElevenLabs, Gemini and MiniMax: the API's order.
- **Dropped always:** an empty id, an id with a control character, an id over
  `CFG_STR_MAX - 1` bytes, a duplicate (the first is kept).
- **Caps per click:** 10 pages a row, 4 MB a reply (Azure's voice list is the large one),
  2,000 entries a row. Reaching a cap keeps what was read and stops.
- **Merging.** A row whose fetch kept at least one entry shows the fetched list instead of
  the seeds. SiliconFlow's voice row shows the seeds, then the fetched entries not already
  among them. A row that kept nothing, or failed, keeps the seeds.
- **The current value is never changed by a refresh.** The combo's edit text after a
  refresh equals the text before it, in the list or not; an empty value stays empty, so the
  cue banner still says "the provider's default".
- **ElevenLabs (D3).** An entry shows as `Name · id` (U+00B7 between two spaces); a name
  is cut to 64 bytes on a UTF-8 boundary. Picking one puts only the id in the edit box, and
  Save and Play sample read the box through `voice_list_value()` too, so `Name · id` never
  reaches the config. No built-in id contains ` · `, so the AI voice row applies it for
  every provider.

## 5. Key and host

- **Speech block:** the page copy (`voice_page_copy()`), then `voice_ais_resolve()`, then
  `voice_ais_key(c, &t)`: Play sample's path exactly. The typed key is used only while its
  binding matches, and a shared key only under `voice_ais_key_shared()`'s same-origin rule.
- **Speech-to-text block:** `voice_stt_resolve()` on the page copy; the key is
  `ai_api_key` when `key_from_chat` is set, else `stt_api_key`. An empty key on any provider
  but Custom stops the request; the line says "Enter the AI assistant's API key." when
  `key_from_chat` is set ("Use current AI assistant"), else "Enter a speech-to-text API key."
  (`voice_list_stt_key_msg()`).
- **A resolve failure sends nothing** and shows the resolve text of TTS spec §8 (for
  example "Enter a speech API key") in the status line.
- **The list URL is built from the resolved base**, and the core refuses one that is not
  `voice_ais_same_origin()` with the resolved target URL. Mistral's, ElevenLabs' and
  Gemini's `{origin}/…` paths are on the same origin.
- **The key goes only in a header**, never in a URL (Gemini's docs show `?key=`; Nutshell
  sends `x-goog-api-key`). A cursor from a reply is percent-encoded into the query of the
  same list URL; nothing else from a reply is ever put in a URL.
- **Redirects are never followed**: a 3xx is a result, not a hop.
- Custom with no key sends no auth header.

## 6. Gating, threads, cancelling

- **One opener.** A new kind `VNK_LIST = 4` in `voice_net_open()`: refused while voice or
  the AI assistant is off, logged by kind and counted in `voice-net-opens`. GETs go through
  the new `ai_http_get_ex()` on that session (never follows a redirect, body cap, caller's
  timeouts). MiniMax's POST goes through the existing `ai_http_post_ct_ex()`.
- **When the buttons are enabled:** both ticks on the dialog (Enable AI assistant and
  Enable voice) are on, **and** voice is saved on (`voice_gate_on()`), as `IDC_AI_REFRESH`
  follows `ai_gate_on()`; the row is shown; the provider has a list for that row (§3); and
  that block is not fetching. Ticked on but not saved: both status lines read "Save with
  voice on to check the key."
- **A click** on either button of a block fetches every row of that block that has a list
  for the provider, in row order (model, then voice), with one key.
- **Workers.** One worker per block, on the `FetchModelsCtx` pattern: a `WorkerLife`, an
  `AiNetCancel`, `thread_join_add`, a post back to the window, so at most two run. The
  context holds copies of the key and URLs; the worker never reads the dialog.
- **Cancel.** A change to the block's provider, key, Base URL or "Use current AI
  assistant", or either tick cleared, fires that block's cancel, drops its pending result
  (the posted context is no longer the block's) and clears its status line. `WM_DESTROY`
  fires both and joins them, as for `d->models`.
- **Per request:** resolve and connect 10 s, send 10 s, receive 30 s.

## 7. UI

- **Buttons.** Each of the four combos gets an owner-drawn ↻ as its `hExtra`
  (`page_ctrl_w(nd, L"BUTTON", L"\x21BB", BS_OWNERDRAW, id, sh)`, width 26 in `add_ctrl`),
  drawn like `IDC_AI_REFRESH`. No `RGB(`, `CreateFont` or `MessageBox`.
- **Busy.** While a block fetches, its buttons are disabled and its status line reads
  "Checking the key…".
- **Two status lines**, each a wide STATIC (`page_ctrl_w`) so the arrow and a provider's non-ANSI text show, in the hint rows' place: the speech-to-text block's under the Live
  model row (or its note), and the speech block's under the AI speech model row, above the
  privacy line. They show with their block's rows, start empty, and are never a MessageBox
  or a notice.

| Result | Status line (exact; `<…>` filled in) |
|---|---|
| A 2xx with entries | "Key works: <n> models, <m> voices." / "Key works: <n> speech-to-text models, <m> live." (only the rows fetched; "1 model", "1 voice") |
| A 2xx, nothing kept | "Key works, but the provider listed none that fit; the suggestions stay." |
| One row 2xx, the other failed (not a key refusal) | the 2xx line, then " The <model\|voice> list could not be fetched (HTTP <n>)." (without the bracket at status 0); a 2xx reply that could not be read: " The <model\|voice> list could not be read." |
| Key refused: 401, 403, MiniMax 1004 or 2049, a 4xx with DashScope `InvalidApiKey`, a 4xx whose `error.details[i].reason` is `API_KEY_INVALID` for any `i` (any details entry, the first eight) (Google answers a bad key with 400; documented ErrorInfo reason, docs.cloud.google.com/iam/docs/troubleshoot-auth-manager; controller's ruling 2026-12-06, serves R3) | "Key refused (HTTP <n>): <message>." / "Key refused (code <n>): <message>."; with no message, "Key refused (HTTP <n>)." |
| Another 4xx, or another MiniMax code | "List request refused (HTTP <n>): <message>. The key could not be checked." (`code <n>` for MiniMax) |
| 404, 405 or a refused 3xx | speech: "No list at this Base URL (HTTP <n>); the key could not be checked. Play sample checks it." speech-to-text: the same without the last sentence |
| 429, 5xx, or a MiniMax busy code | "The provider is busy (HTTP <n>); try ↻ again." (`code <n>` for MiniMax) |
| A network or TLS failure | "Could not reach <host>: <error>." |
| A 2xx whose body is not the row's shape | "The provider's list could not be read; the suggestions stay." |
| Cannot resolve | the resolve text (§5) |
| The key holds a character a header cannot carry (nothing is sent) | "That key has a character a header cannot hold; check it." |
| The provider has no list for the block, or the check's thread cannot start (neither should show: the buttons are greyed without a list) | "This provider has no list to fetch." / "Could not start the check." |
| Not saved on | "Save with voice on to check the key." |

  - **The provider's message** comes from `error.message`, `message`, `detail.message`,
    `detail` (a string) or `base_resp.status_msg`, first found. Control characters are
    removed, it is cut to 120 bytes on a UTF-8 boundary, a final `.` is not doubled, and
    it is never logged.
  - The first key refusal ends the block's fetch: no further request goes out.
- **Help.** Four new `settings_help` entries, kind ACTION, each with a label unique on the
  page: `SH_VOICE_AI_MODEL_REFRESH` "Refresh speech models", `SH_VOICE_AI_VOICE_REFRESH`
  "Refresh voices", `SH_VOICE_STT_MODEL_REFRESH` "Refresh speech-to-text models",
  `SH_VOICE_STT_LIVE_REFRESH` "Refresh live models". Each says what it fetches, that the
  same call checks the key and its result shows in the status line, that the current value
  is kept, and when it is greyed ("OpenAI, Qwen and Custom publish no voice list; MiniMax
  no model list").

## 8. The AI assistant page's Refresh (D4)

- `fetch_models_thread` opens its session with `ns_winhttp_open(NULL)` (the AI gate) and
  calls `ai_http_get_ex()`: a 3xx comes back as "Error: Redirect refused (HTTP n)" in the
  existing error notice, and the key is not re-sent. `ai_http_get()`, then unused, is
  removed with its stub.
- `WM_AI_MODELS_DONE` refills the list and then restores the edit text it read before:
  the item with that text when there is one, otherwise the text itself; an empty model
  stays empty. It never selects item 0.
- Nothing else on that page changes (its errors stay in the notice dialog).

## 9. Code layout

- **`src/core/voice_lists.[ch]`**, pure and native-tested:
  - `voice_list_can()`: whether a row has a list, a merge or nothing for a provider;
  - `voice_list_ask_tts()`, `voice_list_ask_stt()`: the base, target URL, host and
    language of a resolved target;
  - `voice_list_plan()`: URL, method, body and auth prefix per row, pass and cursor,
    refusing a cross-origin URL;
  - `voice_list_parse()`: each reply shape, and the next cursor;
  - `voice_list_finish()`: filter, order, drop, given the language and "now";
  - `voice_list_merge()`, `voice_list_value()`: the combo's strings, the id to save;
  - `voice_list_classify()`, `voice_list_status()`: the result of one reply, the status
    line of a block.
- **`ai_http_get_ex()`** in `src/core/ai_http.h` and `src/ui/ai_http_win.c` (with its
  off-Windows stub), the GET twin of `ai_http_post_ct_ex()`.
- **`src/ui/voice_lists_win.[ch]`**: `voice_lists_fetch()`, the one block fetch a worker
  runs (session, passes, pages, caps, logging, wiping), linked into `wintest`.
- **`src/ui/settings.c`**: buttons, status lines, the two workers, the AI page fixes.

## 10. Tests

- **Native** (`tests/test_voice_lists.c`), with fixtures
  `tests/fixtures/voice_tts/provisional_list_<provider>_<row>.json` written from each
  provider's documented example:
  - every URL, method, body and auth prefix; no key in any URL; a cross-origin URL
    refused; a cursor percent-encoded;
  - each filter rule, positive and negative; order by date and by version; expired and
    deprecated entries dropped;
  - empty, missing, wrong-typed, duplicate, over-long and CR/LF ids; the page, reply and
    entry caps;
  - each error body and each status line, word for word; `voice_list_value()`.
- **Fuzz**: a new target `fuzz_voicelist` over `voice_list_parse()` and
  `voice_list_classify()`, every provider and row, corpus `tests/fuzz/corpus/voicelist/`.
- **`wintest`**, on the loopback:
  - `ai_http_get_ex()`: a 200 body read whole; a 302 refused with one request; the
    redirect-policy seam refused before sending; a body over the cap refused; no session;
  - `voice_lists_fetch()`: a 200 fills the list; a 401 gives the refused result and stops;
    a 302 sends no second request; an endless cursor stops at 10 requests; with the gate
    off nothing opens and `voice_net_open_count()` is unchanged. Cancelling on close
    inherits Wine's WinHTTP-abort skip.
- **Windows test log** (D6): §12's first real calls, the buttons and status lines at 100%
  and 200%, and closing Settings while a list loads on a slow network.

## 11. Logging and secrets

- One line per row: `voice.list kind=<tts_model|tts_voice|stt> provider=<id> status=<n>
  count=<n> pages=<n>`. Never a URL, header, key, body, id, name or provider message.
- `secure_zero()`: the key copies, every header line, the page copy, and every reply body
  (cloned-voice names are the account's data).

## 12. Risks, and the first real calls

1. **Google Cloud `voices.list` with an API key** is undocumented (the docs name only an
   OAuth scope; the same question as TTS spec §12). A refusal shows "Key refused"; if real
   calls show the key is never accepted there, the row is greyed in a follow-up.
2. **Gemini `voices`** is new in the SDK (2.25+) and its reply shape is unverified.
3. **The Qwen list host**: Alibaba's page shows a workspace host and `dashscope-us`, not
   `dashscope-intl`.
4. **SiliconFlow `type=audio`** and its `sub_type` subtraction are read from the reference
   only.
5. Name-based filters (OpenAI, Groq, Gemini speech-to-text) miss a model named outside the
   pattern. It can still be typed, and the current value is kept.
6. Mistral's voice list leaves out some accepted aliases; a current alias is kept because
   the value never changes.

Items 1 to 4 are first-real-call checks in the Part B test log (D6).

## Sources (read 2026-12-06)

- [M1] https://docs.mistral.ai/api/endpoint/models
- [M2] https://docs.mistral.ai/api/endpoint/audio/voices
- [A1] https://learn.microsoft.com/en-us/azure/ai-services/speech-service/rest-text-to-speech
- [E1] https://elevenlabs.io/docs/api-reference/models/list
- [E2] https://elevenlabs.io/docs/api-reference/voices/search
- [G1] https://docs.cloud.google.com/text-to-speech/docs/reference/rest/v1/voices/list
- [G2] https://aistudio.google.com/api-reference/models/list-models and https://aistudio.google.com/api-reference/models
- [G3] https://aistudio.google.com/docs/speech-generation?generate-content=true
- [X1] https://platform.minimax.io/docs/api-reference/voice-management-get
- [Q1] https://www.alibabacloud.com/help/en/model-studio/list-models
- [O1] https://developers.openai.com/api/reference/resources/models/methods/list
- [R1] https://console.groq.com/docs/api-reference#models-list
- [S1] https://docs.siliconflow.com/en/api-reference/models/get-model-list
- [S2] https://docs.siliconflow.com/en/api-reference/audio/voice-list.md
