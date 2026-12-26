/* tests/test_voice_aispeech.c -- AI speech in core: providers, targets, bound keys,
 * request bodies, Mistral's event parser, failure classes and the offset map. */
#include "test_framework.h"
#include "config.h"
#include "voice_aispeech.h"
#include "voice_ais_shapes.h"
#include "voice_config.h"
#include "sse_line.h"
#include "base64.h"
#include "json_parser.h"
#include "net_guard.h"
#include "secure_zero.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIX_WAV  "tests/fixtures/voice_tts/provisional_mistral_wav.sse"
#define FIX_ERR  "tests/fixtures/voice_tts/provisional_mistral_error.sse"
#define CAP_WAV  "tests/fixtures/voice_tts/mistral_stream_wav.sse"
#define CAP_PCM  "tests/fixtures/voice_tts/mistral_stream_pcm.sse"
#define CAP_ERR  "tests/fixtures/voice_tts/mistral_error_bad_voice.sse"

static void base_settings(Settings *s)
{
    memset(s, 0, sizeof *s);
    snprintf(s->voice_tts_provider, sizeof s->voice_tts_provider, "mistral");
    snprintf(s->voice_stt_provider, sizeof s->voice_stt_provider, "openai");
}

static void set_custom(Settings *s, const char *url, const char *model, const char *voice)
{
    snprintf(s->voice_tts_provider, sizeof s->voice_tts_provider, "custom");
    snprintf(s->voice_tts_url, sizeof s->voice_tts_url, "%s", url);
    snprintf(s->voice_ai_tts_model, sizeof s->voice_ai_tts_model, "%s", model);
    snprintf(s->voice_ai_voice, sizeof s->voice_ai_voice, "%s", voice);
}

/* ---- providers, resolution, keys ---- */

int test_vais_provider_table(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const VoiceAisProvider *p = voice_ais_providers(&n);
    ASSERT_TRUE(n >= 2);
    ASSERT_STR_EQ(p[0].id, "mistral");
    ASSERT_STR_EQ(p[n - 1].id, "custom");
    ASSERT_TRUE(voice_ais_provider_find("mistral") != NULL);
    ASSERT_TRUE(voice_ais_provider_find("custom") != NULL);
    ASSERT_TRUE(voice_ais_provider_find("openai") != NULL);
    ASSERT_TRUE(voice_ais_provider_find("siliconflow") != NULL);
    ASSERT_NULL(voice_ais_provider_find("groq"));
    ASSERT_NULL(voice_ais_provider_find(""));
    ASSERT_NULL(voice_ais_provider_find(NULL));
    const VoiceAisProvider *m = voice_ais_provider_find("mistral");
    ASSERT_STR_EQ(m->models[0], "voxtral-mini-tts-3-0");
    ASSERT_NULL(m->models[1]);
    ASSERT_STR_EQ(m->voices[0], "voice_1787");
    ASSERT_STR_EQ(m->voices[1], "voice_1786");
    ASSERT_STR_EQ(m->voices[2], "voice_590");
    ASSERT_STR_EQ(m->voices[3], "gb_jane_neutral");
    ASSERT_EQ(m->shape, VAIS_SHAPE_MISTRAL);
    ASSERT_EQ(m->needs_key, 1);
    const VoiceAisProvider *c = voice_ais_provider_find("custom");
    ASSERT_STR_EQ(c->models[0], "kokoro");
    ASSERT_STR_EQ(c->voices[0], "bf_emma");
    ASSERT_STR_EQ(c->voices[1], "af_heart");
    ASSERT_EQ(c->shape, VAIS_SHAPE_OPENAI);
    ASSERT_EQ(c->needs_key, 0);
    /* the gpt- rule is a table flag, on OpenAI alone */
    for (size_t i = 0; i < n; i++)
        ASSERT_EQ((p[i].flags & VAIS_F_STYLE_GPT_ONLY) != 0, strcmp(p[i].id, "openai") == 0);
    TEST_END();
}

int test_vais_resolve_mistral_defaults(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "sk-m");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.mistral.ai/v1/audio/speech");
    ASSERT_STR_EQ(t.model, "voxtral-mini-tts-3-0");
    ASSERT_STR_EQ(t.voice, "voice_1787");
    ASSERT_STR_EQ(t.provider, "mistral");
    ASSERT_STR_EQ(t.host, "api.mistral.ai");
    ASSERT_EQ(t.shape, VAIS_SHAPE_MISTRAL);
    ASSERT_EQ(t.send_instructions, 0);
    ASSERT_EQ(t.key_from, VAIS_KEY_OWN);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "sk-m");
    /* Typed values win; a typed style is never sent to Mistral. */
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "voice_590");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "m-x");
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "warm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.voice, "voice_590");
    ASSERT_STR_EQ(t.model, "m-x");
    ASSERT_EQ(t.send_instructions, 0);
    TEST_END();
}

int test_vais_resolve_custom(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    set_custom(&s, "  http://localhost:8880/v1/audio/speech/ ", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);   /* an empty key is allowed */
    ASSERT_STR_EQ(t.url, "http://localhost:8880/v1/audio/speech");
    ASSERT_STR_EQ(t.host, "localhost:8880");
    ASSERT_STR_EQ(t.provider, "custom");
    ASSERT_EQ(t.shape, VAIS_SHAPE_OPENAI);
    ASSERT_EQ(t.send_instructions, 0);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "British, calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.send_instructions, 1);
    ASSERT_STR_EQ(t.style, "British, calm");
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "   ");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.send_instructions, 0);
    set_custom(&s, "https://h.example/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://h.example/v1/audio/speech");
    ASSERT_STR_EQ(t.host, "h.example");

    set_custom(&s, "", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter the reading server address");
    set_custom(&s, "   ", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter the reading server address");
    set_custom(&s, "ftp://nope", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is not valid");
    set_custom(&s, "http://h/v1", "", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter the reading model your server uses");
    set_custom(&s, "http://h/v1", "kokoro", "");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter the voice your server uses");
    TEST_END();
}

int test_vais_unknown_provider(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    static const char *const ids[] = {"x", "groq", ""};
    for (size_t i = 0; i < 3; i++) {
        base_settings(&s);
        snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "%s", ids[i]);
        snprintf(s.tts_api_key, sizeof s.tts_api_key, "k");
        snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
        err[0] = '\0';
        ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
        ASSERT_STR_EQ(err, "The read-aloud provider is not known");
        ASSERT_EQ(voice_ais_key_shared(&s), 0);
        char b[64];
        voice_ais_binding(&s, b, sizeof b);
        ASSERT_STR_EQ(b, "");
    }
    TEST_END();
}

/* R43: a key typed for one binding is not kept once the page's binding differs, and the
 * saved key is then not offered for the new binding. */
int test_vais_key_rebind(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char typed[CFG_STR_MAX], now[CFG_STR_MAX], err[200];
    base_settings(&s);
    voice_ais_binding(&s, typed, sizeof typed);
    ASSERT_STR_EQ(typed, "mistral");
    /* unchanged binding: kept */
    voice_ais_binding(&s, now, sizeof now);
    ASSERT_EQ(voice_ais_key_still_bound(typed, now), 1);
    /* the exact scenario: key typed under Mistral, provider then Custom with a URL */
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "KEY");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "%s", typed);
    set_custom(&s, "http://some-host:8880/v1", "kokoro", "bf_emma");
    voice_ais_binding(&s, now, sizeof now);
    ASSERT_TRUE(strcmp(now, typed) != 0);
    ASSERT_EQ(voice_ais_key_still_bound(typed, now), 0);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);   /* custom needs no key */
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");                   /* not offered to the new host */
    /* typed for custom host A, URL now host B: not kept */
    char a[CFG_STR_MAX];
    set_custom(&s, "http://host-a/v1", "kokoro", "bf_emma");
    voice_ais_binding(&s, a, sizeof a);
    set_custom(&s, "http://host-b/v1", "kokoro", "bf_emma");
    voice_ais_binding(&s, now, sizeof now);
    ASSERT_EQ(voice_ais_key_still_bound(a, now), 0);
    ASSERT_EQ(voice_ais_key_still_bound(NULL, now), 0);
    ASSERT_EQ(voice_ais_key_still_bound(a, NULL), 0);
    /* the Save decision: touched and still bound writes and rebinds the key */
    int touched = 1;
    ASSERT_EQ(voice_ais_key_save_decision(&touched, a, a), 1);
    ASSERT_EQ(touched, 1);
    /* touched but rebound elsewhere: not written, and the touched flag is reset */
    ASSERT_EQ(voice_ais_key_save_decision(&touched, a, now), 0);
    ASSERT_EQ(touched, 0);
    /* untouched: nothing to write, whatever the bindings */
    ASSERT_EQ(voice_ais_key_save_decision(&touched, a, a), 0);
    ASSERT_EQ(touched, 0);
    touched = 1;
    ASSERT_EQ(voice_ais_key_save_decision(&touched, NULL, now), 0);
    ASSERT_EQ(touched, 0);
    ASSERT_EQ(voice_ais_key_save_decision(NULL, a, a), 0);
    TEST_END();
}

/* voice_ais_resolve fills t->host before a later error (the Settings privacy line reads it). */
int test_vais_resolve_host_on_error(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    base_settings(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);   /* Mistral without a key */
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    ASSERT_STR_EQ(t.host, "api.mistral.ai");
    set_custom(&s, "http://some-host:8880/v1", "", "bf_emma");   /* Custom without a model */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter the reading model your server uses");
    ASSERT_STR_EQ(t.host, "some-host:8880");
    TEST_END();
}

int test_vais_key_shared(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    base_settings(&s);
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "mistral");
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "stt-key");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_STT);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "own");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.key_from, VAIS_KEY_STT);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "stt-key");   /* the saved key is kept, unused */

    /* "Use current AI assistant" with a Custom chat at the same base. */
    base_settings(&s);
    s.voice_stt_use_ai = 1;
    snprintf(s.ai_provider, sizeof s.ai_provider, "custom");
    snprintf(s.ai_custom_url, sizeof s.ai_custom_url, "http://h/v1/chat/completions");
    snprintf(s.ai_api_key, sizeof s.ai_api_key, "chat-key");
    set_custom(&s, "http://h/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_CHAT);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.key_from, VAIS_KEY_CHAT);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "chat-key");
    /* A Mistral chat cannot lend its key: "Use current AI assistant" is not offered for it. */
    snprintf(s.ai_provider, sizeof s.ai_provider, "mistral");
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "mistral");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    TEST_END();
}

int test_vais_key_not_shared(void)
{
    TEST_BEGIN();
    static Settings s;
    base_settings(&s);                                   /* STT openai, TTS mistral */
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);

    /* Custom with different bases. */
    base_settings(&s);
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "custom");
    snprintf(s.voice_stt_url, sizeof s.voice_stt_url, "http://a/v1");
    set_custom(&s, "http://b/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    /* The same base, spelled differently, is shared. */
    snprintf(s.voice_stt_url, sizeof s.voice_stt_url, "http://b/v1/audio/transcriptions/");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_STT);

    /* An unresolved STT target means no sharing, even with the same provider id. */
    base_settings(&s);
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "custom");
    s.voice_stt_url[0] = '\0';
    set_custom(&s, "http://b/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    base_settings(&s);
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "nonesuch");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    /* Chat provider that cannot do STT. */
    base_settings(&s);
    s.voice_stt_use_ai = 1;
    snprintf(s.ai_provider, sizeof s.ai_provider, "anthropic");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    TEST_END();
}

