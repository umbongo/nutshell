/* tests/test_voice_ais_shapes.c -- the speech auth lines and shape headers. */
#include "test_framework.h"
#include "config.h"
#include "voice_aispeech.h"
#include "voice_ais_shapes.h"
#include "secure_zero.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int test_vais_auth_line(void)
{
    TEST_BEGIN();
    static const struct { VoiceAisAuth a; const char *want; } c[] = {
        {VAIS_AUTH_BEARER, "Authorization: Bearer k1"},
        {VAIS_AUTH_GOOG, "x-goog-api-key: k1"},
        {VAIS_AUTH_AZURE, "Ocp-Apim-Subscription-Key: k1"},
        {VAIS_AUTH_XI, "xi-api-key: k1"},
    };
    for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        size_t cap = 0;
        char *l = voice_ais_auth_line(c[i].a, "k1", &cap);
        ASSERT_NOT_NULL(l);
        if (!l) continue;
        ASSERT_STR_EQ(l, c[i].want);
        ASSERT_TRUE(cap >= strlen(l) + 1);
        free(l);
    }
    TEST_END();
}

int test_vais_auth_line_refuses(void)
{
    TEST_BEGIN();
    static const char *const bad[] = {NULL, "", "a\r\nX: y", "a\tb", "a\x7f"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        size_t cap = 99;
        ASSERT_NULL(voice_ais_auth_line(VAIS_AUTH_BEARER, bad[i], &cap));
        ASSERT_EQ(cap, (size_t)0);
    }
    TEST_END();
}

int test_vais_shape_headers(void)
{
    TEST_BEGIN();
    const char *h[4];
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_MISTRAL, h, 4), (size_t)1);
    ASSERT_STR_EQ(h[0], "Accept: text/event-stream");
    ASSERT_NULL(h[1]);
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_OPENAI, h, 4), (size_t)0);
    ASSERT_NULL(h[0]);
    /* cap == 1: room for the terminator only, so no header is added */
    h[0] = "x";
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_MISTRAL, h, 1), (size_t)0);
    ASSERT_NULL(h[0]);
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_MISTRAL, h, 0), (size_t)0);
    TEST_END();
}

int test_vais_key_header_safe(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_key_header_safe("sk-abc123"), 1);
    static const char *const refused[] = {NULL, "", "a\r\nX: y", "a\tb", "a\x7f"};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        ASSERT_EQ(voice_ais_key_header_safe(refused[i]), 0);
        /* a refusal and a safe key agree with the auth line */
        size_t cap = 99;
        ASSERT_NULL(voice_ais_auth_line(VAIS_AUTH_XI, refused[i], &cap));
        ASSERT_EQ(cap, (size_t)0);
    }
    size_t cap = 0;
    char *l = voice_ais_auth_line(VAIS_AUTH_XI, "sk-abc123", &cap);
    ASSERT_NOT_NULL(l);
    free(l);
    TEST_END();
}

/* ---- request bodies, the OpenAI group ---- */

static const char k_nasty[] =
    "He said \"hi\" \\ \x01\t & <b> 'q' [x] caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD";

static void shapes_settings(Settings *s, const char *provider, const char *model,
                            const char *voice, const char *style)
{
    memset(s, 0, sizeof *s);
    snprintf(s->voice_tts_provider, sizeof s->voice_tts_provider, "%s", provider);
    snprintf(s->voice_ai_tts_model, sizeof s->voice_ai_tts_model, "%s", model);
    snprintf(s->voice_ai_voice, sizeof s->voice_ai_voice, "%s", voice);
    snprintf(s->voice_ai_style, sizeof s->voice_ai_style, "%s", style);
    snprintf(s->tts_api_key, sizeof s->tts_api_key, "k");
    voice_ais_binding(s, s->tts_api_key_for, sizeof s->tts_api_key_for);
}

int test_vais_body_openai_gpt_style(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "openai", "gpt-4o-mini-tts", "marin", "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ(t.send_instructions, 1);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"model\":\"gpt-4o-mini-tts\",\"voice\":\"marin\",\"input\":\"Hello.\","
                         "\"response_format\":\"wav\",\"instructions\":\"calm\"}");
        free(b);
    }
    TEST_END();
}

