/* src/core/voice_ais_shapes.h -- the speech request bodies, the auth line a provider's key
 * goes in and the headers a request shape adds. Pure: no Win32, no I/O, no logging. Buffers
 * returned here hold user text or a key: the caller secure_zero()s and frees them. */
#ifndef NUTSHELL_VOICE_AIS_SHAPES_H
#define NUTSHELL_VOICE_AIS_SHAPES_H

#include <stddef.h>
#include "voice_aispeech.h"

/* The JSON body (heap; *out_len its length, out_len may be NULL), or NULL on bad
 * arguments, a CR or LF in the model or voice, or no memory. Mistral: model, input,
 * voice_id, response_format and stream:true. OPENAI: model, voice, input,
 * response_format "wav", sample_rate 24000 when VAIS_F_RATE_24K, and instructions when
 * send_instructions and a style; with VAIS_F_MODEL_VOICE a voice without ':' goes as
 * "<model>:<voice>". In
 * the input, [ becomes ( and ] becomes ), byte for byte, so offsets stay valid; the
 * caller's text is not changed. */
char *voice_ais_body(const VoiceAisTarget *t, const char *text, size_t len, size_t *out_len);

/* 1 for a non-empty key with no byte < 0x20 or 0x7F: one that can go in a header. */
int voice_ais_key_header_safe(const char *key);

/* "<header>: <key>" for the auth (Bearer: "Authorization: Bearer <key>"), heap, *cap_out the
 * allocation (for secure_zero). NULL for a NULL or empty key, or one with a byte < 0x20 or
 * 0x7F (no header injection; voice_ais_key_header_safe() says which), or no memory. */
char *voice_ais_auth_line(VoiceAisAuth auth, const char *key, size_t *cap_out);

/* The shape's extra headers (static strings, never a key), NULL-terminated into out; returns
 * the count. Mistral: "Accept: text/event-stream". OPENAI: none. */
size_t voice_ais_shape_headers(VoiceAisShape shape, const char **out, size_t cap);

#endif /* NUTSHELL_VOICE_AIS_SHAPES_H */
