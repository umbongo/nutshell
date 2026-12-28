# More text-to-speech providers, phase 1 — design

**Status**: DRAFT, for the maintainer's approval. Written 2026-12-05. Nothing is
built. Decisions are marked **(maintainer)** where the maintainer made them and
**(call: writer)** where the author of this document chose and the maintainer may
overrule, **(call: controller)** where the controller settled a point after the
builder check of 2026-12-05. Everything else is left to the builder (§13). The
maintainer's answers of 2026-12-05 to the questions this draft asked are written in
as decisions (Q1 to Q3 in §12).

It extends the AI speech design: `2026-11-24-voice-live-conversation-design.md`
§8.4, §8.5, §11.3 and §16 "Decisions of 2026-11-25: AI speech provider", and the
voice spec `2026-11-23-voice-input-output-design.md` §5 to §7. Where this document
changes one of their settled decisions it says so in §3.

Provider facts were checked against each provider's own documentation on
2026-12-05. What could not be checked is marked **unverified**, and §12 lists it.

## 1. Intent

The maintainer's request, 2026-12-05: "add these model and providers to the
selectable text to speech models, also include a other param that lets me add my own
base url, include any other model worth considering for use, including the chinese
models". They named Google Cloud TTS (Standard, WaveNet/Neural2), Azure AI Speech
Neural, Amazon Polly, and OpenAI TTS (`tts-1`, `gpt-4o-mini-tts`, with tone
instructions).

Three approaches were offered (§4); the maintainer chose **two phases**
**(maintainer)**. This document is phase 1. The maintainer has not said what the
new providers are mainly for, and this document does not assume a reason.

What success looks like: on the Voice page, with Speech set to AI speech, the
Speech provider list offers each phase-1 provider. Choosing one, typing its key
and pressing Play sample speaks the sample in that provider's voice. Every
provider shows a Base URL row, filled with its default, which can be edited
(another Azure region, a China or international endpoint, a proxy). Custom stays
as the "own server" choice.

## 2. Goals, non-goals, anti-goals

**Goals**
- G1. Phase-1 providers in the Speech provider list **(maintainer)**:
  - the OpenAI-compatible group: OpenAI (kept knowingly, §6.1), SiliconFlow
    (CosyVoice and Fish voices, international account);
  - Google Cloud Text-to-Speech (Standard, WaveNet, Neural2, Chirp 3 HD voices);
  - Google Gemini TTS;
  - Azure AI Speech (neural voices);
  - ElevenLabs;
  - MiniMax (international endpoint `api.minimax.io`);
  - Alibaba Qwen3-TTS (international endpoint `dashscope-intl`).
  Mistral and Custom stay.
- G2. Every provider has an editable Base URL, filled with its default
  **(maintainer)**. Custom stays the "own base URL" option **(maintainer)**.
- G3. Models and voices are editable combos seeded per provider, as today, with
  an English and, where the provider offers one, a Mandarin voice.
- G4. A style (tone) box where the provider takes free-text instructions, enabled
  by provider entry (§5).
- G5. No real-key capture gates the merge **(maintainer)**: fixtures are written
  from each provider's documentation, and each provider's first real call is a
  check in the Windows test log (§11).

**Non-goals (this phase)**
- Phase 2 **(maintainer)**: Amazon Polly (needs AWS SigV4 signing), Fish Audio,
  Deepgram, Cartesia.
- Groq, dropped from phase 1 **(maintainer, 2026-12-05)**: Orpheus is still
  Preview, English only, 200 characters per request and about 100 requests a day.
  It can come back in phase 2 if those limits change. Custom can still point at
  `https://api.groq.com/openai/v1`.
- Skipped altogether **(maintainer)**: Tencent, iFlytek, Baidu and mainland
  Volcengine (request signing, China-account oriented).
- MP3, Opus, AAC or FLAC decoding. Every provider is asked for WAV or raw PCM
  (voice spec §5).
- WebSocket speech transports (Alibaba CosyVoice is WebSocket-only there;
  SiliconFlow is the HTTP route to CosyVoice).
- Request signing of any kind, OAuth or service-account tokens. If the
  maintainer's first real call shows Google Cloud TTS refuses a plain API key
  (§6.2), that row is removed in a follow-up; OAuth is not added.
- Voice cloning, voice design, reference audio, multi-speaker dialogue.
- Resampling. The decoder stays "exactly 24,000 Hz" (ruling of 2026-11-25); every
  provider is asked for 24 kHz.

**Anti-goals: failures even if it "works"**
- Anything loading, starting or connecting while voice is off. No new provider adds
  a window, thread, timer or request outside the existing speech path.
- A new statically imported DLL. Everything goes through the WinHTTP session from
  `voice_net_open()`; no provider needs another DLL.
- A key sent to a host other than the configured base of the provider it was
  entered for: not by key sharing, not by a redirect, not by a URL in a reply.
- A second network destination per provider. No reply's URL is ever fetched
  (Qwen's and MiniMax's "download link" modes are not used, §6.5).
- Reply text or audio in the debug log outside `DLOG_CONTENT`.

## 3. Constraints and what changes from earlier decisions

**From CLAUDE.md**
- **Optional features**: AI speech is part of voice, which is already an optional
  feature with its Enable switch. Every request still opens through
  `voice_net_open(VNK_TTS)` (`src/ui/voice_net_win.h`), the single gate, which
  refuses while voice is off and is counted in the self-report's `voice-net-opens`
  line. No provider adds an entry point.