int test_vais_resolve_openai_tts1_no_instructions(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "openai", "tts-1", "marin", "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ(t.send_instructions, 0);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "instructions") == NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_siliconflow(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "siliconflow", "FunAudioLLM/CosyVoice2-0.5B", "anna", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"model\":\"FunAudioLLM/CosyVoice2-0.5B\","
                         "\"voice\":\"FunAudioLLM/CosyVoice2-0.5B:anna\",\"input\":\"Hello.\","
                         "\"response_format\":\"wav\",\"sample_rate\":24000}");
        free(b);
    }
    /* the composed voice is never stored */
    ASSERT_STR_EQ(t.voice, "anna");
    shapes_settings(&s, "siliconflow", "FunAudioLLM/CosyVoice2-0.5B", "speech:my-voice:abc", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"voice\":\"speech:my-voice:abc\"") != NULL);
        free(b);
    }
    TEST_END();
}

/* The body's capacity counts the composed voice's second copy of the model: a long model of
 * bytes that all escape to six used to overrun the estimate and return NULL. */
int test_vais_body_siliconflow_long_escaped_model(void)
{
    TEST_BEGIN();
    VoiceAisTarget t;
    memset(&t, 0, sizeof t);
    t.shape = VAIS_SHAPE_OPENAI;
    t.flags = VAIS_F_RATE_24K | VAIS_F_MODEL_VOICE;
    memset(t.model, 0x01, 200);
    snprintf(t.voice, sizeof t.voice, "v");
    size_t n = 0;
    char *b = voice_ais_body(&t, "x", 1, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_EQ(strlen(b), n);
        ASSERT_TRUE(strstr(b, ",\"sample_rate\":24000}") != NULL);
        /* the model appears twice: as the model and inside the composed voice */
        size_t hits = 0;
        for (const char *q = b; (q = strstr(q, "\\u0001")) != NULL; q += 6) hits++;
        ASSERT_EQ(hits, (size_t)400);
        secure_zero(b, n);
        free(b);
    }
    TEST_END();
}

int test_vais_resolve_siliconflow_no_style(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "siliconflow", "FunAudioLLM/CosyVoice2-0.5B", "anna", "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ(t.send_instructions, 0);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "instructions") == NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_openai_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "openai", "gpt-4o-mini-tts", "marin", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"input\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & <b> 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\",") != NULL);
        free(b);
    }
    TEST_END();
}

/* ---- Azure: the SSML body, the locale, headers and content type ---- */

int test_vais_body_azure(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "azure", "", "", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.voice, "en-GB-SoniaNeural");
    ASSERT_STR_EQ(t.lang, "en-GB");
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hello.", 6, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "<speak version='1.0' xml:lang='en-GB'>"
                         "<voice name='en-GB-SoniaNeural'>Hello.</voice></speak>");
        ASSERT_EQ(n, strlen(b));
        free(b);
    }
    TEST_END();
}

int test_vais_body_azure_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "azure", "", "", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        /* \x01 became a space, the tab stays, [ ] became ( ) */
        ASSERT_STR_EQ(b, "<speak version='1.0' xml:lang='en-GB'><voice name='en-GB-SoniaNeural'>"
                         "He said &quot;hi&quot; \\ " " " "\t" " &amp; &lt;b&gt; &apos;q&apos; (x) "
                         "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD</voice></speak>");
        free(b);
    }
    /* the other controls: LF and CR stay, 0x1F and 0x00-range bytes become spaces */
    b = voice_ais_body(&t, "a\nb\rc\x1f" "d", 7, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, ">a\nb\rc d</voice>") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_azure_voice_escaped(void)
{
    TEST_BEGIN();
    VoiceAisTarget t;
    memset(&t, 0, sizeof t);
    t.shape = VAIS_SHAPE_AZURE;
    snprintf(t.voice, sizeof t.voice, "a'b");
    snprintf(t.lang, sizeof t.lang, "en-US");
    char *b = voice_ais_body(&t, "x", 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "name='a&apos;b'") != NULL);
        free(b);
    }
    /* a CR or LF in the voice is still refused */
    snprintf(t.voice, sizeof t.voice, "a\nb");
    ASSERT_NULL(voice_ais_body(&t, "x", 1, NULL));
    TEST_END();
}

