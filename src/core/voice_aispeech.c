/* src/core/voice_aispeech.c -- see voice_aispeech.h. No logging, no I/O: the spoken
 * text, the bodies, the audio and the keys are user content. */
#include "voice_aispeech.h"
#include "voice_stt.h"
#include "voice_ais_shapes.h"
#include "base64.h"
#include "json_scan.h"
#include "json_validate.h"
#include "secure_zero.h"
#include "sse_line.h"
#include "../config/json_parser.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPEECH_SUFFIX "/audio/speech"

static const char *const k_mistral_models[] = {"voxtral-mini-tts-3-0", NULL};
static const char *const k_mistral_voices[] = {
    "voice_1787", "voice_1786", "voice_590", "gb_jane_neutral", NULL};
static const char *const k_custom_models[] = {"kokoro", NULL};
static const char *const k_custom_voices[] = {"bf_emma", "af_heart", NULL};

static const char *const k_openai_models[] = {"gpt-4o-mini-tts", NULL};
static const char *const k_openai_voices[] = {"marin", "cedar", "coral", "alloy", NULL};
static const char *const k_silicon_models[] = {
    "FunAudioLLM/CosyVoice2-0.5B", "fishaudio/fish-speech-1.5", "IndexTeam/IndexTTS-2", NULL};
static const char *const k_silicon_voices[] = {"anna", "claire", "alex", "david", NULL};

static const char *const k_azure_voices[] = {
    "en-GB-SoniaNeural", "en-GB-RyanNeural", "en-GB-Ada:DragonHDLatestNeural",
    "en-US-AvaMultilingualNeural", "zh-CN-XiaoxiaoNeural", "zh-CN-YunxiNeural", NULL};

static const char *const k_eleven_models[] = {
    "eleven_flash_v2_5", "eleven_v4", "eleven_multilingual_v2", NULL};
static const char *const k_eleven_voices[] = {
    "6WwXjDDEMyNmFG95zycZ", "WQP7cQUF5aAS6Axh5yaa", "BFd5oBc2DDna33pSi4Gf", NULL};

static const char *const k_google_voices[] = {
    "en-GB-Chirp3-HD-Kore", "en-GB-Neural2-A", "en-GB-Wavenet-A", "en-GB-Standard-A",
    "cmn-CN-Chirp3-HD-Kore", "cmn-CN-Wavenet-A", NULL};

static const char *const k_gemini_models[] = {
    "gemini-3.8-flash-tts", "gemini-3.8-flash-lite-tts", NULL};
static const char *const k_gemini_voices[] = {"Kore", "Aoede", "Charon", "Puck", NULL};

static const char *const k_minimax_models[] = {"speech-2.8-turbo", "speech-2.8-hd", "speech-2.6-turbo", NULL};
static const char *const k_minimax_voices[] = {
    "English_Graceful_Lady", "English_Insightful_Speaker", "Chinese (Mandarin)_Lyrical_Voice",
    "Chinese (Mandarin)_HK_Flight_Attendant", NULL};

static const char *const k_qwen_models[] = {"qwen3-tts-flash", NULL};
static const char *const k_qwen_voices[] = {"Cherry", "Serena", "Ethan", "Ryan", NULL};

static const VoiceAisProvider k_providers[] = {
    {"mistral", "Mistral", "https://api.mistral.ai/v1", SPEECH_SUFFIX, k_mistral_models,
     k_mistral_voices, VAIS_SHAPE_MISTRAL, VAIS_AUTH_BEARER, 1, 1, 0, 0, 0},
    {"qwen", "Alibaba Qwen (international)", "https://dashscope-intl.aliyuncs.com/api/v1",
     "/services/aigc/multimodal-generation/generation", k_qwen_models, k_qwen_voices,
     VAIS_SHAPE_QWEN, VAIS_AUTH_BEARER, 1, 1, 0, 0, 600},
    {"azure", "Azure AI Speech", "https://eastus.tts.speech.microsoft.com",
     "/cognitiveservices/v1", NULL, k_azure_voices, VAIS_SHAPE_AZURE, VAIS_AUTH_AZURE, 1, 0, 0, 0, 0},
    {"elevenlabs", "ElevenLabs", "https://api.elevenlabs.io/v1",
     "/text-to-speech/{voice}/stream?output_format=pcm_24000", k_eleven_models, k_eleven_voices,
     VAIS_SHAPE_ELEVEN, VAIS_AUTH_XI, 1, 1, 0, 0, 0},
    {"google", "Google Cloud TTS", "https://texttospeech.googleapis.com/v1", "/text:synthesize",
     NULL, k_google_voices, VAIS_SHAPE_GOOGLE, VAIS_AUTH_GOOG, 1, 0, 0, 0, 0},
    {"gemini", "Google Gemini", "https://generativelanguage.googleapis.com/v1beta", "/interactions",
     k_gemini_models, k_gemini_voices, VAIS_SHAPE_GEMINI, VAIS_AUTH_GOOG, 1, 1, 1, 0, 0},
    {"minimax", "MiniMax (international)", "https://api.minimax.io/v1", "/t2a_v2", k_minimax_models,
     k_minimax_voices, VAIS_SHAPE_MINIMAX, VAIS_AUTH_BEARER, 1, 1, 0, 0, 0},
    {"openai", "OpenAI", "https://api.openai.com/v1", SPEECH_SUFFIX, k_openai_models,
     k_openai_voices, VAIS_SHAPE_OPENAI, VAIS_AUTH_BEARER, 1, 1, 1, VAIS_F_STYLE_GPT_ONLY, 0},
    {"siliconflow", "SiliconFlow", "https://api.siliconflow.com/v1", SPEECH_SUFFIX,
     k_silicon_models, k_silicon_voices, VAIS_SHAPE_OPENAI, VAIS_AUTH_BEARER, 1, 1, 0,
     VAIS_F_RATE_24K | VAIS_F_MODEL_VOICE, 0},
    {"custom", "Custom", "", SPEECH_SUFFIX, k_custom_models, k_custom_voices, VAIS_SHAPE_OPENAI,
     VAIS_AUTH_BEARER, 0, 1, 1, 0, 0},
};

