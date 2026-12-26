/* tests/test_voice_lists.c -- the voice model and voice lists: what each row asks for, how each
 * reply is read, filtered and ordered, what shows in the combo, and the status line of a block
 * (refresh spec 2026-12-06). The fixtures are written from each provider's documented example. */
#include "test_framework.h"
#include "voice_lists.h"
#include "voice_aispeech.h"
#include "voice_stt.h"
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define FIX(name) "tests/fixtures/voice_tts/provisional_list_" name ".json"
#define NOW 1800000000LL   /* 2027-01-15 */

/* Appends a formatted string at offset o of b (capacity cap). A truncated or
 * failed write leaves o unchanged, so the offset never passes the buffer. */
static size_t vl_appendf(char *b, size_t cap, size_t o, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static size_t vl_appendf(char *b, size_t cap, size_t o, const char *fmt, ...)
{
    if (o >= cap) return o;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(b + o, cap - o, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= cap - o) return o;
    return o + (size_t)w;
}

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = (char *)malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (b) { b[n] = '\0'; *len = (size_t)n; }
    return b;
}

static void mkask(VoiceListAsk *a, const char *prov, VoiceListRow row, const char *base,
                  const char *target, const char *lang)
{
    memset(a, 0, sizeof *a);
    a->row = row;
    snprintf(a->provider, sizeof a->provider, "%s", prov);
    snprintf(a->base, sizeof a->base, "%s", base);
    snprintf(a->target_url, sizeof a->target_url, "%s", target);
    snprintf(a->host, sizeof a->host, "%s", "api.example.com");
    snprintf(a->lang, sizeof a->lang, "%s", lang ? lang : "");
}

/* Parses one fixture into l; returns parse's result (cursor in cur). */
static int parse_fix(const VoiceListAsk *a, int pass, const char *path, VoiceList *l, char *cur, size_t cc)
{
    size_t n = 0;
    char *b = slurp(path, &n);
    if (!b) return -1;
    int r = voice_list_parse(a, pass, b, n, l, cur, cc);
    free(b);
    return r;
}

/* An entry, or an empty one past the end, so a failed assert shows as itself and not as a crash. */
static const VoiceListEntry *E(const VoiceList *l, size_t i)
{
    static const VoiceListEntry none;
    return l->e && i < l->n ? &l->e[i] : &none;
}

static int has_id(const VoiceList *l, size_t i, const char *id)
{
    return i < l->n && strcmp(l->e[i].id, id) == 0;
}

/* ---- what a row can do ---- */

int test_vlist_can(void)
{
    TEST_BEGIN();
    static const struct { const char *p; int model, voice; } tts[] = {
        {"mistral", VL_FETCH, VL_FETCH}, {"azure", VL_NONE, VL_FETCH},
        {"elevenlabs", VL_FETCH, VL_FETCH}, {"google", VL_NONE, VL_FETCH},
        {"gemini", VL_FETCH, VL_FETCH}, {"minimax", VL_NONE, VL_FETCH},
        {"qwen", VL_FETCH, VL_NONE}, {"openai", VL_FETCH, VL_NONE},
        {"siliconflow", VL_FETCH, VL_MERGE}, {"custom", VL_FETCH, VL_NONE}};
    for (size_t i = 0; i < sizeof tts / sizeof tts[0]; i++) {
        ASSERT_EQ((int)voice_list_can(VL_ROW_TTS_MODEL, tts[i].p), tts[i].model);
        ASSERT_EQ((int)voice_list_can(VL_ROW_TTS_VOICE, tts[i].p), tts[i].voice);
    }
    static const struct { const char *p; int model, live; } stt[] = {
        {"openai", VL_FETCH, VL_FETCH}, {"groq", VL_FETCH, VL_NONE}, {"mistral", VL_FETCH, VL_FETCH},
        {"gemini", VL_FETCH, VL_NONE}, {"custom", VL_FETCH, VL_NONE}};
    for (size_t i = 0; i < sizeof stt / sizeof stt[0]; i++) {
        ASSERT_EQ((int)voice_list_can(VL_ROW_STT_MODEL, stt[i].p), stt[i].model);
        ASSERT_EQ((int)voice_list_can(VL_ROW_STT_LIVE, stt[i].p), stt[i].live);
    }
    ASSERT_EQ((int)voice_list_can(VL_ROW_TTS_MODEL, "nope"), (int)VL_NONE);
    ASSERT_EQ((int)voice_list_can(VL_ROW_TTS_MODEL, NULL), (int)VL_NONE);
    ASSERT_EQ((int)voice_list_can(VL_ROW_COUNT, "openai"), (int)VL_NONE);
    TEST_END();
}

/* ---- the request each row sends ---- */

typedef struct {
    const char *prov; VoiceListRow row; const char *base, *target;
    int pass; const char *url; int post; const char *body; const char *auth;
} PlanCase;

static const PlanCase k_plans[] = {
    {"mistral", VL_ROW_TTS_MODEL, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/speech", 0,
     "https://api.mistral.ai/v1/models", 0, NULL, "Authorization: Bearer "},
    {"mistral", VL_ROW_TTS_VOICE, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/speech", 0,
     "https://api.mistral.ai/v2/audio/voices?type=all&page_size=100", 0, NULL, "Authorization: Bearer "},
    {"azure", VL_ROW_TTS_VOICE, "https://eastus.tts.speech.microsoft.com",
     "https://eastus.tts.speech.microsoft.com/cognitiveservices/v1", 0,
     "https://eastus.tts.speech.microsoft.com/cognitiveservices/voices/list", 0, NULL,
     "Ocp-Apim-Subscription-Key: "},
    {"elevenlabs", VL_ROW_TTS_MODEL, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/text-to-speech/x/stream", 0,
     "https://api.elevenlabs.io/v1/models", 0, NULL, "xi-api-key: "},
    {"elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/text-to-speech/x/stream", 0,
     "https://api.elevenlabs.io/v2/voices?page_size=100", 0, NULL, "xi-api-key: "},
    {"google", VL_ROW_TTS_VOICE, "https://texttospeech.googleapis.com/v1", "https://texttospeech.googleapis.com/v1/text:synthesize", 0,
     "https://texttospeech.googleapis.com/v1/voices", 0, NULL, "x-goog-api-key: "},
    {"gemini", VL_ROW_TTS_MODEL, "https://generativelanguage.googleapis.com/v1beta",
     "https://generativelanguage.googleapis.com/v1beta/interactions", 0,
     "https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000", 0, NULL, "x-goog-api-key: "},
    {"gemini", VL_ROW_TTS_VOICE, "https://generativelanguage.googleapis.com/v1beta",
     "https://generativelanguage.googleapis.com/v1beta/interactions", 0,
     "https://generativelanguage.googleapis.com/v1beta/voices", 0, NULL, "x-goog-api-key: "},
    {"minimax", VL_ROW_TTS_VOICE, "https://api.minimax.io/v1", "https://api.minimax.io/v1/t2a_v2", 0,
     "https://api.minimax.io/v1/get_voice", 1, "{\"voice_type\":\"all\"}", "Authorization: Bearer "},
    {"qwen", VL_ROW_TTS_MODEL, "https://dashscope-intl.aliyuncs.com/api/v1",
     "https://dashscope-intl.aliyuncs.com/api/v1/services/aigc/multimodal-generation/generation", 0,
     "https://dashscope-intl.aliyuncs.com/api/v1/models?capabilities=TTS&page_size=100", 0, NULL,
     "Authorization: Bearer "},
    {"openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/speech", 0,
     "https://api.openai.com/v1/models", 0, NULL, "Authorization: Bearer "},
    {"siliconflow", VL_ROW_TTS_MODEL, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", 0,
     "https://api.siliconflow.com/v1/models?type=audio", 0, NULL, "Authorization: Bearer "},
    {"siliconflow", VL_ROW_TTS_MODEL, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", 1,
     "https://api.siliconflow.com/v1/models?type=audio&sub_type=speech-to-text", 0, NULL, "Authorization: Bearer "},
    {"siliconflow", VL_ROW_TTS_VOICE, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", 0,
     "https://api.siliconflow.com/v1/audio/voice/list", 0, NULL, "Authorization: Bearer "},
    {"custom", VL_ROW_TTS_MODEL, "http://localhost:8880/v1", "http://localhost:8880/v1/audio/speech", 0,
     "http://localhost:8880/v1/models", 0, NULL, "Authorization: Bearer "},
    {"openai", VL_ROW_STT_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/transcriptions", 0,
     "https://api.openai.com/v1/models", 0, NULL, "Authorization: Bearer "},
    {"openai", VL_ROW_STT_LIVE, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/transcriptions", 0,
     "https://api.openai.com/v1/models", 0, NULL, "Authorization: Bearer "},
    {"groq", VL_ROW_STT_MODEL, "https://api.groq.com/openai/v1", "https://api.groq.com/openai/v1/audio/transcriptions", 0,
     "https://api.groq.com/openai/v1/models", 0, NULL, "Authorization: Bearer "},
    {"mistral", VL_ROW_STT_MODEL, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/transcriptions", 0,
     "https://api.mistral.ai/v1/models", 0, NULL, "Authorization: Bearer "},
    {"mistral", VL_ROW_STT_LIVE, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/transcriptions", 0,
     "https://api.mistral.ai/v1/models", 0, NULL, "Authorization: Bearer "},
    {"gemini", VL_ROW_STT_MODEL, "https://generativelanguage.googleapis.com/v1beta/openai",
     "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", 0,
     "https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000", 0, NULL, "x-goog-api-key: "},
    {"custom", VL_ROW_STT_MODEL, "http://h.example.com:9000/v1", "http://h.example.com:9000/v1/audio/transcriptions", 0,
     "http://h.example.com:9000/v1/models", 0, NULL, "Authorization: Bearer "},
};