int test_vais_voice_locale(void)
{
    TEST_BEGIN();
    static const struct { const char *voice, *want; } yes[] = {
        {"en-GB-SoniaNeural", "en-GB"},
        {"en-GB-Ada:DragonHDLatestNeural", "en-GB"},
        {"cmn-CN-Wavenet-A", "cmn-CN"},
        {"zh-CN-XiaoxiaoNeural", "zh-CN"},
    };
    for (size_t i = 0; i < sizeof yes / sizeof yes[0]; i++) {
        char o[16] = "";
        ASSERT_EQ(voice_ais_voice_locale(yes[i].voice, o, sizeof o), 1);
        ASSERT_STR_EQ(o, yes[i].want);
    }
    static const char *const no[] = {"Kore", "en-GB", "e-GB-X", "english-GB-X", "", "en-G-X",
                                     "en-GB-", "e1-GB-X", "en-G_-X"};
    for (size_t i = 0; i < sizeof no / sizeof no[0]; i++) {
        char o[16] = "zz";
        ASSERT_EQ(voice_ais_voice_locale(no[i], o, sizeof o), 0);
    }
    char small[5];
    ASSERT_EQ(voice_ais_voice_locale("en-GB-X", small, sizeof small), 0);   /* "en-GB" needs 6 */
    ASSERT_EQ(voice_ais_voice_locale(NULL, small, sizeof small), 0);
    TEST_END();
}

int test_vais_shape_headers_azure(void)
{
    TEST_BEGIN();
    const char *h[4];
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_AZURE, h, 4), (size_t)1);
    ASSERT_STR_EQ(h[0], "X-Microsoft-OutputFormat: riff-24khz-16bit-mono-pcm");
    ASSERT_NULL(h[1]);
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_AZURE, h, 1), (size_t)0);
    TEST_END();
}

int test_vais_content_type(void)
{
    TEST_BEGIN();
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_AZURE), "application/ssml+xml");
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_OPENAI), "application/json");
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_MISTRAL), "application/json");
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_ELEVEN), "application/json");
    TEST_END();
}

/* ---- ElevenLabs: the JSON body and the raw PCM decoder mode ---- */

int test_vais_body_eleven(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "elevenlabs", "", "", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hello.", 6, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"text\":\"Hello.\",\"model_id\":\"eleven_flash_v2_5\"}");
        ASSERT_EQ(n, strlen(b));
        free(b);
    }
    /* the brackets map as everywhere else; the style is never sent */
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    b = voice_ais_body(&t, "a [b] c", 7, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"text\":\"a (b) c\",\"model_id\":\"eleven_flash_v2_5\"}");
        free(b);
    }
    TEST_END();
}

int test_vais_body_eleven_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "elevenlabs", "", "", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"text\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & <b> 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\",\"model_id\":") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_shape_decoder(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_shape_decoder(VAIS_SHAPE_ELEVEN), VWS_RAW_S16_MONO);
    ASSERT_EQ(voice_ais_shape_decoder(VAIS_SHAPE_OPENAI), VWS_RAW_NONE);
    ASSERT_EQ(voice_ais_shape_decoder(VAIS_SHAPE_MISTRAL), VWS_RAW_NONE);
    ASSERT_EQ(voice_ais_shape_decoder(VAIS_SHAPE_AZURE), VWS_RAW_NONE);
    TEST_END();
}

/* Maintainer ruling 2026-12-06: a 69-byte SiliconFlow uploaded voice id reaches the body whole. */
int test_vais_body_siliconflow_uploaded_voice_69(void)
{
    TEST_BEGIN();
    static const char id[] = "speech:your-voice-name:cm04pf7az00061413w7kz5qxs:mjtkgbyuunvtybnsvbxd";
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "siliconflow", "FunAudioLLM/CosyVoice2-0.5B", id, "");
    ASSERT_STR_EQ(s.voice_ai_voice, id);
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.voice, id);
    char *b = voice_ais_body(&t, "Hi", 2, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"voice\":\"speech:your-voice-name:cm04pf7az00061413w7kz5qxs:mjtkgbyuunvtybnsvbxd\",") != NULL);
        free(b);
    }
    TEST_END();
}

/* ---- Google Cloud TTS and the WHOLE-JSON reader (Part B, task B2) ---- */

int test_vais_body_google(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "google", "", "en-GB-Neural2-A", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.lang, "en-GB");
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"input\":{\"text\":\"Hello.\"},\"voice\":{\"languageCode\":\"en-GB\","
                         "\"name\":\"en-GB-Neural2-A\"},\"audioConfig\":{\"audioEncoding\":"
                         "\"LINEAR16\",\"sampleRateHertz\":24000}}");
        free(b);
    }
    TEST_END();
}