int test_vais_key_binding(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200], b[CFG_STR_MAX];
    base_settings(&s);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "the-key");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "the-key");

    /* The same key under Custom is not used. */
    set_custom(&s, "http://a/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");

    /* A key bound to custom http://a/v1 follows only that base. */
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "custom http://a/v1");
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "custom http://a/v1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "the-key");
    snprintf(s.voice_tts_url, sizeof s.voice_tts_url, "http://b/v1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    snprintf(s.voice_tts_url, sizeof s.voice_tts_url, "http://a/v1/");   /* same base */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "the-key");

    /* Back to Mistral: the custom-bound key is not its key. */
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    /* No binding at all is no key. */
    s.tts_api_key_for[0] = '\0';
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    TEST_END();
}

/* "Too long" matters only when a key of its own is typed: a keyless Custom server, or one that
 * shares the speech-to-text key, never reads the binding. */
int test_vais_too_long_only_with_own_typed_key(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200], url[CFG_STR_MAX];
    base_settings(&s);
    memcpy(url, "http://", 7);
    memset(url + 7, 'h', 245);
    url[252] = '\0';
    set_custom(&s, url, "kokoro", "bf_emma");
    /* no key typed: usable */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    /* a typed own key cannot be bound: refused */
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "secret");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is too long");
    ASSERT_TRUE(strstr(err, "secret") == NULL);
    /* the speech-to-text key at the same base is used: usable even with an own key typed */
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "custom");
    snprintf(s.voice_stt_url, sizeof s.voice_stt_url, "%s", url);
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "stt-key");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.key_from, VAIS_KEY_STT);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "stt-key");
    TEST_END();
}

int test_vais_binding_too_long_never_matches(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200], b[CFG_STR_MAX];
    base_settings(&s);
    char url[CFG_STR_MAX];
    memcpy(url, "http://", 7);
    memset(url + 7, 'h', 245);          /* base of 252 bytes: "custom " + it is 259 */
    url[252] = '\0';
    set_custom(&s, url, "kokoro", "bf_emma");
    memset(b, 'x', sizeof b - 1);
    b[sizeof b - 1] = '\0';
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "");               /* it does not fit: nothing, never a prefix */
    /* The stored runtime field can only hold the cut-off prefix; it must not match. */
    char full[CFG_STR_MAX + 16];
    snprintf(full, sizeof full, "custom %s", url);
    memcpy(s.tts_api_key_for, full, sizeof s.tts_api_key_for - 1);
    s.tts_api_key_for[sizeof s.tts_api_key_for - 1] = '\0';
    ASSERT_EQ(strlen(s.tts_api_key_for), sizeof s.tts_api_key_for - 1);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "secret");
    /* F6: resolve used to succeed here and send with no key; now it says why it cannot. */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is too long");
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    /* A small buffer is also "" rather than a cut string. */
    set_custom(&s, "http://a/v1", "kokoro", "bf_emma");
    voice_ais_binding(&s, b, 8);
    ASSERT_STR_EQ(b, "");
    voice_ais_binding(&s, b, 0);        /* no write, no crash */
    TEST_END();
}

/* The Base URL comes from a settings file or a paste. WinHTTP's parser in ai_http_win.c ends the
 * host only at ":" or "/", so a "?" or "#" would make the connect fail; and a space, a control
 * character, a backslash, an empty host or a port that is not 1 to 65535 would not be read the
 * way the privacy line reads it. All are refused up front, as "not valid". */
int test_vais_resolve_refuses_hostile_base_urls(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    const char *const bad[] = {
        "http://h.example?mail=a@b", "http://h.example#[x]", "http://h?x=1", "http://h#f",
        "http://h/v1?key=1", "http://h/v1#frag", "http://h?", "http://h#", "http://h/v1/?",
        "HTTP://h/v1", "Https://h/v1", "ftp://h/v1", "//h/v1", "h/v1", "http:/h/v1", "http://",
        "https://", "http:///v1", "http://:8880/v1", "http://h:abc/v1",
        "http://h:0/v1", "http://h:65536/v1", "http://h:99999999999/v1", "http://h:80:81/v1",
        "http://h :80/v1", "http://h ost/v1", "http://h/v 1", "http://h\tost/v1", "http://h/v1\x01",
        "http://h\n/v1", "http://h/v1\r\nHost: x", "http://h\\v1", "http://h/v1\\x",
        "http://h\x7f/v1", "http://\xc3\xa9.example/v1", "http://[::1]/v1", "http://u:p@h/v1"
    };
    base_settings(&s);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        set_custom(&s, bad[i], "kokoro", "bf_emma");
        err[0] = '\0';
        ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
        ASSERT_TRUE(strcmp(err, "The reading server address is not valid") == 0 ||
                    strcmp(err, "Enter the reading server address") == 0);
    }
    /* what is accepted, and the host the privacy line names */
    set_custom(&s, "http://h.example./v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.host, "h.example.");
    ASSERT_STR_EQ(t.url, "http://h.example./v1/audio/speech");
    set_custom(&s, "http://h:65535", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.host, "h:65535");
    /* an empty port means the default, as parse_url reads it (atoi of "" is 0): accepted, and the
     * host the line names is "h" */
    set_custom(&s, "http://h:/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.host, "h");
    set_custom(&s, "http://h:", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.host, "h");
    TEST_END();
}

/* F4: the host the privacy line names is the host the request goes to. WinHTTP's URL parsing
 * does not take userinfo or an IPv6 literal the way the line's reader does, so a Base URL whose
 * authority has an "@" or a "[" is refused. An "@" or "[" after the authority is a path. */
int test_vais_resolve_refuses_userinfo_and_ipv6(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    const char *const bad[] = {
        "http://a:x@b.example/v1", "http://user@host/v1", "http://[::1]:8880/v1",
        "https://u:p@h.example", "http://host@", "http://[::1]", "http://h[1]/v1",
        "http://a@b?x=1", "http://a@b#frag"
    };
    base_settings(&s);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        set_custom(&s, bad[i], "kokoro", "bf_emma");
        err[0] = '\0';
        ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
        ASSERT_STR_EQ(err, "The reading server address is not valid");
    }
    const char *const good[] = {
        "http://host:8880/v1", "http://host", "https://h.example/v1/a@b", "http://h/v1/[x]",
        "http://h.example.", "http://h.example./v1", "http://localhost:8880/v1/",
        "  http://h/v1  ", "http://h/v1/audio/speech"
    };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        set_custom(&s, good[i], "kokoro", "bf_emma");
        err[0] = '\0';
        ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    }
    set_custom(&s, "http://host:8880/v1", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.host, "host:8880");
    TEST_END();
}

/* F6: "custom " + the base must fit the key binding (CFG_STR_MAX with its NUL), or a typed key
 * could never match and the request would go out with no Authorization header. */
int test_vais_resolve_base_url_binding_boundary(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200], b[CFG_STR_MAX], url[CFG_STR_MAX];
    base_settings(&s);
    const size_t longest = CFG_STR_MAX - 1 - strlen("custom ");     /* 248 */
    for (size_t n = longest - 1; n <= longest + 1; n++) {
        memcpy(url, "http://", 7);
        memset(url + 7, 'h', n - 7);
        url[n] = '\0';
        set_custom(&s, url, "kokoro", "bf_emma");
        snprintf(s.tts_api_key, sizeof s.tts_api_key, "secret");
        voice_ais_binding(&s, b, sizeof b);
        if (n <= longest) {
            ASSERT_EQ(strlen(b), n + 7);
            snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "%s", b);
            err[0] = '\0';
            ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
            ASSERT_STR_EQ(voice_ais_key(&s, &t), "secret");     /* the typed key matches */
        } else {
            ASSERT_STR_EQ(b, "");
            ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
            ASSERT_STR_EQ(err, "The reading server address is too long");
        }
    }
    /* a base that does not normalise is "not valid", not "too long" */
    set_custom(&s, "ftp://x", "kokoro", "bf_emma");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is not valid");
    TEST_END();
}

/* ---- bodies ---- */

static size_t json_member_count(const JsonNode *o)
{
    return o->as.obj.keys.size;
}

static VoiceAisTarget mk_target(VoiceAisShape shape, int instr)
{
    VoiceAisTarget t;
    memset(&t, 0, sizeof t);
    snprintf(t.model, sizeof t.model, "mdl");
    snprintf(t.voice, sizeof t.voice, "vox");
    snprintf(t.style, sizeof t.style, "calm");
    t.shape = shape;
    t.send_instructions = instr;
    return t;
}

int test_vais_body_mistral(void)
{
    TEST_BEGIN();
    VoiceAisTarget t = mk_target(VAIS_SHAPE_MISTRAL, 1);   /* never sends instructions */
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hello", 5, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        ASSERT_EQ(n, strlen(b));
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(json_member_count(r), (size_t)5);
            ASSERT_STR_EQ(json_obj_str(r, "model"), "mdl");
            ASSERT_STR_EQ(json_obj_str(r, "input"), "Hello");
            ASSERT_STR_EQ(json_obj_str(r, "voice_id"), "vox");
                    ASSERT_STR_EQ(json_obj_str(r, "response_format"), "wav");
            JsonNode *st = json_obj_get(r, "stream");
            ASSERT_NOT_NULL(st);
            if (st) { ASSERT_EQ(st->type, JSON_BOOL); ASSERT_TRUE(strstr(b, "\"stream\":true") != NULL); }
            ASSERT_NULL(json_obj_get(r, "instructions"));
            ASSERT_NULL(json_obj_get(r, "voice"));
            json_free(r);
        }
        secure_zero(b, n);
        free(b);
    }
    TEST_END();
}

int test_vais_body_openai_shape(void)
{
    TEST_BEGIN();
    VoiceAisTarget t = mk_target(VAIS_SHAPE_OPENAI, 0);
    size_t n = 0;
    char *b = voice_ais_body(&t, "Hi there", 8, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(json_member_count(r), (size_t)4);
            ASSERT_STR_EQ(json_obj_str(r, "model"), "mdl");
            ASSERT_STR_EQ(json_obj_str(r, "voice"), "vox");
            ASSERT_STR_EQ(json_obj_str(r, "input"), "Hi there");
            ASSERT_STR_EQ(json_obj_str(r, "response_format"), "wav");
            ASSERT_NULL(json_obj_get(r, "instructions"));
            ASSERT_NULL(json_obj_get(r, "stream"));
            ASSERT_NULL(json_obj_get(r, "voice_id"));
            json_free(r);
        }
        free(b);
    }
    t.send_instructions = 1;
    b = voice_ais_body(&t, "Hi", 2, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) {
            ASSERT_EQ(json_member_count(r), (size_t)5);
            ASSERT_STR_EQ(json_obj_str(r, "instructions"), "calm");
            json_free(r);
        }
        free(b);
    }
    /* send_instructions with an empty style adds nothing */
    t.style[0] = '\0';
    b = voice_ais_body(&t, "Hi", 2, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) { ASSERT_NULL(json_obj_get(r, "instructions")); json_free(r); }
        free(b);
    }
    TEST_END();
}

