/* src/core/voice_ais_shapes.h -- the speech request bodies, the auth line a provider's key
 * goes in and the headers a request shape adds. Pure: no Win32, no I/O, no logging. Buffers
 * returned here hold user text or a key: the caller secure_zero()s and frees them. */
#ifndef NUTSHELL_VOICE_AIS_SHAPES_H
#define NUTSHELL_VOICE_AIS_SHAPES_H

#include <stddef.h>
#include "voice_aispeech.h"
#include "voice_wavstream.h"

/* The JSON body (heap; *out_len its length, out_len may be NULL), or NULL on bad
 * arguments, a CR or LF in the model or voice, or no memory. Mistral: model, input,
 * voice_id, response_format and stream:true. OPENAI: model, voice, input,
 * response_format "wav", sample_rate 24000 when VAIS_F_RATE_24K, and instructions when
 * send_instructions and a style; with VAIS_F_MODEL_VOICE a voice without ':' goes as
 * "<model>:<voice>". In
 * the input, [ becomes ( and ] becomes ), byte for byte, so offsets stay valid; the
 * caller's text is not changed. AZURE: the SSML document
 * <speak version='1.0' xml:lang='L'><voice name='V'>TEXT</voice></speak>, L = t->lang;
 * TEXT and V escape & < > ' and ", a byte below 0x20 other than tab, LF and CR becomes a
 * space (XML 1.0 forbids it), and in TEXT [ and ] become ( and ). */
char *voice_ais_body(const VoiceAisTarget *t, const char *text, size_t len, size_t *out_len);

/* 1 for a non-empty key with no byte < 0x20 or 0x7F: one that can go in a header. */
int voice_ais_key_header_safe(const char *key);

/* "<header>: <key>" for the auth (Bearer: "Authorization: Bearer <key>"), heap, *cap_out the
 * allocation (for secure_zero). NULL for a NULL or empty key, or one with a byte < 0x20 or
 * 0x7F (no header injection; voice_ais_key_header_safe() says which), or no memory. */
char *voice_ais_auth_line(VoiceAisAuth auth, const char *key, size_t *cap_out);

/* The shape's extra headers (static strings, never a key), NULL-terminated into out; returns
 * the count. Mistral: "Accept: text/event-stream". OPENAI: none. Azure:
 * "X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm". */
size_t voice_ais_shape_headers(VoiceAisShape shape, const char **out, size_t cap);

/* The request's Content-Type: "application/ssml+xml" for Azure, else "application/json". */
const char *voice_ais_shape_content_type(VoiceAisShape shape);

/* The locale of a voice name: the first two '-' parts when part 1 is 2-3 ASCII letters,
 * part 2 is 2-4 ASCII letters or digits and a non-empty third part follows ("en-GB",
 * "cmn-CN", "zh-CN"). 1 and out, else 0 (out then holds ""). */
int voice_ais_voice_locale(const char *voice, char *out, size_t cap);

/* The raw-PCM decoder mode a shape's reply needs: VWS_RAW_S16_MONO for ELEVEN and QWEN (raw 16-bit
 * little-endian PCM at 24 kHz, no header), else VWS_RAW_NONE (a WAV header is read). Mistral's
 * raw float stream is its own, set by the fetch. */
VoiceWavRaw voice_ais_shape_decoder(VoiceAisShape shape);

/* Which reader a shape's reply needs: SSE (Mistral and Qwen), one whole JSON text (Google, Gemini and
 * MiniMax), the rest raw audio bytes. */
typedef enum { VAIS_READ_RAW = 0, VAIS_READ_SSE, VAIS_READ_WHOLE } VoiceAisRead;
VoiceAisRead voice_ais_shape_reader(VoiceAisShape shape);
/* "openai" "mistral" "azure" "eleven" "google" ...: for log lines (never a URL or a voice). */
const char  *voice_ais_shape_name(VoiceAisShape shape);

/* The WHOLE-JSON reader: the reply body is buffered up to a cap, then one string is read from
 * it and decoded. The caps are the encoded size of VOICE_AIS_MAX_FRAMES 16-bit frames plus 64 KB
 * (spec 6): 4 * ceil(2 * frames / 3) + 65536 for base64, 4 * frames + 65536 for hex. */
#define VOICE_AIS_WHOLE_CAP_B64 19265536u
#define VOICE_AIS_WHOLE_CAP_HEX 28865536u
/* HEX for MiniMax, B64 for the other WHOLE shapes, 0 for a shape that is not WHOLE. */
size_t voice_ais_whole_cap(VoiceAisShape shape);
typedef struct { VoiceAisShape shape; unsigned char *buf; size_t len, cap, limit; int over; } VoiceAisWhole;
/* limit 0: the shape's cap. */
void voice_ais_whole_init(VoiceAisWhole *w, VoiceAisShape shape, size_t limit);
/* 1 when the body has passed the limit: stop reading (w->over is set, nothing more is kept). */
int  voice_ais_whole_feed(VoiceAisWhole *w, const char *data, size_t len);
/* At the end of the body: the decoded audio (heap; the caller secure_zero()s and frees it), *len
 * its size, *hr 0; or NULL with *hr VOICE_AIS_HR_STREAM (over the limit, no audio string, an
 * empty or undecodable one). */
unsigned char *voice_ais_whole_audio(VoiceAisWhole *w, size_t *len, long *hr);
/* secure_zero, free, and the struct is empty again. */
void voice_ais_whole_free(VoiceAisWhole *w);

#endif /* NUTSHELL_VOICE_AIS_SHAPES_H */