int test_vais_body_google_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "google", "", "", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"input\":{\"text\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & <b> 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\"},\"voice\":{") != NULL);
        free(b);
    }
    /* a voice past its locale may carry " and \: both are escaped in "name" */
    shapes_settings(&s, "google", "", "en-GB-a\"b\\c", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.lang, "en-GB");
    b = voice_ais_body(&t, "Hi", 2, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"languageCode\":\"en-GB\",\"name\":\"en-GB-a\\\"b\\\\c\"}") != NULL);
        free(b);
    }
    TEST_END();
}

static unsigned char *whole_read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char *b = (unsigned char *)malloc(1 << 16);
    size_t n = b ? fread(b, 1, 1 << 16, f) : 0;
    /* a file past 64 KiB fails the test loudly (NULL) instead of being cut */
    if (b && fgetc(f) != EOF) { free(b); b = NULL; n = 0; }
    fclose(f);
    *len = n;
    return b;
}

/* Feeds `data` in pieces of `piece`, takes the audio and decodes it; frames, or -1. */
static long whole_decode_shape(VoiceAisShape shape, const unsigned char *data, size_t len,
                               size_t piece, int *finish_ok)
{
    VoiceAisWhole w;
    voice_ais_whole_init(&w, shape, 0);
    for (size_t off = 0; off < len; off += piece) {
        size_t k = len - off < piece ? len - off : piece;
        if (voice_ais_whole_feed(&w, (const char *)data + off, k)) break;
    }
    size_t alen = 0;
    long hr = 99;
    unsigned char *audio = voice_ais_whole_audio(&w, &alen, &hr);
    long frames = -1;
    if (finish_ok) *finish_ok = 0;
    if (audio) {
        VoiceWavStream ws;
        static int16_t out[4096];
        voice_wavs_init(&ws, VWS_RAW_NONE);
        for (size_t off = 0; off < alen; off += 4096) {
            size_t k = alen - off < 4096 ? alen - off : 4096;
            voice_wavs_feed(&ws, audio + off, k, out, voice_wavs_out_max(k));
        }
        if (finish_ok) *finish_ok = voice_wavs_finish_ok(&ws);
        frames = (long)voice_wavs_frames(&ws);
        secure_zero(audio, alen);
        free(audio);
    }
    voice_ais_whole_free(&w);
    return frames;
}

static long whole_decode(const unsigned char *data, size_t len, size_t piece, int *finish_ok)
{
    return whole_decode_shape(VAIS_SHAPE_GOOGLE, data, len, piece, finish_ok);
}

