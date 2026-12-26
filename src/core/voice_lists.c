/* src/core/voice_lists.c -- see voice_lists.h and the refresh spec (2026-12-06). No logging, no
 * I/O: a reply holds the account's own data. Every copy of a reply and every entry list is
 * secure_zero()ed before it is freed. */
#include "voice_lists.h"
#include "json_scan.h"
#include "secure_zero.h"
#include "../config/json_parser.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- small helpers ---- */

static int is_blank(const char *s)
{
    for (; *s; s++)
        if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') return 0;
    return 1;
}

static int str_in(const char *s, const char *const *list)
{
    for (; *list; list++)
        if (strcmp(s, *list) == 0) return 1;
    return 0;
}

/* Case-insensitive compare of at most n bytes (n = SIZE_MAX: whole strings). */
static int ci_ncmp(const char *a, const char *b, size_t n)
{
    for (; n > 0 && (*a || *b); a++, b++, n--) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

static int ci_cmp(const char *a, const char *b) { return ci_ncmp(a, b, (size_t)-1); }

static int starts_with(const char *s, const char *pre)
{
    return strncmp(s, pre, strlen(pre)) == 0;
}

static int ends_with(const char *s, const char *suf)
{
    size_t n = strlen(s), m = strlen(suf);
    return n >= m && memcmp(s + n - m, suf, m) == 0;
}

/* The scheme://authority of a URL into out (empty when it has none). */
static void origin_of(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    out[0] = '\0';
    if (!p) return;
    p += 3;
    size_t n = (size_t)(p - url) + strcspn(p, "/?#");
    if (n + 1 > cap) return;
    memcpy(out, url, n);
    out[n] = '\0';
}

/* The authority (host[:port]) of a URL into out. */
static void authority_of(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t n = strcspn(p, "/?#");
    if (n + 1 > cap) n = cap ? cap - 1 : 0;
    if (cap) { memcpy(out, p, n); out[n] = '\0'; }
}

/* ---- what a row can do ---- */

VoiceListCan voice_list_can(VoiceListRow row, const char *p)
{
    if (!p) return VL_NONE;
    switch (row) {
    case VL_ROW_TTS_MODEL: {
        static const char *const ok[] = {"mistral", "elevenlabs", "gemini", "qwen", "openai",
                                         "siliconflow", "custom", NULL};
        return str_in(p, ok) ? VL_FETCH : VL_NONE;
    }
    case VL_ROW_TTS_VOICE: {
        static const char *const ok[] = {"mistral", "azure", "elevenlabs", "google", "gemini",
                                         "minimax", NULL};
        if (strcmp(p, "siliconflow") == 0) return VL_MERGE;
        return str_in(p, ok) ? VL_FETCH : VL_NONE;
    }
    case VL_ROW_STT_MODEL: {
        static const char *const ok[] = {"openai", "groq", "mistral", "gemini", "custom", NULL};
        return str_in(p, ok) ? VL_FETCH : VL_NONE;
    }
    case VL_ROW_STT_LIVE:
        return strcmp(p, "openai") == 0 || strcmp(p, "mistral") == 0 ? VL_FETCH : VL_NONE;
    default:
        return VL_NONE;
    }
}

/* ---- the ask ---- */

int voice_list_ask_tts(const Settings *s, const VoiceAisTarget *t, VoiceListRow row, VoiceListAsk *a)
{
    if (!s || !t || !a) return 0;
    if (row != VL_ROW_TTS_MODEL && row != VL_ROW_TTS_VOICE) return 0;
    const VoiceAisProvider *p = voice_ais_provider_find(t->provider);
    if (!p || voice_list_can(row, t->provider) == VL_NONE) return 0;
    char base[512];
    if (strcmp(p->id, "custom") == 0) {
        if (!voice_base_url_normalise(s->voice_tts_url, base, sizeof base)) return 0;
    } else {
        const char *src = is_blank(s->voice_tts_base) ? p->base : s->voice_tts_base;
        if (!voice_ais_base_normalise(src, p->suffix, 0, base, sizeof base)) return 0;
    }
    VoiceListAsk o;
    memset(&o, 0, sizeof o);
    o.row = row;
    snprintf(o.provider, sizeof o.provider, "%s", t->provider);
    snprintf(o.base, sizeof o.base, "%s", base);
    snprintf(o.target_url, sizeof o.target_url, "%s", t->url);
    snprintf(o.host, sizeof o.host, "%s", t->host);
    snprintf(o.lang, sizeof o.lang, "%s", s->voice_stt_language);
    *a = o;
    return 1;
}

int voice_list_ask_stt(const Settings *s, const SttTarget *t, VoiceListAsk *a)
{
    if (!s || !t || !a) return 0;
    if (voice_list_can(VL_ROW_STT_MODEL, t->provider) == VL_NONE) return 0;
    char base[512];
    if (snprintf(base, sizeof base, "%s", t->url) >= (int)sizeof base) return 0;
    if (ends_with(base, "/audio/transcriptions")) base[strlen(base) - strlen("/audio/transcriptions")] = '\0';
    else if (ends_with(base, "/chat/completions")) base[strlen(base) - strlen("/chat/completions")] = '\0';
    VoiceListAsk o;
    memset(&o, 0, sizeof o);
    o.row = VL_ROW_STT_MODEL;
    snprintf(o.provider, sizeof o.provider, "%s", t->provider);
    snprintf(o.base, sizeof o.base, "%s", base);
    snprintf(o.target_url, sizeof o.target_url, "%s", t->url);
    authority_of(base, o.host, sizeof o.host);
    snprintf(o.lang, sizeof o.lang, "%s", s->voice_stt_language);
    *a = o;
    return 1;
}

int voice_list_stt_key_ok(const SttTarget *t, const char *key)
{
    if (!t) return 0;
    if (key && key[0]) return 1;
    return strcmp(t->provider, "custom") == 0;
}

void voice_list_stt_key_msg(const Settings *s, const SttTarget *t, char *out, size_t cap)
{
    if (!out || !cap) return;
    if (t && t->key_from_chat) snprintf(out, cap, "Enter the AI assistant's API key.");
    else voice_stt_no_key_msg(s, out, cap);
}

/* ---- the request ---- */

typedef struct {
    const char *prov;
    VoiceListRow row;                 /* VL_ROW_STT_LIVE uses VL_ROW_STT_MODEL's */
    int pass;
    int origin;                       /* 1: the tail follows the origin, not the base */
    const char *tail;
    const char *auth;
    const char *cursor_param;         /* NULL: one page */
    int post;
    const char *body;
} Endpoint;

#define AUTH_BEARER "Authorization: Bearer "
#define AUTH_AZURE  "Ocp-Apim-Subscription-Key: "
#define AUTH_XI     "xi-api-key: "
#define AUTH_GOOG   "x-goog-api-key: "

/* The refresh spec 3 tables. Mistral's voice cursor is page_token (its reference, read 2026-12-06:
 * "Cursor returned as next_page_token by the previous page"); the plan said `cursor`. */
static const Endpoint k_endpoints[] = {
    {"mistral", VL_ROW_TTS_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"mistral", VL_ROW_TTS_VOICE, 0, 1, "/v2/audio/voices?type=all&page_size=100", AUTH_BEARER, "page_token", 0, NULL},
    {"azure", VL_ROW_TTS_VOICE, 0, 0, "/cognitiveservices/voices/list", AUTH_AZURE, NULL, 0, NULL},
    {"elevenlabs", VL_ROW_TTS_MODEL, 0, 0, "/models", AUTH_XI, NULL, 0, NULL},
    {"elevenlabs", VL_ROW_TTS_VOICE, 0, 1, "/v2/voices?page_size=100", AUTH_XI, "next_page_token", 0, NULL},
    {"google", VL_ROW_TTS_VOICE, 0, 0, "/voices", AUTH_GOOG, NULL, 0, NULL},
    {"gemini", VL_ROW_TTS_MODEL, 0, 0, "/models?pageSize=1000", AUTH_GOOG, "pageToken", 0, NULL},
    {"gemini", VL_ROW_TTS_VOICE, 0, 0, "/voices", AUTH_GOOG, "pageToken", 0, NULL},
    {"minimax", VL_ROW_TTS_VOICE, 0, 0, "/get_voice", AUTH_BEARER, NULL, 1, "{\"voice_type\":\"all\"}"},
    {"qwen", VL_ROW_TTS_MODEL, 0, 0, "/models?capabilities=TTS&page_size=100", AUTH_BEARER, "page_no", 0, NULL},
    {"openai", VL_ROW_TTS_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"siliconflow", VL_ROW_TTS_MODEL, 0, 0, "/models?type=audio", AUTH_BEARER, NULL, 0, NULL},
    {"siliconflow", VL_ROW_TTS_MODEL, 1, 0, "/models?type=audio&sub_type=speech-to-text", AUTH_BEARER, NULL, 0, NULL},
    {"siliconflow", VL_ROW_TTS_VOICE, 0, 0, "/audio/voice/list", AUTH_BEARER, NULL, 0, NULL},
    {"custom", VL_ROW_TTS_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"openai", VL_ROW_STT_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"groq", VL_ROW_STT_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"mistral", VL_ROW_STT_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
    {"gemini", VL_ROW_STT_MODEL, 0, 1, "/v1beta/models?pageSize=1000", AUTH_GOOG, "pageToken", 0, NULL},
    {"custom", VL_ROW_STT_MODEL, 0, 0, "/models", AUTH_BEARER, NULL, 0, NULL},
};

static const Endpoint *endpoint_of(const VoiceListAsk *a, int pass)
{
    if (voice_list_can(a->row, a->provider) == VL_NONE) return NULL;
    VoiceListRow row = a->row == VL_ROW_STT_LIVE ? VL_ROW_STT_MODEL : a->row;
    for (size_t i = 0; i < sizeof k_endpoints / sizeof k_endpoints[0]; i++) {
        const Endpoint *e = &k_endpoints[i];
        if (e->row == row && e->pass == pass && strcmp(e->prov, a->provider) == 0) return e;
    }
    return NULL;
}

int voice_list_passes(const VoiceListAsk *a)
{
    return a && a->row == VL_ROW_TTS_MODEL && strcmp(a->provider, "siliconflow") == 0 ? 2 : 1;
}

/* Everything outside RFC 3986 unreserved becomes %XX. 1, or 0 when it does not fit. */
static int pct_encode(const char *in, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            if (n + 2 > cap) return 0;
            out[n++] = (char)c;
        } else {
            if (n + 4 > cap) return 0;
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 15];
        }
    }
    if (n + 1 > cap) return 0;
    out[n] = '\0';
    return 1;
}