const VoiceAisProvider *voice_ais_providers(size_t *n)
{
    if (n) *n = sizeof k_providers / sizeof k_providers[0];
    return k_providers;
}

const VoiceAisProvider *voice_ais_provider_find(const char *id)
{
    if (!id) return NULL;
    for (size_t i = 0; i < sizeof k_providers / sizeof k_providers[0]; i++)
        if (strcmp(k_providers[i].id, id) == 0) return &k_providers[i];
    return NULL;
}

static void put_err(char *err, size_t cap, const char *msg)
{
    if (err && cap) snprintf(err, cap, "%s", msg);
}

static int blank(const char *s)
{
    for (; *s; s++)
        if (*s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') return 0;
    return 1;
}

/* host[:port] of an http(s) URL whose authority passed base_unreadable(). */
static void url_host(const char *url, char *out, size_t cap)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t n = strcspn(p, "/?#");
    if (n + 1 > cap) n = cap ? cap - 1 : 0;
    if (cap) {
        memcpy(out, p, n);
        if (n > 0 && out[n - 1] == ':') n--;       /* an empty port names the host alone */
        out[n] = '\0';
    }
}

/* 1 when the normalised base cannot be sent as it reads. The privacy line's reader and the
 * request's URL parser (parse_url in ai_http_win.c, which ends the host only at ":" or "/" and
 * reads the port with atoi) must see the same host, so refused are: a "?" or "#" anywhere (a
 * query or fragment would also swallow the "/audio/speech" appended after it), a space, a
 * control character, a byte of 0x80 or more or a backslash anywhere, and in the authority (up
 * to the first "/") an "@" (userinfo), a "[" (IPv6 literal), an empty host and a port that is
 * not 1 to 65535 (an empty port, "h:", is the default port and passes). A trailing dot on the host is a valid name and is kept as typed. */
static int base_unreadable(const char *url)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    for (const char *c = url; *c; c++) {
        unsigned char u = (unsigned char)*c;
        if (u <= 0x20 || u >= 0x7F || u == '?' || u == '#' || u == '\\') return 1;
    }
    size_t n = strcspn(p, "/");
    size_t host = n;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '@' || p[i] == '[') return 1;
        if (p[i] == ':' && host == n) host = i;
    }
    if (host == 0) return 1;
    if (host < n) {
        unsigned long port = 0;
        if (n > host + 6) return 1;      /* an empty port is the default, as parse_url reads it */
        for (size_t i = host + 1; i < n; i++) {
            if (p[i] < '0' || p[i] > '9') return 1;
            port = port * 10 + (unsigned long)(p[i] - '0');
        }
        if (n > host + 1 && (port == 0 || port > 65535)) return 1;   /* a port was given */
    }
    return 0;
}

static int prefix_ieq(const char *a, const char *lit, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != lit[i]) return 0;
    return 1;
}

static int ends_with_n(const char *s, size_t n, const char *suf)
{
    size_t m = strlen(suf);
    return m > 0 && n >= m && memcmp(s + n - m, suf, m) == 0;
}