int test_vais_whole_google_fixture(void)
{
    TEST_BEGIN();
    size_t len = 0;
    unsigned char *fx = whole_read_file("tests/fixtures/voice_tts/provisional_google.json", &len);
    ASSERT_NOT_NULL(fx);
    if (fx) {
        int ok = 0;
        ASSERT_EQ(whole_decode(fx, len, 1, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        ASSERT_EQ(whole_decode(fx, len, 4095, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        free(fx);
    }
    TEST_END();
}

/* The growth path of the reader (the first block is 4,096 bytes): a reply of more than 8 KB,
 * the fixture behind a long "x" member, fed in small pieces under the default limit. */
int test_vais_whole_grows_past_8k(void)
{
    TEST_BEGIN();
    size_t len = 0;
    unsigned char *fx = whole_read_file("tests/fixtures/voice_tts/provisional_google.json", &len);
    ASSERT_NOT_NULL(fx);
    ASSERT_TRUE(len > 2 && fx != NULL && memcmp(fx, "{\"", 2) == 0);
    if (fx && len > 2) {
        static const char head[] = "{\"x\":\"";
        const size_t pad = 9000, hl = sizeof head - 1;
        const size_t total = hl + pad + 2 + (len - 1);
        unsigned char *big = (unsigned char *)malloc(total);
        ASSERT_NOT_NULL(big);
        if (big) {
            memcpy(big, head, hl);
            memset(big + hl, 'a', pad);
            memcpy(big + hl + pad, "\",", 2);
            memcpy(big + hl + pad + 2, fx + 1, len - 1);   /* the fixture's own members */
            ASSERT_TRUE(total > 8192);
            int ok = 0;
            ASSERT_EQ(whole_decode(big, total, 1000, &ok), 1200L);
            ASSERT_EQ(ok, 1);
            ASSERT_EQ(whole_decode(big, total, 7, &ok), 1200L);
            ASSERT_EQ(ok, 1);
            free(big);
        }
    }
    free(fx);
    TEST_END();
}

int test_vais_whole_cap(void)
{
    TEST_BEGIN();
    VoiceAisWhole w;
    static char blob[1001];
    memset(blob, 'a', sizeof blob);
    voice_ais_whole_init(&w, VAIS_SHAPE_GOOGLE, 1000);
    ASSERT_EQ(voice_ais_whole_feed(&w, blob, 1000), 0);
    ASSERT_EQ(w.over, 0);
    ASSERT_EQ(voice_ais_whole_feed(&w, blob, 1), 1);
    ASSERT_EQ(w.over, 1);
    size_t alen = 7;
    long hr = 0;
    ASSERT_NULL(voice_ais_whole_audio(&w, &alen, &hr));
    ASSERT_EQ(hr, VOICE_AIS_HR_STREAM);
    voice_ais_whole_free(&w);
    voice_ais_whole_init(&w, VAIS_SHAPE_GOOGLE, 1000);
    ASSERT_EQ(voice_ais_whole_feed(&w, blob, 999), 0);
    ASSERT_EQ(voice_ais_whole_feed(&w, blob, 1), 0);
    ASSERT_EQ(w.over, 0);
    ASSERT_EQ(w.len, (size_t)1000);
    voice_ais_whole_free(&w);
    TEST_END();
}

int test_vais_whole_cap_values(void)
{
    TEST_BEGIN();
    ASSERT_EQ(VOICE_AIS_WHOLE_CAP_B64, 19265536u);
    ASSERT_EQ(VOICE_AIS_WHOLE_CAP_HEX, 28865536u);
    ASSERT_EQ(voice_ais_whole_cap(VAIS_SHAPE_GOOGLE), (size_t)VOICE_AIS_WHOLE_CAP_B64);
    ASSERT_EQ(voice_ais_whole_cap(VAIS_SHAPE_OPENAI), (size_t)0);
    ASSERT_EQ(voice_ais_whole_cap(VAIS_SHAPE_MISTRAL), (size_t)0);
    TEST_END();
}

/* 1 when the body gives no audio and VOICE_AIS_HR_STREAM. */
static int whole_expect_fail(const char *json)
{
    VoiceAisWhole w;
    voice_ais_whole_init(&w, VAIS_SHAPE_GOOGLE, 0);
    voice_ais_whole_feed(&w, json, strlen(json));
    size_t alen = 5;
    long hr = 0;
    unsigned char *a = voice_ais_whole_audio(&w, &alen, &hr);
    const int ok = a == NULL && hr == VOICE_AIS_HR_STREAM;
    if (a) free(a);
    voice_ais_whole_free(&w);
    return ok;
}

int test_vais_whole_empty_audio_fails(void)
{
    TEST_BEGIN();
    ASSERT_EQ(whole_expect_fail("{\"audioContent\":\"\"}"), 1);
    ASSERT_EQ(whole_expect_fail("{}"), 1);
    ASSERT_EQ(whole_expect_fail("{\"audioContent\":\"@@@\"}"), 1);
    ASSERT_EQ(whole_expect_fail("{\"error\":{\"code\":400}}"), 1);
    /* a bare 44-byte header decodes, and the decoder says it holds no audio */
    const char *hdr = "{\"audioContent\":\"UklGRoQJAABXQVZFZm10IBAAAAABAAEAwF0AAIC7AAACABAAZGF0YQAAAAA=\"}";
    int ok = 1;
    ASSERT_EQ(whole_decode((const unsigned char *)hdr, strlen(hdr), 4095, &ok), 0L);
    ASSERT_EQ(ok, 0);
    TEST_END();
}

int test_vais_shape_reader_and_name(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_shape_reader(VAIS_SHAPE_OPENAI), VAIS_READ_RAW);
    ASSERT_EQ(voice_ais_shape_reader(VAIS_SHAPE_MISTRAL), VAIS_READ_SSE);
    ASSERT_EQ(voice_ais_shape_reader(VAIS_SHAPE_AZURE), VAIS_READ_RAW);
    ASSERT_EQ(voice_ais_shape_reader(VAIS_SHAPE_ELEVEN), VAIS_READ_RAW);
    ASSERT_EQ(voice_ais_shape_reader(VAIS_SHAPE_GOOGLE), VAIS_READ_WHOLE);
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_OPENAI), "openai");
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_MISTRAL), "mistral");
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_AZURE), "azure");
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_ELEVEN), "eleven");
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_GOOGLE), "google");
    const char *h[4];
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_GOOGLE, h, 4), (size_t)0);
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_GOOGLE), "application/json");
    ASSERT_EQ(voice_ais_shape_decoder(VAIS_SHAPE_GOOGLE), VWS_RAW_NONE);
    TEST_END();
}

