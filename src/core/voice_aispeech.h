/* src/core/voice_aispeech.h -- AI speech: the providers (Mistral, Custom), target
 * resolution, the speech key and what binds it to its provider, request bodies,
 * Mistral's server-sent events, failure classes and the cut-off offset map.
 *
 * Pure: no Win32, no I/O, no logging. The spoken text, the bodies, the audio and the
 * keys are user content, so nothing here prints them; every buffer this module frees
 * itself is secure_zero()ed first. Buffers it returns (a body, decoded audio) are the
 * caller's to secure_zero() and free(). */
#ifndef NUTSHELL_VOICE_AISPEECH_H
#define NUTSHELL_VOICE_AISPEECH_H

#include <stddef.h>
#include <stdint.h>
#include "../config/config.h"

typedef enum { VAIS_SHAPE_OPENAI = 0, VAIS_SHAPE_MISTRAL, VAIS_SHAPE_AZURE, VAIS_SHAPE_ELEVEN,
               VAIS_SHAPE_GOOGLE, VAIS_SHAPE_GEMINI, VAIS_SHAPE_MINIMAX, VAIS_SHAPE_QWEN } VoiceAisShape;
typedef enum { VAIS_KEY_OWN = 0, VAIS_KEY_STT, VAIS_KEY_CHAT } VoiceAisKey;

typedef enum { VAIS_AUTH_BEARER = 0, VAIS_AUTH_GOOG, VAIS_AUTH_AZURE, VAIS_AUTH_XI } VoiceAisAuth;
#define VAIS_F_RATE_24K    1u   /* OPENAI body adds "sample_rate":24000 (SiliconFlow) */
#define VAIS_F_MODEL_VOICE 2u   /* a voice without ':' is sent as "<model>:<voice>" (SiliconFlow) */
#define VAIS_F_STYLE_GPT_ONLY 4u /* the style is sent only with a "gpt-" model (OpenAI, spec 6.1) */

typedef struct {
    const char *id, *label, *base;
    const char *suffix;               /* appended to the base; "{voice}" is replaced by the voice */
    const char *const *models;        /* NULL-terminated seeds; [0] is a built-in's default; Custom's are suggestions only */
    const char *const *voices;
    VoiceAisShape shape;
    VoiceAisAuth auth;
    int needs_key;                    /* every built-in 1, Custom 0 */
    int has_model;                    /* the AI speech model row shows */
    int style;                        /* the style box is enabled for this entry (spec 5) */
    unsigned flags;                   /* VAIS_F_* */
    size_t max_chunk;                 /* largest chunk in bytes; 0 = the chunker's 1,000; only qwen sets 600 */
} VoiceAisProvider;

const VoiceAisProvider *voice_ais_providers(size_t *n);
const VoiceAisProvider *voice_ais_provider_find(const char *id);   /* NULL for any other id */

typedef struct {
    char url[512];                   /* the full endpoint */
    char model[CFG_STR_MAX];
    char voice[128];
    char style[1024];                /* the typed style, for an entry with p->style */
    char provider[16];               /* "mistral" "custom" "openai" "azure" ... */
    char lang[16];                   /* Azure: the voice's locale, "en-US" when it has none */
    char host[256];                  /* for the privacy line: host[:port] the text goes to */
    VoiceAisShape shape;
    VoiceAisKey key_from;
    VoiceAisAuth auth;
    unsigned flags;                  /* VAIS_F_* of the provider */
    size_t max_chunk;                /* the provider's chunk limit in bytes, 0 = the default */
    int send_instructions;           /* 1: an entry with style, a style typed and, for VAIS_F_STYLE_GPT_ONLY, a gpt- model */
} VoiceAisTarget;

