/* src/core/voice_ais_shapes.c -- see voice_ais_shapes.h. No logging, no I/O. */
#include "voice_ais_shapes.h"
#include "base64.h"
#include "hex.h"
#include "json_scan.h"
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

/* XML text or attribute content: & < > ' " escaped, a control byte XML 1.0 forbids (below
 * 0x20 except tab, LF, CR) written as a space. One byte in, at most six out. */
static void out_xml(Out *o, const char *s, size_t n)
{
    static const struct { char c; const char *e; } map[] = {
        {'&', "&amp;"}, {'<', "&lt;"}, {'>', "&gt;"}, {'\'', "&apos;"}, {'"', "&quot;"}};
    for (size_t i = 0; i < n && o->ok; i++) {
        char c = s[i];
        const char *e = NULL;
        for (size_t k = 0; k < sizeof map / sizeof map[0]; k++)
            if (map[k].c == c) { e = map[k].e; break; }
        if (e) { out_lit(o, e); continue; }
        if ((unsigned char)c < 0x20 && c != '\t' && c != '\n' && c != '\r') c = ' ';
        if (o->pos + 1 >= o->cap) { o->ok = 0; return; }
        o->buf[o->pos++] = c;
    }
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
        /* Gemini reads <sigh> and the like as direction: angle brackets go out as parentheses */
        if (t->shape == VAIS_SHAPE_GEMINI) mapped[i] = c == '<' ? '(' : c == '>' ? ')' : mapped[i];
    }
    Out o;
    /* worst case every byte escapes to 6 ("\u00XX"); a composed voice carries the model a
     * second time, and the fixed literals (sample_rate included) fit the constant */
    size_t composed = (t->flags & VAIS_F_MODEL_VOICE) ? model_len + 1 : 0;
    o.cap = 6 * (len + model_len + voice_len + composed + style_len + strlen(t->lang)) + 256;
    o.buf = (char *)malloc(o.cap);
    o.pos = 0;
    o.ok = o.buf != NULL;
    if (o.ok) {
        if (t->shape == VAIS_SHAPE_AZURE) {
            out_lit(&o, "<speak version='1.0' xml:lang='");
            out_xml(&o, t->lang, strlen(t->lang));
            out_lit(&o, "'><voice name='");
            out_xml(&o, t->voice, voice_len);
            out_lit(&o, "'>");
            out_xml(&o, mapped, len);
            out_lit(&o, "</voice></speak>");
        } else if (t->shape == VAIS_SHAPE_GOOGLE) {
            out_lit(&o, "{\"input\":{\"text\":");
            out_str(&o, mapped, len);
            out_lit(&o, "},\"voice\":{\"languageCode\":");
            out_str(&o, t->lang, strlen(t->lang));
            out_lit(&o, ",\"name\":");
            out_str(&o, t->voice, voice_len);
            out_lit(&o, "},\"audioConfig\":{\"audioEncoding\":\"LINEAR16\",\"sampleRateHertz\":24000}}");
        } else if (t->shape == VAIS_SHAPE_GEMINI) {
            out_lit(&o, "{\"model\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, ",\"input\":[{\"type\":\"user_input\",\"content\":[{\"type\":\"text\",\"text\":");
            out_str(&o, mapped, len);
            if (t->send_instructions && style_len) {
                out_lit(&o, ",\"annotations\":[{\"type\":\"speech_metadata\",\"style\":");
                out_str(&o, t->style, style_len);
                out_lit(&o, "}]");
            }
            out_lit(&o, "}]}],\"response_format\":{\"type\":\"audio\",\"mime_type\":\"audio/wav\"},"
                        "\"generation_config\":{\"speech_config\":[{\"voice\":");
            out_str(&o, t->voice, voice_len);
            out_lit(&o, "}]}}");
        } else if (t->shape == VAIS_SHAPE_MINIMAX) {
            out_lit(&o, "{\"model\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, ",\"text\":");
            out_str(&o, mapped, len);
            out_lit(&o, ",\"stream\":false,\"output_format\":\"hex\",\"voice_setting\":{\"voice_id\":");
            out_str(&o, t->voice, voice_len);
            out_lit(&o, "},\"audio_setting\":{\"format\":\"wav\",\"sample_rate\":24000,\"channel\":1}}");
        } else if (t->shape == VAIS_SHAPE_QWEN) {
            out_lit(&o, "{\"model\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, ",\"input\":{\"text\":");
            out_str(&o, mapped, len);
            out_lit(&o, ",\"voice\":");
            out_str(&o, t->voice, voice_len);
            out_lit(&o, "}}");
        } else if (t->shape == VAIS_SHAPE_ELEVEN) {
            out_lit(&o, "{\"text\":");
            out_str(&o, mapped, len);
            out_lit(&o, ",\"model_id\":");
            out_str(&o, t->model, model_len);
            out_lit(&o, "}");
        } else if (t->shape == VAIS_SHAPE_MISTRAL) {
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
    if (shape == VAIS_SHAPE_QWEN && n + 1 < cap) out[n++] = "X-DashScope-SSE: enable";
    if (shape == VAIS_SHAPE_AZURE && n + 1 < cap)
        out[n++] = "X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm";
    out[n] = NULL;
    return n;
}

const char *voice_ais_shape_content_type(VoiceAisShape shape)
{
    return shape == VAIS_SHAPE_AZURE ? "application/ssml+xml" : "application/json";
}

static int ascii_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int ascii_alnum(char c) { return ascii_alpha(c) || (c >= '0' && c <= '9'); }

int voice_ais_voice_locale(const char *voice, char *out, size_t cap)
{
    if (out && cap) out[0] = '\0';
    if (!voice || !out || cap == 0) return 0;
    const char *d1 = strchr(voice, '-');
    if (!d1) return 0;
    size_t n1 = (size_t)(d1 - voice);
    if (n1 < 2 || n1 > 3) return 0;
    for (size_t i = 0; i < n1; i++)
        if (!ascii_alpha(voice[i])) return 0;
    const char *p2 = d1 + 1;
    const char *d2 = strchr(p2, '-');
    if (!d2) return 0;
    size_t n2 = (size_t)(d2 - p2);
    if (n2 < 2 || n2 > 4) return 0;
    for (size_t i = 0; i < n2; i++)
        if (!ascii_alnum(p2[i])) return 0;
    if (d2[1] == '\0') return 0;                    /* a third part must follow */
    size_t n = n1 + 1 + n2;
    if (n + 1 > cap) return 0;
    memcpy(out, voice, n);
    out[n] = '\0';
    return 1;
}

VoiceWavRaw voice_ais_shape_decoder(VoiceAisShape shape)
{
    return shape == VAIS_SHAPE_ELEVEN || shape == VAIS_SHAPE_QWEN ? VWS_RAW_S16_MONO : VWS_RAW_NONE;
}

/* ---- reply readers ---- */

VoiceAisRead voice_ais_shape_reader(VoiceAisShape shape)
{
    if (shape == VAIS_SHAPE_MISTRAL || shape == VAIS_SHAPE_QWEN) return VAIS_READ_SSE;
    if (shape == VAIS_SHAPE_GOOGLE || shape == VAIS_SHAPE_GEMINI || shape == VAIS_SHAPE_MINIMAX)
        return VAIS_READ_WHOLE;
    return VAIS_READ_RAW;
}

const char *voice_ais_shape_name(VoiceAisShape shape)
{
    switch (shape) {
    case VAIS_SHAPE_OPENAI:  return "openai";
    case VAIS_SHAPE_MISTRAL: return "mistral";
    case VAIS_SHAPE_AZURE:   return "azure";
    case VAIS_SHAPE_ELEVEN:  return "eleven";
    case VAIS_SHAPE_GOOGLE:  return "google";
    case VAIS_SHAPE_GEMINI:  return "gemini";
    case VAIS_SHAPE_MINIMAX: return "minimax";
    case VAIS_SHAPE_QWEN:    return "qwen";
    default:                 return "";
    }
}

size_t voice_ais_whole_cap(VoiceAisShape shape)
{
    if (voice_ais_shape_reader(shape) != VAIS_READ_WHOLE) return 0;
    return shape == VAIS_SHAPE_MINIMAX ? VOICE_AIS_WHOLE_CAP_HEX : VOICE_AIS_WHOLE_CAP_B64;
}

void voice_ais_whole_init(VoiceAisWhole *w, VoiceAisShape shape, size_t limit)
{
    if (!w) return;
    memset(w, 0, sizeof *w);
    w->shape = shape;
    w->limit = limit ? limit : voice_ais_whole_cap(shape);
}

int voice_ais_whole_feed(VoiceAisWhole *w, const char *data, size_t len)
{
    if (!w) return 1;
    if (w->over) return 1;
    if (len == 0) return 0;
    if (!data || len > w->limit - w->len) { w->over = 1; return 1; }
    const size_t need = w->len + len;
    if (need > w->cap) {
        size_t cap = w->cap ? w->cap : 4096;
        while (cap < need) cap = cap > w->limit / 2 ? w->limit : cap * 2;
        unsigned char *fresh = (unsigned char *)malloc(cap);
        if (!fresh) { w->over = 1; return 1; }
        if (w->len) memcpy(fresh, w->buf, w->len);
        unsigned char *old = w->buf;
        const size_t old_cap = w->cap;
        w->buf = fresh;                              /* swapped in before the old block goes */
        w->cap = cap;
        if (old) { secure_zero(old, old_cap); free(old); }
    }
    memcpy(w->buf + w->len, data, len);
    w->len = need;
    return 0;
}

/* Gemini: the first "model_output" step that has an "audio" content item, that item's "data" (spec
 * 6.3); a model_output step without one is skipped. At most 64 steps and 64 items per step are
 * looked at. 1 and the string, or 0. */
#define GEMINI_WALK_MAX 64
static int gemini_audio_string(const char *json, size_t len, size_t max, char **str, size_t *slen)
{
    char seg_i[16], seg_j[16], *t = NULL;
    size_t tl = 0;
    for (int i = 0; i < GEMINI_WALK_MAX; i++) {
        snprintf(seg_i, sizeof seg_i, "[%d]", i);
        const char *const type_path[] = {"steps", seg_i, "type", NULL};
        /* max is the reader limit on purpose: a smaller one would end the walk on a long
         * unknown type (the scan fails) instead of the type just not matching */
        if (!json_scan_path_string(json, len, type_path, max, &t, &tl)) return 0;
        const int out = strcmp(t, "model_output") == 0;
        secure_zero(t, tl + 1);
        free(t);
        t = NULL;
        if (!out) continue;
        for (int j = 0; j < GEMINI_WALK_MAX; j++) {
            snprintf(seg_j, sizeof seg_j, "[%d]", j);
            const char *const item_type[] = {"steps", seg_i, "content", seg_j, "type", NULL};
            if (!json_scan_path_string(json, len, item_type, max, &t, &tl)) break;   /* no more items */
            const int audio = strcmp(t, "audio") == 0;
            secure_zero(t, tl + 1);
            free(t);
            t = NULL;
            if (!audio) continue;
            const char *const data_path[] = {"steps", seg_i, "content", seg_j, "data", NULL};
            return json_scan_path_string(json, len, data_path, max, str, slen);
        }
    }
    return 0;
}

/* Decodes str (slen bytes) into a new buffer of cap bytes with dec (hex_decode or base64_decode).
 * On success sets *len and *hr = 0 and returns the buffer; on an empty or failed decode returns NULL
 * and leaves *len and *hr alone. The buffer is wiped on failure. */
static unsigned char *decode_audio(const char *str, size_t slen, size_t cap,
                                   size_t (*dec)(const char *, size_t, unsigned char *, size_t),
                                   size_t *len, long *hr)
{
    unsigned char *buf = (unsigned char *)malloc(cap);
    if (!buf) return NULL;
    const size_t n = dec(str, slen, buf, cap);
    if (n == (size_t)-1 || n == 0) {
        secure_zero(buf, cap);
        free(buf);
        return NULL;
    }
    if (len) *len = n;
    if (hr) *hr = 0;
    return buf;
}

unsigned char *voice_ais_whole_audio(VoiceAisWhole *w, size_t *len, long *hr)
{
    if (len) *len = 0;
    if (hr) *hr = VOICE_AIS_HR_STREAM;
    if (!w || w->over || !w->buf || w->len == 0) return NULL;
    static const char *const google_path[] = {"audioContent", NULL};
    static const char *const mm_code_path[] = {"base_resp", "status_code", NULL};
    static const char *const mm_audio_path[] = {"data", "audio", NULL};
    char *str = NULL;
    size_t slen = 0;
    if (w->shape == VAIS_SHAPE_MINIMAX) {
        long code = 0;
        if (json_scan_path_number((const char *)w->buf, w->len, mm_code_path, &code) && code != 0) {
            const long n = (code < 0 || code > 99999) ? 99999 : code;   /* out of range: 99999 */
            const VoiceAisCodeClass c = voice_ais_minimax_class(code);
            if (hr) *hr = c == VAIS_CODE_KEY ? VOICE_AIS_HR_CODE_KEY(n)
                        : c == VAIS_CODE_BUSY ? VOICE_AIS_HR_CODE_BUSY(n) : VOICE_AIS_HR_CODE_REQ(n);
            return NULL;
        }
        if (!json_scan_path_string((const char *)w->buf, w->len, mm_audio_path, w->limit, &str, &slen))
            return NULL;
        unsigned char *pcm = (slen > 0 && slen % 2 == 0)
                                 ? decode_audio(str, slen, slen / 2, hex_decode, len, hr) : NULL;
        secure_zero(str, slen + 1);
        free(str);
        return pcm;
    }
    if (w->shape == VAIS_SHAPE_GEMINI) {
        if (!gemini_audio_string((const char *)w->buf, w->len, w->limit, &str, &slen)) return NULL;
    } else if (!json_scan_path_string((const char *)w->buf, w->len, google_path, w->limit, &str, &slen)) {
        return NULL;
    }
    unsigned char *audio = slen > 0 ? decode_audio(str, slen, slen / 4 * 3 + 3, base64_decode, len, hr) : NULL;
    secure_zero(str, slen + 1);
    free(str);
    return audio;
}

void voice_ais_whole_free(VoiceAisWhole *w)
{
    if (!w) return;
    if (w->buf) { secure_zero(w->buf, w->cap); free(w->buf); }
    memset(w, 0, sizeof *w);
}