int voice_ais_base_normalise(const char *in, const char *suffix, int canon, char *out, size_t cap)
{
    char buf[1024];
    if (!in || !out || cap == 0) return 0;
    out[0] = '\0';
    while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
    size_t n = strlen(in);
    while (n > 0 && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\r' || in[n - 1] == '\n')) n--;
    if (n == 0 || n >= sizeof buf) return 0;
    memcpy(buf, in, n);
    buf[n] = '\0';
    size_t scheme = 0;
    if (n >= 8 && prefix_ieq(buf, "https://", 8)) scheme = 8;
    else if (n >= 7 && prefix_ieq(buf, "http://", 7)) scheme = 7;
    else return 0;
    size_t auth_end = scheme + strcspn(buf + scheme, "/");
    for (size_t i = 0; i < auth_end; i++) buf[i] = (char)tolower((unsigned char)buf[i]);
    /* the endpoint tail: trailing '/', then the known speech and transcription suffixes, then
     * the provider's own */
    int templ = suffix && (strchr(suffix, '{') || strchr(suffix, '?'));
    /* a template is searched for with its trailing '/', so that is stripped after the cut */
    if (!templ)
        while (n > auth_end && buf[n - 1] == '/') buf[--n] = '\0';
    if (templ) {
        char fixed[128];
        size_t f = strcspn(suffix, "{?");
        if (f > 0 && f < sizeof fixed) {
            memcpy(fixed, suffix, f);
            fixed[f] = '\0';
            char *hit = strstr(buf + auth_end, fixed);
            /* what follows the fixed part must be empty or "<id>" + the template's own next
             * segment ("/stream"): a proxy path that only holds "/text-to-speech/" is a base */
            if (hit) {
                const char *close = strchr(suffix, '}');
                char mid[32];
                size_t ml = 0;
                if (close) {
                    const char *m = close + 1;
                    ml = strcspn(m, "?");
                    if (ml >= sizeof mid) ml = 0;
                    memcpy(mid, m, ml);
                }
                mid[ml] = '\0';
                const char *rest = hit + f;
                if (*rest && (ml == 0 || !strstr(rest, mid))) hit = NULL;
            }
            if (hit) {
                n = (size_t)(hit - buf);
                buf[n] = '\0';
            } else if (f > 1 && fixed[f - 1] == '/' &&
                       n - auth_end >= f - 1 && memcmp(buf + n - (f - 1), fixed, f - 1) == 0) {
                n -= f - 1;                  /* "…/text-to-speech" with no slash */
                buf[n] = '\0';
            }
        }
    } else {
        static const char *const known[] = {"/audio/transcriptions", "/audio/speech"};
        int cut = 0;
        for (size_t i = 0; i < 2 && !cut; i++)
            if (n - auth_end >= strlen(known[i]) && ends_with_n(buf, n, known[i])) {
                n -= strlen(known[i]);
                cut = 1;
            }
        if (!cut && suffix && ends_with_n(buf, n, suffix) && n - strlen(suffix) >= auth_end)
            n -= strlen(suffix);
        buf[n] = '\0';
    }
    while (n > auth_end && buf[n - 1] == '/') buf[--n] = '\0';
    auth_end = scheme + strcspn(buf + scheme, "/");
    if (auth_end == scheme || buf[scheme] == ':') return 0;      /* no host */
    if (canon) {
        char tail[1024];
        size_t tl = strlen(buf + auth_end);
        memcpy(tail, buf + auth_end, tl + 1);
        char *colon = memchr(buf + scheme, ':', auth_end - scheme);
        if (colon && colon == buf + auth_end - 1) { buf[--auth_end] = '\0'; colon = NULL; }
        if (!colon) {
            const char *port = scheme == 8 ? ":443" : ":80";
            size_t pl = strlen(port);
            if (auth_end + pl + tl + 1 > sizeof buf) return 0;
            memcpy(buf + auth_end, port, pl);
            memcpy(buf + auth_end + pl, tail, tl + 1);
        }
    }
    size_t len = strlen(buf);
    if (len + 1 > cap) return 0;
    memcpy(out, buf, len + 1);
    return 1;
}

int voice_ais_same_origin(const char *url_a, const char *url_b)
{
    char a[1024], b[1024];
    if (!voice_ais_base_normalise(url_a, NULL, 1, a, sizeof a) ||
        !voice_ais_base_normalise(url_b, NULL, 1, b, sizeof b)) return 0;
    size_t sa = a[4] == 's' ? 8 : 7, sb = b[4] == 's' ? 8 : 7;
    size_t la = sa + strcspn(a + sa, "/"), lb = sb + strcspn(b + sb, "/");
    return la == lb && memcmp(a, b, la) == 0;
}

int voice_ais_set_provider(Settings *s, const char *id)
{
    if (!s || !id || !voice_ais_provider_find(id)) return 0;
    if (strcmp(s->voice_tts_provider, id) == 0) return 0;
    snprintf(s->voice_tts_provider, sizeof s->voice_tts_provider, "%s", id);
    s->voice_tts_base[0] = '\0';
    s->voice_ai_voice[0] = '\0';
    s->voice_ai_tts_model[0] = '\0';
    return 1;
}

/* The base a built-in provider sends to: the typed one, else its default. */
static const char *builtin_base(const Settings *s, const VoiceAisProvider *p)
{
    return blank(s->voice_tts_base) ? p->base : s->voice_tts_base;
}

void voice_ais_save_normalise(Settings *s)
{
    if (!s) return;
    const VoiceAisProvider *p = voice_ais_provider_find(s->voice_tts_provider);
    if (!p || strcmp(p->id, "custom") == 0) return;
    char a[CFG_STR_MAX], b[CFG_STR_MAX];
    if (blank(s->voice_tts_base)) {
        s->voice_tts_base[0] = '\0';
    } else if (voice_ais_base_normalise(s->voice_tts_base, p->suffix, 1, a, sizeof a) &&
               voice_ais_base_normalise(p->base, p->suffix, 1, b, sizeof b) && strcmp(a, b) == 0) {
        s->voice_tts_base[0] = '\0';
    } else if (voice_ais_base_normalise(s->voice_tts_base, p->suffix, 0, a, sizeof a)) {
        snprintf(s->voice_tts_base, sizeof s->voice_tts_base, "%s", a);
    }
    if (p->voices && p->voices[0] && strcmp(s->voice_ai_voice, p->voices[0]) == 0)
        s->voice_ai_voice[0] = '\0';
    if (p->models && p->models[0] && strcmp(s->voice_ai_tts_model, p->models[0]) == 0)
        s->voice_ai_tts_model[0] = '\0';
}

void voice_ais_binding(const Settings *s, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!s) return;
    const VoiceAisProvider *p = voice_ais_provider_find(s->voice_tts_provider);
    if (!p) return;
    char base[CFG_STR_MAX];
    int n;
    if (strcmp(p->id, "custom") == 0) {
        if (!voice_base_url_normalise(s->voice_tts_url, base, sizeof base)) return;
        n = snprintf(out, cap, "custom %s", base);
    } else {
        char dflt[CFG_STR_MAX];
        if (!voice_ais_base_normalise(builtin_base(s, p), p->suffix, 1, base, sizeof base) ||
            !voice_ais_base_normalise(p->base, p->suffix, 1, dflt, sizeof dflt)) return;
        n = strcmp(base, dflt) == 0 ? snprintf(out, cap, "%s", p->id)
                                    : snprintf(out, cap, "%s %s", p->id, base);
    }
    if (n < 0 || (size_t)n >= cap) out[0] = '\0';   /* never a cut binding */
}