int voice_list_plan(const VoiceListAsk *a, int pass, const char *cursor, VoiceListReq *r)
{
    if (!a || !r) return 0;
    memset(r, 0, sizeof *r);
    const Endpoint *e = endpoint_of(a, pass);
    if (!e) return 0;
    if (cursor && strlen(cursor) > 512) return 0;
    char root[600];
    if (e->origin) origin_of(a->base, root, sizeof root);
    else if (snprintf(root, sizeof root, "%s", a->base) >= (int)sizeof root) return 0;
    if (root[0] == '\0') return 0;
    int n = snprintf(r->url, sizeof r->url, "%s%s", root, e->tail);
    if (n < 0 || (size_t)n >= sizeof r->url) { memset(r, 0, sizeof *r); return 0; }
    if (cursor && cursor[0] && e->cursor_param) {
        char enc[1600];
        if (!pct_encode(cursor, enc, sizeof enc)) { memset(r, 0, sizeof *r); return 0; }
        int m = snprintf(r->url + n, sizeof r->url - (size_t)n, "%c%s=%s",
                         strchr(e->tail, '?') ? '&' : '?', e->cursor_param, enc);
        if (m < 0 || (size_t)m >= sizeof r->url - (size_t)n) { memset(r, 0, sizeof *r); return 0; }
    }
    if (!voice_ais_same_origin(r->url, a->target_url)) { memset(r, 0, sizeof *r); return 0; }
    r->post = e->post;
    r->body = e->body;
    r->auth = e->auth;
    return 1;
}

/* ---- the entry list ---- */

void voice_list_free(VoiceList *l)
{
    if (!l) return;
    if (l->e) {
        secure_zero(l->e, l->cap * sizeof *l->e);
        free(l->e);
    }
    memset(l, 0, sizeof *l);
}

static int list_has(const VoiceList *l, const char *id)
{
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->e[i].id, id) == 0) return 1;
    return 0;
}

/* The new block holds the entries before the old one is wiped and freed. */
static int list_room(VoiceList *l)
{
    if (l->n < l->cap) return 1;
    size_t nc = l->cap ? l->cap * 2 : 64;
    VoiceListEntry *ne = (VoiceListEntry *)calloc(nc, sizeof *ne);
    if (!ne) return 0;
    if (l->n) memcpy(ne, l->e, l->n * sizeof *ne);
    VoiceListEntry *old = l->e;
    size_t oldcap = l->cap;
    l->e = ne;
    l->cap = nc;
    if (old) { secure_zero(old, oldcap * sizeof *old); free(old); }
    return 1;
}