int test_vais_body_escapes(void)
{
    TEST_BEGIN();
    static const char text[] = "say \"hi\" \\ back\nnew\tTab caf\xC3\xA9 ok \xE2\x9C\x93 end";
    for (int shape = 0; shape < 2; shape++) {
        VoiceAisTarget t = mk_target((VoiceAisShape)shape, 0);
        size_t n = 0;
        char *b = voice_ais_body(&t, text, sizeof text - 1, &n);
        ASSERT_NOT_NULL(b);
        if (!b) continue;
        ASSERT_EQ(n, strlen(b));
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) {
            JsonNode *in = json_obj_get(r, "input");
            ASSERT_NOT_NULL(in);
            if (in) ASSERT_STR_EQ(in->as.str_val, text);
            json_free(r);
        }
        free(b);
    }
    /* A model or voice with a quote still makes valid JSON. */
    VoiceAisTarget t = mk_target(VAIS_SHAPE_OPENAI, 0);
    snprintf(t.voice, sizeof t.voice, "a\"b");
    size_t n = 0;
    char *b = voice_ais_body(&t, "x", 1, &n);
    ASSERT_NOT_NULL(b);
    if (b) {
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) { ASSERT_STR_EQ(json_obj_str(r, "voice"), "a\"b"); json_free(r); }
        free(b);
    }
    TEST_END();
}

int test_vais_brackets_neutralised(void)
{
    TEST_BEGIN();
    char text[] = "[whisper] go [now]";
    const char orig[] = "[whisper] go [now]";
    for (int shape = 0; shape < 2; shape++) {
        VoiceAisTarget t = mk_target((VoiceAisShape)shape, 0);
        size_t n = 0;
        char *b = voice_ais_body(&t, text, strlen(text), &n);
        ASSERT_NOT_NULL(b);
        if (!b) continue;
        JsonNode *r = json_parse(b);
        ASSERT_NOT_NULL(r);
        if (r) {
            JsonNode *in = json_obj_get(r, "input");
            ASSERT_NOT_NULL(in);
            if (in) {
                ASSERT_STR_EQ(in->as.str_val, "(whisper) go (now)");
                ASSERT_EQ(strlen(in->as.str_val), strlen(orig));
            }
            json_free(r);
        }
        free(b);
        ASSERT_STR_EQ(text, orig);              /* the caller's text is unchanged */
    }
    TEST_END();
}

int test_vais_body_rejects_crlf(void)
{
    TEST_BEGIN();
    static const char *const bad[] = {"a\rb", "a\nb", "\r", "x\r\n"};
    for (size_t i = 0; i < 4; i++) {
        VoiceAisTarget t = mk_target(VAIS_SHAPE_MISTRAL, 0);
        size_t n = 99;
        snprintf(t.model, sizeof t.model, "%s", bad[i]);
        ASSERT_NULL(voice_ais_body(&t, "x", 1, &n));
        t = mk_target(VAIS_SHAPE_OPENAI, 0);
        snprintf(t.voice, sizeof t.voice, "%s", bad[i]);
        ASSERT_NULL(voice_ais_body(&t, "x", 1, &n));
    }
    VoiceAisTarget t = mk_target(VAIS_SHAPE_OPENAI, 0);
    ASSERT_NULL(voice_ais_body(NULL, "x", 1, NULL));
    ASSERT_NULL(voice_ais_body(&t, NULL, 1, NULL));
    TEST_END();
}

/* ---- failures ---- */

int test_vais_failure_classes(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_RESOLVE), 1);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_FORMAT), 1);
    ASSERT_EQ(voice_ais_failure_fatal(401), 1);
    ASSERT_EQ(voice_ais_failure_fatal(403), 1);
    ASSERT_EQ(voice_ais_failure_fatal(404), 1);
    ASSERT_EQ(voice_ais_failure_fatal(422), 1);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_NET), 0);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_DEVICE), 0);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_STREAM), 0);
    ASSERT_EQ(voice_ais_failure_fatal(429), 0);
    ASSERT_EQ(voice_ais_failure_fatal(500), 0);
    ASSERT_EQ(voice_ais_failure_fatal(503), 0);
    ASSERT_EQ(voice_ais_failure_fatal(0), 0);
    /* 400 and every 3xx cannot work by trying again (the request is wrong or the URL moved) */
    ASSERT_EQ(voice_ais_failure_fatal(400), 1);
    ASSERT_EQ(voice_ais_failure_fatal(300), 1);
    ASSERT_EQ(voice_ais_failure_fatal(301), 1);
    ASSERT_EQ(voice_ais_failure_fatal(308), 1);
    ASSERT_EQ(voice_ais_failure_fatal(399), 1);
    ASSERT_EQ(voice_ais_failure_fatal(299), 0);
    ASSERT_EQ(voice_ais_failure_fatal(399 + 1), 1);   /* 400 again: the class edge */
    ASSERT_EQ(voice_ais_failure_fatal(408), 0);       /* passing */
    ASSERT_EQ(voice_ais_failure_fatal(401 + 7), 0);   /* 408 */
    TEST_END();
}