int voice_ais_key_shared(const Settings *s)
{
    if (!s) return VAIS_KEY_OWN;
    const VoiceAisProvider *p = voice_ais_provider_find(s->voice_tts_provider);
    if (!p) return VAIS_KEY_OWN;
    SttTarget st;
    if (!voice_stt_resolve(s, &st, NULL, 0)) return VAIS_KEY_OWN;
    if (strcmp(st.provider, p->id) != 0) return VAIS_KEY_OWN;
    if (strcmp(p->id, "custom") == 0) {
        char a[512], b[512];
        if (!voice_base_url_normalise(s->voice_tts_url, a, sizeof a)) return VAIS_KEY_OWN;
        if (!voice_base_url_normalise(st.url, b, sizeof b)) return VAIS_KEY_OWN;
        if (strcmp(a, b) != 0) return VAIS_KEY_OWN;
    } else if (!voice_ais_same_origin(builtin_base(s, p), st.url)) {
        return VAIS_KEY_OWN;      /* the same provider at another host: its key does not go there */
    }
    if (st.key_from_chat) return VAIS_KEY_CHAT;
    /* No key to share: one of the reader's own, bound to this address, still reads. */
    char b[CFG_STR_MAX];
    voice_ais_binding(s, b, sizeof b);
    if (!voice_stt_key(s, &st)[0] && s->tts_api_key[0] && b[0] && strcmp(b, s->tts_api_key_for) == 0)
        return VAIS_KEY_OWN;
    return VAIS_KEY_STT;
}

const char *voice_ais_key(const Settings *s, const VoiceAisTarget *t)
{
    if (!s || !t) return "";
    switch (t->key_from) {
    case VAIS_KEY_CHAT: return s->ai_api_key;
    case VAIS_KEY_STT: {
        SttTarget st;
        return voice_stt_resolve(s, &st, NULL, 0) ? voice_stt_key(s, &st) : "";
    }
    default: break;
    }
    char b[CFG_STR_MAX];
    voice_ais_binding(s, b, sizeof b);
    if (b[0] == '\0' || strcmp(b, s->tts_api_key_for) != 0) return "";
    return s->tts_api_key;
}

int voice_ais_key_still_bound(const char *typed_for, const char *now)
{
    return typed_for && now && strcmp(typed_for, now) == 0;
}

/* 1 to 63 of [A-Za-z0-9_-]: an ElevenLabs voice ID goes into the URL path. */
static int eleven_voice_ok(const char *v)
{
    size_t n = strlen(v);
    if (n < 1 || n > 63) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = v[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) return 0;
    }
    return 1;
}

/* 1 when the key binding does not fit: no own key could ever match it. That matters only when
 * an own key is the one in use and one is typed; a keyless server, or one that shares the
 * speech-to-text or chat key, never reads the binding. */
static int binding_too_long(const Settings *s)
{
    char bind[CFG_STR_MAX];
    voice_ais_binding(s, bind, sizeof bind);
    return bind[0] == '\0' && voice_ais_key_shared(s) == VAIS_KEY_OWN && s->tts_api_key[0];
}