/* ---- Google Gemini through the Interactions API (Part B, task B3) ---- */

int test_vais_body_gemini(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "gemini", "gemini-3.8-flash-tts", "Kore", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"model\":\"gemini-3.8-flash-tts\",\"input\":[{\"type\":\"user_input\","
                         "\"content\":[{\"type\":\"text\",\"text\":\"Hello.\"}]}],"
                         "\"response_format\":{\"type\":\"audio\",\"mime_type\":\"audio/wav\"},"
                         "\"generation_config\":{\"speech_config\":[{\"voice\":\"Kore\"}]}}");
        free(b);
    }
    TEST_END();
}

int test_vais_body_gemini_style(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "gemini", "gemini-3.8-flash-tts", "Kore", "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ(t.send_instructions, 1);
    char *b = voice_ais_body(&t, "Hello.", 6, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"type\":\"text\",\"text\":\"Hello.\",\"annotations\":"
                              "[{\"type\":\"speech_metadata\",\"style\":\"calm\"}]}]}]") != NULL);
        free(b);
    }
    /* a style with a quote and a backslash is escaped */
    shapes_settings(&s, "gemini", "gemini-3.8-flash-tts", "Kore", "say \"x\\y\"");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    b = voice_ais_body(&t, "Hi", 2, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"style\":\"say \\\"x\\\\y\\\"\"}]") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_gemini_angles(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    static const char text[] = "a <sigh> [b]";
    shapes_settings(&s, "gemini", "gemini-3.8-flash-tts", "Kore", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, text, sizeof text - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"text\":\"a (sigh) (b)\"") != NULL);
        ASSERT_TRUE(strchr(b, '<') == NULL && strchr(b, '>') == NULL);
        free(b);
    }
    shapes_settings(&s, "openai", "gpt-4o-mini-tts", "marin", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    b = voice_ais_body(&t, text, sizeof text - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"input\":\"a <sigh> (b)\"") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_gemini_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "gemini", "gemini-3.8-flash-tts", "Kore", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"text\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & (b) 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\"}]}]") != NULL);
        free(b);
    }
    /* a model and a voice holding " and \: both escaped */
    shapes_settings(&s, "gemini", "m\"o\\d", "Ko\"re\\", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    b = voice_ais_body(&t, "Hi", 2, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"model\":\"m\\\"o\\\\d\",") != NULL);
        ASSERT_TRUE(strstr(b, "\"voice\":\"Ko\\\"re\\\\\"}]}}") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_whole_gemini_fixture(void)
{
    TEST_BEGIN();
    size_t len = 0;
    unsigned char *fx = whole_read_file("tests/fixtures/voice_tts/provisional_gemini.json", &len);
    ASSERT_NOT_NULL(fx);
    if (fx) {
        int ok = 0;
        ASSERT_EQ(whole_decode_shape(VAIS_SHAPE_GEMINI, fx, len, 1, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        ASSERT_EQ(whole_decode_shape(VAIS_SHAPE_GEMINI, fx, len, 4095, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        free(fx);
    }
    TEST_END();
}

/* 1 when the shape's reader gives no audio and VOICE_AIS_HR_STREAM for `json`. */
static int whole_expect_fail_shape(VoiceAisShape shape, const char *json)
{
    VoiceAisWhole w;
    voice_ais_whole_init(&w, shape, 0);
    voice_ais_whole_feed(&w, json, strlen(json));
    size_t alen = 5;
    long hr = 0;
    unsigned char *a = voice_ais_whole_audio(&w, &alen, &hr);
    const int ok = a == NULL && hr == VOICE_AIS_HR_STREAM;
    if (a) free(a);
    voice_ais_whole_free(&w);
    return ok;
}

int test_vais_whole_gemini_later_audio(void)
{
    TEST_BEGIN();
    /* a text-only model_output step, then one with audio: the audio step is read (spec 6.3) */
    const char *json =
        "{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"text\",\"text\":\"a\"}]},"
        "{\"type\":\"model_output\",\"content\":[{\"type\":\"audio\",\"data\":\"AAAA\"}]}]}";
    VoiceAisWhole w;
    voice_ais_whole_init(&w, VAIS_SHAPE_GEMINI, 0);
    ASSERT_EQ(voice_ais_whole_feed(&w, json, strlen(json)), 0);
    size_t n = 0;
    long hr = 99;
    unsigned char *a = voice_ais_whole_audio(&w, &n, &hr);
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(hr, 0L);
    ASSERT_EQ((long)n, 3L);
    if (a) { secure_zero(a, n); free(a); }
    voice_ais_whole_free(&w);
    TEST_END();
}

int test_vais_whole_gemini_no_audio(void)
{
    TEST_BEGIN();
    /* a model_output with only text */
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI,
        "{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"text\",\"text\":\"hi\"}]}]}"), 1);
    /* audio in a step that is not model_output (the first one is user_input) */
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI,
        "{\"steps\":[{\"type\":\"user_input\",\"content\":[{\"type\":\"audio\",\"data\":\"AAAA\"}]}]}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI, "{\"steps\":[]}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI, "{}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI, "{\"error\":{\"code\":400}}"), 1);
    /* an audio item with an empty or undecodable data */
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI,
        "{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"audio\",\"data\":\"\"}]}]}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI,
        "{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"audio\",\"data\":\"@@@\"}]}]}"), 1);
    /* no model_output step has an audio item: still a failure */
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_GEMINI,
        "{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"text\",\"text\":\"a\"}]},"
        "{\"type\":\"model_output\",\"content\":[{\"type\":\"text\",\"text\":\"b\"}]}]}"), 1);
    TEST_END();
}