int test_vais_failure_reasons(void)
{
    TEST_BEGIN();
    char o[200];
    voice_ais_failure_reason(401, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider refused the key (HTTP 401)");
    voice_ais_failure_reason(403, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider refused the key (HTTP 403)");
    voice_ais_failure_reason(404, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the reading model or voice was not found (HTTP 404)");
    voice_ais_failure_reason(422, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider refused the request (HTTP 422)");
    voice_ais_failure_reason(400, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider refused the request (HTTP 400)");
    voice_ais_failure_reason(300, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 300): check the server address");
    voice_ais_failure_reason(301, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 301): check the server address");
    voice_ais_failure_reason(308, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 308): check the server address");
    voice_ais_failure_reason(399, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 399): check the server address");
    voice_ais_failure_reason(408, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider returned HTTP 408");
    voice_ais_failure_reason(VOICE_AIS_HR_FORMAT, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "unsupported audio format");
    voice_ais_failure_reason(VOICE_AIS_HR_RESOLVE, "Enter an API key for reading replies aloud", o, sizeof o);
    ASSERT_STR_EQ(o, "Enter an API key for reading replies aloud");
    voice_ais_failure_reason(VOICE_AIS_HR_RESOLVE, NULL, o, sizeof o);
    ASSERT_TRUE(o[0] != '\0');
    voice_ais_failure_reason(VOICE_AIS_HR_NET, NULL, o, sizeof o);
    ASSERT_TRUE(o[0] != '\0');
    voice_ais_failure_reason(503, NULL, o, sizeof o);
    ASSERT_TRUE(strstr(o, "503") != NULL);
    char small[8];
    voice_ais_failure_reason(404, NULL, small, sizeof small);   /* cut, terminated */
    ASSERT_EQ(strlen(small), (size_t)7);
    voice_ais_failure_reason(404, NULL, small, 0);              /* no write */
    TEST_END();
}

/* The wall-clock cap on one request, beside the frame-count cap: a stream that never ends and
 * carries no audio is closed too. Elapsed time is a wrap-safe unsigned difference of ticks. */
int test_vais_request_time_cap(void)
{
    TEST_BEGIN();
    const uint64_t cap = VOICE_AIS_MAX_REQUEST_MS;
    ASSERT_TRUE(cap >= 60000u);                          /* not shorter than a minute */
    ASSERT_EQ(voice_ais_request_too_long(1000, 1000, cap), 0);
    ASSERT_EQ(voice_ais_request_too_long(1000, 1000 + cap - 1, cap), 0);   /* below */
    ASSERT_EQ(voice_ais_request_too_long(1000, 1000 + cap, cap), 0);       /* at: allowed */
    ASSERT_EQ(voice_ais_request_too_long(1000, 1000 + cap + 1, cap), 1);   /* above */
    ASSERT_EQ(voice_ais_request_too_long(0, UINT64_MAX, cap), 1);
    /* across a wrap of the tick counter: start just before it, now just after it */
    ASSERT_EQ(voice_ais_request_too_long(UINT64_MAX - 5, 4, cap), 0);      /* 10 ms elapsed */
    ASSERT_EQ(voice_ais_request_too_long(UINT64_MAX - 5, cap - 7, cap), 0);   /* cap - 1 ms */
    ASSERT_EQ(voice_ais_request_too_long(UINT64_MAX - 5, cap - 6, cap), 0);   /* exactly cap */
    ASSERT_EQ(voice_ais_request_too_long(UINT64_MAX - 5, cap - 5, cap), 1);   /* cap + 1 ms */
    TEST_END();
}

/* The cap on the audio one request may deliver: 5 minutes at 24 kHz. */
int test_vais_audio_cap(void)
{
    TEST_BEGIN();
    ASSERT_EQ((unsigned long)VOICE_AIS_MAX_FRAMES, 7200000UL);
    ASSERT_EQ(voice_ais_audio_over_cap(0, 0), 0);
    ASSERT_EQ(voice_ais_audio_over_cap(0, VOICE_AIS_MAX_FRAMES), 0);       /* exactly the cap */
    ASSERT_EQ(voice_ais_audio_over_cap(0, (uint64_t)VOICE_AIS_MAX_FRAMES + 1), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(VOICE_AIS_MAX_FRAMES - 1, 1), 0);
    ASSERT_EQ(voice_ais_audio_over_cap(VOICE_AIS_MAX_FRAMES - 1, 2), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(VOICE_AIS_MAX_FRAMES, 0), 0);
    ASSERT_EQ(voice_ais_audio_over_cap(VOICE_AIS_MAX_FRAMES, 1), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(3600000, 3600000), 0);
    ASSERT_EQ(voice_ais_audio_over_cap(3600000, 3600001), 1);
    /* The addition must not wrap around to a small number. */
    ASSERT_EQ(voice_ais_audio_over_cap(UINT64_MAX, 1), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(1, UINT64_MAX), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(UINT64_MAX, UINT64_MAX), 1);
    ASSERT_EQ(voice_ais_audio_over_cap(UINT64_MAX - 5, 10), 1);
    /* the general form, for the wintest's lowered cap */
    ASSERT_EQ(voice_ais_frames_over(0, 100, 100), 0);
    ASSERT_EQ(voice_ais_frames_over(0, 101, 100), 1);
    ASSERT_EQ(voice_ais_frames_over(101, 0, 100), 1);
    ASSERT_EQ(voice_ais_frames_over(UINT64_MAX, 1, 100), 1);
    TEST_END();
}

/* F5: what a decoder failure is. Not WAV at the very start cannot work (the spec lists audio
 * Nutshell cannot read as cannot-work); anything after audio began, or any other decoder error,
 * is a passing stream failure. */
int test_vais_decoder_failure_hr(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_decoder_failure(0, 1, 0), VOICE_AIS_HR_FORMAT);   /* ID3 / OggS first */
    ASSERT_EQ(voice_ais_decoder_failure(1, 0, 0), VOICE_AIS_HR_FORMAT);   /* wrong rate */
    ASSERT_EQ(voice_ais_decoder_failure(1, 0, 500), VOICE_AIS_HR_FORMAT);
    ASSERT_EQ(voice_ais_decoder_failure(0, 1, 1), VOICE_AIS_HR_STREAM);   /* broke after a frame */
    ASSERT_EQ(voice_ais_decoder_failure(0, 0, 0), VOICE_AIS_HR_STREAM);   /* second header, too long */
    ASSERT_EQ(voice_ais_decoder_failure(0, 0, 9000), VOICE_AIS_HR_STREAM);
    ASSERT_EQ(voice_ais_failure_fatal(voice_ais_decoder_failure(0, 1, 0)), 1);
    ASSERT_EQ(voice_ais_failure_fatal(voice_ais_decoder_failure(0, 1, 7)), 0);
    TEST_END();
}

/* F2: the Voice page's note when a Play sample fails after it resolved and started. */
/* Every provider has a Base URL box now, so every 3xx reason points at it. */
int test_vais_redirect_reason_per_provider(void)
{
    TEST_BEGIN();
    char o[200];
    voice_ais_failure_reason_for("mistral", 301, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 301): check the server address");
    voice_ais_failure_reason_for("custom", 301, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 301): check the server address");
    voice_ais_failure_reason_for(NULL, 308, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the server redirected the request (HTTP 308): check the server address");
    voice_ais_failure_reason_for("mistral", 401, NULL, o, sizeof o);
    ASSERT_STR_EQ(o, "the read-aloud provider refused the key (HTTP 401)");
    voice_ais_sample_failure_note_for("mistral", 302, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the server redirected the request (HTTP 302): check the server address");
    voice_ais_sample_failure_note_for("custom", 302, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the server redirected the request (HTTP 302): check the server address");
    TEST_END();
}

int test_vais_sample_failure_note(void)
{
    TEST_BEGIN();
    char o[200];
    voice_ais_sample_failure_note(401, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the read-aloud provider refused the key (HTTP 401)");
    voice_ais_sample_failure_note(404, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the reading model or voice was not found (HTTP 404)");
    voice_ais_sample_failure_note(VOICE_AIS_HR_NET, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the read-aloud provider could not be reached");
    voice_ais_sample_failure_note(VOICE_AIS_HR_FORMAT, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: unsupported audio format");
    voice_ais_sample_failure_note(302, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the server redirected the request (HTTP 302): check the server address");
    voice_ais_sample_failure_note(-99, o, sizeof o);      /* an unknown hr still gives a reason */
    ASSERT_STR_EQ(o, "Could not play the sample: the read-aloud request failed");
    voice_ais_sample_failure_note(0, o, sizeof o);
    ASSERT_STR_EQ(o, "Could not play the sample: the read-aloud request failed");
    char small[20];                                         /* cut, terminated, no overrun */
    voice_ais_sample_failure_note(401, small, sizeof small);
    ASSERT_EQ(strlen(small), sizeof small - 1);
    voice_ais_sample_failure_note(401, small, 0);           /* no write */
    voice_ais_sample_failure_note(401, NULL, 10);           /* no crash */
    TEST_END();
}

/* ---- Mistral's events ---- */

#define MAX_EV 64
typedef struct {
    VoiceAisSse st;
    int kinds[MAX_EV];
    int n;
    unsigned char *audio;
    size_t audio_len;
    size_t max_delta;
    int stop_on_terminal;
    int qwen;                /* feed voice_ais_qwen_line */
    int event_http;          /* an ev.event that held "http" */
} EvRec;

static int rec_line(const char *line, size_t len, void *ctx)
{
    EvRec *r = (EvRec *)ctx;
    VoiceAisEv ev;
    int rc = r->qwen ? voice_ais_qwen_line(&r->st, line, len, &ev)
                     : voice_ais_sse_line(&r->st, line, len, &ev);
    if (strstr(ev.event, "http")) r->event_http = 1;
    if (ev.kind != VAIS_EV_NONE && r->n < MAX_EV) r->kinds[r->n++] = (int)ev.kind;
    if (ev.kind == VAIS_EV_AUDIO) {
        if (ev.audio_len > r->max_delta) r->max_delta = ev.audio_len;
        unsigned char *g = (unsigned char *)realloc(r->audio, r->audio_len + ev.audio_len + 1);
        if (g) {
            r->audio = g;
            memcpy(r->audio + r->audio_len, ev.audio, ev.audio_len);
            r->audio_len += ev.audio_len;
        }
    }
    if (ev.audio) { secure_zero(ev.audio, ev.audio_len); free(ev.audio); }
    return r->stop_on_terminal ? rc : 0;
}

static void rec_init(EvRec *r)
{
    memset(r, 0, sizeof *r);
    voice_ais_sse_init(&r->st);
}

static void rec_free(EvRec *r)
{
    if (r->audio) { secure_zero(r->audio, r->audio_len); free(r->audio); }
    r->audio = NULL;
}

static char *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (buf && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); buf = NULL; }
    fclose(f);
    if (buf) { buf[sz] = '\0'; *len = (size_t)sz; }
    return buf;
}

/* Feed a file in `step`-byte pieces through sse_line_feed into the recorder. */
static int feed_file(const char *path, size_t step, EvRec *r)
{
    size_t len = 0;
    char *buf = read_all(path, &len);
    if (!buf) return 0;
    SseLine sl;
    sse_line_init(&sl);
    for (size_t i = 0; i < len; i += step) {
        size_t m = len - i < step ? len - i : step;
        sse_line_feed(&sl, buf + i, m, rec_line, r);
    }
    sse_line_free(&sl);
    free(buf);
    return 1;
}

static int feed_text(const char *text, EvRec *r)
{
    SseLine sl;
    sse_line_init(&sl);
    sse_line_feed(&sl, text, strlen(text), rec_line, r);
    sse_line_free(&sl);
    return 1;
}

/* The assertions every complete good stream satisfies; the WAV one also starts with RIFF. */
static int check_good_stream(const char *path, int expect_riff, int pcm_float)
{
    EvRec r;
    rec_init(&r);
    int ok = feed_file(path, 4096, &r);
    int pass = ok && r.n >= 2 && r.kinds[0] == VAIS_EV_AUDIO &&
               r.kinds[r.n - 1] == VAIS_EV_DONE && r.audio_len > 0;
    for (int i = 0; pass && i < r.n - 1; i++) if (r.kinds[i] != VAIS_EV_AUDIO) pass = 0;
    if (pass && expect_riff)
        pass = r.audio_len > 44 && memcmp(r.audio, "RIFF", 4) == 0 && memcmp(r.audio + 8, "WAVE", 4) == 0;
    if (pass && pcm_float) pass = r.audio_len % 4 == 0;
    rec_free(&r);
    return pass;
}

int test_vais_sse_audio_delta(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    ASSERT_EQ(feed_file(FIX_WAV, 65536, &r), 1);
    ASSERT_EQ(r.n, 4);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[2], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[3], (int)VAIS_EV_DONE);
    ASSERT_TRUE(r.max_delta >= 20000);            /* the first delta: header and 20,000 bytes */
    ASSERT_EQ(r.audio_len, (size_t)(44 + 20000 + 4800 + 4800));
    ASSERT_TRUE(r.audio_len > 4 && memcmp(r.audio, "RIFF", 4) == 0);
    ASSERT_TRUE(r.audio_len > 12 && memcmp(r.audio + 8, "WAVE", 4) == 0);
    ASSERT_TRUE(r.st.audio_seen == 1);
    rec_free(&r);
    TEST_END();
}

int test_vais_sse_type_only(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("data: {\"type\": \"speech.audio.delta\", \"audio_data\": \"QUJDRA==\"}\n\n"
              "data:{\"type\":\"speech.audio.done\",\"usage\":{}}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.audio_len, (size_t)4);
    ASSERT_TRUE(r.audio && memcmp(r.audio, "ABCD", 4) == 0);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_DONE);
    rec_free(&r);
    /* The event: name alone, with a data object that has no type, is enough too. */
    rec_init(&r);
    feed_text("event: speech.audio.delta\ndata: {\"audio_data\": \"QUJDRA==\"}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    rec_free(&r);
    TEST_END();
}

int test_vais_sse_done_and_error(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("event: speech.audio.delta\ndata: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "event: speech.audio.done\ndata: {\"type\":\"speech.audio.done\",\"usage\":{\"x\":1}}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_DONE);
    rec_free(&r);

    rec_init(&r);                               /* an error member */
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "data: {\"error\":{\"message\":\"boom\"}}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_ERROR);
    rec_free(&r);

    rec_init(&r);                               /* an error event, even with no JSON data */
    feed_text("event: error\ndata: whatever\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);

    rec_init(&r);                               /* the provisional error fixture */
    ASSERT_EQ(feed_file(FIX_ERR, 4096, &r), 1);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_ERROR);
    rec_free(&r);

    rec_init(&r);                               /* unknown events and fields are ignored */
    feed_text(": a comment\nevent: speech.something.else\ndata: {\"type\":\"speech.something.else\"}\n\n"
              "id: 7\nretry: 100\n\n"
              "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    rec_free(&r);

    /* The return value tells the feed to stop on a terminal event only. */
    rec_init(&r);
    r.stop_on_terminal = 1;
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "data: {\"type\":\"speech.audio.done\"}\n\n"
              "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    rec_free(&r);
    TEST_END();
}

int test_vais_sse_done_without_audio(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("event: speech.audio.done\ndata: {\"type\":\"speech.audio.done\",\"usage\":{}}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    /* An empty audio_data is not audio either. */
    rec_init(&r);
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"\"}\n\n"
              "data: {\"type\":\"speech.audio.done\"}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    TEST_END();
}

int test_vais_sse_split_lines(void)
{
    TEST_BEGIN();
    EvRec whole, bytes, odd;
    rec_init(&whole);
    rec_init(&bytes);
    rec_init(&odd);
    ASSERT_EQ(feed_file(FIX_WAV, 65536, &whole), 1);
    ASSERT_EQ(feed_file(FIX_WAV, 1, &bytes), 1);
    ASSERT_EQ(feed_file(FIX_WAV, 7, &odd), 1);
    ASSERT_EQ(bytes.n, whole.n);
    ASSERT_EQ(odd.n, whole.n);
    for (int i = 0; i < whole.n && i < bytes.n && i < odd.n; i++) {
        ASSERT_EQ(bytes.kinds[i], whole.kinds[i]);
        ASSERT_EQ(odd.kinds[i], whole.kinds[i]);
    }
    ASSERT_EQ(bytes.audio_len, whole.audio_len);
    ASSERT_EQ(odd.audio_len, whole.audio_len);
    if (bytes.audio_len == whole.audio_len && whole.audio) ASSERT_TRUE(memcmp(bytes.audio, whole.audio, whole.audio_len) == 0);
    if (odd.audio_len == whole.audio_len && whole.audio) ASSERT_TRUE(memcmp(odd.audio, whole.audio, whole.audio_len) == 0);
    rec_free(&whole);
    rec_free(&bytes);
    rec_free(&odd);
    /* CRLF line ends give the same events. */
    EvRec crlf;
    rec_init(&crlf);
    feed_text("event: speech.audio.delta\r\ndata: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\r\n\r\n"
              "event: speech.audio.done\r\ndata: {\"type\":\"speech.audio.done\"}\r\n\r\n", &crlf);
    ASSERT_EQ(crlf.n, 2);
    rec_free(&crlf);
    TEST_END();
}

int test_vais_sse_bad_base64(void)
{
    TEST_BEGIN();
    static const char *const bad[] = {
        "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QU*DRA==\"}\n\n",
        "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"Q\"}\n\n",
        "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJD RA==\"}\n\n",
        "data: {\"type\":\"speech.audio.delta\"}\n\n",
        "data: {\"type\":\"speech.audio.delta\",\"audio_data\":5}\n\n",
        "data: not json at all\n\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        EvRec r;
        rec_init(&r);
        feed_text(bad[i], &r);
        ASSERT_EQ(r.n, 1);
        ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
        ASSERT_EQ(r.audio_len, (size_t)0);
        rec_free(&r);
    }
    TEST_END();
}

/* A forced-error capture: it must never end as a clean reply (no AUDIO then DONE) and it
 * must prove something: the terminal event is ERROR, or the file has no `data:` line at
 * all (a plain, non-SSE HTTP error body). An empty file, or a parser that ignores
 * everything, proves nothing and fails. */
static int check_error_stream(const char *path)
{
    EvRec r;
    rec_init(&r);
    size_t len = 0;
    char *raw = read_all(path, &len);
    if (!raw || len == 0 || !feed_file(path, 4096, &r)) { free(raw); rec_free(&r); return 0; }
    int has_data_line = strstr(raw, "data:") != NULL;
    if (!has_data_line)
        printf("  check_error_stream: %s has no \"data:\" line; accepted as a plain HTTP error body\n", path);
    free(raw);
    int done = 0;
    for (int i = 0; i < r.n; i++) if (r.kinds[i] == VAIS_EV_DONE) done = 1;
    int terminal_error = r.n > 0 && r.kinds[r.n - 1] == VAIS_EV_ERROR;
    int ok = !done && (terminal_error || !has_data_line);
    rec_free(&r);
    return ok;
}

int test_vais_capture_error_check_not_empty(void)
{
    TEST_BEGIN();
    const char *empty = TEST_TMP("nutshell_vais_empty.sse");
    const char *body = TEST_TMP("nutshell_vais_body.sse");
    const char *clean = TEST_TMP("nutshell_vais_clean.sse");
    const char *ignored = TEST_TMP("nutshell_vais_ignored.sse");
    FILE *f = test_fopen_private(empty);
    ASSERT_NOT_NULL(f);
    if (f) fclose(f);
    f = test_fopen_private(body);
    ASSERT_NOT_NULL(f);
    if (f) { fputs("{\"detail\": \"bad voice\"}\n", f); fclose(f); }
    f = test_fopen_private(clean);
    ASSERT_NOT_NULL(f);
    if (f) {
        fputs("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "data: {\"type\":\"speech.audio.done\"}\n\n", f);
        fclose(f);
    }
    f = test_fopen_private(ignored);
    ASSERT_NOT_NULL(f);
    if (f) { fputs("event: speech.unknown\ndata: {\"type\":\"speech.unknown\"}\n\n", f); fclose(f); }
    ASSERT_EQ(check_error_stream(FIX_ERR), 1);     /* a real error stream passes */
    ASSERT_EQ(check_error_stream(body), 1);        /* a non-SSE HTTP error body, stated as such */
    ASSERT_EQ(check_error_stream(empty), 0);       /* nothing at all proves nothing */
    ASSERT_EQ(check_error_stream(clean), 0);       /* a clean reply is not an error capture */
    ASSERT_EQ(check_error_stream(ignored), 0);     /* SSE data that the parser ignored proves nothing */
    ASSERT_EQ(check_error_stream(TEST_TMP("nutshell_vais_missing.sse")), 0);
    remove(empty);
    remove(body);
    remove(clean);
    remove(ignored);
    TEST_END();
}

/* Task 11: replace with the capture's real shape (these three assert the provisional one). */
int test_vais_sse_capture_wav(void)
{
    TEST_BEGIN();
    FILE *f = fopen(CAP_WAV, "rb");
    if (!f) TEST_SKIP("no capture: " CAP_WAV " (Task 0)");
    fclose(f);
    ASSERT_TRUE(check_good_stream(CAP_WAV, 1, 0));
    TEST_END();
}

/* Task 11: replace with the capture's real shape */
int test_vais_sse_capture_pcm(void)
{
    TEST_BEGIN();
    FILE *f = fopen(CAP_PCM, "rb");
    if (!f) TEST_SKIP("no capture: " CAP_PCM " (Task 0)");
    fclose(f);
    ASSERT_TRUE(check_good_stream(CAP_PCM, 0, 1));
    TEST_END();
}

/* Task 11: replace with the capture's real shape */
int test_vais_sse_capture_error(void)
{
    TEST_BEGIN();
    FILE *f = fopen(CAP_ERR, "rb");
    if (!f) TEST_SKIP("no capture: " CAP_ERR " (Task 0)");
    fclose(f);
    ASSERT_TRUE(check_error_stream(CAP_ERR));
    TEST_END();
}

/* I2: under another event name, data that is not JSON is ignored (R28). */
int test_vais_sse_unknown_event_non_json_ignored(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("event: keepalive\ndata: ping\n\n"
              "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    rec_free(&r);
    /* With no event name, or a known one, non-JSON is still a failure. */
    rec_init(&r);
    feed_text("data: ping\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    rec_init(&r);
    feed_text("event: speech.audio.delta\ndata: ping\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    TEST_END();
}

/* Task 7b: under the done name, data that is not JSON fails the reply (R28 as amended). */
int test_vais_sse_done_non_json_is_error(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "event: speech.audio.done\ndata: garbage not json\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_ERROR);
    rec_free(&r);
    /* the same done with JSON data still ends cleanly, and with no data at all too */
    rec_init(&r);
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "event: speech.audio.done\ndata: {\"type\":\"speech.audio.done\"}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_DONE);
    rec_free(&r);
    TEST_END();
}

/* M2: a JSON null error member is not an error. */
int test_vais_sse_null_error_member(void)
{
    TEST_BEGIN();
    EvRec r;
    rec_init(&r);
    feed_text("data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}\n\n"
              "data: {\"type\":\"speech.audio.done\",\"error\":null}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_DONE);
    rec_free(&r);
    rec_init(&r);
    feed_text("data: {\"error\":null,\"x\":1}\n\n", &r);
    ASSERT_EQ(r.n, 0);
    rec_free(&r);
    TEST_END();
}

/* M6: an unknown event's name is carried (name only) so it can be logged. */
int test_vais_sse_unknown_event_name(void)
{
    TEST_BEGIN();
    VoiceAisSse st;
    VoiceAisEv ev;
    voice_ais_sse_init(&st);
    voice_ais_sse_line(&st, "event: speech.something.else", 28, &ev);
    ASSERT_EQ(ev.kind, VAIS_EV_NONE);
    const char *d = "data: {\"type\":\"speech.something.else\",\"secret\":\"hush\"}";
    voice_ais_sse_line(&st, d, strlen(d), &ev);
    ASSERT_EQ(ev.kind, VAIS_EV_NONE);
    ASSERT_STR_EQ(ev.event, "speech.something.else");
    ASSERT_TRUE(strstr(ev.event, "hush") == NULL);
    voice_ais_sse_line(&st, "", 0, &ev);
    ASSERT_STR_EQ(ev.event, "");
    /* Type only, no event: line. */
    const char *d2 = "data: {\"type\":\"speech.other\"}";
    voice_ais_sse_line(&st, d2, strlen(d2), &ev);
    ASSERT_EQ(ev.kind, VAIS_EV_NONE);
    ASSERT_STR_EQ(ev.event, "speech.other");
    /* A known event carries no name. */
    const char *d3 = "data: {\"type\":\"speech.audio.delta\",\"audio_data\":\"QUJDRA==\"}";
    voice_ais_sse_line(&st, d3, strlen(d3), &ev);
    ASSERT_EQ(ev.kind, VAIS_EV_AUDIO);
    ASSERT_STR_EQ(ev.event, "");
    secure_zero(ev.audio, ev.audio_len);
    free(ev.audio);
    TEST_END();
}

/* M7: the shared key's empty message names the speech-to-text key. */
int test_vais_resolve_shared_key_message(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "mistral");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_STT);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for Mistral in Settings > Voice.");
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "k");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    /* Not shared: the own-key message. */
    base_settings(&s);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    TEST_END();
}

/* ---- the offset map ---- */

/* The chunk "One two three four." sits at byte 10 of the text. */
static const char k_text[] = "0123456789One two three four.";

int test_vais_offset_complete(void)
{
    TEST_BEGIN();
    size_t from = 10, len = 19;
    ASSERT_EQ(voice_ais_offset(k_text, from, len, 0, 1000, 1), (size_t)10);
    size_t half = voice_ais_offset(k_text, from, len, 500, 1000, 1);
    ASSERT_EQ(half, (size_t)(10 + 8));              /* the start of "three" */
    ASSERT_TRUE(strncmp(k_text + half, "three", 5) == 0);
    ASSERT_EQ(voice_ais_offset(k_text, from, len, 1000, 1000, 1), (size_t)29);
    ASSERT_EQ(voice_ais_offset(k_text, from, len, 5000, 1000, 1), (size_t)29);   /* past the end */
    ASSERT_EQ(voice_ais_offset(k_text, from, len, 10, 0, 1), (size_t)10);        /* nothing synthesised */
    ASSERT_EQ(voice_ais_offset(k_text, from, 0, 10, 100, 1), (size_t)10);
    ASSERT_EQ(voice_ais_offset(NULL, from, len, 10, 100, 1), from);
    TEST_END();
}

int test_vais_offset_estimate(void)
{
    TEST_BEGIN();
    size_t from = 10, len = 19;
    size_t o = voice_ais_offset(k_text, from, len, (uint64_t)VOICE_AIS_EST_FRAMES_PER_BYTE * 5, 0, 0);
    ASSERT_TRUE(o <= 15);
    ASSERT_TRUE(o >= from);
    ASSERT_EQ(o, (size_t)14);                       /* the word start at or before byte 15: "two" */
    ASSERT_EQ(voice_ais_offset(k_text, from, len, 0, 0, 0), (size_t)10);
    /* The estimate never passes the chunk end, however much has played. */
    ASSERT_EQ(voice_ais_offset(k_text, from, len, (uint64_t)VOICE_AIS_EST_FRAMES_PER_BYTE * 500, 0, 0), (size_t)29);
    ASSERT_EQ(voice_ais_offset(k_text, from, len, UINT64_MAX, 0, 0), (size_t)29);
    ASSERT_EQ(voice_ais_offset(k_text, from, len, UINT64_MAX, UINT64_MAX, 1), (size_t)29);
    for (uint64_t p = 0; p < 40; p++) {
        size_t v = voice_ais_offset(k_text, from, len, p * VOICE_AIS_EST_FRAMES_PER_BYTE, 0, 0);
        ASSERT_TRUE(v >= from && v <= from + len);
    }
    TEST_END();
}

int test_vais_offset_utf8(void)
{
    TEST_BEGIN();
    /* Words of multi-byte characters and one long run with no spaces. */
    static const char t[] = "caf\xC3\xA9 \xE2\x9C\x93\xE2\x9C\x93\xE2\x9C\x93 na\xC3\xAFve \xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";
    size_t len = sizeof t - 1;
    for (uint64_t played = 0; played <= 100; played++) {
        size_t a = voice_ais_offset(t, 0, len, played, 100, 1);
        ASSERT_TRUE(a <= len);
        ASSERT_TRUE(a == len || ((unsigned char)t[a] & 0xC0) != 0x80);
        size_t b = voice_ais_offset(t, 0, len, played * VOICE_AIS_EST_FRAMES_PER_BYTE / 4, 0, 0);
        ASSERT_TRUE(b <= len);
        ASSERT_TRUE(b == len || ((unsigned char)t[b] & 0xC0) != 0x80);
    }
    /* With a chunk that starts mid-text, the same holds. */
    for (uint64_t played = 0; played <= 100; played++) {
        size_t a = voice_ais_offset(t, 6, len - 6, played, 100, 1);
        ASSERT_TRUE(a >= 6 && a <= len);
        ASSERT_TRUE(a == len || ((unsigned char)t[a] & 0xC0) != 0x80);
    }
    TEST_END();
}

/* ---- TEST_SKIP itself ---- */

static int skipping_test(void)
{
    TEST_BEGIN();
    TEST_SKIP("framework self-test, not counted");
    ASSERT_TRUE(0);                                 /* never reached */
    TEST_END();
}

/* The demonstration below fails on purpose. Its framework lines are printed through this
 * filter so that the expected "[FAIL]" reads "[expected-fail]", and a grep for FAIL in the
 * suite's output finds only real failures. The framework's own macros still run unchanged. */
static int expected_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int expected_printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    const char *hit = strstr(buf, "[FAIL]");
    if (hit)
        return printf("%.*s[expected-fail]%s", (int)(hit - buf), buf, hit + 6);
    return printf("%s", buf);
}

/* A test that has already failed must not hide it behind a skip. */
#define printf expected_printf
static int fail_then_skip(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(0 == 1);                            /* expected: framework self-test */
    TEST_SKIP("framework self-test, not counted");
    TEST_END();
}
#undef printf

int test_framework_skip_after_failure_fails(void)
{
    TEST_BEGIN();
    int skipped0 = _tf_skipped, failed0 = _tf_failed, run0 = _tf_run;
    printf("  (framework self-test: the next [expected-fail] line is expected)\n");
    int rc = fail_then_skip();
    ASSERT_EQ(rc, 1);
    ASSERT_EQ(_tf_failed - failed0, 1);
    ASSERT_EQ(_tf_skipped - skipped0, 0);
    /* Take the demonstration back out. */
    _tf_failed = failed0;
    _tf_run = run0;
    TEST_END();
}

int test_framework_skip_counts(void)
{
    TEST_BEGIN();
    int skipped0 = _tf_skipped, failed0 = _tf_failed;
    int rc = skipping_test();
    ASSERT_EQ(rc, 0);
    ASSERT_EQ(_tf_skipped - skipped0, 1);
    ASSERT_EQ(_tf_failed - failed0, 0);
    /* Take the demonstration back out, so the summary counts only real skips. */
    _tf_skipped = skipped0;
    _tf_run--;
        TEST_END();
}

/* ---- A2: provider table members, bases, key binding and sharing ---- */

int test_vais_table_well_formed(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const VoiceAisProvider *p = voice_ais_providers(&n);
    ASSERT_TRUE(n >= 2);
    ASSERT_STR_EQ(p[0].id, "mistral");
    ASSERT_STR_EQ(p[n - 1].id, "custom");
    for (size_t i = 0; i < n; i++) {
        ASSERT_TRUE(strlen(p[i].id) <= 15);
        for (size_t j = i + 1; j < n; j++) ASSERT_TRUE(strcmp(p[i].id, p[j].id) != 0);
        ASSERT_TRUE(p[i].suffix != NULL && p[i].suffix[0] == '/');
        if (i + 1 < n) {
            ASSERT_TRUE(p[i].base[0] != '\0');
            ASSERT_TRUE(p[i].voices && p[i].voices[0]);
            if (p[i].has_model) ASSERT_TRUE(p[i].models && p[i].models[0]);
        }
        if (i > 0 && i + 1 < n) ASSERT_TRUE(strcmp(p[i - 1].label, p[i].label) < 0 || i == 1);
    }
    ASSERT_STR_EQ(p[n - 1].base, "");
    TEST_END();
}

int test_vais_base_canon(void)
{
    TEST_BEGIN();
    static const char *const in[] = {
        "https://api.mistral.ai/v1", " HTTPS://API.Mistral.AI/v1/ ",
        "https://api.mistral.ai:443/v1", "https://api.mistral.ai:/v1",
        "https://api.mistral.ai/v1/audio/speech"};
    char o[512];
    for (size_t i = 0; i < sizeof in / sizeof in[0]; i++) {
        ASSERT_EQ(voice_ais_base_normalise(in[i], "/audio/speech", 1, o, sizeof o), 1);
        ASSERT_STR_EQ(o, "https://api.mistral.ai:443/v1");
    }
    ASSERT_EQ(voice_ais_base_normalise(" HTTPS://API.Mistral.AI/v1/ ", "/audio/speech", 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://api.mistral.ai/v1");
    ASSERT_EQ(voice_ais_base_normalise("http://h/x", "/audio/speech", 1, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "http://h:80/x");
    ASSERT_EQ(voice_ais_base_normalise("ftp://h", "/audio/speech", 1, o, sizeof o), 0);
    ASSERT_EQ(voice_ais_base_normalise("", "/audio/speech", 1, o, sizeof o), 0);
    ASSERT_EQ(voice_ais_base_normalise("https://", "/audio/speech", 1, o, sizeof o), 0);
    ASSERT_EQ(voice_ais_base_normalise("https://H/Path/Case", "/audio/speech", 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://h/Path/Case");           /* the path keeps its case */
    ASSERT_EQ(voice_ais_base_normalise("https://h/v1", "/audio/speech", 1, o, 8), 0);   /* does not fit */
    TEST_END();
}

int test_vais_base_strips_suffix(void)
{
    TEST_BEGIN();
    char o[512];
    ASSERT_EQ(voice_ais_base_normalise("https://uksouth.tts.speech.microsoft.com/cognitiveservices/v1/",
                                       "/cognitiveservices/v1", 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://uksouth.tts.speech.microsoft.com");
    ASSERT_EQ(voice_ais_base_normalise(
                  "https://api.elevenlabs.io/v1/text-to-speech/abc/stream?output_format=pcm_24000",
                  "/text-to-speech/{voice}/stream?output_format=pcm_24000", 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://api.elevenlabs.io/v1");
    ASSERT_EQ(voice_ais_base_normalise("https://api.openai.com/v1/audio/speech", "/audio/speech", 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://api.openai.com/v1");
    TEST_END();
}

int test_vais_binding_pre_upgrade(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char b[CFG_STR_MAX];
    base_settings(&s);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "sk-m");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "sk-m");
    set_custom(&s, "http://127.0.0.1:8880/v1/", "kokoro", "bf_emma");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "custom http://127.0.0.1:8880/v1");
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "custom http://127.0.0.1:8880/v1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "sk-m");
    TEST_END();
}

int test_vais_binding_default_forms(void)
{
    TEST_BEGIN();
    static const char *const in[] = {"https://api.mistral.ai/v1/", "HTTPS://API.MISTRAL.AI/v1",
                                     "https://api.mistral.ai:443/v1", ""};
    static Settings s;
    char b[CFG_STR_MAX];
    for (size_t i = 0; i < sizeof in / sizeof in[0]; i++) {
        base_settings(&s);
        snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "%s", in[i]);
        voice_ais_binding(&s, b, sizeof b);
        ASSERT_STR_EQ(b, "mistral");
    }
    TEST_END();
}

int test_vais_edited_base_host_and_key(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char b[CFG_STR_MAX], err[200] = "";
    base_settings(&s);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "sk-m");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://eu.example.com/v1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    ASSERT_STR_EQ(t.url, "https://eu.example.com/v1/audio/speech");
    ASSERT_STR_EQ(t.host, "eu.example.com");
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "mistral https://eu.example.com:443/v1");
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    /* the speech-to-text provider is Mistral too, with its own key */
    snprintf(s.voice_stt_provider, sizeof s.voice_stt_provider, "mistral");
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "sk-stt");
    ASSERT_EQ(voice_ais_key_shared(&s), VAIS_KEY_OWN);
    s.voice_tts_base[0] = '\0';
    ASSERT_EQ(voice_ais_key_shared(&s), VAIS_KEY_STT);
    TEST_END();
}

int test_vais_old_custom_url_ignored_for_mistral(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    base_settings(&s);
    snprintf(s.voice_tts_url, sizeof s.voice_tts_url, "http://10.0.0.5:8880/v1");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "sk-m");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.url, "https://api.mistral.ai/v1/audio/speech");
    ASSERT_STR_EQ(t.host, "api.mistral.ai");
    TEST_END();
}

int test_vais_bad_base(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "sk-m");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://h/v1?x=1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is not valid");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "http://127.0.0.1:9/v1");
    snprintf(s.tts_api_key_for, sizeof s.tts_api_key_for, "mistral http://127.0.0.1:9/v1");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);   /* plain http is allowed */
    ASSERT_STR_EQ(t.url, "http://127.0.0.1:9/v1/audio/speech");
    ASSERT_STR_EQ(t.host, "127.0.0.1:9");
    TEST_END();
}

int test_vais_set_provider(void)
{
    TEST_BEGIN();
    static Settings s;
    base_settings(&s);
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://eu.example.com/v1");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "v");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "m");
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "calm");
    ASSERT_EQ(voice_ais_set_provider(&s, "mistral"), 0);
    ASSERT_STR_EQ(s.voice_tts_base, "https://eu.example.com/v1");
    ASSERT_EQ(voice_ais_set_provider(&s, "nope"), 0);
    ASSERT_EQ(voice_ais_set_provider(&s, NULL), 0);
    ASSERT_STR_EQ(s.voice_tts_provider, "mistral");
    ASSERT_STR_EQ(s.voice_ai_voice, "v");
    ASSERT_EQ(voice_ais_set_provider(&s, "custom"), 1);
    ASSERT_STR_EQ(s.voice_tts_provider, "custom");
    ASSERT_STR_EQ(s.voice_tts_base, "");
    ASSERT_STR_EQ(s.voice_ai_voice, "");
    ASSERT_STR_EQ(s.voice_ai_tts_model, "");
    ASSERT_STR_EQ(s.voice_ai_style, "calm");
    TEST_END();
}

int test_vais_save_normalise_base(void)
{
    TEST_BEGIN();
    static const char *const dflt[] = {"", "  ", "https://api.mistral.ai/v1/", "HTTPS://api.mistral.ai:443/v1",
                                       "https://api.mistral.ai/v1/audio/speech"};
    static Settings s;
    for (size_t i = 0; i < sizeof dflt / sizeof dflt[0]; i++) {
        base_settings(&s);
        snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "%s", dflt[i]);
        voice_ais_save_normalise(&s);
        ASSERT_STR_EQ(s.voice_tts_base, "");
    }
    base_settings(&s);
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://eu.example.com/v1/");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_tts_base, "https://eu.example.com/v1");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "not a url");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_tts_base, "not a url");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "voice_1787");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "voxtral-mini-tts-3-0");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_ai_voice, "");
    ASSERT_STR_EQ(s.voice_ai_tts_model, "");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "voice_590");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_ai_voice, "voice_590");
    base_settings(&s);
    set_custom(&s, "http://h/v1/", "kokoro", "bf_emma");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://x.example/v1/");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_tts_url, "http://h/v1/");
    ASSERT_STR_EQ(s.voice_ai_voice, "bf_emma");
    ASSERT_STR_EQ(s.voice_ai_tts_model, "kokoro");
    ASSERT_STR_EQ(s.voice_tts_base, "https://x.example/v1/");
    TEST_END();
}

int test_vais_resolve_builtin_binding_too_long(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200], b[CFG_STR_MAX];
    base_settings(&s);
    /* a Mistral base of 250 characters: "mistral " + its canonical form overflows CFG_STR_MAX */
    char url[CFG_STR_MAX];
    memcpy(url, "https://", 8);
    memset(url + 8, 'h', 242);
    url[250] = '\0';
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "%s", url);
    voice_ais_binding(&s, b, sizeof b);
    ASSERT_STR_EQ(b, "");
    /* no key typed: not "too long" (a built-in then asks for its key instead) */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_TRUE(strcmp(err, "The reading server address is too long") != 0);
    /* an own key typed: refused as too long */
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "secret");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "The reading server address is too long");
    ASSERT_TRUE(strstr(err, "secret") == NULL);
    TEST_END();
}

int test_vais_same_origin(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_same_origin("http://h.example/v1", "https://h.example/v1"), 0);
    ASSERT_EQ(voice_ais_same_origin("https://h.example/v1", "https://h.example:443/v1"), 1);
    ASSERT_EQ(voice_ais_same_origin("http://h.example", "http://h.example:80/x"), 1);
    ASSERT_EQ(voice_ais_same_origin("https://h.example/v1", "https://h.example:8443/v1"), 0);
    ASSERT_EQ(voice_ais_same_origin("https://h.example/v1", "https://H.Example/other"), 1);
    ASSERT_EQ(voice_ais_same_origin("https://h.example", "https://o.example"), 0);
    ASSERT_EQ(voice_ais_same_origin("nonsense", "https://h.example"), 0);
    TEST_END();
}

int test_vais_openai_defaults(void)
{
    TEST_BEGIN();
    Settings s;
    VoiceAisTarget t;
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "openai");
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "k");     /* shared at the default base */
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.voice, "marin");
    ASSERT_STR_EQ(t.model, "gpt-4o-mini-tts");
    ASSERT_STR_EQ(t.url, "https://api.openai.com/v1/audio/speech");
    TEST_END();
}

int test_vais_openai_shares_stt_key(void)
{
    TEST_BEGIN();
    Settings s;
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "openai");
    ASSERT_EQ(voice_ais_key_shared(&s), VAIS_KEY_STT);
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://proxy.example.com/v1");
    ASSERT_EQ(voice_ais_key_shared(&s), VAIS_KEY_OWN);
    TEST_END();
}

/* ---- Azure AI Speech ---- */

int test_vais_azure_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "azure");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "az-key");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://eastus.tts.speech.microsoft.com/cognitiveservices/v1");
    ASSERT_STR_EQ(t.voice, "en-GB-SoniaNeural");
    ASSERT_STR_EQ(t.lang, "en-GB");
    ASSERT_STR_EQ(t.model, "");
    ASSERT_EQ(t.shape, VAIS_SHAPE_AZURE);
    ASSERT_EQ(t.auth, VAIS_AUTH_AZURE);
    ASSERT_EQ(t.send_instructions, 0);
    /* a stale model setting is never sent, and a typed style is ignored (the row has none) */
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "gpt-4o-mini-tts");
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.model, "");
    ASSERT_EQ(t.send_instructions, 0);
    /* a voice with no locale falls back to en-US */
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "MyVoice");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.voice, "MyVoice");
    ASSERT_STR_EQ(t.lang, "en-US");
    /* a pasted full endpoint resolves to the base plus one suffix */
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base,
             "https://uksouth.tts.speech.microsoft.com/cognitiveservices/v1");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://uksouth.tts.speech.microsoft.com/cognitiveservices/v1");
    TEST_END();
}

