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