int voice_ais_resolve(const Settings *s, VoiceAisTarget *t, char *err, size_t cap)
{
    if (!s || !t) return 0;
    memset(t, 0, sizeof *t);
    const VoiceAisProvider *p = voice_ais_provider_find(s->voice_tts_provider);
    if (!p) { put_err(err, cap, "The read-aloud provider is not known"); return 0; }
    snprintf(t->provider, sizeof t->provider, "%s", p->id);
    t->shape = p->shape;
    int custom = strcmp(p->id, "custom") == 0;
    if (custom) {
        char base[512];
        if (blank(s->voice_tts_url)) { put_err(err, cap, "Enter the reading server address"); return 0; }
        if (!voice_base_url_normalise(s->voice_tts_url, base, sizeof base) ||
            base_unreadable(base) ||
            snprintf(t->url, sizeof t->url, "%s" SPEECH_SUFFIX, base) >= (int)sizeof t->url) {
            put_err(err, cap, "The reading server address is not valid");
            return 0;
        }
        url_host(base, t->host, sizeof t->host);
        if (binding_too_long(s)) {
            put_err(err, cap, "The reading server address is too long");
            return 0;
        }
        if (s->voice_ai_tts_model[0] == '\0') {
            put_err(err, cap, "Enter the reading model your server uses");
            return 0;
        }
        if (s->voice_ai_voice[0] == '\0') {
            put_err(err, cap, "Enter the voice your server uses");
            return 0;
        }
        snprintf(t->model, sizeof t->model, "%s", s->voice_ai_tts_model);
        snprintf(t->voice, sizeof t->voice, "%s", s->voice_ai_voice);
        if (!blank(s->voice_ai_style)) {
            snprintf(t->style, sizeof t->style, "%s", s->voice_ai_style);
            t->send_instructions = 1;
        }
    } else {
        char base[512];
        if (!voice_ais_base_normalise(builtin_base(s, p), p->suffix, 0, base, sizeof base) ||
            base_unreadable(base) ||
            strlen(base) + strlen(p->suffix) >= sizeof t->url) {
            put_err(err, cap, "The reading server address is not valid");
            return 0;
        }
        url_host(base, t->host, sizeof t->host);
        if (binding_too_long(s)) {
            put_err(err, cap, "The reading server address is too long");
            return 0;
        }
        /* a provider without a model row (Azure) has no model, whatever the setting holds */
        snprintf(t->model, sizeof t->model, "%s",
                 !p->has_model ? ""
                               : s->voice_ai_tts_model[0] ? s->voice_ai_tts_model
                                                          : (p->models ? p->models[0] : ""));
        snprintf(t->voice, sizeof t->voice, "%s",
                 s->voice_ai_voice[0] ? s->voice_ai_voice : p->voices[0]);
        if (strstr(p->suffix, "{voice}") && !eleven_voice_ok(t->voice)) {   /* the voice is in the path */
            put_err(err, cap, "Enter an ElevenLabs voice ID");
            return 0;
        }
        {   /* "{voice}" in the suffix is the voice; the voice was checked for the path */
            const char *ph = strstr(p->suffix, "{voice}");
            if (ph) {
                size_t head = (size_t)(ph - p->suffix);
                if (snprintf(t->url, sizeof t->url, "%s%.*s%s%s", base, (int)head, p->suffix,
                             t->voice, ph + 7) >= (int)sizeof t->url) {
                    put_err(err, cap, "The reading server address is not valid");
                    return 0;
                }
            } else {
                snprintf(t->url, sizeof t->url, "%s%s", base, p->suffix);
            }
        }
        if (p->shape == VAIS_SHAPE_AZURE &&
            !voice_ais_voice_locale(t->voice, t->lang, sizeof t->lang))
            snprintf(t->lang, sizeof t->lang, "en-US");     /* spec 6.4 */
        if (p->shape == VAIS_SHAPE_GOOGLE &&
            !voice_ais_voice_locale(t->voice, t->lang, sizeof t->lang)) {
            put_err(err, cap, "Enter a Google voice name such as en-GB-Neural2-A");
            return 0;
        }
        /* OpenAI documents instructions for its gpt- models only; any other model drops the
         * style silently (spec 6.1). */
        if (p->style && !blank(s->voice_ai_style) &&
            (!(p->flags & VAIS_F_STYLE_GPT_ONLY) || strncmp(t->model, "gpt-", 4) == 0)) {
            snprintf(t->style, sizeof t->style, "%s", s->voice_ai_style);
            t->send_instructions = 1;
        }
    }
    t->auth = p->auth;
    t->flags = p->flags;
    t->max_chunk = p->max_chunk;
    t->key_from = (VoiceAisKey)voice_ais_key_shared(s);
    if (p->needs_key && voice_ais_key(s, t)[0] == '\0') {
        /* A shared key is the speech-to-text one; the speech key row is hidden then (R13). */
        if (t->key_from == VAIS_KEY_STT) voice_stt_no_key_msg(s, err, cap);
        else put_err(err, cap, t->key_from == VAIS_KEY_CHAT
                                   ? "Enter the AI assistant's API key in Settings > Provider."
                                   : "Enter an API key for reading replies aloud");
        return 0;
    }
    return 1;
}