int test_vais_azure_region_edit_asks_key(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "azure");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://uksouth.tts.speech.microsoft.com");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "az-key");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "az-key");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://westeurope.tts.speech.microsoft.com");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an API key for reading replies aloud");
    ASSERT_STR_EQ(voice_ais_key(&s, &t), "");
    ASSERT_STR_EQ(t.host, "westeurope.tts.speech.microsoft.com");
    TEST_END();
}

int test_vais_eleven_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "elevenlabs");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "xi-key");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.elevenlabs.io/v1/text-to-speech/6WwXjDDEMyNmFG95zycZ/"
                         "stream?output_format=pcm_24000");
    ASSERT_STR_EQ(t.host, "api.elevenlabs.io");
    ASSERT_STR_EQ(t.voice, "6WwXjDDEMyNmFG95zycZ");
    ASSERT_STR_EQ(t.model, "eleven_flash_v2_5");
    ASSERT_EQ(t.shape, VAIS_SHAPE_ELEVEN);
    ASSERT_EQ(t.auth, VAIS_AUTH_XI);
    ASSERT_EQ(t.send_instructions, 0);
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "Ab_9-z");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.elevenlabs.io/v1/text-to-speech/Ab_9-z/"
                         "stream?output_format=pcm_24000");
    TEST_END();
}

