/* src/core/voice_ais_shapes.c -- see voice_ais_shapes.h. No logging, no I/O. */
#include "voice_ais_shapes.h"
#include "json_validate.h"
#include "secure_zero.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What Mistral is asked for. R25: "pcm" (raw float32, 24 kHz mono) is the one-line
 * switch if the capture shows one WAV header per delta. */
#define MISTRAL_FORMAT "wav"
#define CUSTOM_FORMAT "wav"

/* ---- request bodies ---- */

typedef struct { char *buf; size_t cap; size_t pos; int ok; } Out;

static void out_lit(Out *o, const char *lit)
{
    size_t n = strlen(lit);
    if (!o->ok || o->pos + n >= o->cap) { o->ok = 0; return; }
    memcpy(o->buf + o->pos, lit, n);
    o->pos += n;
}

/* A quoted, escaped JSON string. */
static void out_str(Out *o, const char *s, size_t n)
{
    if (!o->ok) return;
    size_t np = json_escape_string(s, n, o->buf, o->cap, o->pos, 1);
    if (np == 0) { o->ok = 0; return; }
    o->pos = np;
}

static int has_crlf(const char *s)
{
    return strchr(s, '\r') != NULL || strchr(s, '\n') != NULL;
}

char *voice_ais_body(const VoiceAisTarget *t, const char *text, size_t len, size_t *out_len)
{
    if (!t || (!text && len)) return NULL;
    if (has_crlf(t->model) || has_crlf(t->voice)) return NULL;
    size_t style_len = strlen(t->style);
    size_t model_len = strlen(t->model), voice_len = strlen(t->voice);
    if (len > (size_t)1 << 28) return NULL;
    char *mapped = (char *)malloc(len + 1);
    if (!mapped) return NULL;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        mapped[i] = c == '[' ? '(' : c == ']' ? ')' : c;
    }
    Out o;
    /* worst case every byte escapes to 6 ("\u00XX"); a composed voice carries the model a
     * second time, and the fixed literals (sample_rate included) fit the constant */
    size_t composed = (t->flags & VAIS_F_MODEL_VOICE) ? model_len + 1 : 0;
    o.cap = 6 * (len + model_len + voice_len + composed + style_len) + 256;
    o.buf = (char *)malloc(o.cap);
    o.pos = 0;
    o.ok = o.buf != NULL;
    if (o.ok) {
        if (t->shape == VAIS_SHAPE_MISTRAL) {
            out_lit(&o, "{\"model\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, ",\"input\":");
            out_str(&o, mapped, len);
            out_lit(&o, ",\"voice_id\":");
            out_str(&o, t->voice, voice_len);
            out_lit(&o, ",\"response_format\":\"" MISTRAL_FORMAT "\",\"stream\":true}");
        } else {
            out_lit(&o, "{\"model\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, ",\"voice\":");
            if ((t->flags & VAIS_F_MODEL_VOICE) && strchr(t->voice, ':') == NULL) {
                /* "<model>:<voice>", composed here and never stored (SiliconFlow) */
                char *mv = (char *)malloc(model_len + 1 + voice_len + 1);
                if (!mv) { o.ok = 0; }
                else {
                    snprintf(mv, model_len + 1 + voice_len + 1, "%s:%s", t->model, t->voice);
                    out_str(&o, mv, model_len + 1 + voice_len);
                    free(mv);
                }
            } else {
                out_str(&o, t->voice, voice_len);
            }
            out_lit(&o, ",\"input\":");
            out_str(&o, mapped, len);
            out_lit(&o, ",\"response_format\":\"" CUSTOM_FORMAT "\"");
            if (t->flags & VAIS_F_RATE_24K) out_lit(&o, ",\"sample_rate\":24000");
            if (t->send_instructions && style_len) {
                out_lit(&o, ",\"instructions\":");
                out_str(&o, t->style, style_len);
            }
            out_lit(&o, "}");
        }
    }
    secure_zero(mapped, len);
    free(mapped);
    if (!o.ok) {
        if (o.buf) { secure_zero(o.buf, o.cap); free(o.buf); }
        return NULL;
    }
    o.buf[o.pos] = '\0';
    if (out_len) *out_len = o.pos;
    return o.buf;
}

/* ---- auth and headers ---- */

int voice_ais_key_header_safe(const char *key)
{
    if (!key || key[0] == '\0') return 0;
    for (const char *k = key; *k; k++) {
        unsigned char u = (unsigned char)*k;
        if (u < 0x20 || u == 0x7F) return 0;
    }
    return 1;
}

char *voice_ais_auth_line(VoiceAisAuth auth, const char *key, size_t *cap_out)
{
    const char *name;
    switch (auth) {
    case VAIS_AUTH_GOOG:  name = "x-goog-api-key: "; break;
    case VAIS_AUTH_AZURE: name = "Ocp-Apim-Subscription-Key: "; break;
    case VAIS_AUTH_XI:    name = "xi-api-key: "; break;
    default:              name = "Authorization: Bearer "; break;
    }
    if (cap_out) *cap_out = 0;
    if (!voice_ais_key_header_safe(key)) return NULL;
    size_t cap = strlen(name) + strlen(key) + 1;
    char *line = (char *)malloc(cap);
    if (!line) return NULL;
    snprintf(line, cap, "%s%s", name, key);
    if (cap_out) *cap_out = cap;
    return line;
}

size_t voice_ais_shape_headers(VoiceAisShape shape, const char **out, size_t cap)
{
    size_t n = 0;
    if (!out || cap == 0) return 0;
    if (shape == VAIS_SHAPE_MISTRAL && n + 1 < cap) out[n++] = "Accept: text/event-stream";
    out[n] = NULL;
    return n;
}