- **Secrets**: the speech key stays one DPAPI secret, `tts_api_key`, with its
  binding inside the encrypted value (§7). `secure_zero` on every buffer that held
  a key, a header carrying a key, a body or audio.
- **Config header**: a new `Settings` field goes in `src/config/config.h`, with
  load, save and its upgrade-notice entry in `src/config/loader.c` (the `CK(...)`
  table, lines 593-599 for the speech keys). The selftest configs under
  `tests/selftest/` and the harness config in `tests/integration/NutshellIT.psm1`
  gain it too, or `make selftest-wine` stalls on the notice (MEMORY.md).
- **Builds**: `-Werror` in both builds; the MinGW one adds `-Wconversion`,
  `-Wshadow` and `-Wformat=2`. All the request and reply code goes in `src/core`,
  so the native suite tests it; `src/ui` keeps only the WinHTTP call.
- **Design system**: the Voice page's rows are existing controls. No new colour,
  font or size; any new label text uses the page's existing roles and the hint row
  style of the Base URL warning.
- **JSON**: bodies are built with `snprintf` and `json_escape_string()`; large
  reply strings are read with `json_scan_path_string()` (`src/core/json_scan.h`),
  since the tokenizer caps a string at 8,191 bytes.

**From the code (2026-12-05, `main` at 0fede5b)**
- The provider table is `k_providers[]`, `src/core/voice_aispeech.c:29-33`: Mistral
  (SSE, `VAIS_SHAPE_MISTRAL`, key needed) and Custom (`{base}/audio/speech`,
  `VAIS_SHAPE_OPENAI`, key optional).
- The decoder (`src/core/voice_wavstream.h:11-13`) takes WAV tag 1 16-bit or tag 3
  float32, mono or stereo, at exactly 24,000 Hz, plus a raw float32 mono mode used
  by nothing. It does not resample.
- The chunker (`src/core/voice_speak.h:16-17`) cuts 200 bytes first, then up to
  1,000 bytes, at sentence ends.
- `ais_fetch()` (`src/ui/voice_aispeech_win.c:420-490`) sends only
  `Authorization: Bearer` (line 433), and `ai_http_post_stream_ex()` always adds
  `Content-Type: application/json` (`src/ui/ai_http_win.c:409-411`).
- The fields (`src/config/config.h:111-119`): `voice_tts_provider[32]`,
  `voice_tts_url` (Custom only), `tts_api_key` (+`_for`, `_enc_preserved`),
  `voice_ai_voice[128]` (widened from 64 on 2026-12-05, commit d6766b4: SiliconFlow uploaded voice ids run to 69 characters), `voice_ai_tts_model`, `voice_ai_style[1024]`.
- The Voice page's speech rows: `src/ui/settings.c` 1135-1256 (provider, seeding,
  row visibility through `voice_speech_enables()`,
  `src/core/voice_config.c:237-251`) and 2285-2330 (save; it assumes Mistral or
  Custom and stores a Mistral model or voice equal to the default as "").

**Settled decisions this document changes** (each needs the maintainer's yes,
which approving this document gives):
- "The AI speech providers are Mistral and Custom; OpenAI is not a preset"
  (ruling of 2026-11-25). The maintainer now asks for OpenAI **(maintainer,
  2026-12-05)**, knowing it shuts down on 2027-01-06 (§6.1, Q1). "Groq is cut"
  stands: the maintainer dropped Groq from phase 1 again (Q2).
- "An unknown provider id, openai and gemini included, is a resolve error": the
  rule stays for unknown ids, but `openai` and `gemini` become known ids.
- "Base URL (Custom only)" (§11.3 of the live spec): every provider gets the row.
- The resolve and failure wording that assumed Mistral has no Base URL row
  ("Mistral has no Base URL row to check", `voice_aispeech.c:363-368`) goes: every
  provider now has one.

Unchanged: Windows speech stays the default engine and Mistral the default speech
provider; the per-reply and per-conversation fallback of §8.5; the 5-minute frame
cap and 6-minute wall-clock cap per request; `[` and `]` sent as `(` and `)`.

## 4. Approaches (as offered to the maintainer)

1. **Two phases** — **chosen (maintainer)**. Phase 1: every provider reachable
   with a plain key in a header and a JSON or SSML body (the list in G1). Phase 2:
   Polly (SigV4), Fish Audio, Deepgram, Cartesia.
   - For: no signing code in phase 1; each phase is one reviewable change of
     moderate size; the adapter framework of phase 1 is what phase 2 plugs into.
   - Against: Polly, which the maintainer named, waits.
2. **Everything at once, Polly included.**
   - For: one design, one notice, the full list on the first release.
   - Against: SigV4 (canonical request, HMAC-SHA256 chain, date and region scope)
     is a security-sensitive module of its own with its own tests, and it would
     hold back every other provider. The largest change and the largest review.