int test_vais_eleven_voice_refused(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    const char *bad[] = {"a/b", "a?b", "a b", "a%2F", "a.b", "a\xC3\xA9"};
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "elevenlabs");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "xi-key");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "%s", bad[i]);
        voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
        err[0] = '\0';
        ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
        ASSERT_STR_EQ(err, "Enter an ElevenLabs voice ID");
    }
    /* 63 characters is the longest voice ID resolve accepts (the next test refuses 64). */
    memset(s.voice_ai_voice, 'a', 63);
    s.voice_ai_voice[63] = '\0';
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(strlen(t.voice), (size_t)63);
    TEST_END();
}

int test_vais_openai_model_seeds(void)
{
    TEST_BEGIN();
    const VoiceAisProvider *o = voice_ais_provider_find("openai");
    ASSERT_NOT_NULL(o);
    if (o) {
        ASSERT_STR_EQ(o->models[0], "gpt-4o-mini-tts");
        ASSERT_NULL(o->models[1]);
        ASSERT_STR_EQ(o->voices[0], "marin");
    }
    /* a typed classic model still resolves, with a classic voice */
    static Settings s;
    VoiceAisTarget t;
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "openai");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "tts-1");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "alloy");
    snprintf(s.stt_api_key, sizeof s.stt_api_key, "k");     /* OpenAI shares the STT key */
    ASSERT_EQ(voice_ais_resolve(&s, &t, NULL, 0), 1);
    ASSERT_STR_EQ(t.model, "tts-1");
    ASSERT_STR_EQ(t.voice, "alloy");
    TEST_END();
}

