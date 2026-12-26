/* src/core/voice_lists.h -- the voice model and voice lists the Refresh buttons fetch, and the
 * key check that rides on the same call (refresh spec 2026-12-06). Pure: no Win32, no I/O, no
 * logging. A reply holds the account's own data (cloned-voice names), so nothing here prints it,
 * and every buffer this module frees itself is secure_zero()ed first. The caller sends the
 * requests (voice_list_plan gives the URL, method, body and the header prefix the key follows;
 * the plan never holds the key) and feeds each reply back through parse, finish and merge. */
#ifndef NUTSHELL_VOICE_LISTS_H
#define NUTSHELL_VOICE_LISTS_H

#include <stddef.h>
#include "../config/config.h"
#include "voice_aispeech.h"
#include "voice_stt.h"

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

/* 0 when a speech-to-text list request must not go out: no target, or an empty key on any
 * provider but Custom (the only keyless one). The caller then says voice_list_stt_key_msg(). */
int voice_list_stt_key_ok(const SttTarget *t, const char *key);
/* The status line for that refusal: the assistant's own key when the target uses it
 * ("Enter the AI assistant's API key."), else voice_stt_no_key_msg(). */
void voice_list_stt_key_msg(const Settings *s, const SttTarget *t, char *out, size_t cap);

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
 * row's shape. Empty, control-character, over-long and duplicate ids are skipped. A reply holding
 * any string over json_parse's limit (TOK_VALUE_MAX - 1 = 8,191 bytes) is unreadable as a whole,
 * whatever else it holds. */
int voice_list_parse(const VoiceListAsk *a, int pass, const char *body, size_t len,
                     VoiceList *l, char *cursor, size_t cursor_cap);
/* Filters and orders `in` for `row` into `out` (refresh spec 4); sub is SiliconFlow's second pass
 * (its ids are removed) or NULL. `out` is zeroed or a list of the caller's: its entries are
 * released first. Returns out->n. */
size_t voice_list_finish(const VoiceListAsk *a, VoiceListRow row, const VoiceList *in,
                         const VoiceList *sub, long long now, VoiceList *out);
/* The combo's strings, as consecutive NUL-terminated strings in buf: the fetched entries when
 * l->n > 0, else the seeds; SiliconFlow's voice row: the seeds, then fetched ids not among them.
 * An ElevenLabs voice is "Name · id" (U+00B7 between spaces), else the id. Returns the count;
 * strings that would not fit are left out. */
size_t voice_list_merge(const VoiceListAsk *a, VoiceListRow row, const VoiceList *l,
                        const char *const *seeds, char *buf, size_t cap);
/* A voice id as the list shows it: a built-in voice with a name as "Name \xC2\xB7 id",
 * else the id. */
void voice_list_seed_shown(const char *provider, const char *id, char *out, size_t cap);
/* The id to save for a shown string: the text after the last " · ", else the text. 0 when it does not fit. */
int voice_list_value(const char *shown, char *out, size_t cap);

typedef enum { VLR_NA = 0, VLR_OK, VLR_KEY, VLR_REFUSED, VLR_NOLIST, VLR_BUSY, VLR_NET, VLR_BAD,
               VLR_CANCELLED, VLR_BADKEY } VoiceListOutcome;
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
/* The block's status line (refresh spec 7, word for word). a->row picks the block; res is indexed
 * by VoiceListRow, rows outside the block or not fetched are VLR_NA. A block with no result
 * other than VLR_NA or VLR_CANCELLED gives "". */
void voice_list_status(const VoiceListAsk *a, const VoiceListResult res[VL_ROW_COUNT],
                       char *out, size_t cap);

#endif