/* ---- failures ---- */

int voice_ais_failure_fatal(long hr)
{
    if (hr <= -100000L && hr >= -299999L) return 1;           /* CODE_KEY and CODE_REQ */
    return hr == VOICE_AIS_HR_RESOLVE || hr == VOICE_AIS_HR_FORMAT ||
           (hr >= 300 && hr <= 399) ||                   /* a redirect: the Base URL is wrong */
           hr == 400 || hr == 401 || hr == 403 || hr == 404 || hr == 415 || hr == 422;
}

/* MiniMax's error codes (platform.minimax.io/docs/api-reference/errorcode.md, read 2026-12-06).
 * Key (refresh and TTS spec 8: authentication AND balance): 1004 not authorized, 2049 invalid API
 * key, 2057 not a token-plan key, 1008 insufficient balance, 2053 insufficient credit, 2067 usage
 * limit reached with credit auto consumption off. Busy, because a retry may work: 1000 unknown
 * error, 1001 timeout, 1002 rate limit, 1039 token limit, 1024 internal error, 1033 system error,
 * 1041 connection limit, 1045 task concurrency, 2045 to 2047 growth limits, 2064 high load, 2066
 * timed out, and 1013, which the plan's source calls a service error and the current page does
 * not list. The rest (1042, 2013 ...) is a refused request. */
VoiceAisCodeClass voice_ais_minimax_class(long code)
{
    switch (code) {
    case 1004: case 1008: case 2049: case 2053: case 2057: case 2067:
        return VAIS_CODE_KEY;
    case 1000: case 1001: case 1002: case 1013: case 1039: case 1024: case 1033: case 1041:
    case 1045: case 2045: case 2046: case 2047: case 2064: case 2066:
        return VAIS_CODE_BUSY;
    default:
        return VAIS_CODE_REQ;
    }
}

long voice_ais_hr_code(long hr)
{
    if (hr <= -100000L && hr >= -199999L) return -100000L - hr;
    if (hr <= -200000L && hr >= -299999L) return -200000L - hr;
    if (hr <= -300000L && hr >= -399999L) return -300000L - hr;
    return -1;
}

long voice_ais_decoder_failure(int format_err, int notwav_err, uint64_t frames_decoded)
{
    if (format_err) return VOICE_AIS_HR_FORMAT;
    if (notwav_err && frames_decoded == 0) return VOICE_AIS_HR_FORMAT;
    return VOICE_AIS_HR_STREAM;
}

void voice_ais_failure_reason(long hr, const char *resolve_err, char *out, size_t cap)
{
    voice_ais_failure_reason_for(NULL, hr, resolve_err, out, cap);
}

void voice_ais_failure_reason_for(const char *provider, long hr, const char *resolve_err,
                                  char *out, size_t cap)
{
    (void)provider;
    if (!out || cap == 0) return;
    if (voice_ais_hr_code(hr) >= 0) {
        const char *what = hr <= -300000L ? "could not answer"
                         : hr <= -200000L ? "refused the request" : "refused the key";
        snprintf(out, cap, "the read-aloud provider %s (code %ld)", what, voice_ais_hr_code(hr));
        return;
    }
    switch (hr) {
    case 401:
    case 403:
        snprintf(out, cap, "the read-aloud provider refused the key (HTTP %ld)", hr);
        break;
    case 404:
        snprintf(out, cap, "the reading model or voice was not found (HTTP 404)");
        break;
    case 400:
    case 422:
        snprintf(out, cap, "the read-aloud provider refused the request (HTTP %ld)", hr);
        break;
    case VOICE_AIS_HR_FORMAT:
        snprintf(out, cap, "unsupported audio format");
        break;
    case VOICE_AIS_HR_RESOLVE:
        snprintf(out, cap, "%s", resolve_err && resolve_err[0] ? resolve_err
                                                               : "the read-aloud settings cannot be used");
        break;
    case VOICE_AIS_HR_NET:
        snprintf(out, cap, "the read-aloud provider could not be reached");
        break;
    case VOICE_AIS_HR_DEVICE:
        snprintf(out, cap, "the audio device was lost");
        break;
    case VOICE_AIS_HR_STREAM:
        snprintf(out, cap, "the audio stream was broken");
        break;
    default:
        if (hr >= 300 && hr <= 399) {
            snprintf(out, cap, "the server redirected the request (HTTP %ld): check the server address", hr);
        }
        else if (hr > 0) snprintf(out, cap, "the read-aloud provider returned HTTP %ld", hr);
        else snprintf(out, cap, "the read-aloud request failed");
        break;
    }
}