int test_vais_eleven_voice_64_refused(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    ASSERT_TRUE(sizeof s.voice_ai_voice >= 128);
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "elevenlabs");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "xi-key");
    memset(s.voice_ai_voice, 'a', 64);
    s.voice_ai_voice[64] = '\0';
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter an ElevenLabs voice ID");
    TEST_END();
}

int test_vais_template_cut_needs_stream(void)
{
    TEST_BEGIN();
    char o[512];
    static const char *const sfx = "/text-to-speech/{voice}/stream?output_format=pcm_24000";
    /* a proxy path that merely holds the fixed part is a base, not a pasted endpoint */
    ASSERT_EQ(voice_ais_base_normalise("https://proxy.example/text-to-speech/v1", sfx, 0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://proxy.example/text-to-speech/v1");
    ASSERT_EQ(voice_ais_base_normalise("https://proxy.example/v1/text-to-speech/XYZ/stream", sfx, 0, o,
                                       sizeof o), 1);
    ASSERT_STR_EQ(o, "https://proxy.example/v1");
    TEST_END();
}

/* A base pasted with leading blanks is normalised on the page copy, so the clear-text
 * hint (which tests that copy) sees http:// and shows. */
int test_vais_cleartext_after_normalise(void)
{
    TEST_BEGIN();
    static const char *const in[] = {" http://remote.example/v1", "\thttp://remote.example/v1",
                                     "  \t http://remote.example/v1/audio/speech"};
    static Settings s;
    for (size_t i = 0; i < sizeof in / sizeof in[0]; i++) {
        base_settings(&s);
        snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "openai");
        snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "%s", in[i]);
        voice_ais_save_normalise(&s);
        ASSERT_STR_EQ(s.voice_tts_base, "http://remote.example/v1");
        ASSERT_EQ(net_url_cleartext_remote(s.voice_tts_base), 1);
    }
    TEST_END();
}

int test_vais_eleven_pasted_endpoint(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "elevenlabs");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "xi-key");
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base,
             "https://api.elevenlabs.io/v1/text-to-speech/XYZ/stream?output_format=pcm_24000");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_STR_EQ(s.tts_api_key_for, "elevenlabs");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.elevenlabs.io/v1/text-to-speech/6WwXjDDEMyNmFG95zycZ/"
                         "stream?output_format=pcm_24000");
    voice_ais_save_normalise(&s);
    ASSERT_STR_EQ(s.voice_tts_base, "");
    /* a path that ends at the speech endpoint, with or without its slash, is cut too */
    char o[512];
    ASSERT_EQ(voice_ais_base_normalise("https://api.elevenlabs.io/v1/text-to-speech/",
                                       "/text-to-speech/{voice}/stream?output_format=pcm_24000",
                                       0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://api.elevenlabs.io/v1");
    ASSERT_EQ(voice_ais_base_normalise("https://api.elevenlabs.io/v1/text-to-speech",
                                       "/text-to-speech/{voice}/stream?output_format=pcm_24000",
                                       0, o, sizeof o), 1);
    ASSERT_STR_EQ(o, "https://api.elevenlabs.io/v1");
    /* the default base retyped (host case, :443, trailing slash) is the default: saved as "" */
    const char *retyped[] = {"https://API.ElevenLabs.io/v1", "https://api.elevenlabs.io:443/v1",
                             "https://api.elevenlabs.io/v1/"};
    for (size_t i = 0; i < sizeof retyped / sizeof retyped[0]; i++) {
        snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "%s", retyped[i]);
        voice_ais_save_normalise(&s);
        ASSERT_STR_EQ(s.voice_tts_base, "");
    }
    TEST_END();
}

int test_vais_voice_path_checked(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    const char *bad[] = {"a/b", "a?b", "a b", "a\r\nX: y"};
    size_t n = 0, rows = 0;
    const VoiceAisProvider *ps = voice_ais_providers(&n);
    for (size_t i = 0; i < n; i++) {
        if (!strstr(ps[i].suffix, "{voice}")) continue;
        rows++;
        for (size_t j = 0; j < sizeof bad / sizeof bad[0]; j++) {
            base_settings(&s);
            snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "%s", ps[i].id);
            snprintf(s.tts_api_key, sizeof s.tts_api_key, "key");
            snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "%s", bad[j]);
            voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
            err[0] = '\0';
            ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
            ASSERT_TRUE(err[0] != '\0');
        }
    }
    ASSERT_TRUE(rows >= 1);
    TEST_END();
}

int test_vais_415_fatal(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_failure_fatal(415), 1);
    char r[200];
    voice_ais_failure_reason_for("azure", 415, NULL, r, sizeof r);
    ASSERT_STR_EQ(r, "the read-aloud provider returned HTTP 415");
    TEST_END();
}

int test_vais_google_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "google");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "goog-key");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://texttospeech.googleapis.com/v1/text:synthesize");
    ASSERT_STR_EQ(t.host, "texttospeech.googleapis.com");
    ASSERT_STR_EQ(t.voice, "en-GB-Chirp3-HD-Kore");
    ASSERT_STR_EQ(t.lang, "en-GB");
    ASSERT_STR_EQ(t.model, "");
    ASSERT_EQ(t.auth, VAIS_AUTH_GOOG);
    ASSERT_EQ(t.shape, VAIS_SHAPE_GOOGLE);
    ASSERT_EQ(t.send_instructions, 0);
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "cmn-CN-Wavenet-A");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.lang, "cmn-CN");
    TEST_END();
}

int test_vais_google_voice_refused(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "google");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "goog-key");
    snprintf(s.voice_ai_voice, sizeof s.voice_ai_voice, "Kore");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 0);
    ASSERT_STR_EQ(err, "Enter a Google voice name such as en-GB-Neural2-A");
    TEST_END();
}

/* ---- Google Gemini ---- */