/* ---- MiniMax ---- */

int test_vais_body_minimax(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "minimax", "speech-2.8-turbo", "English_Graceful_Lady", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ((int)t.shape, (int)VAIS_SHAPE_MINIMAX);
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hello.", 6, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"model\":\"speech-2.8-turbo\",\"text\":\"Hello.\",\"stream\":false,"
                         "\"output_format\":\"hex\",\"voice_setting\":{\"voice_id\":\"English_Graceful_Lady\"},"
                         "\"audio_setting\":{\"format\":\"wav\",\"sample_rate\":24000,\"channel\":1}}");
        ASSERT_EQ((long)n, (long)strlen(b));
        ASSERT_TRUE(strstr(b, "\"url\"") == NULL);
        free(b);
    }
    ASSERT_EQ((int)voice_ais_shape_reader(VAIS_SHAPE_MINIMAX), (int)VAIS_READ_WHOLE);
    ASSERT_EQ((long)voice_ais_whole_cap(VAIS_SHAPE_MINIMAX), (long)VOICE_AIS_WHOLE_CAP_HEX);
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_MINIMAX), "minimax");
    TEST_END();
}

int test_vais_body_minimax_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "minimax", "m\"o\\d", "Chinese (Mandarin)_Lyr\"i\\c", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"model\":\"m\\\"o\\\\d\",\"text\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & <b> 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\",\"stream\":false") != NULL);
        ASSERT_TRUE(strstr(b, "\"voice_id\":\"Chinese (Mandarin)_Lyr\\\"i\\\\c\"}") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_body_qwen(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "qwen", "qwen3-tts-flash", "Cherry", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_EQ((int)t.shape, (int)VAIS_SHAPE_QWEN);
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hello.", 6, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_STR_EQ(b, "{\"model\":\"qwen3-tts-flash\",\"input\":{\"text\":\"Hello.\",\"voice\":\"Cherry\"}}");
        ASSERT_EQ((long)n, (long)strlen(b));
        free(b);
    }
    /* the bracket mapping applies */
    b = voice_ais_body(&t, "a [b] c", 7, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "\"text\":\"a (b) c\"") != NULL);
        free(b);
    }
    ASSERT_EQ((int)voice_ais_shape_reader(VAIS_SHAPE_QWEN), (int)VAIS_READ_SSE);
    ASSERT_EQ((int)voice_ais_shape_decoder(VAIS_SHAPE_QWEN), (int)VWS_RAW_S16_MONO);
    ASSERT_STR_EQ(voice_ais_shape_name(VAIS_SHAPE_QWEN), "qwen");
    ASSERT_STR_EQ(voice_ais_shape_content_type(VAIS_SHAPE_QWEN), "application/json");
    TEST_END();
}