/* Copies up to `max` bytes of src (srclen bytes) into out and ends it: control characters
 * dropped, a multi-byte sequence kept whole or not at all. */
static void clean_copy(const char *src, size_t srclen, char *out, size_t max)
{
    size_t n = 0, i = 0;
    while (i < srclen) {
        unsigned char c = (unsigned char)src[i];
        size_t seq = 1;
        if (c < 0x20 || c == 0x7F) { i++; continue; }
        if (c >= 0x80) {
            seq = c >= 0xF0 && c <= 0xF7 ? 4u : c >= 0xE0 && c <= 0xEF ? 3u : c >= 0xC2 && c <= 0xDF ? 2u : 0u;
            int ok = seq > 0 && i + seq <= srclen;
            for (size_t k = 1; ok && k < seq; k++)
                if (((unsigned char)src[i + k] & 0xC0) != 0x80) ok = 0;
            if (!ok) { i++; continue; }
            /* C1 controls (U+0080-U+009F) and the bidi controls (U+202A-U+202E, U+2066-U+2069) */
            if (seq == 2 && c == 0xC2 && (unsigned char)src[i + 1] < 0xA0) { i += seq; continue; }
            if (seq == 3 && c == 0xE2) {
                unsigned char c1 = (unsigned char)src[i + 1], c2 = (unsigned char)src[i + 2];
                if ((c1 == 0x80 && c2 >= 0xAA && c2 <= 0xAE) || (c1 == 0x81 && c2 >= 0xA6 && c2 <= 0xA9)) {
                    i += seq;
                    continue;
                }
            }
        }
        if (n + seq > max) break;
        memcpy(out + n, src + i, seq);
        n += seq;
        i += seq;
    }
    out[n] = '\0';
}

/* An id is a non-empty string without control characters that fits CFG_STR_MAX. */
static int id_ok(const char *id)
{
    size_t n = strlen(id);
    if (n == 0 || n >= CFG_STR_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)id[i];
        if (c < 0x20 || c == 0x7F) return 0;
    }
    return 1;
}

static int list_add(VoiceList *l, const char *id, const char *name, const char *locale,
                    long long created, long long gone_at, unsigned caps)
{
    if (!id || !id_ok(id) || l->n >= VL_MAX_ENTRIES || list_has(l, id)) return 0;
    if (!list_room(l)) return 0;
    VoiceListEntry *e = &l->e[l->n];
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "%s", id);
    if (name) clean_copy(name, strlen(name), e->name, 64);
    if (locale) clean_copy(locale, strlen(locale), e->locale, sizeof e->locale - 1);
    e->created = created;
    e->gone_at = gone_at;
    e->caps = caps;
    l->n++;
    return 1;
}

/* ---- reading JSON ---- */

static void wipe_tree(JsonNode *n)
{
    if (!n) return;
    if (n->type == JSON_STRING && n->as.str_val) {
        secure_zero(n->as.str_val, strlen(n->as.str_val));
    } else if (n->type == JSON_ARRAY) {
        for (size_t i = 0; i < vec_size(&n->as.arr); i++) wipe_tree((JsonNode *)vec_get(&n->as.arr, i));
    } else if (n->type == JSON_OBJECT) {
        for (size_t i = 0; i < vec_size(&n->as.obj.vals); i++)
            wipe_tree((JsonNode *)vec_get(&n->as.obj.vals, i));
    }
}

static const char *jstr(const JsonNode *obj, const char *key)
{
    const JsonNode *n = json_obj_get(obj, key);
    if (!n || n->type != JSON_STRING || !n->as.str_val) return NULL;
    if (n->str_len != strlen(n->as.str_val)) return NULL;     /* a NUL inside: not an id */
    return n->as.str_val;
}

static const JsonNode *jarr(const JsonNode *obj, const char *key)
{
    const JsonNode *n = json_obj_get(obj, key);
    return n && n->type == JSON_ARRAY ? n : NULL;
}

static int jbool_is(const JsonNode *obj, const char *key, int want)
{
    const JsonNode *n = json_obj_get(obj, key);
    return n && n->type == JSON_BOOL && (n->as.bool_val != 0) == want;
}