/* 1 and *t filled, or 0 with a user-facing reason in err (err may be NULL). The
 * reasons: "The read-aloud provider is not known", "Enter the reading server address", "The
 * reading server address is not valid", "The reading server address is too long" (any provider:
 * the key binding would not fit CFG_STR_MAX, and the reading key is its own and one is typed),
 * "Enter the reading model your server uses", "Enter the voice your server uses" (Custom only),
 * "Enter an ElevenLabs voice ID", "Enter a Google voice name such as en-GB-Neural2-A" and, when
 * the provider needs a key and voice_ais_key() gives "", "Enter an API key for reading replies
 * aloud" (its own key) or "Enter an API key for voice" (a shared one). For a built-in,
 * an empty voice takes voices[0] and an empty model takes models[0] (only when has_model);
 * Custom has no default. */
/* t->host (and t->provider, url, model, voice) are filled before a later error such as a
 * missing model or key, so the Settings privacy line can name the host even then. */
int  voice_ais_resolve(const Settings *s, VoiceAisTarget *t, char *err, size_t cap);

/* The provider binding of the speech key: "<id>" for a built-in at its default base,
 * "<id> <canonical base>" for a built-in at an edited base, "custom <normalised base>" for
 * Custom, or "" (unknown provider, an unusable Custom base, or a binding that does not fit
 * cap, in which case "" and never a cut string). Bindings are compared whole. */
void voice_ais_binding(const Settings *s, char *out, size_t cap);

/* R43, the Settings page: a key typed while the page's binding was typed_for is still the
 * user's for the binding now on the page only when the two are equal; otherwise it is not
 * kept (and never rebound), and the key is asked for again. NULL is never kept. */
int  voice_ais_key_still_bound(const char *typed_for, const char *now);
/* Save-time decision on the typed speech key: 1 when *touched and the key is still bound
 * (write it and rebind it to `now`); otherwise 0, and a touched flag that is no longer valid
 * is reset to 0 so the stale key is not kept. NULL touched: 0. */
int  voice_ais_key_save_decision(int *touched, const char *typed_for, const char *now);

/* The key the speech provider shares with the effective speech-to-text target: its
 * own key (VAIS_KEY_CHAT when it reads the AI assistant's, else VAIS_KEY_STT) when
 * the provider ids match and the bases agree (Custom: the normalised bases; a built-in:
 * voice_ais_same_origin), VAIS_KEY_OWN
 * otherwise or when that target does not resolve. Returns a VoiceAisKey. */
int  voice_ais_key_shared(const Settings *s);

/* The key to send: the shared one, or the saved tts_api_key when tts_api_key_for
 * equals the current binding exactly; "" otherwise (never NULL). */
const char *voice_ais_key(const Settings *s, const VoiceAisTarget *t);

/* Lower-cases the scheme and host and trims. Trailing '/' go first. A suffix with "{voice}" or
 * "?" (the template branch) strips no known suffix: only its fixed part up to the first '{' or
 * '?', with everything after it. Any other suffix (the plain branch) strips at most one tail:
 * "/audio/transcriptions", else "/audio/speech", else `suffix`. Then trailing '/' again. With canon, the default
 * port is made explicit (":443" https, ":80" http; an empty "h:" port too). 1, or 0 when the
 * result is not http(s) with a host, or does not fit. */
int  voice_ais_base_normalise(const char *in, const char *suffix, int canon, char *out, size_t cap);
/* 1 when two http(s) URLs have the same canonical scheme, host and port. */
int  voice_ais_same_origin(const char *url_a, const char *url_b);
/* Sets voice_tts_provider to a known id. When it changed: voice_tts_base, voice_ai_voice and
 * voice_ai_tts_model become "", and voice_ai_style is kept. 1 when changed; 0 for the same id,
 * an unknown id or NULL (nothing touched). The one setter product code other than the
 * Settings page uses (the AI settings tool, once it exists, spec 7.1). */