void voice_ais_sample_failure_note(long hr, char *out, size_t cap)
{
    voice_ais_sample_failure_note_for(NULL, hr, out, cap);
}

void voice_ais_sample_failure_note_for(const char *provider, long hr, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    char reason[160];
    voice_ais_failure_reason_for(provider, hr, NULL, reason, sizeof reason);
    snprintf(out, cap, "Could not play the sample: %s", reason);
}

int voice_ais_frames_over(uint64_t total, uint64_t add, uint64_t cap)
{
    if (total > cap) return 1;
    return add > cap - total;
}

int voice_ais_request_too_long(uint64_t start_ms, uint64_t now_ms, uint64_t cap_ms)
{
    return (uint64_t)(now_ms - start_ms) > cap_ms;
}

int voice_ais_audio_over_cap(uint64_t total, uint64_t add)
{
    return voice_ais_frames_over(total, add, VOICE_AIS_MAX_FRAMES);
}

/* ---- Mistral's events ---- */

#define EV_DELTA "speech.audio.delta"
#define EV_DONE "speech.audio.done"
#define EV_ERROR "error"

void voice_ais_sse_init(VoiceAisSse *s)
{
    if (s) memset(s, 0, sizeof *s);
}

static int field_value(const char *line, size_t len, const char *name, const char **v, size_t *vl)
{
    size_t nl = strlen(name);
    if (len < nl || memcmp(line, name, nl) != 0) return 0;
    size_t i = nl;
    if (i < len && line[i] == ' ') i++;
    *v = line + i;
    *vl = len - i;
    return 1;
}

static int is_name(const char *a, const char *b)
{
    return a && strcmp(a, b) == 0;
}

static void free_scan(char *p, size_t n)
{
    if (p) { secure_zero(p, n); free(p); }
}

/* The data of one event. The event: name and the data "type" each name it. */
static void handle_data(VoiceAisSse *s, const char *data, size_t len, VoiceAisEv *ev)
{
    char *type = NULL;
    size_t type_len = 0;
    if (len > 0) {
        if (!json_scan_string(data, len, 1, "type", 63, &type, &type_len)) type = NULL;
    }
    char type_name[64];
    snprintf(type_name, sizeof type_name, "%s", type ? type : "");
    int err_name = is_name(s->event, EV_ERROR) || is_name(type, EV_ERROR);
    int delta = is_name(s->event, EV_DELTA) || is_name(type, EV_DELTA);
    int done = is_name(s->event, EV_DONE) || is_name(type, EV_DONE);
    free_scan(type, type_len + 1);

    if (err_name) { ev->kind = VAIS_EV_ERROR; return; }
    if (delta) {
        char *b64 = NULL;
        size_t b64_len = 0;
        if (len == 0 || !json_scan_string(data, len, 1, "audio_data", SSE_LINE_MAX, &b64, &b64_len)) {
            ev->kind = VAIS_EV_ERROR;               /* a delta with no audio_data string */
            return;
        }
        size_t cap = b64_len / 4 * 3 + 3;
        unsigned char *raw = (unsigned char *)malloc(cap);
        size_t n = raw ? base64_decode(b64, b64_len, raw, cap) : (size_t)-1;
        free_scan(b64, b64_len + 1);
        if (n == (size_t)-1) {
            if (raw) { secure_zero(raw, cap); free(raw); }
            ev->kind = VAIS_EV_ERROR;
            return;
        }
        if (n == 0) {                               /* an empty delta is no audio */
            free(raw);
            return;
        }
        s->audio_seen = 1;
        ev->kind = VAIS_EV_AUDIO;
        ev->audio = raw;
        ev->audio_len = n;
        return;
    }
    /* Everything else is small: parse it for an error member. */
    JsonNode *root = NULL;
    if (len > 0) {
        char *z = (char *)malloc(len + 1);
        if (z) {
            memcpy(z, data, len);
            z[len] = '\0';
            root = json_parse(z);
            secure_zero(z, len);
            free(z);
        }
    }
    int parsed = root != NULL;
    const JsonNode *errm = (root && root->type == JSON_OBJECT) ? json_obj_get(root, "error") : NULL;
    int has_error = errm && errm->type != JSON_NULL;   /* "error": null is no error */
    json_free(root);
    if (has_error) { ev->kind = VAIS_EV_ERROR; return; }
    if (done) {
        if (len > 0 && !parsed) {                   /* a known name with data that is not JSON fails */
            ev->kind = VAIS_EV_ERROR;
            return;
        }
        ev->kind = s->audio_seen ? VAIS_EV_DONE : VAIS_EV_ERROR;   /* a reply with no audio is a failure */
        return;
    }
    /* Data that is not JSON fails the reply under no event name; under any other
     * (unknown) name the event is ignored, as R28 says of unknown events. */
    if (len > 0 && !parsed && s->event[0] == '\0') {
        ev->kind = VAIS_EV_ERROR;
        return;
    }
    /* An ignored event: its name (never its data) for the log. */
    snprintf(ev->event, sizeof ev->event, "%s", s->event[0] ? s->event : type_name);
}