int test_vlist_plan_urls(void)
{
    TEST_BEGIN();
    for (size_t i = 0; i < sizeof k_plans / sizeof k_plans[0]; i++) {
        const PlanCase *c = &k_plans[i];
        VoiceListAsk a;
        VoiceListReq r;
        mkask(&a, c->prov, c->row, c->base, c->target, "");
        memset(&r, 0, sizeof r);
        int ok = voice_list_plan(&a, c->pass, NULL, &r);
        ASSERT_EQ(ok, 1);
        if (!ok) { printf("  case %zu %s\n", i, c->prov); continue; }
        ASSERT_STR_EQ(r.url, c->url);
        ASSERT_EQ(r.post, c->post);
        ASSERT_EQ(r.body != NULL, c->body != NULL);
        if (r.body && c->body) { ASSERT_STR_EQ(r.body, c->body); }
        ASSERT_STR_EQ(r.auth, c->auth);
        /* an empty cursor is the first page */
        VoiceListReq r2;
        ASSERT_EQ(voice_list_plan(&a, c->pass, "", &r2), 1);
        ASSERT_STR_EQ(r2.url, c->url);
    }
    /* passes */
    VoiceListAsk a;
    mkask(&a, "siliconflow", VL_ROW_TTS_MODEL, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_passes(&a), 2);
    a.row = VL_ROW_TTS_VOICE;
    ASSERT_EQ(voice_list_passes(&a), 1);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_passes(&a), 1);
    /* a row that has no list, and a second pass for a one-pass row */
    VoiceListReq r;
    mkask(&a, "azure", VL_ROW_TTS_MODEL, "https://eastus.tts.speech.microsoft.com", "https://eastus.tts.speech.microsoft.com/cognitiveservices/v1", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    mkask(&a, "minimax", VL_ROW_TTS_MODEL, "https://api.minimax.io/v1", "https://api.minimax.io/v1/t2a_v2", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    mkask(&a, "qwen", VL_ROW_TTS_VOICE, "https://dashscope-intl.aliyuncs.com/api/v1", "https://dashscope-intl.aliyuncs.com/api/v1/x", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 1, NULL, &r), 0);
    ASSERT_EQ(voice_list_plan(NULL, 0, NULL, &r), 0);
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, NULL), 0);
    TEST_END();
}

int test_vlist_plan_edited_base(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceListReq r;
    mkask(&a, "azure", VL_ROW_TTS_VOICE, "https://westeurope.tts.speech.microsoft.com",
          "https://westeurope.tts.speech.microsoft.com/cognitiveservices/v1", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    ASSERT_STR_EQ(r.url, "https://westeurope.tts.speech.microsoft.com/cognitiveservices/voices/list");
    mkask(&a, "mistral", VL_ROW_TTS_VOICE, "https://eu.example.com/v1", "https://eu.example.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    ASSERT_STR_EQ(r.url, "https://eu.example.com/v2/audio/voices?type=all&page_size=100");
    mkask(&a, "mistral", VL_ROW_TTS_MODEL, "https://eu.example.com/v1", "https://eu.example.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    ASSERT_STR_EQ(r.url, "https://eu.example.com/v1/models");
    /* a port is part of the origin */
    mkask(&a, "elevenlabs", VL_ROW_TTS_VOICE, "http://127.0.0.1:8080/proxy/v1", "http://127.0.0.1:8080/proxy/v1/x", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    ASSERT_STR_EQ(r.url, "http://127.0.0.1:8080/v2/voices?page_size=100");
    TEST_END();
}

int test_vlist_plan_no_key_in_url(void)
{
    TEST_BEGIN();
    static const char *const provs[] = {"mistral", "azure", "elevenlabs", "google", "gemini",
                                        "minimax", "qwen", "openai", "siliconflow", "custom", "groq"};
    int plans = 0;
    for (size_t i = 0; i < sizeof provs / sizeof provs[0]; i++)
        for (int row = 0; row < VL_ROW_COUNT; row++)
            for (int pass = 0; pass < 2; pass++) {
                VoiceListAsk a;
                VoiceListReq r;
                mkask(&a, provs[i], (VoiceListRow)row, "https://h.example.com/v1", "https://h.example.com/v1/audio/speech", "");
                if (!voice_list_plan(&a, pass, "tok", &r)) continue;
                plans++;
                ASSERT_TRUE(strstr(r.url, "key=") == NULL);
                ASSERT_TRUE(strstr(r.url, "Key=") == NULL);
                size_t n = strlen(r.auth);
                ASSERT_TRUE(n >= 7 && (strcmp(r.auth + n - 2, ": ") == 0 || strcmp(r.auth + n - 7, "Bearer ") == 0));
            }
    ASSERT_TRUE(plans >= 20);                                  /* the loop looked at real requests */
    TEST_END();
}

int test_vlist_plan_cross_origin(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceListReq r;
    mkask(&a, "mistral", VL_ROW_TTS_VOICE, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    mkask(&a, "mistral", VL_ROW_TTS_VOICE, "https://api.mistral.ai/v1", "https://evil.example.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    mkask(&a, "mistral", VL_ROW_TTS_MODEL, "https://api.mistral.ai/v1", "https://api.mistral.ai:8443/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "http://api.openai.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 0);
    /* the default port spelled out is the same origin */
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com:443/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    TEST_END();
}

int test_vlist_plan_cursor(void)
{
    TEST_BEGIN();
    static const struct { const char *prov; VoiceListRow row; const char *base, *target, *tail; } c[] = {
        {"mistral", VL_ROW_TTS_VOICE, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/speech",
         "&page_token=a%20b%2Fc%26d"},
        {"elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x",
         "&next_page_token=a%20b%2Fc%26d"},
        {"gemini", VL_ROW_TTS_MODEL, "https://generativelanguage.googleapis.com/v1beta",
         "https://generativelanguage.googleapis.com/v1beta/interactions", "&pageToken=a%20b%2Fc%26d"},
        {"gemini", VL_ROW_TTS_VOICE, "https://generativelanguage.googleapis.com/v1beta",
         "https://generativelanguage.googleapis.com/v1beta/interactions", "?pageToken=a%20b%2Fc%26d"},
        {"qwen", VL_ROW_TTS_MODEL, "https://dashscope-intl.aliyuncs.com/api/v1",
         "https://dashscope-intl.aliyuncs.com/api/v1/x", "&page_no=a%20b%2Fc%26d"},
        {"gemini", VL_ROW_STT_MODEL, "https://generativelanguage.googleapis.com/v1beta/openai",
         "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", "&pageToken=a%20b%2Fc%26d"},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        VoiceListAsk a;
        VoiceListReq r, first;
        mkask(&a, c[i].prov, c[i].row, c[i].base, c[i].target, "");
        ASSERT_EQ(voice_list_plan(&a, 0, NULL, &first), 1);
        ASSERT_EQ(voice_list_plan(&a, 0, "a b/c&d", &r), 1);
        size_t fl = strlen(first.url);
        ASSERT_TRUE(strncmp(r.url, first.url, fl) == 0);
        /* the cursor joins with '?' when the first URL has no query yet, else with '&' */
        char want[1100];
        snprintf(want, sizeof want, "%s%s", first.url, c[i].tail);
        ASSERT_STR_EQ(r.url, want);
        /* unreserved characters pass through */
        ASSERT_EQ(voice_list_plan(&a, 0, "Az09-._~", &r), 1);
        ASSERT_TRUE(strstr(r.url, "Az09-._~") != NULL);
        /* a cursor of 512 bytes is the longest; 513 is refused */
        char big[600];
        memset(big, 'x', 513);
        big[513] = '\0';
        ASSERT_EQ(voice_list_plan(&a, 0, big, &r), 0);
        big[512] = '\0';
        ASSERT_EQ(voice_list_plan(&a, 0, big, &r), 1);
    }
    /* a row that does not page ignores a cursor */
    VoiceListAsk a;
    VoiceListReq r;
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/audio/speech", "");
    ASSERT_EQ(voice_list_plan(&a, 0, "zzz", &r), 1);
    ASSERT_STR_EQ(r.url, "https://api.openai.com/v1/models");
    TEST_END();
}

/* ---- the ask: base, target, host, language ---- */

static void bind_key(Settings *s)
{
    snprintf(s->tts_api_key, sizeof s->tts_api_key, "k");
    voice_ais_binding(s, s->tts_api_key_for, sizeof s->tts_api_key_for);
}

int test_vlist_ask(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    VoiceListAsk a;
    char err[200];
    memset(&s, 0, sizeof s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "mistral");
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "openai");
    snprintf(s.voice_stt_language, sizeof s.voice_stt_language, "en-GB");
    bind_key(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_VOICE, &a), 1);
    ASSERT_EQ((int)a.row, (int)VL_ROW_TTS_VOICE);
    ASSERT_STR_EQ(a.provider, "mistral");
    ASSERT_STR_EQ(a.base, "https://api.mistral.ai/v1");
    ASSERT_STR_EQ(a.target_url, "https://api.mistral.ai/v1/audio/speech");
    ASSERT_STR_EQ(a.host, "api.mistral.ai");
    ASSERT_STR_EQ(a.lang, "en-GB");
    /* an edited base, pasted as a full endpoint with a slash */
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://EU.example.com/v1/audio/speech/");
    bind_key(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_MODEL, &a), 1);
    ASSERT_STR_EQ(a.base, "https://eu.example.com/v1");
    ASSERT_STR_EQ(a.target_url, "https://eu.example.com/v1/audio/speech");
    ASSERT_STR_EQ(a.host, "eu.example.com");
    /* Azure in another region */
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "azure");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://westeurope.tts.speech.microsoft.com/cognitiveservices/v1");
    bind_key(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_VOICE, &a), 1);
    ASSERT_STR_EQ(a.base, "https://westeurope.tts.speech.microsoft.com");
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_MODEL, &a), 0);     /* Azure has no model row */
    /* MiniMax has voices only, Qwen models only */
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "minimax");
    s.voice_tts_base[0] = '\0';
    bind_key(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_MODEL, &a), 0);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_VOICE, &a), 1);
    ASSERT_STR_EQ(a.base, "https://api.minimax.io/v1");
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_STT_MODEL, &a), 0);     /* not a speech row */
    /* Custom: its URL, normalised */
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "custom");
    snprintf(s.voice_tts_url, sizeof s.voice_tts_url, "http://localhost:8880/v1/audio/speech/");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "kokoro");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_MODEL, &a), 1);
    ASSERT_STR_EQ(a.base, "http://localhost:8880/v1");
    ASSERT_STR_EQ(a.target_url, "http://localhost:8880/v1/audio/speech");
    ASSERT_STR_EQ(a.host, "localhost:8880");
    ASSERT_EQ(voice_list_ask_tts(&s, &t, VL_ROW_TTS_VOICE, &a), 0);
    ASSERT_EQ(voice_list_ask_tts(NULL, &t, VL_ROW_TTS_MODEL, &a), 0);
    ASSERT_EQ(voice_list_ask_tts(&s, NULL, VL_ROW_TTS_MODEL, &a), 0);
    /* speech-to-text: the AI assistant's provider and key */
    SttTarget st;
    s.voice_stt_use_ai = 1;
    snprintf(s.ai_provider, sizeof s.ai_provider, "openai");
    ASSERT_EQ(voice_stt_resolve(&s, &st, err, sizeof err), 1);
    ASSERT_EQ(st.key_from_chat, 1);
    ASSERT_EQ(voice_list_ask_stt(&s, &st, &a), 1);
    ASSERT_EQ((int)a.row, (int)VL_ROW_STT_MODEL);
    ASSERT_STR_EQ(a.provider, "openai");
    ASSERT_STR_EQ(a.base, "https://api.openai.com/v1");
    ASSERT_STR_EQ(a.target_url, "https://api.openai.com/v1/audio/transcriptions");
    ASSERT_STR_EQ(a.host, "api.openai.com");
    ASSERT_STR_EQ(a.lang, "en-GB");
    /* its own provider: Gemini's base keeps the /openai tail, the list uses the origin */
    s.voice_stt_use_ai = 0;
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "gemini");
    ASSERT_EQ(voice_stt_resolve(&s, &st, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_stt(&s, &st, &a), 1);
    ASSERT_STR_EQ(a.base, "https://generativelanguage.googleapis.com/v1beta/openai");
    ASSERT_STR_EQ(a.target_url, "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions");
    VoiceListReq r;
    ASSERT_EQ(voice_list_plan(&a, 0, NULL, &r), 1);
    ASSERT_STR_EQ(r.url, "https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000");
    /* Custom speech-to-text */
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "custom");
    snprintf(s.voice_stt_url, sizeof s.voice_stt_url, "http://h.example.com:9000/v1/audio/transcriptions");
    ASSERT_EQ(voice_stt_resolve(&s, &st, err, sizeof err), 1);
    ASSERT_EQ(voice_list_ask_stt(&s, &st, &a), 1);
    ASSERT_STR_EQ(a.base, "http://h.example.com:9000/v1");
    ASSERT_STR_EQ(a.host, "h.example.com:9000");
    ASSERT_EQ(voice_list_ask_stt(&s, NULL, &a), 0);
    TEST_END();
}