int  voice_ais_set_provider(Settings *s, const char *id);
/* For a built-in provider: voice_tts_base becomes "" when blank or canonically equal to the
 * default; otherwise its normalised (canon = 0) form, or the raw text when that fails, so that
 * resolve reports it. voice_ai_voice and voice_ai_tts_model equal to voices[0] or models[0]
 * become "". Custom and unknown ids: untouched. */
void voice_ais_save_normalise(Settings *s);

/* Failures as VoiceTtsMsg.hr in an AI context; positive values are HTTP statuses. */
#define VOICE_AIS_HR_NET     (-1L)   /* transport, passing */
#define VOICE_AIS_HR_RESOLVE (-2L)   /* a setting that cannot work */
#define VOICE_AIS_HR_FORMAT  (-3L)   /* unsupported audio format: cannot work */
#define VOICE_AIS_HR_DEVICE  (-4L)   /* render lost or pre-empted while playing: passing */
#define VOICE_AIS_HR_STREAM  (-5L)   /* a stream failure of R32: passing */

/* A provider's own error code inside a 200 reply (spec 8): MiniMax's base_resp.status_code. The
 * code (0 to 99999) rides in the hr, by class. */
#define VOICE_AIS_HR_CODE_KEY(n)  (-100000L - (long)(n))   /* refused the key: fatal */
#define VOICE_AIS_HR_CODE_REQ(n)  (-200000L - (long)(n))   /* refused the request: fatal */
#define VOICE_AIS_HR_CODE_BUSY(n) (-300000L - (long)(n))   /* rate limit or server error: passing */
typedef enum { VAIS_CODE_KEY = 0, VAIS_CODE_REQ, VAIS_CODE_BUSY } VoiceAisCodeClass;
/* MiniMax's class of a base_resp.status_code (platform.minimax.io, spec 8). */
VoiceAisCodeClass voice_ais_minimax_class(long code);
/* The provider code inside a CODE_* hr, or -1 for any other hr. */
long voice_ais_hr_code(long hr);

/* 1 for a setting that cannot work: RESOLVE, FORMAT, 400, 401, 403, 404, 415, 422, 300 to 399,
 * and a CODE_KEY or CODE_REQ hr. */
int  voice_ais_failure_fatal(long hr);
/* The hr of a decoder failure of a 200 reply: VOICE_AIS_HR_FORMAT for an unsupported format
 * (format_err) and for audio that is not WAV at its start (notwav_err with no frame decoded
 * yet), which Nutshell cannot read and a retry cannot fix; VOICE_AIS_HR_STREAM for anything
 * else, including a stream that began as valid WAV and broke later. */
long voice_ais_decoder_failure(int format_err, int notwav_err, uint64_t frames_decoded);
/* The reason for the chat note, no full stop: for RESOLVE it is resolve_err. */
void voice_ais_failure_reason(long hr, const char *resolve_err, char *out, size_t cap);
/* The same, taking a provider id that no longer changes the text: a 3xx always ends
 * ": check the server address". */
void voice_ais_failure_reason_for(const char *provider, long hr, const char *resolve_err,
                                  char *out, size_t cap);

/* The most audio one request may deliver: 5 minutes of 24 kHz frames. A server that sends
 * more (an endless body) fails that chunk as VOICE_AIS_HR_STREAM and the request is closed. */
#define VOICE_AIS_MAX_FRAMES 7200000u
/* 1 when `total` frames already taken plus `add` more pass VOICE_AIS_MAX_FRAMES (exactly the
 * cap is allowed); the addition cannot wrap. */
int  voice_ais_audio_over_cap(uint64_t total, uint64_t add);
/* The most wall-clock time one request may stay open: 6 minutes, 20% over the 5 minutes of
 * audio the frame cap allows, so a server that streams slightly slower than real time still
 * finishes, while a stream that never ends and carries no audio (Mistral keep-alive lines, a
 * server that stalls after the header) cannot hold the request, the render queue and the
 * speech-request ledger slot until the 10-minute Speaking watchdog fires. The cap is checked
 * as each piece of the audio stream arrives, so it covers the stream only: an error body
 * (status 300 or more) is read by ai_http_win.c without a callback and is bounded by its 64 KB
 * limit and the receive timeout instead. */