static long long days_from_civil(long long y, unsigned m, unsigned d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned mp = m > 2 ? m - 3 : m + 9;
    unsigned doy = (153 * mp + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}

static int dig(const char *s, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}

/* "YYYY-MM-DD", then optionally 'T' or ' ' and "HH:MM[:SS]", a fraction, and 'Z' or a +hh:mm
 * offset; UTC when there is none. 0 for anything else. */
static long long parse_iso(const char *s)
{
    int y, mo, d, h = 0, mi = 0, sec = 0;
    if (!s || strlen(s) < 10 || !dig(s, 4, &y) || s[4] != '-' || !dig(s + 5, 2, &mo) || s[7] != '-' ||
        !dig(s + 8, 2, &d)) return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    const char *p = s + 10;
    if (*p == 'T' || *p == ' ') {
        if (!dig(p + 1, 2, &h) || p[3] != ':' || !dig(p + 4, 2, &mi)) return 0;
        p += 6;
        if (*p == ':') {
            if (!dig(p + 1, 2, &sec)) return 0;
            p += 3;
        }
        if (h > 23 || mi > 59 || sec > 60) return 0;
        if (*p == '.')
            for (p++; *p >= '0' && *p <= '9'; p++) {}
    }
    long long off = 0;
    if (*p == 'Z') {
        p++;
    } else if (*p == '+' || *p == '-') {
        int oh, om;
        if (!dig(p + 1, 2, &oh) || p[3] != ':' || !dig(p + 4, 2, &om)) return 0;
        off = (long long)(oh * 3600 + om * 60) * (*p == '+' ? 1 : -1);
        p += 6;
    }
    if (*p) return 0;
    long long t = days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + sec - off;
    return t > 0 ? t : 0;
}

/* A date field: unix seconds (a number) or ISO 8601 (a string); 0 when absent or unreadable. */
static long long date_of(const JsonNode *obj, const char *key)
{
    const JsonNode *n = json_obj_get(obj, key);
    if (!n) return 0;
    if (n->type == JSON_NUMBER) return n->as.num_val > 0 && n->as.num_val < 1e12 ? (long long)n->as.num_val : 0;
    if (n->type == JSON_STRING && n->as.str_val) return parse_iso(n->as.str_val);
    return 0;
}

/* ---- parse ---- */

typedef enum {
    SH_NONE = 0, SH_MODELS_DATA, SH_MISTRAL_MODELS, SH_ELEVEN_MODELS, SH_GEMINI_MODELS,
    SH_QWEN_MODELS, SH_MISTRAL_VOICES, SH_AZURE, SH_ELEVEN_VOICES, SH_GOOGLE, SH_GEMINI_VOICES,
    SH_MINIMAX, SH_SILICON_VOICES
} Shape;

static Shape shape_of(const VoiceListAsk *a)
{
    const char *p = a->provider;
    if (voice_list_can(a->row, p) == VL_NONE) return SH_NONE;
    if (a->row != VL_ROW_TTS_VOICE) {
        if (strcmp(p, "mistral") == 0) return SH_MISTRAL_MODELS;
        if (strcmp(p, "elevenlabs") == 0) return SH_ELEVEN_MODELS;
        if (strcmp(p, "gemini") == 0) return SH_GEMINI_MODELS;
        if (strcmp(p, "qwen") == 0) return SH_QWEN_MODELS;
        return SH_MODELS_DATA;                         /* openai, groq, siliconflow, custom */
    }
    if (strcmp(p, "mistral") == 0) return SH_MISTRAL_VOICES;
    if (strcmp(p, "azure") == 0) return SH_AZURE;
    if (strcmp(p, "elevenlabs") == 0) return SH_ELEVEN_VOICES;
    if (strcmp(p, "google") == 0) return SH_GOOGLE;
    if (strcmp(p, "gemini") == 0) return SH_GEMINI_VOICES;
    if (strcmp(p, "minimax") == 0) return SH_MINIMAX;
    return SH_SILICON_VOICES;
}

static int gemini_generates(const JsonNode *item)
{
    const JsonNode *m = jarr(item, "supportedGenerationMethods");
    for (size_t i = 0; m && i < vec_size(&m->as.arr); i++) {
        const JsonNode *x = (const JsonNode *)vec_get(&m->as.arr, i);
        if (x && x->type == JSON_STRING && x->as.str_val && strcmp(x->as.str_val, "generateContent") == 0) return 1;
    }
    return 0;
}

static const char *first_string_of(const JsonNode *arr)
{
    if (!arr || arr->type != JSON_ARRAY || vec_size(&arr->as.arr) == 0) return NULL;
    const JsonNode *x = (const JsonNode *)vec_get(&arr->as.arr, 0);
    return x && x->type == JSON_STRING && x->as.str_val ? x->as.str_val : NULL;
}

/* A non-empty string or a number under key. */
static int has_value(const JsonNode *obj, const char *key)
{
    const JsonNode *n = json_obj_get(obj, key);
    if (!n) return 0;
    if (n->type == JSON_STRING) return n->as.str_val && n->as.str_val[0] != '\0';
    return n->type == JSON_NUMBER;
}

static int voice_shape(Shape sh)
{
    return sh == SH_MISTRAL_VOICES || sh == SH_ELEVEN_VOICES || sh == SH_GOOGLE || sh == SH_GEMINI_VOICES ||
           sh == SH_MINIMAX || sh == SH_SILICON_VOICES || sh == SH_AZURE;
}

#define VL_MAX_REJECTS (4u * VL_MAX_ENTRIES)   /* ids refused in one page before the read stops */

static void add_items(VoiceList *l, Shape sh, const JsonNode *items)
{
    size_t rejects = 0;
    for (size_t i = 0; items && i < vec_size(&items->as.arr); i++) {
        if (l->n >= VL_MAX_ENTRIES || rejects > VL_MAX_REJECTS) break;
        const JsonNode *it = (const JsonNode *)vec_get(&items->as.arr, i);
        if (!it || it->type != JSON_OBJECT) continue;
        long long created = 0, ends = 0;
        unsigned caps = 0;
        const char *id = NULL, *name = NULL, *locale = NULL;
        switch (sh) {
        case SH_MODELS_DATA:
            id = jstr(it, "id");
            created = date_of(it, "created");
            ends = date_of(it, "shutdown_date");
            if (jbool_is(it, "active", 0)) caps |= VL_CAP_INACTIVE;
            break;
        case SH_MISTRAL_MODELS: {
            id = jstr(it, "id");
            created = date_of(it, "created");
            ends = date_of(it, "deprecation");
            const JsonNode *c = json_obj_get(it, "capabilities");
            if (jbool_is(c, "audio_speech", 1)) caps |= VL_CAP_SPEECH;
            if (jbool_is(c, "audio_transcription", 1)) caps |= VL_CAP_STT;
            if (jbool_is(c, "audio_transcription_realtime", 1)) caps |= VL_CAP_LIVE;
            break;
        }
        case SH_ELEVEN_MODELS:
            id = jstr(it, "model_id");
            if (jbool_is(it, "can_do_text_to_speech", 1)) caps |= VL_CAP_SPEECH;
            break;
        case SH_GEMINI_MODELS:
            id = jstr(it, "name");
            if (id && starts_with(id, "models/")) id += strlen("models/");
            if (gemini_generates(it)) caps |= VL_CAP_GENERATE;
            break;
        case SH_QWEN_MODELS: {
            id = jstr(it, "model");
            created = date_of(it, "published_time");
            const JsonNode *off = json_obj_get(it, "inference_offline_info");
            if (off && off->type == JSON_ARRAY && vec_size(&off->as.arr) > 0)
                off = (const JsonNode *)vec_get(&off->as.arr, 0);
            ends = date_of(off, "offline_time");
            if (ends == 0 && has_value(off, "offline_time")) ends = 1;   /* set, whether or not it parses: gone */
            break;
        }
        case SH_MISTRAL_VOICES:
            id = jstr(it, "id");
            break;
        case SH_SILICON_VOICES:
            id = jstr(it, "uri");
            break;
        case SH_MINIMAX:
            id = jstr(it, "voice_id");
            break;
        case SH_AZURE: {
            id = jstr(it, "ShortName");
            locale = jstr(it, "Locale");
            const char *st = jstr(it, "Status");
            if (st && strcmp(st, "Deprecated") == 0) caps |= VL_CAP_DEPRECATED;
            break;
        }
        case SH_ELEVEN_VOICES:
            id = jstr(it, "voice_id");
            name = jstr(it, "name");
            break;
        case SH_GOOGLE:
            id = jstr(it, "name");
            locale = first_string_of(json_obj_get(it, "languageCodes"));
            break;
        case SH_GEMINI_VOICES:
            id = jstr(it, "id");
            locale = jstr(it, "languageCode");
            if (!locale) locale = jstr(it, "language_code");
            break;
        default:
            break;
        }
        if (!id) continue;
        if (voice_shape(sh) && strstr(id, " \xC2\xB7 ")) continue;       /* voice_list_value would cut it */
        if (!list_add(l, id, name, locale, created, ends, caps)) rejects++;
    }
}

/* A token that does not fit is dropped whole: no cursor ends the paging, a cut one would
 * ask for a page that does not exist. */
static void put_cursor(char *next, size_t cap, const char *s)
{
    if (!s) return;
    int n = snprintf(next, cap, "%s", s);
    if (n < 0 || (size_t)n >= cap) next[0] = '\0';
}

int voice_list_parse(const VoiceListAsk *a, int pass, const char *body, size_t len,
                     VoiceList *l, char *cursor, size_t cursor_cap)
{
    (void)pass;                                       /* every pass of a row reads the same shape */
    if (cursor && cursor_cap > 0) cursor[0] = '\0';
    if (!a || !body || !l || len == 0 || len > VL_MAX_REPLY) return 0;
    Shape sh = shape_of(a);
    if (sh == SH_NONE) return 0;
    char *copy = (char *)malloc(len + 1);
    if (!copy) return 0;
    memcpy(copy, body, len);
    copy[len] = '\0';
    JsonNode *root = json_parse(copy);
    secure_zero(copy, len + 1);
    free(copy);
    if (!root) return 0;

    /* find the lists and the next page's cursor before anything is appended */
    const JsonNode *lists[3] = {NULL, NULL, NULL};
    size_t nlists = 0;
    char next[600] = "";
    int ok = root->type == JSON_ARRAY || root->type == JSON_OBJECT;
    int array_ok = sh == SH_MODELS_DATA || sh == SH_MISTRAL_MODELS || sh == SH_ELEVEN_MODELS || sh == SH_AZURE;
    if (ok && root->type == JSON_ARRAY && !array_ok) ok = 0;
    if (ok) switch (sh) {
    case SH_MODELS_DATA:
    case SH_MISTRAL_MODELS:
        lists[nlists++] = root->type == JSON_ARRAY ? root : jarr(root, "data");
        break;
    case SH_ELEVEN_MODELS:
        lists[nlists++] = root->type == JSON_ARRAY ? root : jarr(root, "models");
        break;
    case SH_AZURE:
        lists[nlists++] = root->type == JSON_ARRAY ? root : NULL;
        break;
    case SH_GEMINI_MODELS:
        lists[nlists++] = jarr(root, "models");
        put_cursor(next, sizeof next, jstr(root, "nextPageToken"));
        break;
    case SH_QWEN_MODELS: {
        const JsonNode *o = json_obj_get(root, "output");
        lists[nlists++] = o && o->type == JSON_OBJECT ? jarr(o, "models") : NULL;
        if (o && o->type == JSON_OBJECT) {
            double total = json_obj_num(o, "total", 0), no = json_obj_num(o, "page_no", 1);
            double size = json_obj_num(o, "page_size", 0);
            if (no < 1) no = 1;
            if (size > 0 && no * size < total && no < 1e6) snprintf(next, sizeof next, "%.0f", no + 1);
        }
        break;
    }
    case SH_MISTRAL_VOICES:
        lists[0] = jarr(root, "data");
        if (!lists[0]) lists[0] = jarr(root, "items");
        nlists = 1;
        put_cursor(next, sizeof next, jstr(root, "next_page_token"));
        break;
    case SH_ELEVEN_VOICES:
        lists[nlists++] = jarr(root, "voices");
        if (jbool_is(root, "has_more", 1)) put_cursor(next, sizeof next, jstr(root, "next_page_token"));
        break;
    case SH_GOOGLE:
        lists[nlists++] = jarr(root, "voices");
        break;
    case SH_GEMINI_VOICES:
        lists[nlists++] = jarr(root, "voices");
        put_cursor(next, sizeof next, jstr(root, "nextPageToken"));
        if (next[0] == '\0') put_cursor(next, sizeof next, jstr(root, "next_page_token"));
        break;
    case SH_MINIMAX: {
        static const char *const keys[] = {"system_voice", "voice_cloning", "voice_generation"};
        int present = 0;
        for (size_t i = 0; i < 3; i++) {
            const JsonNode *m = json_obj_get(root, keys[i]);
            if (!m) continue;
            present++;
            if (m->type == JSON_NULL) continue;            /* null: an empty group */
            if (m->type != JSON_ARRAY) { ok = 0; break; }
            lists[nlists++] = m;
        }
        if (present == 0) ok = 0;                          /* none of the three keys: not a voice list */
        break;
    }
    case SH_SILICON_VOICES:
        {
            const JsonNode *rs = json_obj_get(root, "results");
            if (rs && rs->type == JSON_NULL) break;        /* null: no uploaded voices, an empty list */
            lists[nlists++] = rs && rs->type == JSON_ARRAY ? rs : NULL;
        }
        break;
    default:
        ok = 0;
        break;
    }
    for (size_t i = 0; ok && i < nlists; i++)
        if (!lists[i]) ok = 0;
    if (ok && cursor && cursor_cap > 0 && strlen(next) + 1 > cursor_cap) ok = 0;   /* the caller's buffer is too small to hold it: unreadable */
    if (ok) {
        for (size_t i = 0; i < nlists; i++) add_items(l, sh, lists[i]);
        if (cursor && cursor_cap > 0) snprintf(cursor, cursor_cap, "%s", next);
    }
    wipe_tree(root);
    json_free(root);
    return ok;
}

/* ---- filter and order ---- */

enum { ORD_API = 0, ORD_CREATED, ORD_VERSION, ORD_LOCALE };

typedef struct {
    size_t idx;
    int mode;
    int g;
    long long k;
    const char *s;
} SortRec;

static int sort_cmp(const void *x, const void *y)
{
    const SortRec *p = (const SortRec *)x, *q = (const SortRec *)y;
    int c = 0;
    switch (p->mode) {
    case ORD_CREATED:                                 /* group, then newest first */
        c = p->g != q->g ? (p->g < q->g ? -1 : 1) : p->k != q->k ? (p->k > q->k ? -1 : 1) : 0;
        break;
    case ORD_VERSION:                                 /* highest version, then stable before preview */
        c = p->k != q->k ? (p->k > q->k ? -1 : 1) : p->g != q->g ? (p->g < q->g ? -1 : 1) : 0;
        break;
    case ORD_LOCALE:                                  /* the page's language first, then by name */
        c = p->g != q->g ? (p->g < q->g ? -1 : 1) : ci_cmp(p->s, q->s);
        break;
    default:
        break;
    }
    if (c) return c;
    return p->idx < q->idx ? -1 : p->idx > q->idx;
}

static int contains(const char *s, const char *sub) { return strstr(s, sub) != NULL; }

static int expired(const VoiceListEntry *e, long long now) { return e->gone_at > 0 && e->gone_at <= now; }

/* "gemini-3.8-flash" -> 3008 (major * 1000 + minor); -1 when the id carries no version. */
static long long gemini_version(const char *id)
{
    const char *p = strchr(id, '-');
    if (!p || !isdigit((unsigned char)p[1])) return -1;
    long long major = 0, minor = 0;
    for (p++; isdigit((unsigned char)*p); p++)
        if (major < 100000) major = major * 10 + (*p - '0');
    if (*p == '.')
        for (p++; isdigit((unsigned char)*p); p++)
            if (minor < 1000) minor = minor * 10 + (*p - '0');
    if (minor > 999) minor = 999;
    return major * 1000 + minor;
}

/* 1 when the entry stays for this row; *mode is the row's order. */
static int keeps(const VoiceListAsk *a, VoiceListRow row, const VoiceListEntry *e, long long now,
                 const VoiceList *sub, int *mode)
{
    const char *p = a->provider, *id = e->id;
    *mode = ORD_API;
    switch (row) {
    case VL_ROW_TTS_MODEL:
        if (strcmp(p, "mistral") == 0) { *mode = ORD_CREATED; return (e->caps & VL_CAP_SPEECH) && !expired(e, now); }
        if (strcmp(p, "elevenlabs") == 0) return (e->caps & VL_CAP_SPEECH) != 0;
        if (strcmp(p, "gemini") == 0) { *mode = ORD_VERSION; return contains(id, "tts"); }
        if (strcmp(p, "qwen") == 0) { *mode = ORD_CREATED; return e->gone_at == 0; }
        if (strcmp(p, "openai") == 0) { *mode = ORD_CREATED; return contains(id, "tts") && !expired(e, now); }
        if (strcmp(p, "siliconflow") == 0) { *mode = ORD_CREATED; return !(sub && list_has(sub, id)); }
        return strcmp(p, "custom") == 0;
    case VL_ROW_STT_MODEL:
        if (strcmp(p, "openai") == 0) {
            *mode = ORD_CREATED;
            return (contains(id, "transcribe") || starts_with(id, "whisper")) && !contains(id, "live") &&
                   !contains(id, "realtime") && !expired(e, now);
        }
        if (strcmp(p, "groq") == 0) { *mode = ORD_CREATED; return contains(id, "whisper") && !(e->caps & VL_CAP_INACTIVE); }
        if (strcmp(p, "mistral") == 0) { *mode = ORD_CREATED; return (e->caps & VL_CAP_STT) && !expired(e, now); }
        if (strcmp(p, "gemini") == 0) {
            *mode = ORD_VERSION;
            return (e->caps & VL_CAP_GENERATE) && starts_with(id, "gemini-") && !contains(id, "tts") &&
                   !contains(id, "image") && !contains(id, "embedding");
        }
        return strcmp(p, "custom") == 0;
    case VL_ROW_STT_LIVE:
        if (strcmp(p, "openai") == 0) {
            *mode = ORD_CREATED;
            return contains(id, "transcribe") && (contains(id, "live") || contains(id, "realtime")) &&
                   !expired(e, now);
        }
        if (strcmp(p, "mistral") == 0) { *mode = ORD_CREATED; return (e->caps & VL_CAP_LIVE) && !expired(e, now); }
        return 0;
    case VL_ROW_TTS_VOICE:
        if (strcmp(p, "azure") == 0) { *mode = ORD_LOCALE; return !(e->caps & VL_CAP_DEPRECATED); }
        if (strcmp(p, "google") == 0) { *mode = ORD_LOCALE; return 1; }
        return 1;
    default:
        return 0;
    }
}

/* 0: the page's exact locale, 1: the same primary language ("en" of "en-GB"), 2: the rest. */
static int locale_group(const char *lang, const char *loc)
{
    if (lang[0] == '\0' || ci_cmp(lang, loc) == 0) return 0;
    size_t pl = strcspn(lang, "-_");
    if (pl > 0 && pl == strcspn(loc, "-_") && ci_ncmp(lang, loc, pl) == 0) return 1;
    return 2;
}

size_t voice_list_finish(const VoiceListAsk *a, VoiceListRow row, const VoiceList *in,
                         const VoiceList *sub, long long now, VoiceList *out)
{
    if (!out) return 0;
    voice_list_free(out);
    if (!a || !in || in->n == 0 || voice_list_can(row, a->provider) == VL_NONE) return 0;
    SortRec *rec = (SortRec *)calloc(in->n, sizeof *rec);
    if (!rec) return 0;
    size_t n = 0;
    int mode = ORD_API;
    int mistral = strcmp(a->provider, "mistral") == 0;
    for (size_t i = 0; i < in->n; i++) {
        const VoiceListEntry *e = &in->e[i];
        int m = ORD_API;
        if (!keeps(a, row, e, now, sub, &m)) continue;
        mode = m;
        SortRec *r = &rec[n++];
        r->idx = i;
        r->mode = m;
        r->s = e->id;
        if (m == ORD_CREATED) {
            r->g = mistral && e->gone_at > now ? 1 : 0;   /* Mistral: a deprecation still ahead goes last */
            r->k = e->created;
        } else if (m == ORD_VERSION) {
            r->k = gemini_version(e->id);
            r->g = contains(e->id, "preview") ? 1 : 0;
        } else if (m == ORD_LOCALE) {
            r->g = locale_group(a->lang, e->locale);
        }
    }
    if (mode != ORD_API && n > 1) qsort(rec, n, sizeof *rec, sort_cmp);
    for (size_t i = 0; i < n; i++) {
        if (!list_room(out)) break;
        out->e[out->n++] = in->e[rec[i].idx];
    }
    free(rec);
    return out->n;
}

/* ---- the combo's strings ---- */

/* The one "name, then id" form of the voice list; voice_list_value() undoes it. */
static void shown_with_name(const char *name, const char *id, char *out, size_t cap)
{
    (void)snprintf(out, cap, "%s \xC2\xB7 %s", name, id);
}

/* The built-in voices whose id says nothing: the names stated in the docs
 * (specs 2026-11-24 voice live conversation and 2026-12-05 TTS providers). */
void voice_list_seed_shown(const char *provider, const char *id, char *out, size_t cap)
{
    static const struct { const char *provider, *id, *name; } k[] = {
        { "mistral", "voice_1787", "Mary, English (UK)" },
        { "mistral", "voice_1786", "Sky, English (UK)" },
        { "mistral", "voice_590", "Harriet, English (UK)" },
        { "mistral", "gb_jane_neutral", "Jane, English (UK)" },
        { "elevenlabs", "6WwXjDDEMyNmFG95zycZ", "Eldrin, British" },
        { "elevenlabs", "WQP7cQUF5aAS6Axh5yaa", "Elara" },
        { "elevenlabs", "BFd5oBc2DDna33pSi4Gf", "Alicia" },
    };
    if (!out || !cap) return;
    for (size_t i = 0; provider && id && i < sizeof k / sizeof k[0]; i++)
        if (strcmp(k[i].provider, provider) == 0 && strcmp(k[i].id, id) == 0) {
            shown_with_name(k[i].name, id, out, cap);
            return;
        }
    (void)snprintf(out, cap, "%s", id ? id : "");
}

static int put_str(char *buf, size_t cap, size_t *pos, const char *s)
{
    size_t n = strlen(s);
    if (*pos + n + 1 > cap) return 0;
    memcpy(buf + *pos, s, n + 1);
    *pos += n + 1;
    return 1;
}

size_t voice_list_merge(const VoiceListAsk *a, VoiceListRow row, const VoiceList *l,
                        const char *const *seeds, char *buf, size_t cap)
{
    if (!buf || cap == 0) return 0;
    size_t pos = 0, count = 0;
    int fetched = l && l->n > 0;
    int silicon_voice = a && row == VL_ROW_TTS_VOICE && strcmp(a->provider, "siliconflow") == 0;
    int eleven_voice = a && row == VL_ROW_TTS_VOICE && strcmp(a->provider, "elevenlabs") == 0;
    if ((!fetched || silicon_voice) && seeds)
        for (const char *const *s = seeds; *s; s++) {
            char shown[CFG_STR_MAX + 80];
            if (a && row == VL_ROW_TTS_VOICE)
                voice_list_seed_shown(a->provider, *s, shown, sizeof shown);
            else
                snprintf(shown, sizeof shown, "%s", *s);
            if (put_str(buf, cap, &pos, shown)) count++;
        }
    if (!fetched) return count;
    for (size_t i = 0; i < l->n; i++) {
        const VoiceListEntry *e = &l->e[i];
        if (silicon_voice && seeds && str_in(e->id, seeds)) continue;
        char shown[CFG_STR_MAX + 80];
        if (eleven_voice && e->name[0])
            shown_with_name(e->name, e->id, shown, sizeof shown);
        else if (a && row == VL_ROW_TTS_VOICE)
            voice_list_seed_shown(a->provider, e->id, shown, sizeof shown);
        else
            snprintf(shown, sizeof shown, "%s", e->id);
        if (put_str(buf, cap, &pos, shown)) count++;
    }
    return count;
}

int voice_list_value(const char *shown, char *out, size_t cap)
{
    static const char sep[] = " \xC2\xB7 ";
    if (!shown || !out || cap == 0) return 0;
    const char *tail = shown, *hit = shown;
    while ((hit = strstr(hit, sep)) != NULL) {
        hit += sizeof sep - 1;
        tail = hit;
    }
    size_t n = strlen(tail);
    if (n + 1 > cap) return 0;
    memcpy(out, tail, n + 1);
    return 1;
}

/* ---- the outcome of one reply ---- */

/* The provider's message: error.message, message, detail.message, detail (a string) or
 * base_resp.status_msg, first found and not empty. 1 when there is one. */
static int scan_message(const char *body, size_t len, int minimax_only, char *out, size_t cap)
{
    static const char *const p_err[] = {"error", "message", NULL};
    static const char *const p_msg[] = {"message", NULL};
    static const char *const p_dmsg[] = {"detail", "message", NULL};
    static const char *const p_det[] = {"detail", NULL};
    static const char *const p_base[] = {"base_resp", "status_msg", NULL};
    static const char *const *const generic[] = {p_err, p_msg, p_dmsg, p_det, p_base};
    static const char *const *const only_base[] = {p_base};
    const char *const *const *paths = minimax_only ? only_base : generic;
    size_t np = minimax_only ? 1 : sizeof generic / sizeof generic[0];
    out[0] = '\0';
    if (!body || len == 0) return 0;
    for (size_t i = 0; i < np; i++) {
        char *s = NULL;
        size_t sl = 0;
        if (!json_scan_path_string(body, len, paths[i], 65536, &s, &sl)) continue;
        char tmp[121];
        clean_copy(s, sl, tmp, 120);
        secure_zero(s, sl + 1);
        free(s);
        if (tmp[0] == '\0') continue;
        snprintf(out, cap, "%s", tmp);
        return 1;
    }
    return 0;
}

void voice_list_classify(const char *provider, int rc, int status, const char *error,
                         const char *body, size_t len, int cancelled, VoiceListResult *r)
{
    if (!r) return;
    memset(r, 0, sizeof *r);
    r->code = -1;
    r->status = status > 0 ? status : 0;
    if (cancelled) { r->o = VLR_CANCELLED; return; }
    int minimax = provider && strcmp(provider, "minimax") == 0;
    if (status <= 0) {
        r->o = VLR_NET;
        if (error) clean_copy(error, strlen(error), r->detail, sizeof r->detail - 1);
        return;
    }
    if (status >= 300 && status < 400) { r->o = VLR_NOLIST; return; }
    if (status == 401 || status == 403) {
        r->o = VLR_KEY;
        (void)scan_message(body, len, 0, r->detail, sizeof r->detail);
        return;
    }
    if (status == 404 || status == 405) { r->o = VLR_NOLIST; return; }
    if (status == 429 || status >= 500) { r->o = VLR_BUSY; return; }
    if (status >= 400) {
        static const char *const p_code[] = {"code", NULL};
        char idx[8][4];
        char *c = NULL;
        size_t cl = 0;
        int bad_key = 0;
        if (body && len && json_scan_path_string(body, len, p_code, 128, &c, &cl)) {
            bad_key = strcmp(c, "InvalidApiKey") == 0;
            secure_zero(c, cl + 1);
            free(c);
        }
        for (int i = 0; i < 8 && !bad_key && body && len; i++) {   /* Google: 400, ErrorInfo reason API_KEY_INVALID in any details entry */
            snprintf(idx[i], sizeof idx[i], "[%d]", i);
            const char *p_reason[] = {"error", "details", idx[i], "reason", NULL};
            c = NULL;
            if (json_scan_path_string(body, len, p_reason, 128, &c, &cl)) {
                bad_key = strcmp(c, "API_KEY_INVALID") == 0;
                secure_zero(c, cl + 1);
                free(c);
            }
        }
        r->o = bad_key ? VLR_KEY : VLR_REFUSED;
        (void)scan_message(body, len, 0, r->detail, sizeof r->detail);
        return;
    }
    if (status < 200 || rc != 0) { r->o = VLR_BAD; return; }
    r->o = VLR_OK;
    if (minimax && body && len) {
        static const char *const p_sc[] = {"base_resp", "status_code", NULL};
        long code = 0;
        if (json_scan_path_number(body, len, p_sc, &code) && code != 0) {
            if (code < 0 || code > 99999) code = 99999;
            r->code = code;
            VoiceAisCodeClass k = voice_ais_minimax_class(code);
            r->o = k == VAIS_CODE_KEY ? VLR_KEY : k == VAIS_CODE_BUSY ? VLR_BUSY : VLR_REFUSED;
            (void)scan_message(body, len, 1, r->detail, sizeof r->detail);
        }
    }
}

/* ---- the block's line ---- */

static void cat(char *t, size_t cap, const char *s)
{
    size_t n = strlen(t);
    if (n + 1 < cap) snprintf(t + n, cap - n, "%s", s);
}

/* "HTTP 401" or, for a provider's own code, "code 1004". */
static const char *cause(const VoiceListResult *r, char *buf, size_t cap)
{
    if (r->code >= 0) snprintf(buf, cap, "code %ld", r->code);
    else snprintf(buf, cap, "HTTP %d", r->status);
    return buf;
}

/* ": message." (no second full stop) or "." */
static void message_end(char *t, size_t cap, const char *msg)
{
    if (msg[0] == '\0') { cat(t, cap, "."); return; }
    cat(t, cap, ": ");
    cat(t, cap, msg);
    if (msg[strlen(msg) - 1] != '.') cat(t, cap, ".");
}

static const char *plural(unsigned long n) { return n == 1 ? "" : "s"; }

void voice_list_status(const VoiceListAsk *a, const VoiceListResult res[VL_ROW_COUNT],
                       char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!a || !res) return;
    int speech = a->row == VL_ROW_TTS_MODEL || a->row == VL_ROW_TTS_VOICE;
    const VoiceListRow rows[2] = {speech ? VL_ROW_TTS_MODEL : VL_ROW_STT_MODEL,
                                  speech ? VL_ROW_TTS_VOICE : VL_ROW_STT_LIVE};
    char t[1024] = "", tmp[160];
    int any = 0, ok_rows = 0, ok_count = 0;
    for (int i = 0; i < 2; i++) {
        VoiceListOutcome o = res[rows[i]].o;
        if (o != VLR_NA && o != VLR_CANCELLED) any = 1;
        if (o == VLR_OK) {
            ok_rows++;
            if (res[rows[i]].count > 0) ok_count++;
        }
    }
    if (!any) return;
    for (int i = 0; i < 2; i++) {                                   /* the first key refusal wins */
        const VoiceListResult *r = &res[rows[i]];
        if (r->o != VLR_KEY) continue;
        cat(t, sizeof t, "Key refused (");
        cat(t, sizeof t, cause(r, tmp, sizeof tmp));
        cat(t, sizeof t, ")");
        message_end(t, sizeof t, r->detail);
        snprintf(out, cap, "%s", t);
        return;
    }
    if (ok_rows > 0) {                                              /* the key works */
        if (ok_count == 0) {
            cat(t, sizeof t, "Key works, but the provider listed none that fit; the suggestions stay.");
        } else {
            cat(t, sizeof t, "Key works: ");
            int first = 1;
            for (int i = 0; i < 2; i++) {
                const VoiceListResult *r = &res[rows[i]];
                if (r->o != VLR_OK) continue;
                unsigned long n = (unsigned long)r->count;
                if (rows[i] == VL_ROW_TTS_MODEL) snprintf(tmp, sizeof tmp, "%lu model%s", n, plural(n));
                else if (rows[i] == VL_ROW_TTS_VOICE) snprintf(tmp, sizeof tmp, "%lu voice%s", n, plural(n));
                else if (rows[i] == VL_ROW_STT_MODEL)
                    snprintf(tmp, sizeof tmp, "%lu voice model%s", n, plural(n));
                else snprintf(tmp, sizeof tmp, "%lu live", n);
                if (!first) cat(t, sizeof t, ", ");
                cat(t, sizeof t, tmp);
                first = 0;
            }
            cat(t, sizeof t, ".");
        }
        for (int i = 0; i < 2; i++) {
            const VoiceListResult *r = &res[rows[i]];
            if (r->o == VLR_OK || r->o == VLR_NA || r->o == VLR_CANCELLED) continue;
            cat(t, sizeof t, " The ");
            cat(t, sizeof t, rows[i] == VL_ROW_TTS_VOICE ? "voice" : rows[i] == VL_ROW_STT_LIVE ? "live model" : "model");
            if (r->o == VLR_BAD) {                                 /* it came, it did not read */
                cat(t, sizeof t, " list could not be read.");
                continue;
            }
            cat(t, sizeof t, " list could not be fetched");
            if (r->status > 0) {
                snprintf(tmp, sizeof tmp, " (HTTP %d)", r->status);
                cat(t, sizeof t, tmp);
            }
            cat(t, sizeof t, ".");
        }
        snprintf(out, cap, "%s", t);
        return;
    }
    for (int i = 0; i < 2; i++) {                                   /* the first row's failure */
        const VoiceListResult *r = &res[rows[i]];
        if (r->o == VLR_NA || r->o == VLR_CANCELLED) continue;
        switch (r->o) {
        case VLR_REFUSED:
            cat(t, sizeof t, "List request refused (");
            cat(t, sizeof t, cause(r, tmp, sizeof tmp));
            cat(t, sizeof t, ")");
            message_end(t, sizeof t, r->detail);
            cat(t, sizeof t, " The key could not be checked.");
            break;
        case VLR_NOLIST:
            snprintf(tmp, sizeof tmp, "No list at this server address (HTTP %d); the key could not be checked.", r->status);
            cat(t, sizeof t, tmp);
            if (speech) cat(t, sizeof t, " Play checks it.");
            break;
        case VLR_BUSY:
            cat(t, sizeof t, "The provider is busy (");
            cat(t, sizeof t, cause(r, tmp, sizeof tmp));
            cat(t, sizeof t, "); press Check again.");
            break;
        case VLR_BADKEY:                                           /* nothing was sent */
            cat(t, sizeof t, "That key has a character a header cannot hold; check it.");
            break;
        case VLR_NET:
            cat(t, sizeof t, "Could not reach ");
            cat(t, sizeof t, a->host);
            message_end(t, sizeof t, r->detail);
            break;
        default:
            cat(t, sizeof t, "The provider's list could not be read; the suggestions stay.");
            break;
        }
        break;
    }
    snprintf(out, cap, "%s", t);
}