/* ---- reading a reply ---- */

int test_vlist_parse_fixtures(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l;
    char cur[600];
    static const struct { const char *prov; VoiceListRow row; int pass; const char *file; size_t n; } c[] = {
        {"mistral", VL_ROW_TTS_MODEL, 0, FIX("mistral_models"), 6},
        {"mistral", VL_ROW_TTS_VOICE, 0, FIX("mistral_voices"), 3},
        {"azure", VL_ROW_TTS_VOICE, 0, FIX("azure_voices"), 31},
        {"elevenlabs", VL_ROW_TTS_MODEL, 0, FIX("eleven_models"), 3},
        {"elevenlabs", VL_ROW_TTS_VOICE, 0, FIX("eleven_voices"), 3},
        {"google", VL_ROW_TTS_VOICE, 0, FIX("google_voices"), 5},
        {"gemini", VL_ROW_TTS_MODEL, 0, FIX("gemini_models"), 9},
        {"gemini", VL_ROW_STT_MODEL, 0, FIX("gemini_models"), 9},
        {"gemini", VL_ROW_TTS_VOICE, 0, FIX("gemini_voices"), 3},
        {"minimax", VL_ROW_TTS_VOICE, 0, FIX("minimax_voices"), 4},
        {"qwen", VL_ROW_TTS_MODEL, 0, FIX("qwen_models"), 3},
        {"openai", VL_ROW_TTS_MODEL, 0, FIX("openai_models"), 13},
        {"openai", VL_ROW_STT_MODEL, 0, FIX("openai_models"), 13},
        {"groq", VL_ROW_STT_MODEL, 0, FIX("groq_models"), 4},
        {"siliconflow", VL_ROW_TTS_MODEL, 0, FIX("siliconflow_audio"), 5},
        {"siliconflow", VL_ROW_TTS_MODEL, 1, FIX("siliconflow_stt"), 2},
        {"siliconflow", VL_ROW_TTS_VOICE, 0, FIX("siliconflow_voices"), 2},
        {"custom", VL_ROW_TTS_MODEL, 0, FIX("openai_models"), 13},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        memset(&l, 0, sizeof l);
        mkask(&a, c[i].prov, c[i].row, "https://h.example.com/v1", "https://h.example.com/v1/audio/speech", "");
        strcpy(cur, "stale");
        ASSERT_EQ(parse_fix(&a, c[i].pass, c[i].file, &l, cur, sizeof cur), 1);
        ASSERT_EQ((long)l.n, (long)c[i].n);
        if (l.n != c[i].n) printf("  fixture %s\n", c[i].file);
        const char *want_cur = strcmp(c[i].prov, "elevenlabs") == 0 && c[i].row == VL_ROW_TTS_VOICE
                                   ? "eyJwYWdlIjoxfQ==" : "";
        ASSERT_STR_EQ(cur, want_cur);
        voice_list_free(&l);
        ASSERT_NULL(l.e);
        ASSERT_EQ((long)l.n, 0L);
    }
    /* the fields that carry meaning */
    memset(&l, 0, sizeof l);
    mkask(&a, "azure", VL_ROW_TTS_VOICE, "https://eastus.tts.speech.microsoft.com", "https://eastus.tts.speech.microsoft.com/cognitiveservices/v1", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("azure_voices"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(has_id(&l, 0, "en-GB-SoniaNeural"));
    ASSERT_STR_EQ(E(&l, 0)->locale, "en-GB");
    ASSERT_TRUE(E(&l, 3)->caps & VL_CAP_DEPRECATED);
    ASSERT_FALSE(E(&l, 0)->caps & VL_CAP_DEPRECATED);
    voice_list_free(&l);
    mkask(&a, "google", VL_ROW_TTS_VOICE, "https://texttospeech.googleapis.com/v1", "https://texttospeech.googleapis.com/v1/text:synthesize", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("google_voices"), &l, cur, sizeof cur), 1);
    ASSERT_STR_EQ(E(&l, 4)->locale, "cmn-CN");              /* the first of languageCodes */
    voice_list_free(&l);
    mkask(&a, "minimax", VL_ROW_TTS_VOICE, "https://api.minimax.io/v1", "https://api.minimax.io/v1/t2a_v2", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("minimax_voices"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(has_id(&l, 0, "English_Graceful_Lady"));            /* system, then cloned, then designed */
    ASSERT_TRUE(has_id(&l, 2, "test12345"));
    ASSERT_TRUE(has_id(&l, 3, "ttv-voice-2025082011321125-2uEN0X1S"));
    voice_list_free(&l);
    mkask(&a, "gemini", VL_ROW_TTS_MODEL, "https://generativelanguage.googleapis.com/v1beta", "https://generativelanguage.googleapis.com/v1beta/interactions", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("gemini_models"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(has_id(&l, 0, "gemini-3.8-flash-tts"));             /* "models/" is cut */
    ASSERT_TRUE(E(&l, 0)->caps & VL_CAP_GENERATE);
    ASSERT_FALSE(E(&l, 6)->caps & VL_CAP_GENERATE);                    /* embedding */
    voice_list_free(&l);
    mkask(&a, "elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("eleven_voices"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(has_id(&l, 0, "21m00Tcm4TlvDq8ikWAM"));
    ASSERT_STR_EQ(E(&l, 0)->name, "Rachel");
    voice_list_free(&l);
    mkask(&a, "elevenlabs", VL_ROW_TTS_MODEL, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("eleven_models"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(E(&l, 0)->caps & VL_CAP_SPEECH);
    ASSERT_FALSE(E(&l, 2)->caps & VL_CAP_SPEECH);
    voice_list_free(&l);
    mkask(&a, "qwen", VL_ROW_TTS_MODEL, "https://dashscope-intl.aliyuncs.com/api/v1", "https://dashscope-intl.aliyuncs.com/api/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("qwen_models"), &l, cur, sizeof cur), 1);
    ASSERT_EQ(E(&l, 0)->created, 1757289600LL);                        /* 2025-09-08 00:00:00 UTC */
    ASSERT_EQ(E(&l, 0)->gone_at, 0LL);
    ASSERT_EQ(E(&l, 2)->gone_at, 1782777600LL);                        /* 2026-06-30 00:00:00 UTC */
    voice_list_free(&l);
    mkask(&a, "mistral", VL_ROW_TTS_MODEL, "https://api.mistral.ai/v1", "https://api.mistral.ai/v1/audio/speech", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("mistral_models"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(E(&l, 1)->caps & VL_CAP_SPEECH);
    ASSERT_EQ(E(&l, 1)->created, 1769900000LL);
    ASSERT_EQ(E(&l, 2)->gone_at, 1735689600LL);                        /* 2025-01-01T00:00:00Z */
    ASSERT_TRUE(E(&l, 5)->caps & VL_CAP_LIVE);
    ASSERT_TRUE(E(&l, 4)->caps & VL_CAP_STT);
    voice_list_free(&l);
    mkask(&a, "groq", VL_ROW_STT_MODEL, "https://api.groq.com/openai/v1", "https://api.groq.com/openai/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("groq_models"), &l, cur, sizeof cur), 1);
    ASSERT_TRUE(E(&l, 2)->caps & VL_CAP_INACTIVE);
    ASSERT_FALSE(E(&l, 0)->caps & VL_CAP_INACTIVE);
    voice_list_free(&l);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("openai_models"), &l, cur, sizeof cur), 1);
    ASSERT_EQ(E(&l, 2)->gone_at, 1577836800LL);                        /* tts-1: 2020-01-01 */
    voice_list_free(&l);
    /* a JSON null under a list key is an empty list (final review, Important 1) */
    {
        static const struct { const char *prov; const char *body; int ok; long n; } nl[] = {
            {"minimax", "{\"system_voice\":[{\"voice_id\":\"English_Graceful_Lady\"}],\"voice_cloning\":null,\"voice_generation\":null}", 1, 1},
            {"minimax", "{\"system_voice\":null,\"voice_cloning\":[{\"voice_id\":\"c1\"}]}", 1, 1},
            {"minimax", "{\"system_voice\":null,\"voice_cloning\":null,\"voice_generation\":null}", 1, 0},
            {"minimax", "{\"system_voice\":[{\"voice_id\":\"a\"}],\"voice_cloning\":\"x\"}", 0, 0},
            {"minimax", "{\"base_resp\":{\"status_code\":0}}", 0, 0},
            {"siliconflow", "{\"results\":null}", 1, 0},
        };
        for (size_t i = 0; i < sizeof nl / sizeof nl[0]; i++) {
            memset(&l, 0, sizeof l);
            mkask(&a, nl[i].prov, VL_ROW_TTS_VOICE, "https://h.example.com/v1", "https://h.example.com/v1/x", "");
            ASSERT_EQ(voice_list_parse(&a, 0, nl[i].body, strlen(nl[i].body), &l, cur, sizeof cur), nl[i].ok);
            ASSERT_EQ((long)l.n, nl[i].n);
            voice_list_free(&l);
        }
    }
    TEST_END();
}

int test_vlist_parse_bad(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l;
    char cur[64];
    static const char *const bad[] = {"", "not json", "{", "hello", "\"x\"", "42", "null", "{}", "{\"data\":5}",
                                      "{\"data\":{}}", "{\"data\":\"x\"}", "{\"data\":null}", "[}"};
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(&l, 0, sizeof l);
        ASSERT_EQ(voice_list_parse(&a, 0, bad[i], strlen(bad[i]), &l, cur, sizeof cur), 0);
        ASSERT_EQ((long)l.n, 0L);
        voice_list_free(&l);
    }
    /* each other shape rejects a body of the wrong type */
    static const struct { const char *prov; VoiceListRow row; const char *body; } w[] = {
        {"azure", VL_ROW_TTS_VOICE, "{\"voices\":[]}"},
        {"azure", VL_ROW_TTS_VOICE, "\"x\""},
        {"elevenlabs", VL_ROW_TTS_VOICE, "{\"voices\":3}"},
        {"elevenlabs", VL_ROW_TTS_VOICE, "[]"},
        {"google", VL_ROW_TTS_VOICE, "{\"voices\":\"x\"}"},
        {"gemini", VL_ROW_TTS_MODEL, "{\"models\":{}}"},
        {"gemini", VL_ROW_TTS_VOICE, "{\"voices\":true}"},
        {"minimax", VL_ROW_TTS_VOICE, "{\"base_resp\":{\"status_code\":0}}"},
        {"minimax", VL_ROW_TTS_VOICE, "{\"system_voice\":5}"},
        {"qwen", VL_ROW_TTS_MODEL, "{\"output\":{\"models\":7}}"},
        {"qwen", VL_ROW_TTS_MODEL, "{\"output\":5}"},
        {"mistral", VL_ROW_TTS_VOICE, "{\"data\":7}"},
        {"siliconflow", VL_ROW_TTS_VOICE, "{\"results\":9}"},
    };
    for (size_t i = 0; i < sizeof w / sizeof w[0]; i++) {
        memset(&l, 0, sizeof l);
        mkask(&a, w[i].prov, w[i].row, "https://h.example.com/v1", "https://h.example.com/v1/x", "");
        ASSERT_EQ(voice_list_parse(&a, 0, w[i].body, strlen(w[i].body), &l, cur, sizeof cur), 0);
        ASSERT_EQ((long)l.n, 0L);
        if (l.n) printf("  case %zu\n", i);
        voice_list_free(&l);
    }
    /* an empty but well-formed list is a list */
    memset(&l, 0, sizeof l);
    ASSERT_EQ(voice_list_parse(&a, 0, "{\"data\":[]}", 11, &l, cur, sizeof cur), 0);   /* last ask is siliconflow voices */
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    ASSERT_EQ(voice_list_parse(&a, 0, "{\"data\":[]}", 11, &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 0L);
    ASSERT_EQ(voice_list_parse(&a, 0, "[]", 2, &l, cur, sizeof cur), 1);
    /* over the reply cap: refused before it is read */
    size_t big = VL_MAX_REPLY + 1;
    char *b = (char *)malloc(big + 1);
    ASSERT_NOT_NULL(b);
    if (b) {
        memset(b, ' ', big);
        memcpy(b, "{\"data\":[]}", 11);
        b[big] = '\0';
        ASSERT_EQ(voice_list_parse(&a, 0, b, big, &l, cur, sizeof cur), 0);
        ASSERT_EQ(voice_list_parse(&a, 0, b, big - 1, &l, cur, sizeof cur), 1);   /* exactly the cap */
        free(b);
    }
    ASSERT_EQ(voice_list_parse(&a, 0, NULL, 0, &l, cur, sizeof cur), 0);
    ASSERT_EQ(voice_list_parse(&a, 0, "[]", 2, NULL, cur, sizeof cur), 0);
    voice_list_free(&l);
    TEST_END();
}

int test_vlist_parse_ids(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l;
    char cur[8];
    char body[2048];
    char longid[300], okid[300];
    memset(longid, 'L', 256);
    longid[256] = '\0';                       /* one past CFG_STR_MAX - 1 */
    memset(okid, 'K', 255);
    okid[255] = '\0';                         /* the longest kept */
    snprintf(body, sizeof body,
             "{\"data\":[{\"id\":\"\"},{},{\"id\":5},{\"id\":null},{\"id\":true},\"str\",null,7,{\"id\":\"a\"},"
             "{\"id\":\"a\"},{\"id\":\"b\\r\"},{\"id\":\"c\\nd\"},{\"id\":\"e\\u0001\"},{\"id\":\"f\\u007f\"},"
             "{\"id\":\"%s\"},{\"id\":\"%s\"},{\"id\":\"ok\"},{\"id\":\"a\"}]}", longid, okid);
    memset(&l, 0, sizeof l);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    ASSERT_EQ(voice_list_parse(&a, 0, body, strlen(body), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 3L);
    ASSERT_TRUE(has_id(&l, 0, "a"));
    ASSERT_TRUE(has_id(&l, 1, okid));
    ASSERT_TRUE(has_id(&l, 2, "ok"));
    /* a second page does not repeat what the first held */
    ASSERT_EQ(voice_list_parse(&a, 0, body, strlen(body), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 3L);
    voice_list_free(&l);
    /* a name with a control character loses it; a long one is cut on a UTF-8 boundary */
    mkask(&a, "elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x", "");
    char nm[400] = "{\"voices\":[{\"voice_id\":\"v1\",\"name\":\"A\\u0001B\\nC\"},{\"voice_id\":\"v2\",\"name\":\"x";
    for (int i = 0; i < 49; i++) strcat(nm, "\xC3\xA9");
    strcat(nm, "\"}],\"has_more\":false,\"next_page_token\":\"zzz\"}");
    memset(&l, 0, sizeof l);
    ASSERT_EQ(voice_list_parse(&a, 0, nm, strlen(nm), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 2L);
    ASSERT_STR_EQ(E(&l, 0)->name, "ABC");
    ASSERT_EQ((long)strlen(E(&l, 1)->name), 63L);
    ASSERT_STR_EQ(cur, "");                                   /* has_more false: the end */
    voice_list_free(&l);
    /* a cursor that does not fit is a failed read, never a cut one */
    memset(&l, 0, sizeof l);
    ASSERT_EQ(parse_fix(&a, 0, FIX("eleven_voices"), &l, cur, sizeof cur), 0);
    ASSERT_EQ((long)l.n, 0L);
    voice_list_free(&l);
    TEST_END();
}

int test_vlist_entry_cap(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l;
    char cur[8];
    size_t cap = 2500 * 24 + 64, n = 0;
    char *b = (char *)malloc(cap);
    ASSERT_NOT_NULL(b);
    if (!b) { TEST_END(); }
    n = vl_appendf(b, cap, n, "{\"data\":[");
    for (int i = 0; i < 2500; i++) n = vl_appendf(b, cap, n, "%s{\"id\":\"m%d\"}", i ? "," : "", i);
    n = vl_appendf(b, cap, n, "]}");
    memset(&l, 0, sizeof l);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    ASSERT_EQ(voice_list_parse(&a, 0, b, n, &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, (long)VL_MAX_ENTRIES);
    ASSERT_TRUE(has_id(&l, 1999, "m1999"));
    /* the cap is for the row, over every page */
    ASSERT_EQ(voice_list_parse(&a, 0, "{\"data\":[{\"id\":\"extra\"}]}", strlen("{\"data\":[{\"id\":\"extra\"}]}"), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, (long)VL_MAX_ENTRIES);
    voice_list_free(&l);
    free(b);
    TEST_END();
}

/* ---- filter and order ---- */

static int ids_are(const VoiceList *l, const char *const *want, size_t n)
{
    if (l->n != n) return 0;
    for (size_t i = 0; i < n; i++)
        if (strcmp(l->e[i].id, want[i]) != 0) return 0;
    return 1;
}

static void finish_fix(const char *prov, VoiceListRow row, const char *file, const char *lang,
                       VoiceList *out)
{
    VoiceListAsk a;
    VoiceList in;
    char cur[600];
    memset(&in, 0, sizeof in);
    memset(out, 0, sizeof *out);
    mkask(&a, prov, row, "https://h.example.com/v1", "https://h.example.com/v1/audio/speech", lang);
    if (parse_fix(&a, 0, file, &in, cur, sizeof cur) != 1) printf("  parse of %s failed\n", file);
    voice_list_finish(&a, row, &in, NULL, NOW, out);
    voice_list_free(&in);
}

int test_vlist_finish_openai(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("openai", VL_ROW_TTS_MODEL, FIX("openai_models"), "", &o);
    static const char *const tts[] = {"gpt-4o-mini-tts-2025-12-15", "gpt-4o-mini-tts", "tts-1-hd"};
    ASSERT_TRUE(ids_are(&o, tts, 3));                 /* tts-1 is past its shutdown_date */
    voice_list_free(&o);
    finish_fix("openai", VL_ROW_STT_MODEL, FIX("openai_models"), "", &o);
    static const char *const stt[] = {"gpt-transcribe", "gpt-4o-mini-transcribe", "gpt-4o-transcribe", "whisper-1"};
    ASSERT_TRUE(ids_are(&o, stt, 4));                 /* no live, no realtime */
    voice_list_free(&o);
    finish_fix("openai", VL_ROW_STT_LIVE, FIX("openai_models"), "", &o);
    static const char *const live[] = {"gpt-4o-transcribe-live"};
    ASSERT_TRUE(ids_are(&o, live, 1));
    voice_list_free(&o);
    /* a shutdown date still ahead keeps the model */
    VoiceListAsk a;
    VoiceList in, out;
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    char cur[8];
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    const char *body = "{\"data\":[{\"id\":\"tts-a\",\"created\":5,\"shutdown_date\":\"2099-01-01\"},{\"id\":\"tts-b\",\"created\":9,\"shutdown_date\":\"2027-01-15\"},{\"id\":\"tts-c\",\"created\":7,\"shutdown_date\":\"2027-01-16\"}]}";
    ASSERT_EQ(voice_list_parse(&a, 0, body, strlen(body), &in, cur, sizeof cur), 1);
    ASSERT_EQ((long)voice_list_finish(&a, VL_ROW_TTS_MODEL, &in, NULL, NOW, &out), 2L);
    ASSERT_TRUE(has_id(&out, 0, "tts-c"));            /* the 15th at midnight has passed by NOW; the 16th has not */
    ASSERT_TRUE(has_id(&out, 1, "tts-a"));
    voice_list_free(&in);
    voice_list_free(&out);
    TEST_END();
}

int test_vlist_finish_mistral(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("mistral", VL_ROW_TTS_MODEL, FIX("mistral_models"), "", &o);
    static const char *const tts[] = {"voxtral-mini-tts-3-0", "voxtral-tts-sunset"};   /* old dropped, future last */
    ASSERT_TRUE(ids_are(&o, tts, 2));
    voice_list_free(&o);
    finish_fix("mistral", VL_ROW_STT_MODEL, FIX("mistral_models"), "", &o);
    static const char *const stt[] = {"voxtral-mini-realtime", "voxtral-mini-transcribe-3"};
    ASSERT_TRUE(ids_are(&o, stt, 2));
    voice_list_free(&o);
    finish_fix("mistral", VL_ROW_STT_LIVE, FIX("mistral_models"), "", &o);
    static const char *const live[] = {"voxtral-mini-realtime"};
    ASSERT_TRUE(ids_are(&o, live, 1));
    voice_list_free(&o);
    /* voices: the API's order, nothing dropped */
    finish_fix("mistral", VL_ROW_TTS_VOICE, FIX("mistral_voices"), "en-GB", &o);
    static const char *const v[] = {"voice_1787", "voice_1786", "voice_590"};
    ASSERT_TRUE(ids_are(&o, v, 3));
    voice_list_free(&o);
    TEST_END();
}

int test_vlist_finish_groq(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("groq", VL_ROW_STT_MODEL, FIX("groq_models"), "", &o);
    static const char *const w[] = {"whisper-large-v3-turbo", "whisper-large-v3"};   /* the inactive one and llama are out */
    ASSERT_TRUE(ids_are(&o, w, 2));
    voice_list_free(&o);
    finish_fix("groq", VL_ROW_STT_LIVE, FIX("groq_models"), "", &o);
    ASSERT_EQ((long)o.n, 0L);
    voice_list_free(&o);
    TEST_END();
}

int test_vlist_finish_qwen(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("qwen", VL_ROW_TTS_MODEL, FIX("qwen_models"), "", &o);
    static const char *const w[] = {"qwen3-tts-instruct-flash", "qwen3-tts-flash"};   /* offline_time set: dropped */
    ASSERT_TRUE(ids_are(&o, w, 2));
    voice_list_free(&o);
    TEST_END();
}

int test_vlist_finish_siliconflow_subtract(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList in, sub, out;
    char cur[8];
    memset(&in, 0, sizeof in);
    memset(&sub, 0, sizeof sub);
    memset(&out, 0, sizeof out);
    mkask(&a, "siliconflow", VL_ROW_TTS_MODEL, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("siliconflow_audio"), &in, cur, sizeof cur), 1);
    ASSERT_EQ(parse_fix(&a, 1, FIX("siliconflow_stt"), &sub, cur, sizeof cur), 1);
    ASSERT_EQ((long)voice_list_finish(&a, VL_ROW_TTS_MODEL, &in, &sub, NOW, &out), 3L);
    static const char *const w[] = {"IndexTeam/IndexTTS-2", "FunAudioLLM/CosyVoice2-0.5B", "fishaudio/fish-speech-1.5"};
    ASSERT_TRUE(ids_are(&out, w, 3));
    /* without the second pass nothing is removed */
    ASSERT_EQ((long)voice_list_finish(&a, VL_ROW_TTS_MODEL, &in, NULL, NOW, &out), 5L);
    voice_list_free(&in);
    voice_list_free(&sub);
    voice_list_free(&out);
    TEST_END();
}

int test_vlist_finish_gemini(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("gemini", VL_ROW_TTS_MODEL, FIX("gemini_models"), "", &o);
    static const char *const tts[] = {"gemini-3.8-flash-tts", "gemini-3.8-flash-lite-tts"};
    ASSERT_TRUE(ids_are(&o, tts, 2));
    voice_list_free(&o);
    finish_fix("gemini", VL_ROW_STT_MODEL, FIX("gemini_models"), "", &o);
    static const char *const stt[] = {"gemini-3.8-flash", "gemini-2.5-flash", "gemini-2.5-flash-preview"};
    ASSERT_TRUE(ids_are(&o, stt, 3));
    voice_list_free(&o);
    /* order by the version in the id, not by the API's order or by text */
    VoiceListAsk a;
    VoiceList in, out;
    char cur[8];
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    mkask(&a, "gemini", VL_ROW_STT_MODEL, "https://generativelanguage.googleapis.com/v1beta/openai", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", "");
    const char *body = "{\"models\":["
        "{\"name\":\"models/gemini-2.5-flash-preview\",\"supportedGenerationMethods\":[\"generateContent\"]},"
        "{\"name\":\"models/gemini-2.5-flash\",\"supportedGenerationMethods\":[\"generateContent\"]},"
        "{\"name\":\"models/gemini-10.1-pro\",\"supportedGenerationMethods\":[\"generateContent\"]},"
        "{\"name\":\"models/gemini-3.8-flash\",\"supportedGenerationMethods\":[\"generateContent\"]},"
        "{\"name\":\"models/gemini-pro\",\"supportedGenerationMethods\":[\"generateContent\"]},"
        "{\"name\":\"models/gemma-3\",\"supportedGenerationMethods\":[\"generateContent\"]}]}";
    ASSERT_EQ(voice_list_parse(&a, 0, body, strlen(body), &in, cur, sizeof cur), 1);
    ASSERT_EQ((long)voice_list_finish(&a, VL_ROW_STT_MODEL, &in, NULL, NOW, &out), 5L);
    ASSERT_TRUE(has_id(&out, 0, "gemini-10.1-pro"));
    ASSERT_TRUE(has_id(&out, 1, "gemini-3.8-flash"));
    ASSERT_TRUE(has_id(&out, 2, "gemini-2.5-flash"));
    ASSERT_TRUE(has_id(&out, 3, "gemini-2.5-flash-preview"));
    ASSERT_TRUE(has_id(&out, 4, "gemini-pro"));                  /* no version: last */
    voice_list_free(&in);
    voice_list_free(&out);
    TEST_END();
}

int test_vlist_finish_other_providers(void)
{
    TEST_BEGIN();
    VoiceList o;
    /* ElevenLabs and Custom keep the API's order; only the capability filter applies */
    finish_fix("elevenlabs", VL_ROW_TTS_MODEL, FIX("eleven_models"), "", &o);
    static const char *const e[] = {"eleven_flash_v2_5", "eleven_multilingual_v2"};
    ASSERT_TRUE(ids_are(&o, e, 2));
    voice_list_free(&o);
    finish_fix("elevenlabs", VL_ROW_TTS_VOICE, FIX("eleven_voices"), "en-GB", &o);
    ASSERT_EQ((long)o.n, 3L);
    ASSERT_TRUE(has_id(&o, 0, "21m00Tcm4TlvDq8ikWAM"));
    voice_list_free(&o);
    finish_fix("custom", VL_ROW_TTS_MODEL, FIX("openai_models"), "", &o);
    ASSERT_EQ((long)o.n, 13L);
    ASSERT_TRUE(has_id(&o, 0, "gpt-4o-mini-tts"));
    voice_list_free(&o);
    finish_fix("custom", VL_ROW_STT_MODEL, FIX("openai_models"), "", &o);
    ASSERT_EQ((long)o.n, 13L);
    voice_list_free(&o);
    finish_fix("minimax", VL_ROW_TTS_VOICE, FIX("minimax_voices"), "en-GB", &o);
    ASSERT_EQ((long)o.n, 4L);
    ASSERT_TRUE(has_id(&o, 0, "English_Graceful_Lady"));
    voice_list_free(&o);
    finish_fix("siliconflow", VL_ROW_TTS_VOICE, FIX("siliconflow_voices"), "", &o);
    ASSERT_EQ((long)o.n, 2L);
    voice_list_free(&o);
    /* a row with no list for the provider yields nothing */
    finish_fix("openai", VL_ROW_TTS_VOICE, FIX("openai_models"), "", &o);
    ASSERT_EQ((long)o.n, 0L);
    voice_list_free(&o);
    TEST_END();
}

int test_vlist_finish_voice_locale(void)
{
    TEST_BEGIN();
    VoiceList o;
    finish_fix("azure", VL_ROW_TTS_VOICE, FIX("azure_voices"), "en-GB", &o);
    ASSERT_EQ((long)o.n, 30L);                                   /* Deprecated dropped */
    ASSERT_TRUE(has_id(&o, 0, "en-GB-AlfieNeural"));             /* exact locale, by name */
    ASSERT_TRUE(has_id(&o, 1, "en-GB-BellaNeural"));
    ASSERT_TRUE(has_id(&o, 5, "en-GB-SoniaNeural"));
    ASSERT_TRUE(has_id(&o, 6, "en-AU-AnnetteNeural"));           /* then the same language */
    ASSERT_TRUE(has_id(&o, 10, "en-US-AriaNeural"));
    ASSERT_TRUE(has_id(&o, 15, "en-US-JennyNeural"));
    ASSERT_TRUE(has_id(&o, 16, "de-DE-AmalaNeural"));            /* then the rest by name */
    ASSERT_TRUE(has_id(&o, 29, "zh-CN-YunxiNeural"));
    for (size_t i = 0; i < o.n; i++) ASSERT_TRUE(strcmp(E(&o, i)->id, "en-GB-MaisieNeural") != 0);
    voice_list_free(&o);
    finish_fix("azure", VL_ROW_TTS_VOICE, FIX("azure_voices"), "", &o);
    ASSERT_EQ((long)o.n, 30L);
    ASSERT_TRUE(has_id(&o, 0, "de-DE-AmalaNeural"));             /* no language: all by name */
    voice_list_free(&o);
    finish_fix("azure", VL_ROW_TTS_VOICE, FIX("azure_voices"), "fr", &o);
    ASSERT_TRUE(has_id(&o, 0, "fr-FR-DeniseNeural"));            /* a bare language: its voices first */
    voice_list_free(&o);
    finish_fix("google", VL_ROW_TTS_VOICE, FIX("google_voices"), "en-GB", &o);
    static const char *const g[] = {"en-GB-Chirp3-HD-Kore", "en-GB-Neural2-A", "en-US-Wavenet-D", "cmn-CN-Wavenet-A", "fr-FR-Standard-A"};
    ASSERT_TRUE(ids_are(&o, g, 5));
    voice_list_free(&o);
    finish_fix("google", VL_ROW_TTS_VOICE, FIX("google_voices"), "", &o);
    ASSERT_TRUE(has_id(&o, 0, "cmn-CN-Wavenet-A"));
    voice_list_free(&o);
    TEST_END();
}

/* ---- the combo's strings ---- */

static size_t merged(const VoiceListAsk *a, VoiceListRow row, const VoiceList *l, const char *const *seeds,
                     char *buf, size_t cap, const char **out, size_t max)
{
    for (size_t i = 0; i < max; i++) out[i] = "";
    size_t n = voice_list_merge(a, row, l, seeds, buf, cap);
    const char *p = buf;
    for (size_t i = 0; i < n && i < max; i++) { out[i] = p; p += strlen(p) + 1; }
    return n;
}

int test_vlist_merge(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l;
    char cur[600], buf[4096];
    const char *s[32];
    static const char *const seeds[] = {"anna", "claire", "alex", "david", NULL};
    static const char *const one[] = {"gpt-4o-mini-tts", NULL};
    /* none fetched: the seeds */
    memset(&l, 0, sizeof l);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_MODEL, &l, one, buf, sizeof buf, s, 32), 1L);
    ASSERT_STR_EQ(s[0], "gpt-4o-mini-tts");
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_MODEL, NULL, one, buf, sizeof buf, s, 32), 1L);
    /* fetched entries replace the seeds */
    ASSERT_EQ(parse_fix(&a, 0, FIX("openai_models"), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_MODEL, &l, one, buf, sizeof buf, s, 32), 13L);
    ASSERT_STR_EQ(s[0], "gpt-4o-mini-tts");
    ASSERT_STR_EQ(s[1], "gpt-4o-mini-tts-2025-12-15");
    voice_list_free(&l);
    /* SiliconFlow's voice row: the seeds, then what is not among them */
    mkask(&a, "siliconflow", VL_ROW_TTS_VOICE, "https://api.siliconflow.com/v1", "https://api.siliconflow.com/v1/audio/speech", "");
    const char *body = "{\"results\":[{\"uri\":\"speech:my-voice:x:y\"},{\"uri\":\"anna\"},{\"uri\":\"speech:other:x:z\"}]}";
    ASSERT_EQ(voice_list_parse(&a, 0, body, strlen(body), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_VOICE, &l, seeds, buf, sizeof buf, s, 32), 6L);
    ASSERT_STR_EQ(s[0], "anna");
    ASSERT_STR_EQ(s[3], "david");
    ASSERT_STR_EQ(s[4], "speech:my-voice:x:y");
    ASSERT_STR_EQ(s[5], "speech:other:x:z");
    voice_list_free(&l);
    /* nothing fetched there: just the seeds */
    memset(&l, 0, sizeof l);
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_VOICE, &l, seeds, buf, sizeof buf, s, 32), 4L);
    /* ElevenLabs: Name · id */
    mkask(&a, "elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x", "");
    ASSERT_EQ(parse_fix(&a, 0, FIX("eleven_voices"), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_VOICE, &l, seeds, buf, sizeof buf, s, 32), 3L);
    ASSERT_STR_EQ(s[0], "Rachel \xC2\xB7 21m00Tcm4TlvDq8ikWAM");
    voice_list_free(&l);
    /* a 99-byte name: cut on a UTF-8 boundary, and the id still follows */
    char nm[400] = "{\"voices\":[{\"voice_id\":\"v2\",\"name\":\"x";
    for (int i = 0; i < 49; i++) strcat(nm, "\xC3\xA9");
    strcat(nm, "\"},{\"voice_id\":\"v3\",\"name\":\"\"}]}");
    ASSERT_EQ(voice_list_parse(&a, 0, nm, strlen(nm), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)merged(&a, VL_ROW_TTS_VOICE, &l, seeds, buf, sizeof buf, s, 32), 2L);
    ASSERT_EQ((long)strlen(s[0]), 63L + 4L + 2L);                 /* name, " · ", id */
    ASSERT_STR_EQ(s[0] + 63, " \xC2\xB7 v2");
    ASSERT_STR_EQ(s[1], "v3");                                    /* no name: the id */
    voice_list_free(&l);
    /* a string that would not fit is left out, the rest stay */
    memset(&l, 0, sizeof l);
    mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    const char *b2 = "{\"data\":[{\"id\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"},{\"id\":\"b\"},{\"id\":\"c\"}]}";
    ASSERT_EQ(voice_list_parse(&a, 0, b2, strlen(b2), &l, cur, sizeof cur), 1);
    char small[8];
    ASSERT_EQ((long)voice_list_merge(&a, VL_ROW_TTS_MODEL, &l, one, small, sizeof small), 2L);
    ASSERT_STR_EQ(small, "b");
    ASSERT_STR_EQ(small + 2, "c");
    ASSERT_EQ((long)voice_list_merge(&a, VL_ROW_TTS_MODEL, &l, one, small, 0), 0L);
    voice_list_free(&l);
    TEST_END();
}

int test_vlist_value(void)
{
    TEST_BEGIN();
    char o[64];
    ASSERT_EQ(voice_list_value("Rachel \xC2\xB7 21m00Tcm4TlvDq8ikWAM", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "21m00Tcm4TlvDq8ikWAM");
    ASSERT_EQ(voice_list_value("Kore", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "Kore");
    ASSERT_EQ(voice_list_value("a \xC2\xB7 b \xC2\xB7 c", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "c");
    ASSERT_EQ(voice_list_value("", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "");
    /* a bare middle dot without its spaces is part of the text */
    ASSERT_EQ(voice_list_value("a\xC2\xB7" "b", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "a\xC2\xB7" "b");
    ASSERT_EQ(voice_list_value("x \xC2\xB7 ", o, sizeof o), 1);
    ASSERT_STR_EQ(o, "");
    /* it must fit, with its NUL */
    ASSERT_EQ(voice_list_value("Rachel \xC2\xB7 21m00", o, 5), 0);
    ASSERT_EQ(voice_list_value("Rachel \xC2\xB7 21m00", o, 6), 1);
    ASSERT_STR_EQ(o, "21m00");
    ASSERT_EQ(voice_list_value("Kore", o, 4), 0);
    ASSERT_EQ(voice_list_value("Kore", o, 0), 0);
    ASSERT_EQ(voice_list_value(NULL, o, sizeof o), 0);
    TEST_END();
}

/* ---- the outcome of one reply, and the line for a block ---- */

static VoiceListResult cls(const char *prov, int rc, int status, const char *err, const char *body, int cancelled)
{
    VoiceListResult r;
    memset(&r, 0x5a, sizeof r);
    voice_list_classify(prov, rc, status, err, body, body ? strlen(body) : 0, cancelled, &r);
    return r;
}

int test_vlist_classify(void)
{
    TEST_BEGIN();
    VoiceListResult r;
    r = cls("openai", 0, 200, "", "{\"data\":[]}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_OK);
    ASSERT_EQ(r.status, 200);
    ASSERT_EQ(r.code, -1L);
    r = cls("openai", 0, 401, "", "{\"error\":{\"message\":\"Incorrect API key provided\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "Incorrect API key provided");
    r = cls("mistral", 0, 403, "", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "");
    r = cls("elevenlabs", 0, 401, "", "{\"detail\":{\"status\":\"invalid_api_key\",\"message\":\"Invalid API key\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "Invalid API key");
    /* Google answers a bad key with 400 and an ErrorInfo reason API_KEY_INVALID */
    r = cls("gemini", 0, 400, "", "{\"error\":{\"code\":400,\"message\":\"API key not valid. Please pass a valid API key.\",\"status\":\"INVALID_ARGUMENT\",\"details\":[{\"@type\":\"type.googleapis.com/google.rpc.ErrorInfo\",\"reason\":\"API_KEY_INVALID\",\"domain\":\"googleapis.com\"}]}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "API key not valid. Please pass a valid API key.");
    {   /* keyless is for Custom only (refresh spec section 5) */
        SttTarget st;
        memset(&st, 0, sizeof st);
        snprintf(st.provider, sizeof st.provider, "%s", "openai");
        ASSERT_EQ(voice_list_stt_key_ok(&st, ""), 0);
        ASSERT_EQ(voice_list_stt_key_ok(&st, "sk-x"), 1);
        snprintf(st.provider, sizeof st.provider, "%s", "custom");
        ASSERT_EQ(voice_list_stt_key_ok(&st, ""), 1);
        ASSERT_EQ(voice_list_stt_key_ok(NULL, "k"), 0);
        st.key_from_chat = 0;
        static Settings ks;
        char msg[200];
        config_default_settings(&ks);
        ks.voice_stt_use_ai = 0;
        snprintf(ks.voice_stt_provider, sizeof ks.voice_stt_provider, "%s", "groq");
        voice_list_stt_key_msg(&ks, &st, msg, sizeof msg);
        ASSERT_STR_EQ(msg, "Enter an API key for Groq in Settings > Voice.");
        st.key_from_chat = 1;
        voice_list_stt_key_msg(&ks, &st, msg, sizeof msg);
        ASSERT_STR_EQ(msg, "Enter the AI assistant's API key.");
        voice_list_stt_key_msg(&ks, NULL, msg, sizeof msg);
        ASSERT_STR_EQ(msg, "Enter an API key for Groq in Settings > Voice.");
    }
    r = cls("gemini", 0, 400, "", "{\"error\":{\"code\":400,\"message\":\"API key not valid.\",\"details\":[{\"@type\":\"x\",\"reason\":\"OTHER\"},{\"reason\":\"API_KEY_INVALID\"}]}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);                          /* any details entry */
    r = cls("google", 0, 400, "", "{\"error\":{\"code\":400,\"message\":\"Bad field\",\"details\":[{\"reason\":\"OTHER_REASON\"}]}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_REFUSED);
    r = cls("qwen", 0, 400, "", "{\"code\":\"InvalidApiKey\",\"message\":\"Invalid API-key provided.\",\"request_id\":\"x\"}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "Invalid API-key provided.");
    r = cls("qwen", 0, 400, "", "{\"code\":\"InvalidParameter\",\"message\":\"bad page_no\"}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_REFUSED);
    ASSERT_STR_EQ(r.detail, "bad page_no");
    r = cls("openai", 0, 422, "", "{\"detail\":\"Unprocessable\"}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_REFUSED);
    ASSERT_STR_EQ(r.detail, "Unprocessable");
    r = cls("custom", 0, 400, "", "plain text, not json", 0);
    ASSERT_EQ((int)r.o, (int)VLR_REFUSED);
    ASSERT_STR_EQ(r.detail, "");
    r = cls("custom", 0, 404, "", "{\"message\":\"no such route\"}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_NOLIST);
    r = cls("custom", 0, 405, "", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_NOLIST);
    r = cls("custom", -1, 302, "Redirect refused (HTTP 302)", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_NOLIST);
    ASSERT_EQ(r.status, 302);
    r = cls("custom", 0, 301, "", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_NOLIST);
    r = cls("openai", 0, 429, "", "{\"error\":{\"message\":\"slow down\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_BUSY);
    r = cls("openai", 0, 500, "", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_BUSY);
    r = cls("openai", 0, 503, "", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_BUSY);
    r = cls("openai", -1, 0, "WinHttpSendRequest failed: 12029", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_NET);
    ASSERT_EQ(r.status, 0);
    ASSERT_STR_EQ(r.detail, "WinHttpSendRequest failed: 12029");
    r = cls("openai", -1, 200, "Reply too large", NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_BAD);
    r = cls("openai", -1, 0, "cancelled", NULL, 1);
    ASSERT_EQ((int)r.o, (int)VLR_CANCELLED);
    r = cls("openai", 0, 401, "", NULL, 1);                         /* cancel wins over everything */
    ASSERT_EQ((int)r.o, (int)VLR_CANCELLED);
    /* MiniMax: a 2xx whose base_resp says no */
    r = cls("minimax", 0, 200, "", "{\"base_resp\":{\"status_code\":1004,\"status_msg\":\"login fail\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_EQ(r.code, 1004L);
    ASSERT_STR_EQ(r.detail, "login fail");
    r = cls("minimax", 0, 200, "", "{\"base_resp\":{\"status_code\":2049,\"status_msg\":\"invalid api key\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_EQ(r.code, 2049L);
    r = cls("minimax", 0, 200, "", "{\"base_resp\":{\"status_code\":1008,\"status_msg\":\"insufficient balance\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);                              /* balance is the key's account (spec 8) */
    r = cls("minimax", 0, 200, "", "{\"base_resp\":{\"status_code\":1002,\"status_msg\":\"rate limit\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_BUSY);
    ASSERT_EQ(r.code, 1002L);
    r = cls("minimax", 0, 200, "", "{\"base_resp\":{\"status_code\":2013,\"status_msg\":\"invalid params\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_REFUSED);
    ASSERT_EQ(r.code, 2013L);
    ASSERT_STR_EQ(r.detail, "invalid params");
    r = cls("minimax", 0, 200, "", "{\"system_voice\":[],\"base_resp\":{\"status_code\":0,\"status_msg\":\"success\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_OK);
    ASSERT_EQ(r.code, -1L);
    r = cls("minimax", 0, 200, "", "{\"system_voice\":[]}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_OK);
    r = cls("minimax", 0, 401, "", "{\"base_resp\":{\"status_code\":1004,\"status_msg\":\"nope\"}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_KEY);
    ASSERT_STR_EQ(r.detail, "nope");
    /* another provider's body is never read for a MiniMax code */
    r = cls("openai", 0, 200, "", "{\"base_resp\":{\"status_code\":1004}}", 0);
    ASSERT_EQ((int)r.o, (int)VLR_OK);
    /* the message: first found of error.message, message, detail.message, detail, base_resp.status_msg */
    r = cls("x", 0, 400, "", "{\"message\":\"m\",\"error\":{\"message\":\"e\"}}", 0);
    ASSERT_STR_EQ(r.detail, "e");
    r = cls("x", 0, 400, "", "{\"detail\":\"d\",\"message\":\"m\"}", 0);
    ASSERT_STR_EQ(r.detail, "m");
    r = cls("x", 0, 400, "", "{\"detail\":{\"message\":\"dm\"},\"base_resp\":{\"status_msg\":\"b\"}}", 0);
    ASSERT_STR_EQ(r.detail, "dm");
    r = cls("x", 0, 400, "", "{\"detail\":\"d\",\"base_resp\":{\"status_msg\":\"b\"}}", 0);
    ASSERT_STR_EQ(r.detail, "d");
    r = cls("x", 0, 400, "", "{\"base_resp\":{\"status_msg\":\"b\"}}", 0);
    ASSERT_STR_EQ(r.detail, "b");
    /* control characters go; the cut is on a UTF-8 boundary at 120 bytes */
    r = cls("x", 0, 400, "", "{\"message\":\"a\\u0001b\\nc\\td\"}", 0);
    ASSERT_STR_EQ(r.detail, "abcd");
    char body[600] = "{\"message\":\"x";
    for (int i = 0; i < 100; i++) strcat(body, "\xC3\xA9");
    strcat(body, "\"}");
    r = cls("x", 0, 400, "", body, 0);
    ASSERT_EQ((long)strlen(r.detail), 119L);
    ASSERT_EQ((int)((unsigned char)r.detail[118]), 0xA9);
    char asc[400] = "{\"message\":\"";
    memset(asc + strlen(asc), 'q', 300);
    strcat(asc, "\"}");
    r = cls("x", 0, 400, "", asc, 0);
    ASSERT_EQ((long)strlen(r.detail), 120L);
    /* the error text of a transport failure is copied whole up to the buffer */
    r = cls("x", -1, 0, NULL, NULL, 0);
    ASSERT_EQ((int)r.o, (int)VLR_NET);
    ASSERT_STR_EQ(r.detail, "");
    TEST_END();
}

static VoiceListResult R(VoiceListOutcome o, int status, size_t count, const char *detail, long code)
{
    VoiceListResult r;
    memset(&r, 0, sizeof r);
    r.o = o;
    r.status = status;
    r.count = count;
    r.code = code;
    snprintf(r.detail, sizeof r.detail, "%s", detail ? detail : "");
    return r;
}

static void status_of(const VoiceListAsk *a, const VoiceListResult *res, char *out, size_t cap)
{
    voice_list_status(a, res, out, cap);
}

int test_vlist_status_lines(void)
{
    TEST_BEGIN();
    VoiceListAsk sp, st;
    VoiceListResult res[VL_ROW_COUNT];
    char out[512];
    mkask(&sp, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    mkask(&st, "openai", VL_ROW_STT_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
    snprintf(sp.host, sizeof sp.host, "api.example.com");
    memset(res, 0, sizeof res);
    /* nothing to say */
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    res[VL_ROW_TTS_MODEL] = R(VLR_CANCELLED, 0, 0, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_CANCELLED, 0, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    /* the key works */
    memset(res, 0, sizeof res);
    res[VL_ROW_TTS_MODEL] = R(VLR_OK, 200, 3, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_OK, 200, 12, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 3 models, 12 voices.");
    res[VL_ROW_TTS_MODEL].count = 1;
    res[VL_ROW_TTS_VOICE].count = 1;
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 1 model, 1 voice.");
    res[VL_ROW_TTS_MODEL].count = 0;
    res[VL_ROW_TTS_VOICE].count = 4;
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 0 models, 4 voices.");
    res[VL_ROW_TTS_VOICE] = R(VLR_NA, 0, 0, "", -1);               /* only the rows fetched */
    res[VL_ROW_TTS_MODEL].count = 2;
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 2 models.");
    res[VL_ROW_TTS_MODEL] = R(VLR_NA, 0, 0, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_OK, 200, 31, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 31 voices.");
    /* a 2xx with nothing kept */
    res[VL_ROW_TTS_VOICE].count = 0;
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works, but the provider listed none that fit; the suggestions stay.");
    res[VL_ROW_TTS_MODEL] = R(VLR_OK, 200, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works, but the provider listed none that fit; the suggestions stay.");
    /* one row worked, the other failed (not a key refusal) */
    res[VL_ROW_TTS_MODEL] = R(VLR_OK, 200, 3, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_BUSY, 503, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 3 models. The voice list could not be fetched (HTTP 503).");
    res[VL_ROW_TTS_VOICE] = R(VLR_NET, 0, 0, "timed out", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 3 models. The voice list could not be fetched.");
    res[VL_ROW_TTS_VOICE] = R(VLR_BAD, 200, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 3 models. The voice list could not be read.");
    res[VL_ROW_TTS_MODEL] = R(VLR_NOLIST, 404, 0, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_OK, 200, 5, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 5 voices. The model list could not be fetched (HTTP 404).");
    res[VL_ROW_TTS_MODEL] = R(VLR_CANCELLED, 0, 0, "", -1);        /* a cancelled row is not a failure */
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 5 voices.");
    /* the key was refused: that wins over a row that worked */
    res[VL_ROW_TTS_MODEL] = R(VLR_OK, 200, 3, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 401, 0, "Invalid key", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 401): Invalid key.");
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 400, 0, "API key not valid. Please pass a valid API key.", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 400): API key not valid. Please pass a valid API key.");
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 403, 0, "Invalid key.", -1);   /* no second full stop */
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 403): Invalid key.");
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 401, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 401).");
    res[VL_ROW_TTS_MODEL] = R(VLR_NA, 0, 0, "", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 200, 0, "not authorized", 1004);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (code 1004): not authorized.");
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 200, 0, "", 2049);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (code 2049).");
    /* the first key refusal in row order is the one shown */
    res[VL_ROW_TTS_MODEL] = R(VLR_KEY, 401, 0, "first", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_KEY, 403, 0, "second", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 401): first.");
    /* another failure: the first row's, the key could not be checked */
    res[VL_ROW_TTS_MODEL] = R(VLR_REFUSED, 400, 0, "bad field", -1);
    res[VL_ROW_TTS_VOICE] = R(VLR_BUSY, 503, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "List request refused (HTTP 400): bad field. The key could not be checked.");
    res[VL_ROW_TTS_MODEL] = R(VLR_REFUSED, 400, 0, "bad field.", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "List request refused (HTTP 400): bad field. The key could not be checked.");
    res[VL_ROW_TTS_MODEL] = R(VLR_REFUSED, 400, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "List request refused (HTTP 400). The key could not be checked.");
    res[VL_ROW_TTS_MODEL] = R(VLR_REFUSED, 200, 0, "invalid params", 2013);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "List request refused (code 2013): invalid params. The key could not be checked.");
    res[VL_ROW_TTS_MODEL] = R(VLR_NA, 0, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "The provider is busy (HTTP 503); press Check again.");
    res[VL_ROW_TTS_VOICE] = R(VLR_BUSY, 200, 0, "rate limit", 1002);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "The provider is busy (code 1002); press Check again.");
    res[VL_ROW_TTS_VOICE] = R(VLR_NOLIST, 404, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "No list at this server address (HTTP 404); the key could not be checked. Play checks it.");
    status_of(&st, res, out, sizeof out);                          /* the other block sees none of it */
    ASSERT_STR_EQ(out, "");
    res[VL_ROW_TTS_VOICE] = R(VLR_NET, 0, 0, "timed out", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Could not reach api.example.com: timed out.");
    res[VL_ROW_TTS_VOICE] = R(VLR_NET, 0, 0, "TLS failed.", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Could not reach api.example.com: TLS failed.");
    res[VL_ROW_TTS_VOICE] = R(VLR_BADKEY, 0, 0, "", -1);           /* never sent: not "could not reach" */
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "That key has a character a header cannot hold; check it.");
    res[VL_ROW_TTS_VOICE] = R(VLR_BAD, 200, 0, "", -1);
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "The provider's list could not be read; the suggestions stay.");
    /* the speech-to-text block */
    memset(res, 0, sizeof res);
    res[VL_ROW_STT_MODEL] = R(VLR_OK, 200, 4, "", -1);
    res[VL_ROW_STT_LIVE] = R(VLR_OK, 200, 1, "", -1);
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 4 voice models, 1 live.");
    res[VL_ROW_STT_MODEL].count = 1;
    res[VL_ROW_STT_LIVE].count = 2;
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 1 voice model, 2 live.");
    res[VL_ROW_STT_LIVE] = R(VLR_NA, 0, 0, "", -1);
    res[VL_ROW_STT_MODEL].count = 2;
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works: 2 voice models.");
    res[VL_ROW_STT_MODEL].count = 0;
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key works, but the provider listed none that fit; the suggestions stay.");
    res[VL_ROW_STT_MODEL] = R(VLR_NOLIST, 404, 0, "", -1);
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "No list at this server address (HTTP 404); the key could not be checked.");
    res[VL_ROW_STT_MODEL] = R(VLR_KEY, 401, 0, "bad", -1);
    status_of(&st, res, out, sizeof out);
    ASSERT_STR_EQ(out, "Key refused (HTTP 401): bad.");
    status_of(&sp, res, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    /* a small buffer is cut, never overrun, and always ends */
    char small[12];
    memset(small, 'z', sizeof small);
    status_of(&st, res, small, sizeof small);
    ASSERT_EQ((long)strlen(small), 11L);
    status_of(&st, res, small, 1);
    ASSERT_STR_EQ(small, "");
    TEST_END();
}

/* ---- the B6 review's fixes ---- */

int test_vlist_review_fixes(void)
{
    TEST_BEGIN();
    VoiceListAsk a;
    VoiceList l, o;
    char cur[1024];
    /* 4: a future deprecation goes last even when it is the newest model (see the Mistral fixture) */
    /* 5: a token that does not fit the cursor buffer ends the paging, never comes back cut */
    char big[1500];
    size_t n = (size_t)snprintf(big, sizeof big, "{\"models\":[{\"name\":\"models/gemini-3.0-tts\"}],\"nextPageToken\":\"");
    memset(big + n, 'T', 700);
    n += 700;
    snprintf(big + n, sizeof big - n, "\"}");
    memset(&l, 0, sizeof l);
    mkask(&a, "gemini", VL_ROW_TTS_MODEL, "https://generativelanguage.googleapis.com/v1beta",
          "https://generativelanguage.googleapis.com/v1beta/interactions", "");
    ASSERT_EQ(voice_list_parse(&a, 0, big, strlen(big), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 1L);
    ASSERT_STR_EQ(cur, "");
    voice_list_free(&l);
    /* 7: Qwen drops a model whose offline_time is there but does not parse */
    const char *qb = "{\"output\":{\"models\":[{\"model\":\"qwen3-tts-old\",\"inference_offline_info\":{\"offline_time\":\"soon-ish\"}},"
                     "{\"model\":\"qwen3-tts-new\"},{\"model\":\"qwen3-tts-empty\",\"inference_offline_info\":{\"offline_time\":\"\"}}],"
                     "\"total\":3,\"page_no\":1,\"page_size\":100}}";
    mkask(&a, "qwen", VL_ROW_TTS_MODEL, "https://dashscope-intl.aliyuncs.com/api/v1",
          "https://dashscope-intl.aliyuncs.com/api/v1/x", "");
    memset(&l, 0, sizeof l);
    memset(&o, 0, sizeof o);
    ASSERT_EQ(voice_list_parse(&a, 0, qb, strlen(qb), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)voice_list_finish(&a, VL_ROW_TTS_MODEL, &l, NULL, NOW, &o), 2L);
    ASSERT_TRUE(has_id(&o, 0, "qwen3-tts-new"));
    ASSERT_TRUE(has_id(&o, 1, "qwen3-tts-empty"));
    voice_list_free(&l);
    voice_list_free(&o);
    /* 8: a flood of duplicates ends the read; the id after it is never reached */
    size_t cap = 1000 * 24 + 100000 * 16 + 200, m = 0;
    char *f = (char *)malloc(cap);
    ASSERT_NOT_NULL(f);
    if (f) {
        m = vl_appendf(f, cap, m, "{\"data\":[");
        for (int i = 0; i < 1000; i++) m = vl_appendf(f, cap, m, "%s{\"id\":\"m%d\"}", i ? "," : "", i);
        for (int i = 0; i < 100000; i++) m = vl_appendf(f, cap, m, ",{\"id\":\"m999\"}");
        m = vl_appendf(f, cap, m, ",{\"id\":\"tail\"}]}");
        mkask(&a, "openai", VL_ROW_TTS_MODEL, "https://api.openai.com/v1", "https://api.openai.com/v1/x", "");
        memset(&l, 0, sizeof l);
        ASSERT_EQ(voice_list_parse(&a, 0, f, m, &l, cur, sizeof cur), 1);
        ASSERT_EQ((long)l.n, 1000L);
        voice_list_free(&l);
        free(f);
    }
    /* 9: a voice id holding " · " would be cut by voice_list_value, so it is skipped */
    const char *vb = "{\"voices\":[{\"voice_id\":\"my \xC2\xB7 clone\",\"name\":\"X\"},{\"voice_id\":\"ok1\",\"name\":\"Y\"},"
                     "{\"voice_id\":\"a\xC2\xB7" "b\",\"name\":\"Z\"}]}";
    mkask(&a, "elevenlabs", VL_ROW_TTS_VOICE, "https://api.elevenlabs.io/v1", "https://api.elevenlabs.io/v1/x", "");
    memset(&l, 0, sizeof l);
    ASSERT_EQ(voice_list_parse(&a, 0, vb, strlen(vb), &l, cur, sizeof cur), 1);
    ASSERT_EQ((long)l.n, 2L);
    ASSERT_TRUE(has_id(&l, 0, "ok1"));
    ASSERT_TRUE(has_id(&l, 1, "a\xC2\xB7" "b"));
    voice_list_free(&l);
    /* 10: C1 controls and bidi controls leave a name; ordinary non-ASCII stays */
    const char *nb = "{\"voices\":[{\"voice_id\":\"v\",\"name\":\"A\\u0085B\\u202eC\\u2066D\\u2069E\\u202aF\\u009fG\\u00e9\\u00a0H\\u2065\"}]}";
    memset(&l, 0, sizeof l);
    ASSERT_EQ(voice_list_parse(&a, 0, nb, strlen(nb), &l, cur, sizeof cur), 1);
    ASSERT_STR_EQ(E(&l, 0)->name, "ABCDEFG\xC3\xA9\xC2\xA0H\xE2\x81\xA5");
    voice_list_free(&l);
    char det[128];
    memset(det, 0, sizeof det);
    VoiceListResult r = cls("google", 0, 401, "", "{\"error\":{\"message\":\"x\\u0085y\\u202ez\"}}", 0);
    snprintf(det, sizeof det, "%s", r.detail);
    ASSERT_STR_EQ(det, "xyz");
    TEST_END();
}

/* The built-in voices show a name, in the fetched list's "name . id" form. */
int test_voice_list_seed_shown(void)
{
    TEST_BEGIN();
    static const struct { const char *p, *id, *want; } k[] = {
        { "mistral", "voice_1787", "Mary, English (UK) \xC2\xB7 voice_1787" },
        { "mistral", "voice_1786", "Sky, English (UK) \xC2\xB7 voice_1786" },
        { "mistral", "voice_590", "Harriet, English (UK) \xC2\xB7 voice_590" },
        { "mistral", "gb_jane_neutral", "Jane, English (UK) \xC2\xB7 gb_jane_neutral" },
        { "elevenlabs", "6WwXjDDEMyNmFG95zycZ", "Eldrin, British \xC2\xB7 6WwXjDDEMyNmFG95zycZ" },
        { "elevenlabs", "WQP7cQUF5aAS6Axh5yaa", "Elara \xC2\xB7 WQP7cQUF5aAS6Axh5yaa" },
        { "elevenlabs", "BFd5oBc2DDna33pSi4Gf", "Alicia \xC2\xB7 BFd5oBc2DDna33pSi4Gf" },
        { "openai", "voice_1787", "voice_1787" },
        { "mistral", "other", "other" },
        { "mistral", "", "" },
    };
    char out[200], id[64];
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        voice_list_seed_shown(k[i].p, k[i].id, out, sizeof out);
        ASSERT_STR_EQ(out, k[i].want);
        ASSERT_EQ(voice_list_value(out, id, sizeof id), 1);
        ASSERT_STR_EQ(id, k[i].id);
    }
    /* every Mistral and ElevenLabs seed has a name */
    static const char *const named[] = { "mistral", "elevenlabs" };
    for (size_t n = 0; n < 2; n++) {
        const VoiceAisProvider *p = voice_ais_provider_find(named[n]);
        for (size_t i = 0; p->voices[i]; i++) {
            voice_list_seed_shown(p->id, p->voices[i], out, sizeof out);
            ASSERT_TRUE(strcmp(out, p->voices[i]) != 0);
        }
    }
    /* the combo's strings: seeds, then a fetched list holding one of them */
    VoiceListAsk a;
    memset(&a, 0, sizeof a);
    snprintf(a.provider, sizeof a.provider, "mistral");
    a.row = VL_ROW_TTS_VOICE;
    static const char *const seeds[] = { "voice_1787", NULL };
    char buf[400];
    ASSERT_EQ(voice_list_merge(&a, VL_ROW_TTS_VOICE, NULL, seeds, buf, sizeof buf), 1);
    ASSERT_STR_EQ(buf, "Mary, English (UK) \xC2\xB7 voice_1787");
    VoiceListEntry e[2];
    memset(e, 0, sizeof e);
    snprintf(e[0].id, sizeof e[0].id, "voice_1787");
    snprintf(e[1].id, sizeof e[1].id, "new-one");
    VoiceList l = { e, 2, 2 };
    ASSERT_EQ(voice_list_merge(&a, VL_ROW_TTS_VOICE, &l, seeds, buf, sizeof buf), 2);
    ASSERT_STR_EQ(buf, "Mary, English (UK) \xC2\xB7 voice_1787");
    ASSERT_STR_EQ(buf + strlen(buf) + 1, "new-one");
    /* a model row is never renamed */
    ASSERT_EQ(voice_list_merge(&a, VL_ROW_TTS_MODEL, NULL, seeds, buf, sizeof buf), 1);
    ASSERT_STR_EQ(buf, "voice_1787");
    TEST_END();
}
