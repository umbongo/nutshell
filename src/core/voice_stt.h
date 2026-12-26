/* src/core/voice_stt.h -- speech-to-text providers, endpoint resolution, request
 * bodies and response parsing. Pure: no I/O, no logging (the transcript and the key
 * are user content). */
#ifndef NUTSHELL_VOICE_STT_H
#define NUTSHELL_VOICE_STT_H

#include <stddef.h>
#include "../config/config.h"
#include "voice_lang.h"

typedef enum { STT_SHAPE_OPENAI = 0, STT_SHAPE_GEMINI_CHAT = 1 } SttShape;

typedef struct {
    const char *id;            /* "openai" "groq" "mistral" "gemini" "custom" */
    const char *label;         /* "OpenAI" "Groq" "Mistral" "Google Gemini" "Custom" */
    const char *base;          /* default base URL, "" for custom */
    const char *const *models; /* NULL-terminated seed list, [0] is the default */
    SttShape shape;
} SttProvider;

const SttProvider *voice_stt_providers(size_t *n);
const SttProvider *voice_stt_provider_find(const char *id);   /* NULL when unknown */

/* Trim spaces and trailing '/', then strip a trailing "/audio/transcriptions" or
 * "/audio/speech" (and any '/' it leaves). Returns 0 when the result is empty, not
 * http(s):// or does not fit cap, else 1. */
int voice_base_url_normalise(const char *in, char *out, size_t cap);

/* Why "Use current AI assistant" cannot be ticked for this chat provider, or NULL. */
const char *voice_stt_use_ai_reason(const char *chat_provider, const char *chat_custom_url);

typedef struct {
    char url[512];        /* full endpoint */
    char model[CFG_STR_MAX];
    char language[16];    /* the stored id: "" "en-GB" "fr" "cy" ... */
    char provider[16];    /* "openai" "groq" "mistral" "gemini" "custom" */
    int accepts_prompt;   /* 1: the transcription endpoint takes a `prompt` field */
    SttShape shape;
    int key_from_chat;    /* 1: use Settings.ai_api_key; 0: stt_api_key */
} SttTarget;

/* OpenAI retired its batch models (gpt-4o-mini-transcribe, gpt-4o-transcribe and
 * -diarize, whisper-1, dated snapshots) for gpt-transcribe. 1 and "gpt-transcribe"
 * in out when provider is "openai" and model names a retired one, else 0 and out
 * untouched. Other providers keep their own whisper-1 and the like. */
int voice_stt_model_migrate(const char *provider, const char *model, char *out, size_t cap);

/* Whose provider hears, decided here for everything that sends: the assistant's
 * (use_ai on and it can transcribe), the stored one, or neither (the assistant
 * cannot transcribe and no provider of the user's own is set up; use_ai does not
 * matter then, as v1.3.52 stored it off at any save). */
typedef enum { VSTT_ASSISTANT = 0, VSTT_OWN, VSTT_UNSET } VoiceSttSource;
VoiceSttSource voice_stt_source(const Settings *s);
/* 1 when voice_stt_resolve takes the assistant branch: use_ai on, and the source
 * is not the stored provider. */
int voice_stt_by_assistant(const Settings *s);

/* 1 and *t filled, or 0 with a user-facing reason in err. */
int voice_stt_resolve(const Settings *s, SttTarget *t, char *err, size_t cap);

/* The key to send to target t, never NULL: the assistant's when t->key_from_chat,
 * else stt_api_key only when it is bound to t->provider (an empty binding counts
 * as bound to voice_stt_provider), else "". Every sender takes its key here. */
const char *voice_stt_key(const Settings *s, const SttTarget *t);

#define VOICE_STT_PAGE_DEFAULT "mistral"

/* voice_stt_resolve plus a key check, for the start of a recording: a provider
 * other than Custom with no key is 0 with what to enter. With VSTT_UNSET it asks
 * for a VOICE_STT_PAGE_DEFAULT key, the provider the Voice page then shows.
 * t may not be NULL. */
int voice_stt_ready(const Settings *s, SttTarget *t, char *err, size_t cap);

/* 1 when a voice provider was chosen at some time, not just the untouched default. */
int voice_stt_provider_set_up(const Settings *s);

/* "Enter an API key for <name> in Settings > Voice.", the provider the Voice page
 * shows for s: VOICE_STT_PAGE_DEFAULT with VSTT_UNSET, else the stored one. */
void voice_stt_no_key_msg(const Settings *s, char *err, size_t cap);

/* The base a custom chat URL derives from: it minus "/chat/completions",
 * normalised. 0 when the URL is not usable. */
int voice_stt_chat_base(const char *chat_url, char *base, size_t cap);

/* The spelling hint to send as `prompt` for this target, or NULL (the provider
 * does not take a prompt, or the language has no hint). */
const char *voice_stt_prompt(const SttTarget *t);

/* 1 when a request that got HTTP `http_status` should be sent once more without
 * its language and prompt parts: only a 400 (the provider rejected a field, such as
 * a language it does not know) and only when the request carried a language or a
 * prompt, so there is something to drop. 401, 429, 5xx and the rest never retry. */
int voice_stt_retry_plain(int http_status, const SttTarget *t);
/* *out = *t with the language cleared and no prompt: the retry's request (it
 * carries neither part, and voice_stt_retry_plain says no for it). */
void voice_stt_target_plain(const SttTarget *t, SttTarget *out);

/* multipart/form-data body (heap, free()); *out_len is its byte count. Everything
 * but the audio comes from the target: model, and the language as its ISO code
 * (`language`, or one `languages[]` for a gpt-transcribe model; none for ""), plus
 * the `prompt` part from voice_stt_prompt(t). NULL for CR/LF in the model or
 * language. */
char *voice_stt_multipart(const char *boundary, const unsigned char *wav, size_t wav_len,
                          const SttTarget *t, size_t *out_len);

/* OpenAI chat-completions body carrying the audio as an input_audio part. The
 * instruction names the language in words ("The language is English.") and, for
 * en-GB, asks for British spelling. Heap, NUL-terminated; *out_len excludes the NUL. */
char *voice_stt_gemini_body(const unsigned char *wav, size_t wav_len,
                            const char *model, const char *language, size_t *out_len);

/* The smallest transcript buffer an upload result carries (heap): a 10-minute
 * recording's text fits. */
#define VOICE_STT_TEXT_MIN 65536

/* WinHTTP send and receive timeouts (ms) for uploading a WAV of wav_len bytes
 * (16 kHz 16-bit mono plus a 44-byte header): send 30 s + 1 s per 64 KiB, receive
 * 60 s + 1 s per 10 s of audio; each capped at 10 minutes. Either output may be NULL. */
void voice_stt_upload_timeouts(size_t wav_len, int *send_ms, int *recv_ms);

/* 1 and the trimmed transcript in out, or 0 with err. */
int voice_stt_parse(SttShape shape, const char *body, size_t len,
                    char *out, size_t cap, char *err, size_t errcap);

/* User-facing text for a failed request. */
void voice_stt_http_error(int status, const char *transport_err, char *out, size_t cap);

#endif