int test_vais_body_qwen_nasty(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    shapes_settings(&s, "qwen", "m\"o\\d", "Che\"r\\ry", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    char *b = voice_ais_body(&t, k_nasty, sizeof k_nasty - 1, NULL);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_TRUE(strstr(b, "{\"model\":\"m\\\"o\\\\d\",\"input\":{\"text\":\"He said \\\"hi\\\" \\\\ \\u0001\\t & <b> 'q' (x) "
                              "caf\xC3\xA9 \xE4\xBD\xA0\xE5\xA5\xBD\",\"voice\":\"Che\\\"r\\\\ry\"}}") != NULL);
        free(b);
    }
    TEST_END();
}

int test_vais_shape_headers_qwen(void)
{
    TEST_BEGIN();
    const char *h[4];
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_QWEN, h, 4), (size_t)1);
    ASSERT_STR_EQ(h[0], "X-DashScope-SSE: enable");
    ASSERT_NULL(h[1]);
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_QWEN, h, 1), (size_t)0);
    TEST_END();
}

int test_vais_whole_minimax_fixture(void)
{
    TEST_BEGIN();
    size_t len = 0;
    unsigned char *fx = whole_read_file("tests/fixtures/voice_tts/provisional_minimax.json", &len);
    ASSERT_NOT_NULL(fx);
    if (fx) {
        int ok = 0;
        ASSERT_EQ(whole_decode_shape(VAIS_SHAPE_MINIMAX, fx, len, 1, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        ASSERT_EQ(whole_decode_shape(VAIS_SHAPE_MINIMAX, fx, len, 4095, &ok), 1200L);
        ASSERT_EQ(ok, 1);
        free(fx);
    }
    TEST_END();
}

int test_vais_whole_minimax_hex_bad(void)
{
    TEST_BEGIN();
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_MINIMAX,
        "{\"data\":{\"audio\":\"abc\"},\"base_resp\":{\"status_code\":0}}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_MINIMAX,
        "{\"data\":{\"audio\":\"00zz\"},\"base_resp\":{\"status_code\":0}}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_MINIMAX,
        "{\"data\":{\"audio\":\"\"},\"base_resp\":{\"status_code\":0}}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_MINIMAX, "{\"data\":{}}"), 1);
    ASSERT_EQ(whole_expect_fail_shape(VAIS_SHAPE_MINIMAX, "{}"), 1);
    TEST_END();
}

static long whole_hr_shape(VoiceAisShape shape, const char *json)
{
    VoiceAisWhole w;
    voice_ais_whole_init(&w, shape, 0);
    voice_ais_whole_feed(&w, json, strlen(json));
    size_t n = 0;
    long hr = 99;
    unsigned char *a = voice_ais_whole_audio(&w, &n, &hr);
    if (a) { secure_zero(a, n); free(a); }
    voice_ais_whole_free(&w);
    return hr;
}

int test_vais_whole_minimax_code(void)
{
    TEST_BEGIN();
    size_t len = 0;
    unsigned char *fx = whole_read_file("tests/fixtures/voice_tts/provisional_minimax_error.json", &len);
    ASSERT_NOT_NULL(fx);
    if (fx) {
        char *z = (char *)malloc(len + 1);
        if (z) {
            memcpy(z, fx, len);
            z[len] = '\0';
            ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, z), VOICE_AIS_HR_CODE_KEY(1004));
            free(z);
        }
        free(fx);
    }
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":1002}}"),
              VOICE_AIS_HR_CODE_BUSY(1002));
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":2013}}"),
              VOICE_AIS_HR_CODE_REQ(2013));
    /* a code past 99999 is clamped, and an error code wins over audio in the same reply */
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":123456789}}"),
              VOICE_AIS_HR_CODE_REQ(99999));
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":4294968300}}"),
              VOICE_AIS_HR_CODE_REQ(99999));
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX,
        "{\"base_resp\":{\"status_code\":123456789012345678901234567890}}"), VOICE_AIS_HR_CODE_REQ(99999));
    /* a negative code is out of range too */
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":-5}}"),
              VOICE_AIS_HR_CODE_REQ(99999));
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX,
        "{\"data\":{\"audio\":\"00\"},\"base_resp\":{\"status_code\":1004}}"), VOICE_AIS_HR_CODE_KEY(1004));
    /* success status with no audio is a broken stream, not a code */
    ASSERT_EQ(whole_hr_shape(VAIS_SHAPE_MINIMAX, "{\"base_resp\":{\"status_code\":0}}"), VOICE_AIS_HR_STREAM);
    TEST_END();
}