3. **Only the OpenAI-compatible group, Google Cloud and Azure.**
   - For: the smallest change; three reply shapes.
   - Against: misses what the maintainer asked for beyond the four they named ("any
     other model worth considering … including the chinese models"): no
     MiniMax, Qwen, Gemini or ElevenLabs.

## 5. The provider table

`VoiceAisProvider` gains these members **(call: writer)**:
- `shape` (the request and reply adapter, §6), `auth` (`VAIS_AUTH_BEARER`,
  `VAIS_AUTH_GOOG` for `x-goog-api-key`, `VAIS_AUTH_AZURE` for
  `Ocp-Apim-Subscription-Key`, `VAIS_AUTH_XI` for `xi-api-key`);
- `suffix`, the path appended to the base;
- `max_chunk`, the largest chunk in bytes (0 = the chunker's 1,000); only Qwen
  sets it (600);
- `has_model` (the model row shows), `style` (the style box is enabled for this
  provider entry: yes or no) **(call: controller)**. It is decided by the entry
  alone, never by the model name; what OpenAI does with the text is in §6.1.

Seeds are the combo's lists; `[0]` is the provider's default, used when the field
is empty, as Mistral's is today. Custom keeps no defaults.

| id | Label | Default base | Suffix | Shape | Auth | Models (seeds) | Voices (seeds) | Style | Audio asked for |
|---|---|---|---|---|---|---|---|---|---|
| `mistral` | Mistral | `https://api.mistral.ai/v1` | `/audio/speech` | MISTRAL (unchanged) | Bearer | `voxtral-mini-tts-3-0` | unchanged | no | WAV, SSE |
| `qwen` | Alibaba Qwen (international) | `https://dashscope-intl.aliyuncs.com/api/v1` | `/services/aigc/multimodal-generation/generation` | QWEN | Bearer | `qwen3-tts-flash` | `Cherry`, `Serena`, `Ethan`, `Ryan` | no | PCM16 24 kHz, SSE |
| `azure` | Azure AI Speech | `https://eastus.tts.speech.microsoft.com` | `/cognitiveservices/v1` | AZURE | Azure | (row hidden) | `en-GB-SoniaNeural`, `en-GB-RyanNeural`, `en-GB-Ada:DragonHDLatestNeural`, `en-US-AvaMultilingualNeural`, `zh-CN-XiaoxiaoNeural`, `zh-CN-YunxiNeural` | no | `riff-24khz-16bit-mono-pcm` |
| `elevenlabs` | ElevenLabs | `https://api.elevenlabs.io/v1` | `/text-to-speech/{voice}/stream?output_format=pcm_24000` | ELEVEN | xi | `eleven_flash_v2_5`, `eleven_v4`, `eleven_multilingual_v2` | `6WwXjDDEMyNmFG95zycZ` (Eldrin, British), `WQP7cQUF5aAS6Axh5yaa` (Elara), `BFd5oBc2DDna33pSi4Gf` (Alicia) | no | PCM16 24 kHz raw |
| `google` | Google Cloud TTS | `https://texttospeech.googleapis.com/v1` | `/text:synthesize` | GOOGLE | goog | (row hidden) | `en-GB-Chirp3-HD-Kore`, `en-GB-Neural2-A`, `en-GB-Wavenet-A`, `en-GB-Standard-A`, `cmn-CN-Chirp3-HD-Kore`, `cmn-CN-Wavenet-A` | no | `LINEAR16` at 24,000 Hz (WAV) |
| `gemini` | Google Gemini | `https://generativelanguage.googleapis.com/v1beta` | `/interactions` | GEMINI | goog | `gemini-3.8-flash-tts`, `gemini-3.8-flash-lite-tts` | `Kore`, `Aoede`, `Charon`, `Puck` | yes | `audio/wav` (24 kHz) |
| `minimax` | MiniMax (international) | `https://api.minimax.io/v1` | `/t2a_v2` | MINIMAX | Bearer | `speech-2.8-turbo`, `speech-2.8-hd`, `speech-2.6-turbo` | `English_Graceful_Lady`, `English_Insightful_Speaker`, `Chinese (Mandarin)_Lyrical_Voice`, `Chinese (Mandarin)_HK_Flight_Attendant` | no | WAV 24 kHz mono, hex |
| `openai` | OpenAI | `https://api.openai.com/v1` | `/audio/speech` | OPENAI | Bearer | `gpt-4o-mini-tts` (the only seed: the maintainer dropped `tts-1` and `tts-1-hd` on 2026-12-05, commit d6766b4) | `marin`, `cedar`, `coral`, `alloy` | yes (sent for `gpt-` models only) | WAV (see Q1) |
| `siliconflow` | SiliconFlow | `https://api.siliconflow.com/v1` | `/audio/speech` | OPENAI (+`sample_rate`) | Bearer | `FunAudioLLM/CosyVoice2-0.5B`, `fishaudio/fish-speech-1.5`, `IndexTeam/IndexTTS-2` | `anna`, `claire`, `alex`, `david` | no | WAV 24 kHz |
| `custom` | Custom | (empty) | `/audio/speech` | OPENAI | Bearer, optional | `kokoro` | `bf_emma`, `af_heart` | yes | WAV |

Notes on the table:
- **Left out means absent** **(call: controller)**: a provider that is left out
  (Groq, or a row removed later) is not in `k_providers[]` at all: no hidden or
  flagged rows. No test hard-codes the number of providers; tests iterate the
  table.
- **Order** **(call: writer)**: Mistral first (the default), then the rest by label,
  Custom last. The combo is a flat drop-down list; ten entries need no
  grouping, and Win32 combos have no group headers. The labels carry
  "(international)" where the provider has a separate China endpoint.
- **Azure's default region** **(call: writer)**: `eastus`, the first region in
  Microsoft's examples. Keys are per region, so most users edit it; the row's help
  says to replace `eastus` with the resource's region, and that a resource's own
  endpoint works too.
- **Google model row hidden** **(call: writer)**: the voice name carries the tier
  (Standard, WaveNet, Neural2, Chirp 3 HD), so there is nothing to choose
  separately. Azure likewise.
- **Mandarin**: Azure, Google and MiniMax have Mandarin-named voices; Qwen's eight
  voices all speak Mandarin and English; Gemini, ElevenLabs and CosyVoice detect
  the language from the text.
- **The 2026-12 deadlines found while checking**: OpenAI's three speech models
  shut down on 2027-01-06 (Q1, kept by the maintainer's decision); Gemini's preview TTS models shut down on
  2026-12-18, so only the 3.8 models are seeded; ElevenLabs' "Default" voices
  expire on 2026-12-31, so the seeds are the "Infinity" voices ElevenLabs names as
  their replacements.

## 6. Request and reply adapters

Each shape is a pure function pair in `src/core` **(call: writer)**: one builds the
URL, the header list (without the key) and the body from a `VoiceAisTarget` and the
chunk; one consumes reply bytes and hands audio bytes to the decoder. The Win32
side (`ais_fetch`) stays one function: it adds the auth header the table names and
the content type the shape names, opens through `voice_net_open(VNK_TTS)` and
feeds the reply reader. `voice_aispeech.c` is 561 lines; the adapters go in a new
`src/core/voice_ais_shapes.c` rather than growing it.

Three reply readers cover every shape:
- **RAW**: the body is audio bytes, streamed into the decoder as they arrive (OpenAI
  group, Custom, Azure, ElevenLabs).
- **SSE**: the existing `sse_line` splitter with a per-provider event parser
  (Mistral, unchanged; Qwen).
- **WHOLE-JSON**: the body is buffered, then one string is read with
  `json_scan_path_string()` and decoded from base64 or hex into the decoder
  (Google, Gemini, MiniMax). Playback starts when the reply is complete, so these
  three start later than the streaming ones by the provider's synthesis time for
  the first chunk (200 bytes of text).
  - The buffer is capped **(call: writer)** at the encoded size of
    `VOICE_AIS_MAX_FRAMES` 16-bit frames plus 64 KB (about 19.3 MB for base64,
    28.9 MB for hex). A reply over the cap fails the chunk as `VOICE_AIS_HR_STREAM`,
    as the frame cap does today.

### 6.1 OPENAI group (OpenAI, SiliconFlow, Custom)

`POST {base}/audio/speech`, `Authorization: Bearer`, JSON `model`, `voice`,
`input`, `response_format: "wav"`, as Custom's body is today
(`voice_aispeech.c:256-307`). The reply is the WAV file, chunked.
- **OpenAI** **(maintainer: add it anyway)**: the row stays although OpenAI retires
  `tts-1`, `tts-1-hd` and `gpt-4o-mini-tts` on 2027-01-06 (Q1). After that date the
  provider returns OpenAI's error and the failure reason shows it; nothing is
  special-cased. The row is removed in a later release (an Open-list item).
  - The style box is enabled for the OpenAI entry **(call: controller)**.
    `instructions` carries the style, sent only when a style is typed and the model
    starts with `gpt-`, and silently omitted for any other model **(call:
    writer)**: OpenAI documents instructions for `gpt-4o-mini-tts` and says nothing
    for `tts-1`. The style help says so.
  - Its PCM is 24 kHz 16-bit; its WAV rate is not stated on the guide page, and the
    earlier capture design assumed 24 kHz (**unverified**).
- **Groq** is not a preset (§2). A user can point Custom at it; Orpheus takes at
  most 200 characters per request, which Custom's chunker does not honour, so long
  replies may fail there.
- **SiliconFlow**: the body adds `"sample_rate": 24000` (its WAV default is
  44,100 Hz) **(call: writer: a per-provider flag)**. Its voices are written
  `<model>:<voice>`; the adapter prefixes `<model>:` when the voice has no `:`, so
  the seeds stay short and one voice name works across its models **(call:
  writer)**. A voice with a `:` (a user's uploaded voice, `speech:…`) is sent as
  typed. CosyVoice2's style goes inside the text with `<|endofprompt|>`; phase 1
  sends no style to SiliconFlow **(call: writer)**, since a model that does not
  read that marker would speak it.

### 6.2 GOOGLE (Cloud Text-to-Speech)

`POST {base}/text:synthesize` with `x-goog-api-key: <key>` (header, never `?key=`,
so the key is not in a URL). Body:
`{"input":{"text":…},"voice":{"languageCode":…,"name":…},"audioConfig":{"audioEncoding":"LINEAR16","sampleRateHertz":24000}}`.
- `languageCode` is the voice name's first two `-` parts (`en-GB`, `cmn-CN`)
  **(call: writer)**; a voice name without that form is a resolve error, "Enter a
  Google voice name such as en-GB-Neural2-A".
- Reply: JSON `audioContent`, base64. For LINEAR16 Google documents that "we
  include the WAV header", so it goes through the WAV decoder. Google converts to
  the requested rate.
- **Unverified, a real risk, not a build gate** **(maintainer: captures waived;
  call: controller)**: Google's Text-to-Speech pages document only OAuth and
  Application Default Credentials. Google's general API-key page says the header
  form works for "APIs that accept API keys" without naming this one. Many clients
  use a key with this API, but there is no capture. The builder ships the row as
  designed. If the maintainer's first real call shows Google refuses a plain key,
  the row is removed in a follow-up (an absent provider rather than a broken one,
  as the voice spec did for Gemini), since OAuth is a non-goal.

### 6.3 GEMINI (Gemini API speech generation)

`POST {base}/interactions` with `x-goog-api-key`. Google's speech page documents
the Interactions API for the 3.8 TTS models. It mentions `generateContent` only in
the migration notes and does not say it serves 3.8. So the Interactions API is used
**(call: writer)**. Body:
`{"model":…,"input":[{"type":"user_input","content":[{"type":"text","text":…}]}],"response_format":{"type":"audio","mime_type":"audio/wav"},"generation_config":{"speech_config":[{"voice":…}]}}`.
When a style is typed, the text item carries
`"annotations":[{"type":"speech_metadata","style":…}]`.
- Unary replies are WAV, 24 kHz, mono, 16-bit, base64 in the step whose `type` is
  `model_output`, content item `type` `audio`, member `data`. The full reply JSON
  is not shown in the docs (**unverified**): the reader walks `steps` for the
  first `model_output` with an `audio` item, rather than a fixed index. The first
  real call settles it (§11).
- Gemini reads `<sigh>`, `<laugh>` and similar angle-bracket tags inside the text.
  For Gemini, `<` and `>` are also sent as `(` and `)`, byte for byte, extending
  the bracket rule **(call: writer)**, so a reply cannot steer the voice.
- Streaming (`"stream": true`, raw `audio/l16`) exists but is not used in phase
  1 **(call: writer)**: its event framing is not documented.

### 6.4 AZURE (Azure AI Speech, REST)

`POST {base}/cognitiveservices/v1`, `Ocp-Apim-Subscription-Key: <key>`,
`Content-Type: application/ssml+xml`,
`X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm`. Microsoft requires a
`User-Agent`; WinHTTP sends the session's `Nutshell/1.0`.
- Body: `<speak version='1.0' xml:lang='L'><voice name='V'>TEXT</voice></speak>`,
  with the text and the voice XML-escaped (`&`, `<`, `>`, `'`, `"`) and `L` taken
  from the voice name as for Google (`en-US` if it has no locale)
  **(call: writer)**. The resume offsets are computed on the source text, not the
  body, so escaping does not move them.
- `ai_http_post_stream_ex()` always sends `Content-Type: application/json`. It
  gains a content-type parameter (or an `_ct` twin, as `ai_http_post_ct_ex`
  already has), not a second header **(call: writer)**.
- The reply is a WAV file, playable as it arrives (Microsoft: "can be played as
  it's transferred"). `riff-` is chosen over `raw-24khz-16bit-mono-pcm` because
  a header states its own rate **(call: writer)**; the raw format is the one-line
  fallback if the header's sizes are not accepted, as with Mistral's R25.
- Azure styles (`mstts:express-as`) are single keywords per voice, not free text,
  so the style box is off for Azure in phase 1.
- A misspelt region fails to resolve the host: a network error, so a passing
  failure (§8.5 of the live spec). The Base URL help names the region as the first
  thing to check.

### 6.5 ELEVEN, MINIMAX and QWEN

**ElevenLabs**: `POST {base}/text-to-speech/{voice}/stream?output_format=pcm_24000`,
`xi-api-key: <key>`, JSON `{"text":…,"model_id":…}`. The reply is raw 16-bit PCM at
24 kHz, streamed (ElevenLabs lists no WAV format on that endpoint).
- The voice goes into the URL path, so it must be letters, digits, `_` or `-`,
  else the resolve error "Enter an ElevenLabs voice ID" **(call: writer)**.
- `pcm_44100` needs a paid tier; `pcm_24000` is not marked as needing one.
- The Infinity voices "will remain available in the Voice Library". Whether an
  account must first add one to My Voices before the API accepts its ID is
  **unverified**.

**MiniMax**: `POST {base}/t2a_v2`, `Authorization: Bearer`, JSON
`{"model":…,"text":…,"stream":false,"output_format":"hex","voice_setting":{"voice_id":…},"audio_setting":{"format":"wav","sample_rate":24000,"channel":1}}`.
- The reply is JSON: `data.audio` hex-encoded, `base_resp.status_code` 0 on success.
  It is read whole **(call: writer)**: MiniMax's streaming mode is listed as
  `text/event-stream`, but its examples show a JSON array and no SSE framing.
- `output_format: "url"` (a 24-hour download link on another host) is never sent.
- A 200 reply whose `base_resp.status_code` is not 0 is a failure (§8).
- Text limit 10,000 characters: the chunker's 1,000 bytes are within it.
- China endpoint `api.minimaxi.com` (from the survey, **unverified**), typed into
  the Base URL.

**Qwen3-TTS (Alibaba Model Studio)**: `POST {base}/services/aigc/multimodal-generation/generation`,
`Authorization: Bearer`, `X-DashScope-SSE: enable`, JSON
`{"model":…,"input":{"text":…,"voice":…}}`.
- Streaming is required **(call: writer)**. Without the SSE header, the reply holds
  only `output.audio.url`, a 24-hour link on an object-storage host
  (`dashscope-result-….oss-….aliyuncs.com` in the example, and over `http://`).
  Fetching it would be a second destination, so the non-streaming mode is not
  used.
- Each event's `output.audio.data` is base64 PCM. The last event carries `url`
  and empty `data`; the `url` is ignored, never fetched and never logged. The
  stream ends at the event whose `output.finish_reason` is `stop`, or at the end
  of the body after audio.
- The PCM format is not stated; Alibaba's playback examples use 24,000 Hz, 16-bit,
  mono, little-endian (**unverified**; the first real call settles it).
- Text limit 600 characters, so `max_chunk` is 600 (the only provider that sets
  it).
- Singapore and Beijing keys differ. The Beijing endpoint (believed to be
  `dashscope.aliyuncs.com`, **unverified**) is typed into the Base URL.
- `qwen3-tts-instruct-flash` and its instruction field are not confirmed for the
  international region, so phase 1 sends no style to Qwen.

## 7. Base URLs and keys

### 7.1 Where the base is stored

A new field `voice_tts_base[CFG_STR_MAX]` holds the base for the selected built-in
provider; empty means the provider's default **(call: writer)**. Custom keeps
`voice_tts_url`.
- Why not reuse `voice_tts_url`: today's save writes the URL edit whatever the
  provider, so a config whose provider is Mistral may still hold an old Custom URL.
  Reading that field as Mistral's base after the upgrade would send Mistral's text
  and key to the old Custom server. A new field has no such past.
- One field, not one per provider. **(call: controller)** The reset to ""
  (the new provider's default) happens wherever product code changes the provider:
  the Settings save, and any setter that changes `voice_tts_provider` (for example
  the AI settings tool of spec PR #141, when it exists). It does not happen at
  load: a base a person typed by hand into the config for the current provider is
  their own choice and is used. Cost: an edited Azure region is lost when the user
  saves another provider and comes back. Accepted for one field and one notice
  line instead of ten.
- **A provider change also reseeds the model and the voice** to the new provider's
  defaults, as Mistral does today, even if the user had typed a voice **(call:
  controller)**: voice ids are provider-specific (an ElevenLabs id is a URL path
  segment and is validated). The style text is kept, being free text, but is sent
  only where §5 and §6.1 allow.
- The Settings row shows the default when the field is empty and saves "" when
  the edit equals the default (normalised), as the model and voice do.
- Normalising for use (`voice_base_url_normalise`) trims slashes and strips a pasted
  `/audio/speech`. It also strips the selected provider's own suffix, so a pasted
  full endpoint works for every provider **(call: writer)**.
- `base_unreadable()` checks every base, built-in or Custom. Plain `http://` is
  allowed for every provider, with the existing clear-text warning
  **(call: writer, extending the Custom ruling of 2026-11-25)**: the user may run
  a local proxy.
- The settings tool spec (`2026-12-05-ai-settings-tool-design.md`, its
  "endpoints" exclusion row) gains `voice_tts_base` beside `voice_tts_url`. A model
  must never be able to choose the endpoint.

### 7.2 One bound key, not one per provider

The speech key stays one DPAPI secret bound to its provider **(call: writer)**.
- Bases are compared after normalising **(call: controller)**: lower-case scheme
  and host, the default port made explicit, the trailing slash removed. The
  binding becomes `<id>` when the normalised base equals the normalised default
  base, else `<id> <normalised base>`; Custom stays `custom <normalised base>`.
  Typing the default URL with a trailing slash or in different case therefore does
  not ask for the key again. A saved Mistral key's binding, `mistral`, is
  unchanged and keeps working after the upgrade. A key entered for
  Azure in `uksouth` is not sent once the region is edited to `westeurope`; it is
  asked for again.
- Why not per-provider keys: ten secret fields, each with its preserved twin,
  would add up to 20 config keys and notice lines and ten save paths. The cost
  of one key is the one R43 already accepted: changing the provider asks for the
  key again. If the maintainer switches providers often, a later change can hold
  several `<binding>\n<key>` pairs in the same encrypted value without a new
  config key; this is noted, not designed.
- **Sharing** with the speech-to-text or chat key (`voice_ais_key_shared`) widens
  from Mistral and Custom to every id both lists know: `openai`, `gemini`,
  `mistral`, `custom`. For a built-in provider a key is shared only when the speech
  base's scheme, host and port (normalised as above) equal those of the
  speech-to-text target's URL **(call: writer)**. The rule applies to every
  provider, Mistral included, because Mistral's speech-to-text base can now be
  edited **(call: controller)**. That is the host, not the full base, because
  Gemini's speech-to-text base is `…/v1beta/openai` and its speech base is
  `…/v1beta` on the same host. Custom keeps its whole-base rule. An edited base on
  another host never receives the shared key, which is anti-goal 3.

## 8. Failures

The classes of `voice_ais_failure_fatal()` stay. Additions:
- **Resolve**: "Enter a Google voice name such as en-GB-Neural2-A", "Enter an
  ElevenLabs voice ID", and "The speech Base URL is not valid" for any provider's
  base (not only Custom's).
- **A 200 reply that says it failed**:
  - MiniMax `base_resp.status_code` not 0. The builder takes MiniMax's error-code
    table on the day: authentication or balance codes are fatal ("the speech
    provider refused the key (code N)"); rate limits and server errors are
    passing; anything else is fatal as "the speech provider refused the request
    (code N)".
  - A Qwen error event, or a Gemini or Google reply with no audio string: passing,
    as "the speech stream was broken"; a JSON reply over the cap likewise.
  - The text of an error body is never shown or logged; only the code is.
- **HTTP 415** (Azure, a wrong content type, which would be Nutshell's bug) joins
  the fatal list.
- The redirect reason "check the Base URL" now applies to every provider; the
  Mistral exception goes (§3).

## 9. Settings

Rows under Speech (live spec §11.3), changed per provider **(call: writer)**:

| Row | Shows for |
|---|---|
| Speech provider | AI speech (unchanged), now ten entries |
| Base URL, with the clear-text warning | every provider (was Custom only) |
| API key | every provider unless shared (unchanged rule) |
| AI voice | every provider |
| AI speech model | every provider except Google Cloud TTS and Azure |
| Accent and style | enabled by provider entry for Custom, OpenAI and Gemini, not by model name; greyed otherwise. OpenAI sends it only to `gpt-` models; the help says so |
| Privacy line | unchanged: "Each spoken reply's text is sent to <host>." |

- `voice_speech_enables()` takes the provider's table entry, not only its id, so
  the rules follow `has_model` and `style` instead of `strcmp(provider,
  "custom")`; it never looks at the model name **(call: controller)**.
- `voice_ais_seed()` fills the default voice and model for every built-in
  provider (today only Mistral's), and the Base URL edit with the provider's
  default. A provider change in the combo reseeds the model, voice and base
  (§7.1). Save stores a voice, model or base equal to its default as "" for every
  built-in provider (today only Mistral's).
- Help (`settings_help`): the Base URL help names the provider's default and, for
  Azure, the region; the AI voice help says the voice name chooses the language
  for Google and Azure, and that ElevenLabs takes a voice ID.
- **The upgrade notice** gains one line, for `voice_tts_base`: "Voice: speech base
  URL — the provider's default". The settings-key count goes from 71 to 72, under
  `CFG_KEYS_MAX` (96). `voice_settings_digest()` hashes the new field.

## 10. Logging

- Unchanged lines: `voice.speech_request kind=<provider id> status=<n>`, and the
  trailer count.
- Added: `voice.speech_reply shape=<shape> bytes=<n>` for a WHOLE-JSON reply, and
  `voice.speech_error code=<n>` for a MiniMax code. Counts and codes only.
- Never logged: bodies, SSML, header values, keys, voice IDs in the ElevenLabs
  URL (the request line names the provider, not the URL), Qwen's `url`, any
  reply string. The spoken text is logged only through `DLOG_CONTENT`, as today.

## 11. Testing

**Native (`make test`)**, all in `src/core`, from fixtures written from each
provider's documentation (named `provisional_*` under `tests/fixtures/voice_tts/`,
as Mistral's were; they stay provisional **(maintainer: captures waived)**). Tests
iterate `k_providers[]`; none hard-codes the number of providers **(call:
controller)**:
- Per shape: the URL, the header list and the body, byte for byte, for a plain
  chunk, a chunk with `"`, `\`, control characters, `&<>'`, brackets and
  multi-byte UTF-8; Gemini's `<` `>` mapping; SiliconFlow's voice prefixing;
  OpenAI's `instructions` only for `gpt-` models; Azure's and Google's locale
  derivation, including a voice with no locale; ElevenLabs refusing a voice with
  `/`, `?`, space or `%`.
- Per reader: Google `audioContent`, Gemini `steps` (with the audio not in the first
  step), MiniMax hex (odd length, non-hex byte, `base_resp` error), Qwen events (a
  final `url` event, an error event, an event split across reads), each through to
  decoded samples; the WHOLE-JSON cap at, just under and over the limit.
- Decoder: the new raw 16-bit mono mode (`VWS_RAW_S16_MONO`, 24 kHz): odd byte
  counts across feeds, an embedded `RIFF????WAVE` as today's error, and the frame
  cap.
- Chunker: `max_chunk` 600 (Qwen) and the default, on English and Mandarin text, never splitting
  a UTF-8 character.
- Keys: the binding with the default and an edited base; a pre-upgrade `mistral`
  binding still matching; sharing per id with the host rule (Gemini shares across
  the two bases; an edited OpenAI base on another host does not; an edited Mistral
  speech-to-text base, which the rule now covers). One row each **(call:
  controller)** for: the default base typed with a trailing slash, the default
  base typed in upper case, and an explicit default port (`:443`), each still
  binding as `<id>` and not asking for the key again.
- Provider change: reseeds model and voice (a typed voice is replaced), resets
  `voice_tts_base`, keeps the style text; a hand-edited `voice_tts_base` in a loaded
  config is used, not reset; the settings-tool setter resets the base once it
  exists.
- Config: `voice_tts_base` load, save, default, the notice line, and an old config
  whose provider is Mistral and whose `voice_tts_url` holds a URL still resolving
  to `api.mistral.ai`.
- Settings rules: `voice_speech_enables()` for each provider (the style row follows
  the entry, whatever the model name); OpenAI's `instructions` sent for a `gpt-`
  model and omitted for `tts-1`.

**`make wintest` (Wine)**, through the existing `http_loopback_win` server: one case
per reader (RAW WAV, RAW PCM16, WHOLE-JSON base64, WHOLE-JSON hex, Qwen SSE),
asserting the auth header's name and value, Azure's `Content-Type` and output
header, that no second request is made after Qwen's `url` event, and that a
MiniMax `base_resp` error is classified as §8 says.

**The exe self-report**: with voice off, `voice-net-opens: 0` and no new DLL in
the requested-DLL list. The existing tests cover it; the builder confirms they
still pass and adds nothing.

**Captures are waived** **(maintainer, 2026-12-05)**: no real-key capture gates the
merge. The reply shapes marked unverified (Gemini's reply JSON, Qwen's PCM rate
and events, OpenAI's WAV rate, Google's acceptance of a key) are written from the
documentation and settled by the maintainer's first real call to each provider.
A provider that misbehaves then is fixed then.

**Windows test log**: only what automation cannot reach. One check per provider,
its first real call: hearing it through Play sample and one spoken reply (the
voice, the language, no clicks between chunks), with what to note if it fails
(for Google, whether a plain key is accepted; for OpenAI, that it works until
2027-01-06). Also the clear-text warning on an edited `http://` base.

## 12. Open questions for the maintainer, and what was not verified

- **Q1, OpenAI: decided, add it anyway** **(maintainer, 2026-12-05)**. OpenAI's
  deprecations page (read 2026-12-05) says `tts-1`, `tts-1-hd` and
  `gpt-4o-mini-tts` (with both dated snapshots) shut down on **2027-01-06**; their
  replacement, `gpt-realtime-2.1-mini`, "isn't a supported model for
  `/v1/audio/speech`". The row stays, with the `gpt-` `instructions` logic. After
  the shutdown the provider returns OpenAI's error and the failure reason shows it.
  The row is removed in a later release: an Open-list item, to be added to the
  notes document when this is built.
- **Q2, Groq: decided, dropped from phase 1** **(maintainer, 2026-12-05)**:
  Preview, English only, 200 characters and about 100 requests a day. Listed with
  phase 2 in §2; Custom can still point at it.
- **Q3, captures: decided, waived** **(maintainer, 2026-12-05)**: fixtures from the
  documentation; the first real call to each provider is a Windows test-log check
  (§11). The Google API-key question is a real risk, handled in §6.2.
- **Unverified** (each marked above; settled by the first real call, §11): Google
  API-key acceptance (a risk, §6.2);
  Gemini's full reply JSON; Qwen's PCM format, the Beijing host and the instruct
  model abroad; OpenAI's WAV rate; MiniMax's
  China host, error codes and stream framing; whether ElevenLabs Infinity voices
  need adding to My Voices; the Google seed voice names `en-GB-Chirp3-HD-Kore` and
  `cmn-CN-Chirp3-HD-Kore` (built from the documented
  `<locale>-Chirp3-HD-<voice>` pattern), `en-GB-Neural2-A`, `en-GB-Wavenet-A`,
  `en-GB-Standard-A` and `cmn-CN-Wavenet-A` (from memory); Azure's
  `zh-CN-XiaoxiaoNeural` (the page was cut before the zh-CN rows; `zh-CN-YunxiNeural`
  is in Microsoft's sample); `IndexTeam/IndexTTS-2`'s voice naming on SiliconFlow.

## 13. Left to the builder

- Verify every seed model and voice against the provider's docs or voices
  endpoint on the day, and drop a seed that does not answer.
- The exact C names (shape and auth enums, the `ai_http` content-type parameter,
  the decoder mode), and the file split between `voice_aispeech.c` and the new
  shapes file.
- The hex decoder (a small one in `src/core`; the base64 one exists).
- Whether `voice_tts_base` needs its own settings-help id or shares
  `SH_VOICE_TTS_URL` with `voice_tts_url`.
- Delivery: the writer suggests two pull requests **(call: writer)**: (1) the table,
  the base field, keys, Settings, the OPENAI group (OpenAI, SiliconFlow, Custom),
  Azure, ElevenLabs and the PCM16 mode; (2) the WHOLE-JSON readers (Google, Gemini,
  MiniMax) and Qwen's SSE. Each bumps the version once, after its final review. No
  capture gates either; each adds its Windows test-log file with one first-real-call
  check per new provider.
- A provider whose first real call shows a rate other than 24 kHz, or no usable WAV
  or PCM, is fixed or removed from `k_providers[]` in a follow-up and reported to
  the maintainer; resampling stays a non-goal. The builder ships every row as
  designed, Google's included.
- ~~Add to the notes document's Open list: removing the OpenAI row after 2027-01-06.~~ The row stays
  (maintainer, 2026-12-28).

## Sources (read 2026-12-05)

- OpenAI: `developers.openai.com/api/docs/deprecations.md`,
  `developers.openai.com/api/docs/guides/text-to-speech.md`.
- Groq (read for the decision to drop it): `console.groq.com/docs/text-to-speech`,
  `console.groq.com/docs/model/canopylabs/orpheus-v1-english`.
- SiliconFlow: `docs.siliconflow.com/en/api-reference/audio/create-speech`,
  `docs.siliconflow.cn/en/userguide/capabilities/text-to-speech`,
  `www.siliconflow.com/models/indexteam-indextts-2`.
- Google Cloud: `docs.cloud.google.com/text-to-speech/docs/reference/rest/v1/text/synthesize`,
  `.../rest/v1/AudioConfig`, `.../docs/chirp3-hd`, `.../docs/authentication`,
  `docs.cloud.google.com/docs/authentication/api-keys-use`.
- Gemini: `aistudio.google.com/docs/speech-generation`,
  `aistudio.google.com/docs/deprecations`.
- Azure: `learn.microsoft.com/en-us/azure/ai-services/speech-service/rest-text-to-speech`,
  `.../language-support?tabs=tts`.
- ElevenLabs: `elevenlabs.io/docs/api-reference/text-to-speech/stream`,
  `elevenlabs.io/docs/overview/models`, the help-centre pages "How do I access
  ElevenLabs Default voices?" and "What are Default voices?".
- MiniMax: `platform.minimax.io/docs/api-reference/speech-t2a-http`.
- Alibaba: `www.alibabacloud.com/help/en/model-studio/qwen-tts-api`,
  `.../qwen-tts`, `.../qwen-tts-voice-list`.