typedef void (*DataFn)(VoiceAisSse *, const char *, size_t, VoiceAisEv *);

static int sse_dispatch(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev, DataFn data_fn)
{
    if (!ev) return 0;
    memset(ev, 0, sizeof *ev);
    if (!s || (!line && len)) return 0;
    const char *v;
    size_t vl;
    if (len == 0) {
        /* A blank line ends an event; an "event: error" with no data is still one. */
        if (is_name(s->event, EV_ERROR)) ev->kind = VAIS_EV_ERROR;
        s->event[0] = '\0';
    } else if (field_value(line, len, "event:", &v, &vl)) {
        if (vl >= sizeof s->event) vl = 0;          /* longer than any name we know */
        memcpy(s->event, v, vl);
        s->event[vl] = '\0';
    } else if (field_value(line, len, "data:", &v, &vl)) {
        data_fn(s, v, vl, ev);
        s->event[0] = '\0';
    }
    return ev->kind == VAIS_EV_DONE || ev->kind == VAIS_EV_ERROR;
}

int voice_ais_sse_line(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev)
{
    return sse_dispatch(s, line, len, ev, handle_data);
}

/* ---- Qwen's events ---- */

static void qwen_data(VoiceAisSse *s, const char *data, size_t len, VoiceAisEv *ev)
{
    if (is_name(s->event, EV_ERROR)) { ev->kind = VAIS_EV_ERROR; return; }
    if (len == 0) return;
    static const char *const code_path[] = {"code", NULL};
    static const char *const data_path[] = {"output", "audio", "data", NULL};
    static const char *const fin_path[] = {"output", "finish_reason", NULL};
    char *str = NULL;
    size_t sl = 0;
    if (json_scan_path_string(data, len, code_path, SSE_LINE_MAX, &str, &sl)) {
        free_scan(str, sl + 1);
        if (sl > 0) { ev->kind = VAIS_EV_ERROR; return; }
    }
    int got_audio = 0;
    if (json_scan_path_string(data, len, data_path, SSE_LINE_MAX, &str, &sl)) {
        if (sl > 0) {
            size_t cap = sl / 4 * 3 + 3;
            unsigned char *raw = (unsigned char *)malloc(cap);
            size_t n = raw ? base64_decode(str, sl, raw, cap) : (size_t)-1;
            free_scan(str, sl + 1);
            if (n == (size_t)-1) {
                if (raw) { secure_zero(raw, cap); free(raw); }
                ev->kind = VAIS_EV_ERROR;
                return;
            }
            if (n == 0) {
                free(raw);
            } else {
                s->audio_seen = 1;
                got_audio = 1;
                ev->kind = VAIS_EV_AUDIO;
                ev->audio = raw;
                ev->audio_len = n;
            }
        } else {
            free_scan(str, sl + 1);
        }
    }
    if (json_scan_path_string(data, len, fin_path, 15, &str, &sl)) {
        const int stop = strcmp(str, "stop") == 0;
        free_scan(str, sl + 1);
        if (stop) {
            if (got_audio) s->done_pending = 1;        /* the DONE comes with the next line */
            else ev->kind = s->audio_seen ? VAIS_EV_DONE : VAIS_EV_ERROR;
        }
    }
    if (ev->kind == VAIS_EV_NONE && s->event[0])       /* an ignored event: its name, never its data */
        snprintf(ev->event, sizeof ev->event, "%s", s->event);
}

int voice_ais_qwen_line(VoiceAisSse *s, const char *line, size_t len, VoiceAisEv *ev)
{
    if (!ev) return 0;
    if (s && s->done_pending) {
        memset(ev, 0, sizeof *ev);
        s->done_pending = 0;
        ev->kind = VAIS_EV_DONE;
        return 1;
    }
    return sse_dispatch(s, line, len, ev, qwen_data);
}

/* ---- the offset map ---- */

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

size_t voice_ais_offset(const char *text, size_t chunk_from, size_t chunk_len,
                        uint64_t played, uint64_t total, int complete)
{
    if (!text || chunk_len == 0 || played == 0) return chunk_from;
    size_t into;
    if (complete) {
        if (total == 0) return chunk_from;
        if (played >= total) return chunk_from + chunk_len;
        into = (size_t)((double)played / (double)total * (double)chunk_len);
    } else {
        uint64_t bytes = played / VOICE_AIS_EST_FRAMES_PER_BYTE;
        if (bytes >= chunk_len) return chunk_from + chunk_len;
        into = (size_t)bytes;
    }
    if (into >= chunk_len) return chunk_from + chunk_len;
    size_t idx = chunk_from + into;
    while (idx > chunk_from && ((unsigned char)text[idx] & 0xC0) == 0x80) idx--;
    while (idx > chunk_from && !is_space(text[idx - 1])) idx--;
    return idx;
}