#define VOICE_AIS_MAX_REQUEST_MS 360000u
/* 1 when more than cap_ms milliseconds passed between two reads of one 64-bit tick source
 * (GetTickCount64): the unsigned difference, so a counter that wrapped between the reads
 * still gives the true elapsed time; exactly the cap is allowed. */
int  voice_ais_request_too_long(uint64_t start_ms, uint64_t now_ms, uint64_t cap_ms);
/* voice_ais_audio_over_cap() against any cap (the wintest seam lowers it): 1 when
 * total + add > cap. */
int  voice_ais_frames_over(uint64_t total, uint64_t add, uint64_t cap);

/* The Voice page's note for a Play sample that failed after it started:
 * "Could not play the sample: <voice_ais_failure_reason(hr)>". Cut and terminated to cap. */
void voice_ais_sample_failure_note(long hr, char *out, size_t cap);
void voice_ais_sample_failure_note_for(const char *provider, long hr, char *out, size_t cap);

/* Mistral's stream, one SSE line at a time (lines from sse_line_feed). */
typedef enum { VAIS_EV_NONE = 0, VAIS_EV_AUDIO, VAIS_EV_DONE, VAIS_EV_ERROR } VoiceAisEvKind;
typedef struct { char event[64]; int audio_seen; int done_pending; } VoiceAisSse;
typedef struct {
    VoiceAisEvKind kind;
    unsigned char *audio;            /* AUDIO only: decoded bytes, the caller frees */
    size_t audio_len;
    char event[64];                  /* an unknown event's name (name only, never data), for the log */
} VoiceAisEv;

void voice_ais_sse_init(VoiceAisSse *s);
/* Fills *ev (always, zeroed first). Returns 1 when the stream is over (DONE or
 * ERROR), else 0, so it can be returned from an SseLineFn to stop the feed.
 * speech.audio.delta (by its event: name or its data "type") carries audio_data,
 * base64; speech.audio.done ends it, and is an ERROR when no audio came before it;
 * an error event or member, an undecodable delta, or data that is not JSON under
 * no event name or under a known one (delta, done, error) is an ERROR; anything
 * else, including non-JSON data under an unknown name, is ignored. */
int  voice_ais_sse_line(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev);

/* Qwen's stream, one SSE line at a time. Same contract as voice_ais_sse_line: fills *ev,
 * returns 1 when the stream is over. Each data: line is JSON read with json_scan (the base64 may
 * pass 8,191 bytes): an "error" event name or a non-empty top-level "code" is an ERROR; a
 * non-empty output.audio.data is AUDIO; output.finish_reason "stop" is DONE (an ERROR when no
 * audio came; after audio on the same line the DONE comes with the next line). Anything else,
 * the final event's output.audio.url included, is ignored: the URL is never copied or logged. */
int  voice_ais_qwen_line(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev);

/* While a reply streams: 1,600 frames of 24 kHz audio per UTF-8 byte of its chunk. */
#define VOICE_AIS_EST_FRAMES_PER_BYTE 1600

/* The byte offset into text where reading should resume: within the chunk
 * text[chunk_from, chunk_from + chunk_len), `played` frames in. With complete, total
 * is the whole chunk's frames and the offset is in proportion; otherwise it is
 * estimated at VOICE_AIS_EST_FRAMES_PER_BYTE. Snapped back to a word start and
 * never inside a UTF-8 character; chunk_from when nothing played, the chunk's end
 * when all of it has. */
size_t voice_ais_offset(const char *text, size_t chunk_from, size_t chunk_len,
                        uint64_t played, uint64_t total, int complete);

#endif /* NUTSHELL_VOICE_AISPEECH_H */