int test_vais_gemini_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200] = "";
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "gemini");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "gem-key");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://generativelanguage.googleapis.com/v1beta/interactions");
    ASSERT_STR_EQ(t.host, "generativelanguage.googleapis.com");
    ASSERT_STR_EQ(t.model, "gemini-3.8-flash-tts");
    ASSERT_STR_EQ(t.voice, "Kore");
    ASSERT_EQ(t.auth, VAIS_AUTH_GOOG);
    ASSERT_EQ(t.shape, VAIS_SHAPE_GEMINI);
    ASSERT_EQ(t.send_instructions, 0);
    snprintf(s.voice_ai_style, sizeof s.voice_ai_style, "calm");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_EQ(t.send_instructions, 1);
    ASSERT_STR_EQ(t.style, "calm");
    snprintf(s.voice_ai_tts_model, sizeof s.voice_ai_tts_model, "gemini-3.8-flash-lite-tts");
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.model, "gemini-3.8-flash-lite-tts");
    TEST_END();
}

/* Spec 7.2: the speech base (.../v1beta) and the speech-to-text base (.../v1beta/openai) are on
 * one host, so the AI assistant's Gemini key serves Gemini speech; another host does not. */
int test_vais_gemini_shares_across_bases(void)
{
    TEST_BEGIN();
    static Settings s;
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "gemini");
    s.voice_stt_use_ai = 1;
    snprintf(s.ai_provider, sizeof s.ai_provider, "gemini");
    snprintf(s.ai_api_key, sizeof s.ai_api_key, "chat-key");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_CHAT);
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://proxy.example.com/v1beta");
    ASSERT_EQ(voice_ais_key_shared(&s), (int)VAIS_KEY_OWN);
    TEST_END();
}

int test_vais_code_hr(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_CODE_KEY(1004)), 1);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_CODE_REQ(2013)), 1);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_CODE_BUSY(1002)), 0);
    ASSERT_EQ(voice_ais_failure_fatal(VOICE_AIS_HR_STREAM), 0);
    char why[128];
    voice_ais_failure_reason_for("minimax", VOICE_AIS_HR_CODE_KEY(1004), NULL, why, sizeof why);
    ASSERT_STR_EQ(why, "the read-aloud provider refused the key (code 1004)");
    voice_ais_failure_reason_for("minimax", VOICE_AIS_HR_CODE_REQ(2013), NULL, why, sizeof why);
    ASSERT_STR_EQ(why, "the read-aloud provider refused the request (code 2013)");
    voice_ais_failure_reason_for("minimax", VOICE_AIS_HR_CODE_BUSY(1002), NULL, why, sizeof why);
    ASSERT_STR_EQ(why, "the read-aloud provider could not answer (code 1002)");
    ASSERT_EQ(voice_ais_hr_code(VOICE_AIS_HR_CODE_KEY(1004)), 1004L);
    ASSERT_EQ(voice_ais_hr_code(VOICE_AIS_HR_CODE_REQ(0)), 0L);
    ASSERT_EQ(voice_ais_hr_code(VOICE_AIS_HR_CODE_BUSY(99999)), 99999L);
    ASSERT_EQ(voice_ais_hr_code(401), -1L);
    ASSERT_EQ(voice_ais_hr_code(0), -1L);
    ASSERT_EQ(voice_ais_hr_code(VOICE_AIS_HR_NET), -1L);
    ASSERT_EQ(voice_ais_hr_code(VOICE_AIS_HR_STREAM), -1L);
    /* the class table */
    static const long key[] = {1004, 1008, 2049, 2053, 2057, 2067};
    static const long busy[] = {1000, 1001, 1002, 1013, 1039, 1024, 1033, 1041, 1045, 2045, 2046, 2047, 2064, 2066};
    static const long req[] = {1026, 1042, 2013, 2052, 5, 99999};
    for (size_t i = 0; i < sizeof key / sizeof key[0]; i++)
        ASSERT_EQ((int)voice_ais_minimax_class(key[i]), (int)VAIS_CODE_KEY);
    for (size_t i = 0; i < sizeof busy / sizeof busy[0]; i++)
        ASSERT_EQ((int)voice_ais_minimax_class(busy[i]), (int)VAIS_CODE_BUSY);
    for (size_t i = 0; i < sizeof req / sizeof req[0]; i++)
        ASSERT_EQ((int)voice_ais_minimax_class(req[i]), (int)VAIS_CODE_REQ);
    TEST_END();
}

int test_vais_minimax_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "minimax");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "k");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.minimax.io/v1/t2a_v2");
    ASSERT_STR_EQ(t.model, "speech-2.8-turbo");
    ASSERT_STR_EQ(t.voice, "English_Graceful_Lady");
    ASSERT_STR_EQ(t.host, "api.minimax.io");
    ASSERT_EQ((int)t.shape, (int)VAIS_SHAPE_MINIMAX);
    ASSERT_EQ((int)t.auth, (int)VAIS_AUTH_BEARER);
    ASSERT_EQ(t.send_instructions, 0);
    /* a pasted full endpoint resolves to the base plus one suffix */
    snprintf(s.voice_tts_base, sizeof s.voice_tts_base, "https://api.minimaxi.com/v1/t2a_v2");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);   /* a new host: the key is bound again */
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.minimaxi.com/v1/t2a_v2");
    TEST_END();
}

/* ---- Qwen ---- */

#define FIX_QWEN     "tests/fixtures/voice_tts/provisional_qwen.sse"
#define FIX_QWEN_ERR "tests/fixtures/voice_tts/provisional_qwen_error.sse"

static void qwen_rec_init(EvRec *r)
{
    rec_init(r);
    r->qwen = 1;
}

int test_vais_qwen_events_fixture(void)
{
    TEST_BEGIN();
    EvRec r;
    qwen_rec_init(&r);
    ASSERT_EQ(feed_file(FIX_QWEN, 65536, &r), 1);
    ASSERT_EQ(r.n, 4);
    for (int i = 0; i < 3; i++) ASSERT_EQ(r.kinds[i], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[3], (int)VAIS_EV_DONE);
    ASSERT_EQ((long)r.audio_len, 2400L);
    ASSERT_EQ((long)r.max_delta, 800L);
    ASSERT_EQ(r.event_http, 0);
    rec_free(&r);
    TEST_END();
}

int test_vais_qwen_error_event(void)
{
    TEST_BEGIN();
    EvRec r;
    qwen_rec_init(&r);
    ASSERT_EQ(feed_file(FIX_QWEN_ERR, 65536, &r), 1);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_ERROR);
    rec_free(&r);
    /* a non-empty top-level code is an error without the event name; an empty one is not */
    qwen_rec_init(&r);
    feed_text("data: {\"code\":\"Throttling\",\"message\":\"m\"}\n\n", &r);
    ASSERT_EQ(r.n, 1);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    qwen_rec_init(&r);
    feed_text("data: {\"code\":\"\",\"output\":{\"finish_reason\":null}}\n\n", &r);
    ASSERT_EQ(r.n, 0);
    rec_free(&r);
    /* a code longer than 255 bytes is still a code: audio first, then the error */
    {
        static char line[512];
        char code[301];
        memset(code, 'E', 300);
        code[300] = '\0';
        snprintf(line, sizeof line,
                 "data: {\"output\":{\"audio\":{\"data\":\"AAAA\"}}}\n\ndata: {\"code\":\"%s\"}\n\n", code);
        qwen_rec_init(&r);
        feed_text(line, &r);
        ASSERT_EQ(r.n, 2);
        ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
        ASSERT_EQ(r.kinds[1], (int)VAIS_EV_ERROR);
        rec_free(&r);
    }
    /* a stop with no audio before it is a failure; bad base64 is one too */
    qwen_rec_init(&r);
    feed_text("data: {\"output\":{\"finish_reason\":\"stop\",\"audio\":{\"data\":\"\"}}}\n\n", &r);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    qwen_rec_init(&r);
    feed_text("data: {\"output\":{\"audio\":{\"data\":\"!!!!\"}}}\n\n", &r);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_ERROR);
    rec_free(&r);
    /* audio and stop on one line: the audio, then DONE */
    qwen_rec_init(&r);
    feed_text("data: {\"output\":{\"finish_reason\":\"stop\",\"audio\":{\"data\":\"AAAA\"}}}\n\n", &r);
    ASSERT_EQ(r.n, 2);
    ASSERT_EQ(r.kinds[0], (int)VAIS_EV_AUDIO);
    ASSERT_EQ(r.kinds[1], (int)VAIS_EV_DONE);
    rec_free(&r);
    TEST_END();
}

int test_vais_qwen_split_reads(void)
{
    TEST_BEGIN();
    EvRec a, b;
    qwen_rec_init(&a);
    qwen_rec_init(&b);
    ASSERT_EQ(feed_file(FIX_QWEN, 65536, &a), 1);
    ASSERT_EQ(feed_file(FIX_QWEN, 1, &b), 1);
    ASSERT_EQ(b.n, a.n);
    for (int i = 0; i < a.n && i < b.n; i++) ASSERT_EQ(b.kinds[i], a.kinds[i]);
    ASSERT_EQ((long)b.audio_len, (long)a.audio_len);
    ASSERT_TRUE(a.audio && b.audio && memcmp(a.audio, b.audio, a.audio_len) == 0);
    rec_free(&a);
    rec_free(&b);
    TEST_END();
}

int test_vais_qwen_resolve(void)
{
    TEST_BEGIN();
    static Settings s;
    VoiceAisTarget t;
    char err[200];
    base_settings(&s);
    snprintf(s.voice_tts_provider, sizeof s.voice_tts_provider, "qwen");
    snprintf(s.tts_api_key, sizeof s.tts_api_key, "k");
    voice_ais_binding(&s, s.tts_api_key_for, sizeof s.tts_api_key_for);
    ASSERT_EQ(voice_ais_resolve(&s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://dashscope-intl.aliyuncs.com/api/v1/services/aigc/multimodal-generation/generation");
    ASSERT_STR_EQ(t.model, "qwen3-tts-flash");
    ASSERT_STR_EQ(t.voice, "Cherry");
    ASSERT_STR_EQ(t.host, "dashscope-intl.aliyuncs.com");
    ASSERT_EQ((int)t.shape, (int)VAIS_SHAPE_QWEN);
    ASSERT_EQ((int)t.auth, (int)VAIS_AUTH_BEARER);
    ASSERT_EQ((long)t.max_chunk, 600L);
    ASSERT_EQ(t.send_instructions, 0);
    size_t n = 0;
    const VoiceAisProvider *p = voice_ais_providers(&n);
    for (size_t i = 0; i < n; i++)
        ASSERT_EQ((long)p[i].max_chunk, strcmp(p[i].id, "qwen") == 0 ? 600L : 0L);
    TEST_END();
}

/* Reading with the shared speech-to-text key keeps that key's binding. */
int test_vais_shared_key_respects_binding(void)
{
    TEST_BEGIN();
    Settings *s = (Settings *)calloc(1, sizeof(*s));
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    config_default_settings(s);
    s->voice_stt_use_ai = 0;
    snprintf(s->voice_stt_provider, sizeof s->voice_stt_provider, "mistral");
    snprintf(s->voice_tts_provider, sizeof s->voice_tts_provider, "mistral");
    snprintf(s->stt_api_key, sizeof s->stt_api_key, "gsk-other");
    snprintf(s->stt_api_key_for, sizeof s->stt_api_key_for, "groq");
    VoiceAisTarget t;
    memset(&t, 0, sizeof t);
    t.key_from = (VoiceAisKey)voice_ais_key_shared(s);
    ASSERT_EQ(t.key_from, VAIS_KEY_STT);
    ASSERT_STR_EQ(voice_ais_key(s, &t), "");
    char err[160];
    ASSERT_EQ(voice_ais_resolve(s, &t, err, sizeof err), 0);
    snprintf(s->stt_api_key_for, sizeof s->stt_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_resolve(s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(s, &t), "gsk-other");
    free(s);
    TEST_END();
}
