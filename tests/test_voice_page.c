/* tests/test_voice_page.c -- the Voice settings page's decisions. Keys are made up. */
#include "test_framework.h"
#include "config.h"
#include "voice_config.h"
#include "voice_aispeech.h"
#include "voice_page.h"
#include "voice_stt.h"
#include "voice_read.h"
#include "settings_same.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define SET(field, text) snprintf((field), sizeof(field), "%s", (text))
#define CUSTOM_CHAT "http://box.lan:8080/v1/chat/completions"
#define CUSTOM_BASE "http://box.lan:8080/v1"

static Settings *vp_new(const char *assistant)
{
    Settings *s = (Settings *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    config_default_settings(s);
    s->ai_enabled = 1;
    SET(s->ai_provider, assistant);
    SET(s->ai_api_key, "ai-key");
    if (strcmp(assistant, "custom") == 0) SET(s->ai_custom_url, CUSTOM_CHAT);
    return s;
}

/* The page as it opens, nothing touched. */
static VoicePageChoice vp_choice(const Settings *s, const VoicePageView *v)
{
    VoicePageChoice c;
    memset(&c, 0, sizeof c);
    c.provider = v->provider;
    c.url = v->url;
    c.key = v->own_key ? voice_page_saved_key(s, v->provider) : "";
    c.showed_key = v->own_key;
    c.follows = v->follows;
    c.different = v->different;
    c.reader = v->reader;
    c.pristine = v->pristine;
    return c;
}

/* ---- the table of saved states for the round trip ---- */

typedef void (*VpSetup)(Settings *s);

static void st_default_off(Settings *s) { (void)s; }
static void st_default_on(Settings *s) { s->voice_enabled = 1; }
static void st_parked_groq(Settings *s)
{
    s->voice_enabled = 1;
    SET(s->stt_api_key, "gsk-parked");
    SET(s->stt_api_key_for, "groq");
}
static void st_own_groq(Settings *s)
{
    s->voice_enabled = 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "groq");
    SET(s->stt_api_key, "gsk-own");
    SET(s->stt_api_key_for, "groq");
}
static void st_unbound_groq(Settings *s) { st_own_groq(s); s->stt_api_key_for[0] = '\0'; }
static void st_two_keys(Settings *s)
{
    s->voice_enabled = 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "mistral");
    SET(s->stt_api_key, "mi-own");
    SET(s->stt_api_key_for, "mistral");
    s->voice_speech_engine = VOICE_SPEECH_AI;
    SET(s->voice_tts_provider, "elevenlabs");
    SET(s->tts_api_key, "xi-own");
    SET(s->tts_api_key_for, "elevenlabs");
    SET(s->voice_ai_voice, "voice-x");
    SET(s->voice_ai_tts_model, "model-x");
}
static void st_same_mistral(Settings *s)
{
    st_two_keys(s);
    SET(s->voice_tts_provider, "mistral");
    s->tts_api_key[0] = s->tts_api_key_for[0] = '\0';
}
static void st_other_host(Settings *s)
{
    st_same_mistral(s);
    SET(s->voice_tts_base, "https://proxy.lan/v1");
}
static void st_unknown_reader(Settings *s)
{
    st_two_keys(s);
    SET(s->voice_tts_provider, "a-provider-of-the-future");
}
static void st_custom_own(Settings *s)
{
    s->voice_enabled = 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "custom");
    SET(s->voice_stt_url, "http://10.0.0.5:8880/v1/");
    s->voice_speech_engine = VOICE_SPEECH_AI;
    SET(s->voice_tts_provider, "custom");
    SET(s->voice_tts_url, "http://10.0.0.5:8880/v1/audio/speech");
    SET(s->voice_ai_tts_model, "kokoro");
}
static void st_custom_two_servers(Settings *s)
{
    st_custom_own(s);
    SET(s->voice_tts_url, "http://10.0.0.6:8880/v1");
}

static const struct { const char *assistant; VpSetup set; } k_round[] = {
    { "openai", st_default_off }, { "openai", st_default_on }, { "anthropic", st_default_off },
    { "anthropic", st_default_on }, { "gemini", st_default_on }, { "custom", st_default_off },
    { "openai", st_parked_groq }, { "gemini", st_parked_groq }, { "openai", st_own_groq },
    { "anthropic", st_own_groq }, { "openai", st_unbound_groq }, { "openai", st_two_keys },
    { "gemini", st_two_keys }, { "openai", st_same_mistral }, { "openai", st_other_host },
    { "openai", st_unknown_reader }, { "openai", st_custom_own },
    { "openai", st_custom_two_servers },
};

int test_voice_page_round_trip_changes_nothing(void)
{
    TEST_BEGIN();
    for (size_t i = 0; i < sizeof k_round / sizeof k_round[0]; i++) {
        Settings *s = vp_new(k_round[i].assistant);
        ASSERT_NOT_NULL(s);
        if (!s) continue;
        k_round[i].set(s);
        Settings *was = (Settings *)malloc(sizeof(*was));
        ASSERT_NOT_NULL(was);
        if (was) {
            memcpy(was, s, sizeof(*s));
            VoicePageView v;
            voice_page_open(s, &v);
            VoicePageChoice c = vp_choice(s, &v);
            voice_page_apply(s, &c);
            if (memcmp(was, s, sizeof(*s)) != 0) printf("  round trip case %u\n", (unsigned)i);
            ASSERT_EQ(memcmp(was, s, sizeof(*s)), 0);
            free(was);
        }
        free(s);
    }
    TEST_END();
}

/* A saved Windows voice survives with every provider, ticked where one could read. */
int test_voice_page_saved_windows_voice_stays(void)
{
    TEST_BEGIN();
    static const char *const p[] = { "openai", "groq", "mistral", "gemini", "custom" };
    for (size_t i = 0; i < 5; i++) {
        Settings *s = vp_new("anthropic");
        ASSERT_NOT_NULL(s);
        if (!s) continue;
        s->voice_enabled = 1;
        s->voice_stt_use_ai = 0;
        SET(s->voice_stt_provider, p[i]);
        SET(s->voice_stt_url, "http://10.0.0.5/v1");
        SET(s->voice_windows_voice, "tok-hazel");
        VoicePageView v;
        voice_page_open(s, &v);
        ASSERT_EQ(v.keep_windows, 1);
        /* "openai" with no key is nothing set up: the page shows Mistral */
        ASSERT_EQ(v.different, voice_page_same_can_read(i == 0 ? "mistral" : p[i]));
        ASSERT_STR_EQ(v.reader, "windows");
        ASSERT_EQ(voice_page_tick_after_provider(&v, "mistral"), 1);
        ASSERT_EQ(voice_page_tick_after_provider(&v, "groq"), 0);
        VoicePageChoice c = vp_choice(s, &v);
        voice_page_apply(s, &c);
        ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
        free(s);
    }
    TEST_END();
}

int test_voice_page_open_follows_or_not(void)
{
    TEST_BEGIN();
    VoicePageView v;
    Settings *s = vp_new("gemini");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    /* case 1 */
    st_parked_groq(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 1);
    ASSERT_STR_EQ(v.provider, "gemini");
    ASSERT_STR_EQ(v.url, "");
    ASSERT_EQ(v.own_key, 0);
    /* case 1, Custom: the address is the assistant's base */
    SET(s->ai_provider, "custom");
    SET(s->ai_custom_url, CUSTOM_CHAT);
    voice_page_open(s, &v);
    ASSERT_STR_EQ(v.provider, "custom");
    ASSERT_STR_EQ(v.url, CUSTOM_BASE);
    /* case 2 */
    config_default_settings(s);
    SET(s->ai_provider, "anthropic");
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 1);
    ASSERT_STR_EQ(v.provider, "mistral");
    ASSERT_EQ(v.own_key, 0);
    /* case 3: openai with a key is a set-up provider */
    SET(s->stt_api_key, "sk-own");
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 0);
    ASSERT_STR_EQ(v.provider, "openai");
    ASSERT_EQ(v.own_key, 1);
    /* case 3: use_ai off */
    st_own_groq(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 0);
    ASSERT_STR_EQ(v.provider, "groq");
    ASSERT_EQ(v.own_key, 1);
    ASSERT_STR_EQ(voice_page_saved_key(s, "groq"), "gsk-own");
    ASSERT_STR_EQ(voice_page_saved_key(s, "mistral"), "");
    free(s);
    TEST_END();
}

int test_voice_page_tick_and_never_set_up(void)
{
    TEST_BEGIN();
    VoicePageView v;
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 1);
    ASSERT_EQ(v.different, 0);
    ASSERT_STR_EQ(v.reader, "windows");       /* OpenAI does not read by default */
    s->voice_enabled = 1;                      /* used before: not never set up */
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 0);
    s->voice_enabled = 0;
    SET(s->ai_provider, "gemini");
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 0);
    ASSERT_STR_EQ(v.reader, "gemini");
    SET(s->ai_provider, "custom");
    SET(s->ai_custom_url, CUSTOM_CHAT);
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 1);
    ASSERT_EQ(v.different, 1);
    ASSERT_STR_EQ(v.reader, "windows");
    ASSERT_EQ(voice_page_tick_after_provider(&v, "mistral"), 0);
    ASSERT_EQ(voice_page_tick_after_provider(&v, "custom"), 1);
    /* a saved AI reader: the tick stays as it is */
    st_two_keys(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.keep_windows, 0);
    ASSERT_EQ(v.different, 1);
    ASSERT_STR_EQ(v.reader, "elevenlabs");
    ASSERT_EQ(voice_page_tick_after_provider(&v, "groq"), 1);
    st_same_mistral(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 0);
    ASSERT_EQ(voice_page_tick_after_provider(&v, "groq"), 0);
    st_other_host(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 1);
    st_custom_own(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 0);
    st_custom_two_servers(s);
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 1);
    free(s);
    TEST_END();
}

int test_voice_page_same_reader_and_shares(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_page_same_can_read("mistral"), 1);
    ASSERT_EQ(voice_page_same_can_read("gemini"), 1);
    ASSERT_EQ(voice_page_same_can_read("custom"), 1);
    ASSERT_EQ(voice_page_same_can_read("openai"), 0);
    ASSERT_EQ(voice_page_same_can_read("groq"), 0);
    ASSERT_STR_EQ(voice_page_same_reader("mistral"), "mistral");
    ASSERT_STR_EQ(voice_page_same_reader("openai"), "windows");
    ASSERT_EQ(voice_page_reader_shares("openai", "", "openai", "", ""), 1);
    ASSERT_EQ(voice_page_reader_shares("mistral", "", "elevenlabs", "", ""), 0);
    ASSERT_EQ(voice_page_reader_shares("groq", "", "windows", "", ""), 0);
    ASSERT_EQ(voice_page_reader_shares("mistral", "", "mistral", "", "https://proxy.lan/v1"), 0);
    ASSERT_EQ(voice_page_reader_shares("mistral", "", "mistral", "",
                                       "https://api.mistral.ai/v2"), 1);
    ASSERT_EQ(voice_page_reader_shares("custom", CUSTOM_BASE, "custom", CUSTOM_BASE "/", ""), 1);
    ASSERT_EQ(voice_page_reader_shares("custom", CUSTOM_BASE, "custom", "http://b/v1", ""), 0);
    TEST_END();
}

int test_voice_page_uses_assistant_and_follow(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("gemini");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    ASSERT_EQ(voice_page_uses_assistant(s, "gemini", "", ""), 1);
    ASSERT_EQ(voice_page_uses_assistant(s, "gemini", "", "typed"), 0);
    ASSERT_EQ(voice_page_uses_assistant(s, "mistral", "", ""), 0);
    s->ai_api_key[0] = '\0';
    ASSERT_EQ(voice_page_uses_assistant(s, "gemini", "", ""), 0);
    SET(s->ai_provider, "custom");
    SET(s->ai_custom_url, CUSTOM_CHAT);
    ASSERT_EQ(voice_page_uses_assistant(s, "custom", CUSTOM_BASE "/", ""), 1);
    ASSERT_EQ(voice_page_uses_assistant(s, "custom", "http://other/v1", ""), 0);
    SET(s->ai_provider, "anthropic");
    SET(s->ai_api_key, "ai-key");
    ASSERT_EQ(voice_page_uses_assistant(s, "anthropic", "", ""), 0);

    char p[32], u[512];
    voice_page_follow(s, p, sizeof p, u, sizeof u);
    ASSERT_STR_EQ(p, "mistral");
    ASSERT_STR_EQ(u, "");
    st_parked_groq(s);                          /* the stored one is openai with no key */
    voice_page_follow(s, p, sizeof p, u, sizeof u);
    ASSERT_STR_EQ(p, "mistral");
    SET(s->voice_stt_provider, "custom");
    SET(s->voice_stt_url, "http://10.0.0.5/v1");
    voice_page_follow(s, p, sizeof p, u, sizeof u);
    ASSERT_STR_EQ(p, "custom");
    ASSERT_STR_EQ(u, "http://10.0.0.5/v1");
    SET(s->ai_provider, "openai");
    voice_page_follow(s, p, sizeof p, u, sizeof u);
    ASSERT_STR_EQ(p, "openai");
    ASSERT_STR_EQ(u, "");
    free(s);
    TEST_END();
}

int test_voice_page_apply_provider_and_use_ai(void)
{
    TEST_BEGIN();
    VoicePageView v;
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    /* own provider equal to the assistant's with no key: the assistant's key */
    s->voice_enabled = 1;
    s->voice_stt_use_ai = 0;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    /* another provider chosen by hand */
    c.provider = "groq";
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_STR_EQ(s->voice_stt_provider, "groq");
    /* Custom at another address than the assistant's */
    SET(s->ai_provider, "custom");
    SET(s->ai_custom_url, CUSTOM_CHAT);
    c.provider = "custom";
    c.url = "http://10.0.0.5/v1";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_STR_EQ(s->voice_stt_url, "http://10.0.0.5/v1");
    /* unticked Custom: the reading address is the same one */
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_AI);
    ASSERT_STR_EQ(s->voice_tts_provider, "custom");
    ASSERT_STR_EQ(s->voice_tts_url, "http://10.0.0.5/v1");
    /* at the assistant's address: follows the assistant again, address left alone */
    c.url = CUSTOM_BASE;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    ASSERT_STR_EQ(s->voice_stt_url, "http://10.0.0.5/v1");
    ASSERT_STR_EQ(s->voice_tts_url, CUSTOM_BASE);
    free(s);
    TEST_END();
}

int test_voice_page_apply_keys(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    st_own_groq(s);
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    /* the provider changes and no key is typed: the old key stays, bound to it */
    c.provider = "mistral";
    c.key = "";
    c.showed_key = 0;
    s->stt_api_key_for[0] = '\0';
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "gsk-own");
    ASSERT_STR_EQ(s->stt_api_key_for, "groq");
    ASSERT_STR_EQ(s->voice_stt_provider, "mistral");
    /* typed then emptied on a box that showed nothing: the parked key stays */
    c.key_touched = 1;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "gsk-own");
    /* a box that showed a key for another provider does not remove it either */
    c.showed_key = 1;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "gsk-own");
    /* the key untouched is never removed, whatever the box holds */
    c.provider = "groq";
    c.key_touched = 0;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "gsk-own");
    /* emptied by hand while showing this provider's key: gone */
    c.key_touched = 1;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "");
    ASSERT_STR_EQ(s->stt_api_key_for, "");
    /* a new key is bound to the provider now selected, and drops a stale blob */
    SET(s->stt_api_key_enc_preserved, "$dpapi$v1$old");
    c.provider = "mistral";
    c.key = "mi-new";
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "mi-new");
    ASSERT_STR_EQ(s->stt_api_key_for, "mistral");
    ASSERT_STR_EQ(s->stt_api_key_enc_preserved, "");
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    free(s);
    TEST_END();
}

/* Case 2 with nothing chosen is left alone; voice off and never set up too. */
int test_voice_page_apply_leaves_alone(void)
{
    TEST_BEGIN();
    VoicePageView v;
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    s->voice_enabled = 1;                       /* ticked on the page */
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    ASSERT_STR_EQ(s->voice_stt_provider, "openai");
    /* a key typed in case 2 is a choice */
    c.key = "mi-new";
    c.key_touched = 1;
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_STR_EQ(s->voice_stt_provider, "mistral");
    ASSERT_STR_EQ(s->stt_api_key_for, "mistral");
    /* voice off and never set up: provider and reading fields stay */
    config_default_settings(s);
    SET(s->ai_provider, "gemini");
    c = vp_choice(s, &v);
    c.provider = "groq";
    c.follows = 0;
    c.different = 1;
    c.reader = "elevenlabs";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    ASSERT_STR_EQ(s->voice_stt_provider, "openai");
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    ASSERT_STR_EQ(s->voice_tts_provider, "mistral");
    /* the same choice with voice on is stored */
    s->voice_enabled = 1;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_stt_provider, "groq");
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_AI);
    ASSERT_STR_EQ(s->voice_tts_provider, "elevenlabs");
    free(s);
    TEST_END();
}

int test_voice_page_apply_reader(void)
{
    TEST_BEGIN();
    VoicePageView v;
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    st_two_keys(s);
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    /* the reader "windows" leaves the stored provider and its boxes */
    c.reader = "windows";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    ASSERT_STR_EQ(s->voice_tts_provider, "elevenlabs");
    ASSERT_STR_EQ(s->voice_ai_voice, "voice-x");
    /* a changed reader takes the new provider's defaults */
    c.reader = "openai";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_AI);
    ASSERT_STR_EQ(s->voice_tts_provider, "openai");
    ASSERT_STR_EQ(s->voice_ai_voice, "");
    ASSERT_STR_EQ(s->voice_ai_tts_model, "");
    ASSERT_STR_EQ(s->tts_api_key, "xi-own");
    /* unticked: the hearing provider reads, or Windows when it cannot */
    c.different = 0;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_tts_provider, "mistral");
    c.provider = "groq";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    /* unticked on a base at another host: back to the provider's own */
    st_other_host(s);
    c.provider = "mistral";
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_tts_base, "");
    free(s);
    TEST_END();
}

int test_voice_page_finish(void)
{
    TEST_BEGIN();
    ASSERT_STR_EQ(voice_finish_label(VFIN_BOX), "Put my words in the message box");
    ASSERT_STR_EQ(voice_finish_label(VFIN_SEND), "Send them straight away");
    ASSERT_STR_EQ(voice_finish_label(VFIN_CONVERSE), "Hold a conversation");
    ASSERT_EQ(voice_finish_from(VOICE_MODE_DICTATION, 0), VFIN_BOX);
    ASSERT_EQ(voice_finish_from(VOICE_MODE_DICTATION, 1), VFIN_SEND);
    ASSERT_EQ(voice_finish_from(VOICE_MODE_CONVERSATION, 0), VFIN_CONVERSE);
    ASSERT_EQ(voice_finish_from(VOICE_MODE_CONVERSATION, 1), VFIN_CONVERSE);
    int mode = VOICE_MODE_CONVERSATION, send = 0;
    voice_finish_apply(VFIN_SEND, &mode, &send);
    ASSERT_EQ(mode, VOICE_MODE_DICTATION);
    ASSERT_EQ(send, 1);
    voice_finish_apply(VFIN_CONVERSE, &mode, &send);
    ASSERT_EQ(mode, VOICE_MODE_CONVERSATION);
    ASSERT_EQ(send, 1);
    voice_finish_apply(VFIN_BOX, &mode, &send);
    ASSERT_EQ(mode, VOICE_MODE_DICTATION);
    ASSERT_EQ(send, 0);
    TEST_END();
}

static VoicePageState vp_state(const char *provider)
{
    VoicePageState in;
    memset(&in, 0, sizeof in);
    in.voice = in.assistant = in.has_key = 1;
    in.provider = provider;
    in.reader = "windows";
    in.key_mode = VOICE_MODE_TOGGLE;
    return in;
}

int test_voice_page_rows_service(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.ai_note + r.url + r.url_warning + r.key_missing + r.read_with + r.reader_key, 0);
    ASSERT_EQ(r.windows_reads, 0);
    ASSERT_EQ(r.language + r.gain + r.stt_model + r.read_model + r.style + r.pause, 0);
    in.assistant = 0;
    in.has_key = 0;
    in.check_status = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.ai_note, 1);
    ASSERT_EQ(r.key_missing, 1);
    ASSERT_EQ(r.check_status, 1);
    in.uses_assistant = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.key_missing, 0);
    in.uses_assistant = 0;
    in.voice = 0;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.key_missing, 0);
    /* Custom: the address row and its warning, no key warning */
    in = vp_state("custom");
    in.has_key = 0;
    in.insecure = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.url, 1);
    ASSERT_EQ(r.url_warning, 1);
    ASSERT_EQ(r.key_missing, 0);
    in.provider = "groq";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.url_warning, 0);
    ASSERT_EQ(r.windows_reads, 1);
    in.no_uk_voice = in.win_voice_missing = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.no_uk_voice, 1);
    ASSERT_EQ(r.win_voice_missing, 1);
    in.provider = "mistral";                    /* a provider reads: no Windows notes */
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.no_uk_voice + r.win_voice_missing, 0);
    TEST_END();
}

int test_voice_page_rows_reader(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("groq");
    in.different = 1;
    in.reader = "elevenlabs";
    in.read_status = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.read_with, 1);
    ASSERT_EQ(r.reader_key, 1);
    ASSERT_EQ(r.reader_status, 1);
    ASSERT_EQ(r.reader_goes, 1);
    ASSERT_EQ(r.reader_url + r.windows_reads, 0);
    in.reader_shares = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_key + r.reader_status + r.reader_goes, 0);
    in.reader = "custom";
    in.reader_shares = 0;
    in.reader_insecure = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_url, 1);
    ASSERT_EQ(r.reader_url_warning, 1);
    in.reader = "windows";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.read_with, 1);
    ASSERT_EQ(r.reader_url + r.reader_key + r.reader_url_warning + r.windows_reads, 0);
    TEST_END();
}

int test_voice_page_rows_advanced(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    in.advanced = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.language + r.key_mode + r.gain + r.stt_model + r.live_model, 5);
    ASSERT_EQ(r.mic_delay, 0);
    ASSERT_EQ(r.read_model, 1);
    ASSERT_EQ(r.read_base, 1);
    ASSERT_EQ(r.pause + r.mute + r.duck_note + r.echo_note, 0);
    in.key_mode = VOICE_MODE_HOLD;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.mic_delay, 1);
    in.finish = VFIN_CONVERSE;
    in.no_echo_cancel = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.key_mode + r.mic_delay, 0);
    ASSERT_EQ(r.pause + r.mute + r.duck_note + r.echo_note, 4);
    in.provider = "groq";                       /* no live text, Windows reads */
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.live_model + r.read_model + r.read_base + r.style, 0);
    in.different = 1;
    in.reader = "openai";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.read_model, 1);
    ASSERT_EQ(r.read_base, 1);
    ASSERT_EQ(r.style, 1);
    in.reader = "custom";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.read_model, 1);
    ASSERT_EQ(r.read_base, 0);
    in.reader = "from-the-future";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.read_model, 1);
    ASSERT_EQ(r.read_base + r.reader_url + r.style, 0);
    TEST_END();
}

int test_voice_page_captions(void)
{
    TEST_BEGIN();
    char out[200];
    voice_page_goes_line("mistral", "", 1, 0, out, sizeof out);
    ASSERT_STR_EQ(out, "Recordings, and replies you have read aloud, go to api.mistral.ai");
    voice_page_goes_line("groq", "", 0, 0, out, sizeof out);
    ASSERT_STR_EQ(out, "Recordings go to api.groq.com");
    voice_page_goes_line("custom", "http://user@box.lan:8080/v1", 0, 1, out, sizeof out);
    ASSERT_STR_EQ(out, "Uses the AI assistant's key. Recordings go to box.lan:8080");
    voice_page_goes_line("custom", "", 0, 1, out, sizeof out);
    ASSERT_STR_EQ(out, "");
    voice_page_reads_line("elevenlabs", "", "", out, sizeof out);
    ASSERT_STR_EQ(out, "Replies you have read aloud go to api.elevenlabs.io");
    voice_page_reads_line("mistral", "", "https://proxy.lan/v1", out, sizeof out);
    ASSERT_STR_EQ(out, "Replies you have read aloud go to proxy.lan");
    voice_page_reads_line("custom", "http://10.0.0.5/v1", "", out, sizeof out);
    ASSERT_STR_EQ(out, "Replies you have read aloud go to 10.0.0.5");
    voice_page_reads_line("windows", "", "", out, sizeof out);
    ASSERT_STR_EQ(out, "");
    TEST_END();
}

int test_voice_page_leaves_alone(void)
{
    TEST_BEGIN();
    Settings s;
    config_default_settings(&s);
    VoicePageChoice c;
    memset(&c, 0, sizeof c);
    c.provider = "mistral";
    c.url = c.key = "";
    VoicePageView v;
    voice_page_open(&s, &v);
    c.pristine = v.pristine;
    ASSERT_EQ(voice_page_leaves_alone(&s, &c), 1);
    c.key = "made-up";
    ASSERT_EQ(voice_page_leaves_alone(&s, &c), 1);      /* not typed by the user */
    c.key_touched = 1;
    ASSERT_EQ(voice_page_leaves_alone(&s, &c), 0);
    c.key_touched = 0;
    s.voice_enabled = 1;
    ASSERT_EQ(voice_page_leaves_alone(&s, &c), 0);
    s.voice_enabled = 0;
    s.voice_speech_engine = VOICE_SPEECH_AI;    /* saved: the page reads it again */
    voice_page_open(&s, &v);
    c.pristine = v.pristine;
    ASSERT_EQ(voice_page_leaves_alone(&s, &c), 0);
    ASSERT_EQ(voice_page_leaves_alone(NULL, &c), 0);
    TEST_END();
}

int test_voice_page_voice_row_and_shared_status(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    in.reader_shares = 1;
    in.read_status = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.windows_voice, 0);
    ASSERT_EQ(r.shared_status, 1);
    ASSERT_EQ(r.reader_status, 0);
    in.different = 1;
    in.reader = "elevenlabs";
    in.reader_shares = 0;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.windows_voice, 0);
    ASSERT_EQ(r.shared_status, 0);
    ASSERT_EQ(r.reader_status, 1);
    in.reader = "windows";
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.windows_voice, 1);
    ASSERT_EQ(r.shared_status, 0);
    TEST_END();
}

int test_voice_page_state_captions(void)
{
    TEST_BEGIN();
    char out[96];
    ASSERT_STR_EQ(voice_page_hears_line(1), "Hears you and reads replies aloud");
    ASSERT_STR_EQ(voice_page_hears_line(0), "Hears you");
    ASSERT_STR_EQ(voice_page_talk_line(VFIN_BOX, VOICE_MODE_TOGGLE),
                  "Press to start, press again to stop");
    ASSERT_STR_EQ(voice_page_talk_line(VFIN_SEND, VOICE_MODE_HOLD), "Hold it while you speak");
    ASSERT_STR_EQ(voice_page_talk_line(VFIN_CONVERSE, VOICE_MODE_HOLD),
                  "Press to start talking, again to end");
    voice_page_key_line("gemini", out, sizeof out);
    ASSERT_STR_EQ(out, "Enter an API key for Google Gemini");
    voice_page_key_line("nope", out, sizeof out);
    ASSERT_STR_EQ(out, "");
    TEST_END();
}

/* A built-in's edited base is in Advanced, ticked or not: warn there too. */
int test_voice_page_rows_base_warning(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    in.reader_insecure = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_url_warning, 0);
    in.advanced = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_url_warning, 1);
    TEST_END();
}

/* Unticked, a reading address moved to another host needs its own key. */
int test_voice_page_rows_base_elsewhere(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_key, 0);
    in.base_elsewhere = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_key, 1);
    ASSERT_EQ(r.reader_goes, 1);
    ASSERT_EQ(r.read_with, 0);
    TEST_END();
}

/* ---- never set up ---- */

static void m_device(Settings *s) { SET(s->voice_input_device, "{dev}"); }
static void m_device_name(Settings *s) { SET(s->voice_input_device_name, "Headset"); }
static void m_mode(Settings *s) { s->voice_mode = VOICE_MODE_CONVERSATION; }
static void m_auto_send(Settings *s) { s->voice_auto_send = 1; }
static void m_gain(Settings *s) { s->voice_mic_gain_db = 6; }
static void m_speed(Settings *s) { s->voice_speed = 125; }
static void m_pause(Settings *s) { s->voice_pause_ms = 2000; }
static void m_ptt_key(Settings *s) { s->voice_ptt_key = VOICE_PTT_F9; }
static void m_ptt_mode(Settings *s) { s->voice_ptt_mode = VOICE_MODE_HOLD; }
static void m_mic_delay(Settings *s) { s->voice_mic_delay_ms = 300; }
static void m_mute(Settings *s) { s->voice_conv_mute_speaking = 1; }
static void m_language(Settings *s) { SET(s->voice_stt_language, "cy"); }
static void m_style(Settings *s) { SET(s->voice_ai_style, "calm"); }
static void m_engine(Settings *s) { s->voice_speech_engine = VOICE_SPEECH_AI; }
static void m_provider(Settings *s) { SET(s->voice_stt_provider, "groq"); }
static void m_url(Settings *s) { SET(s->voice_stt_url, "http://h/v1"); }
static void m_model(Settings *s) { SET(s->voice_stt_model, "m"); }
static void m_live(Settings *s) { SET(s->voice_stt_live_model, "m"); }
static void m_key(Settings *s) { SET(s->stt_api_key, "k"); }
static void m_key_blob(Settings *s) { SET(s->stt_api_key_enc_preserved, "$dpapi$v1$x"); }
static void m_tts_provider(Settings *s) { SET(s->voice_tts_provider, "openai"); }
static void m_tts_url(Settings *s) { SET(s->voice_tts_url, "http://h/v1"); }
static void m_tts_base(Settings *s) { SET(s->voice_tts_base, "https://h/v1"); }
static void m_tts_key(Settings *s) { SET(s->tts_api_key, "k"); }
static void m_tts_blob(Settings *s) { SET(s->tts_api_key_enc_preserved, "$dpapi$v1$x"); }
static void m_win_voice(Settings *s) { SET(s->voice_windows_voice, "tok"); }
static void m_win_voice_name(Settings *s) { SET(s->voice_windows_voice_name, "Hazel"); }
static void m_ai_voice(Settings *s) { SET(s->voice_ai_voice, "v"); }
static void m_ai_model(Settings *s) { SET(s->voice_ai_tts_model, "m"); }

int test_voice_page_never_set_up_every_field(void)
{
    TEST_BEGIN();
    static const VpSetup set[] = {
        m_device, m_device_name, m_mode, m_auto_send, m_gain, m_pause, m_ptt_key, m_ptt_mode,
        m_mic_delay, m_mute, m_language, m_style, m_engine, m_provider, m_url, m_model,
        m_live, m_key, m_key_blob, m_tts_provider, m_tts_url, m_tts_base, m_tts_key, m_tts_blob,
        m_win_voice, m_win_voice_name, m_ai_voice, m_ai_model, m_speed,
    };
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 1);
    ASSERT_EQ(v.pristine, 1);
    for (size_t i = 0; i < sizeof set / sizeof set[0]; i++) {
        config_default_settings(s);
        SET(s->ai_provider, "openai");
        set[i](s);
        voice_page_open(s, &v);
        if (v.never_set_up || v.pristine) printf("  never set up, field case %u\n", (unsigned)i);
        ASSERT_EQ(v.never_set_up, 0);
        ASSERT_EQ(v.pristine, 0);
    }
    free(s);
    TEST_END();
}

/* The page writes mode, microphone and the rest into the copy it reads: a second
 * read of that copy answers as the first did. */
int test_voice_page_never_set_up_read_twice(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("gemini");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    c.provider = "groq";
    c.follows = 0;
    ASSERT_EQ(voice_page_leaves_alone(s, &c), 1);
    voice_page_apply(s, &c);
    s->voice_mode = VOICE_MODE_CONVERSATION;
    SET(s->voice_input_device, "{dev}");
    ASSERT_EQ(voice_page_leaves_alone(s, &c), 1);
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_stt_provider, "openai");
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    /* a page that was not never set up does not leave the fields */
    c.pristine = 0;
    ASSERT_EQ(voice_page_leaves_alone(s, &c), 0);
    free(s);
    TEST_END();
}

/* Voice on: the file is set up, so its Windows voice is the user's to change. */
int test_voice_page_never_set_up_voice_on(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 0);
    ASSERT_EQ(v.keep_windows, 1);
    ASSERT_EQ(v.different, 1);
    ASSERT_STR_EQ(v.provider, "mistral");
    ASSERT_STR_EQ(v.reader, "windows");
    s->voice_auto_send = 1;
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 0);
    s->voice_auto_send = 0;
    SET(s->ai_provider, "gemini");           /* a used Windows voice */
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 0);
    ASSERT_EQ(v.keep_windows, 1);
    free(s);
    TEST_END();
}

/* Case 2, voice ticked, nothing chosen: the reading fields stay too. */
int test_voice_page_case2_save_leaves_reader(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    s->voice_enabled = 1;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    ASSERT_STR_EQ(s->voice_tts_provider, "mistral");
    /* reopened with voice on: the Windows voice shows ticked, and a typed key keeps it */
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 1);
    ASSERT_STR_EQ(v.provider, "mistral");
    ASSERT_STR_EQ(v.reader, "windows");
    c = vp_choice(s, &v);
    c.key = "mi-new";
    c.key_touched = 1;
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    /* the reader tickbox on is a choice of reader */
    config_default_settings(s);
    SET(s->ai_provider, "anthropic");
    s->voice_enabled = 1;
    voice_page_open(s, &v);
    c = vp_choice(s, &v);
    c.different = 1;
    c.reader = "elevenlabs";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_AI);
    ASSERT_STR_EQ(s->voice_tts_provider, "elevenlabs");
    ASSERT_STR_EQ(s->voice_stt_provider, "openai");
    free(s);
    TEST_END();
}

int test_voice_page_case2_parked_mistral(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    SET(s->stt_api_key, "mi-parked");
    SET(s->stt_api_key_for, "mistral");
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 1);
    ASSERT_STR_EQ(v.provider, "mistral");
    ASSERT_EQ(v.own_key, 1);
    VoicePageChoice c = vp_choice(s, &v);
    ASSERT_STR_EQ(c.key, "mi-parked");
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_STR_EQ(s->voice_stt_provider, "mistral");
    ASSERT_STR_EQ(s->stt_api_key, "mi-parked");
    free(s);
    TEST_END();
}

/* A key parked for the assistant's own provider, typed over and emptied: the box
 * showed nothing, so the parked key stays. */
int test_voice_page_apply_parked_key_not_shown(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    SET(s->stt_api_key, "sk-parked");
    SET(s->stt_api_key_for, "openai");
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.own_key, 0);
    VoicePageChoice c = vp_choice(s, &v);
    c.key_touched = 1;
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "sk-parked");
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    free(s);
    TEST_END();
}

/* Only a page still following leaves case 2 alone. */
int test_voice_page_apply_leave_needs_follows(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    s->voice_enabled = 1;
    c.provider = "groq";
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_STR_EQ(s->voice_stt_provider, "groq");
    free(s);
    TEST_END();
}

int test_voice_page_apply_key_while_voice_off(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    c.key = "mi-new";
    c.key_touched = 1;
    c.follows = 0;
    ASSERT_EQ(voice_page_leaves_alone(s, &c), 0);
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key, "mi-new");
    ASSERT_STR_EQ(s->voice_stt_provider, "mistral");
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    free(s);
    TEST_END();
}

/* A key kept as a blob is a provider set up once, and is that provider's. */
int test_voice_page_preserved_blob(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    SET(s->stt_api_key_enc_preserved, "$dpapi$v1$foreign");
    SET(s->stt_api_key_for, "openai");
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 0);
    ASSERT_STR_EQ(v.provider, "openai");
    ASSERT_EQ(v.own_key, 0);
    /* use_ai 0: an assistant of the same provider is not switched to */
    SET(s->ai_provider, "openai");
    s->voice_stt_use_ai = 0;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    ASSERT_EQ(voice_page_uses_assistant(s, "openai", "", ""), 0);
    /* the provider changes: the blob stays its provider's */
    s->stt_api_key_for[0] = '\0';
    c.provider = "groq";
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key_for, "openai");
    ASSERT_STR_EQ(s->stt_api_key_enc_preserved, "$dpapi$v1$foreign");
    ASSERT_STR_EQ(voice_page_saved_key(s, "groq"), "");
    /* the box touched: the switch is allowed */
    c.provider = "openai";
    c.key = "";
    c.key_touched = 1;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    ASSERT_EQ(voice_page_uses_assistant(s, "openai", "", ""), 1);
    /* a new key drops the blob */
    c.key = "sk-new";
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->stt_api_key_enc_preserved, "");
    ASSERT_STR_EQ(s->stt_api_key_for, "openai");
    free(s);
    TEST_END();
}

/* Unticked Custom with an address that is not one: reading is refused, and the
 * old server is told nothing. */
int test_voice_page_apply_custom_bad_address(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    st_custom_own(s);
    VoicePageView v;
    voice_page_open(s, &v);
    VoicePageChoice c = vp_choice(s, &v);
    c.url = "box.lan:9000";
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_tts_url, "box.lan:9000");
    VoiceAisTarget t;
    char err[160];
    ASSERT_EQ(voice_ais_resolve(s, &t, err, sizeof err), 0);
    c.url = "";
    voice_page_apply(s, &c);
    ASSERT_STR_EQ(s->voice_tts_url, "");
    free(s);
    TEST_END();
}

int test_voice_page_shares_blank_base(void)
{
    TEST_BEGIN();
    ASSERT_EQ(voice_page_reader_shares("mistral", "", "mistral", "", "  "), 1);
    TEST_END();
}

int test_voice_page_has_key(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_speech_engine = VOICE_SPEECH_AI;
    ASSERT_EQ(voice_page_has_key(s, 0), 0);
    ASSERT_EQ(voice_page_has_key(s, 1), 0);
    SET(s->tts_api_key, "mi-read");
    SET(s->tts_api_key_for, "mistral");
    ASSERT_EQ(voice_page_has_key(s, 1), 1);
    SET(s->ai_provider, "openai");           /* the assistant's */
    ASSERT_EQ(voice_page_has_key(s, 0), 1);
    s->ai_api_key[0] = '\0';
    ASSERT_EQ(voice_page_has_key(s, 0), 0);
    s->voice_stt_use_ai = 0;                  /* typed or saved, and shared with reading */
    SET(s->voice_stt_provider, "mistral");
    SET(s->stt_api_key, "mi-key");
    SET(s->stt_api_key_for, "mistral");
    s->tts_api_key[0] = '\0';
    ASSERT_EQ(voice_page_has_key(s, 0), 1);
    ASSERT_EQ(voice_page_has_key(s, 1), 1);
    free(s);
    TEST_END();
}

/* ---- the reviewed faults ---- */

int test_voice_page_own_key_follows_the_assistant(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    SET(s->stt_api_key, "sk-old");
    SET(s->stt_api_key_for, "openai");
    ASSERT_EQ(voice_page_own_key(s, "openai", 1), 0);   /* the assistant's is used */
    ASSERT_EQ(voice_page_own_key(s, "openai", 0), 1);
    SET(s->ai_provider, "anthropic");
    ASSERT_EQ(voice_page_own_key(s, "openai", 1), 1);   /* this one will be used */
    ASSERT_EQ(voice_page_own_key(s, "groq", 1), 0);
    free(s);
    TEST_END();
}

int test_voice_page_model_is_the_providers_own(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    SET(s->voice_stt_model, "typed-model");
    SET(s->voice_stt_live_model, "typed-live");
    ASSERT_STR_EQ(voice_page_model_shown(s, "mistral", "mistral", 0), "typed-model");
    ASSERT_STR_EQ(voice_page_model_shown(s, "mistral", "mistral", 1), "typed-live");
    ASSERT_STR_EQ(voice_page_model_shown(s, "mistral", "openai", 0), "");
    ASSERT_STR_EQ(voice_page_model_shown(s, "mistral", "groq", 1), "");
    free(s);
    TEST_END();
}

int test_voice_page_choose_back_restores(void)
{
    TEST_BEGIN();
    VoicePagePick p;
    Settings *s = vp_new("custom");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    voice_page_choose(s, "groq", &p);
    ASSERT_EQ(p.home, 0);
    ASSERT_EQ(p.follows, 0);
    voice_page_choose(s, "custom", &p);
    ASSERT_EQ(p.home, 1);
    ASSERT_EQ(p.follows, 1);
    ASSERT_EQ(p.own_key, 0);
    ASSERT_EQ(p.set_url, 1);
    ASSERT_STR_EQ(p.url, CUSTOM_BASE);
    free(s);

    s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    SET(s->stt_api_key, "sk-old");
    SET(s->stt_api_key_for, "openai");
    voice_page_choose(s, "openai", &p);
    ASSERT_EQ(p.follows, 1);
    ASSERT_EQ(p.own_key, 0);
    /* a parked key of a provider the page did not open with shows */
    SET(s->stt_api_key_for, "groq");
    voice_page_choose(s, "groq", &p);
    ASSERT_EQ(p.home, 0);
    ASSERT_EQ(p.own_key, 1);
    free(s);

    /* not following: the saved provider comes back with its key and address */
    s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "custom");
    SET(s->voice_stt_url, "https://stt.example/v1");
    SET(s->stt_api_key, "own");
    SET(s->stt_api_key_for, "custom");
    voice_page_choose(s, "custom", &p);
    ASSERT_EQ(p.follows, 0);
    ASSERT_EQ(p.own_key, 1);
    ASSERT_STR_EQ(p.url, "https://stt.example/v1");
    free(s);

    /* Custom chosen with no saved address takes a Custom assistant's */
    s = vp_new("custom");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "groq");
    voice_page_choose(s, "custom", &p);
    ASSERT_EQ(p.home, 0);
    ASSERT_EQ(p.set_url, 1);
    ASSERT_STR_EQ(p.url, CUSTOM_BASE);
    free(s);
    TEST_END();
}

int test_voice_page_follows_again_after_an_undone_edit(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("custom");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    ASSERT_EQ(voice_page_still_follows(s, "custom", CUSTOM_BASE, ""), 1);
    ASSERT_EQ(voice_page_still_follows(s, "custom", "http://other/v1", ""), 0);
    ASSERT_EQ(voice_page_still_follows(s, "custom", "", ""), 0);
    ASSERT_EQ(voice_page_still_follows(s, "custom", CUSTOM_BASE, "typed"), 0);
    ASSERT_EQ(voice_page_still_follows(s, "groq", "", ""), 0);
    s->voice_stt_use_ai = 0;                             /* never followed */
    SET(s->voice_stt_provider, "groq");
    ASSERT_EQ(voice_page_still_follows(s, "groq", "", ""), 0);
    ASSERT_EQ(voice_page_key_touched("", 0, 0), 0);
    ASSERT_EQ(voice_page_key_touched("", 1, 0), 1);
    ASSERT_EQ(voice_page_key_touched("", 0, 1), 1);
    ASSERT_EQ(voice_page_key_touched("x", 0, 0), 1);
    free(s);
    TEST_END();
}

int test_voice_page_advanced_tick_of_the_pages_own(void)
{
    TEST_BEGIN();
    int by_page = 0;
    ASSERT_EQ(voice_page_advanced(0, &by_page, 1, 1), 1);
    ASSERT_EQ(by_page, 1);
    ASSERT_EQ(voice_page_advanced(1, &by_page, 0, 1), 1);   /* the other list is still Custom */
    ASSERT_EQ(voice_page_advanced(1, &by_page, 0, 0), 0);
    ASSERT_EQ(by_page, 0);
    ASSERT_EQ(voice_page_advanced(1, &by_page, 1, 1), 1);   /* the user's tick stays */
    ASSERT_EQ(by_page, 0);
    ASSERT_EQ(voice_page_advanced(1, &by_page, 0, 0), 1);
    TEST_END();
}

int test_voice_page_typed_reading_key(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    SET(s->voice_stt_provider, "groq");
    s->voice_stt_use_ai = 0;
    s->voice_speech_engine = VOICE_SPEECH_AI;
    SET(s->voice_tts_provider, "custom");
    SET(s->voice_tts_url, "https://a.example/v1");
    char owner[CFG_STR_MAX];
    voice_page_typed_owner(s, owner, sizeof owner);
    ASSERT_EQ(voice_page_typed_applies(s, owner), 1);
    SET(s->voice_tts_url, "https://b.example/v1");        /* a corrected address */
    ASSERT_EQ(voice_page_typed_applies(s, owner), 1);
    s->voice_speech_engine = VOICE_SPEECH_WINDOWS;
    ASSERT_EQ(voice_page_typed_applies(s, owner), 0);
    s->voice_speech_engine = VOICE_SPEECH_AI;
    SET(s->voice_tts_provider, "elevenlabs");
    ASSERT_EQ(voice_page_typed_applies(s, owner), 0);     /* another reader */
    voice_page_typed_owner(s, owner, sizeof owner);
    ASSERT_EQ(voice_page_typed_applies(s, owner), 1);
    SET(s->voice_tts_base, "https://proxy.example/v1");   /* a built-in moved */
    ASSERT_EQ(voice_page_typed_applies(s, owner), 0);
    /* one key does both: the typed one is not kept */
    SET(s->voice_stt_provider, "custom");
    SET(s->voice_stt_url, "https://a.example/v1");
    SET(s->voice_tts_provider, "custom");
    SET(s->voice_tts_url, "https://a.example/v1");
    voice_page_typed_owner(s, owner, sizeof owner);
    ASSERT_EQ(voice_page_typed_applies(s, owner), 0);
    free(s);
    TEST_END();
}

/* A blob from another PC holds the switch only for its own provider. */
int test_voice_page_preserved_blob_of_another_provider(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "groq");
    SET(s->stt_api_key_enc_preserved, "$dpapi$v1$foreign");
    ASSERT_EQ(voice_page_uses_assistant(s, "openai", "", ""), 1);
    VoicePageChoice c;
    memset(&c, 0, sizeof c);
    c.provider = "openai";
    c.url = c.key = "";
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    ASSERT_STR_EQ(s->voice_stt_provider, "groq");       /* the blob's still */
    ASSERT_STR_EQ(s->stt_api_key_enc_preserved, "$dpapi$v1$foreign");
    free(s);
    TEST_END();
}

/* A built-in reader's moved clear-text address is warned about with Advanced
 * closed too, and by one row only. */
int test_voice_page_rows_base_warning_closed(void)
{
    TEST_BEGIN();
    VoicePageRows r;
    VoicePageState in = vp_state("mistral");
    in.base_elsewhere = 1;
    in.reader_insecure = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_url_warning, 1);
    ASSERT_EQ(r.read_base, 0);
    in.advanced = 1;
    voice_page_rows(&in, &r);
    ASSERT_EQ(r.reader_url_warning, 1);
    ASSERT_EQ(r.read_base, 1);
    TEST_END();
}

/* Which of reading model, address and style show, for every speech provider. */
int test_voice_page_rows_per_reader(void)
{
    TEST_BEGIN();
    static const struct { const char *id; int model, base, style; } want[] = {
        {"mistral", 1, 1, 0}, {"qwen", 1, 1, 0}, {"azure", 0, 1, 0},
        {"elevenlabs", 1, 1, 0}, {"google", 0, 1, 0}, {"gemini", 1, 1, 1},
        {"minimax", 1, 1, 0}, {"openai", 1, 1, 1}, {"siliconflow", 1, 1, 0},
        {"custom", 1, 0, 1},
    };
    size_t n = 0;
    const VoiceAisProvider *tab = voice_ais_providers(&n);
    ASSERT_EQ(n, sizeof want / sizeof want[0]);
    for (size_t i = 0; i < n; i++) {
        size_t k = 0;
        while (k < sizeof want / sizeof want[0] && strcmp(want[k].id, tab[i].id) != 0) k++;
        ASSERT_TRUE(k < sizeof want / sizeof want[0]);
        if (k >= sizeof want / sizeof want[0]) continue;
        VoicePageRows r;
        VoicePageState in = vp_state("groq");
        in.different = 1;
        in.reader = tab[i].id;
        in.advanced = 1;
        voice_page_rows(&in, &r);
        ASSERT_EQ(r.read_model, want[k].model);
        ASSERT_EQ(r.read_base, want[k].base);
        ASSERT_EQ(r.style, want[k].style);
    }
    TEST_END();
}

/* The one message for a missing key names the provider the page shows. */
int test_voice_page_no_key_message(void)
{
    TEST_BEGIN();
    char out[200];
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    voice_stt_no_key_msg(s, out, sizeof out);
    ASSERT_STR_EQ(out, "Enter an API key for Mistral in Settings > Voice.");
    SET(s->voice_stt_provider, "groq");
    voice_stt_no_key_msg(s, out, sizeof out);
    ASSERT_STR_EQ(out, "Enter an API key for Groq in Settings > Voice.");
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_provider, "openai");
    voice_stt_no_key_msg(s, out, sizeof out);
    ASSERT_STR_EQ(out, "Enter an API key for Mistral in Settings > Voice.");
    SET(s->ai_provider, "gemini");              /* it can transcribe: OpenAI was chosen */
    voice_stt_no_key_msg(s, out, sizeof out);
    ASSERT_STR_EQ(out, "Enter an API key for OpenAI in Settings > Voice.");
    SET(s->ai_provider, "anthropic");
    SttTarget t;
    s->voice_stt_use_ai = 1;
    SET(s->stt_api_key, "sk");
    SET(s->stt_api_key_for, "openai");
    ASSERT_EQ(voice_stt_ready(s, &t, out, sizeof out), 1);   /* the set up provider hears */
    ASSERT_STR_EQ(t.url, "https://api.openai.com/v1/audio/transcriptions");
    ASSERT_STR_EQ(voice_stt_key(s, &t), "sk");
    free(s);
    voice_read_error_text(VOICE_SPEECH_AI, VOICE_AIS_HR_RESOLVE,
                          "Enter an API key for Groq in Settings > Voice.", out, sizeof out);
    ASSERT_STR_EQ(out, "Could not read the reply aloud: Enter an API key for Groq in Settings > Voice.");
    TEST_END();
}

/* The assistant cannot transcribe and the user's own provider is set up: that
 * provider is the one that hears, whatever use_ai says (Custom without a key too). */
int test_voice_page_own_provider_when_assistant_cannot(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    SttTarget t;
    char err[200] = "";
    SET(s->voice_stt_provider, "groq");
    SET(s->stt_api_key, "gsk-own");
    ASSERT_EQ(voice_stt_source(s), VSTT_OWN);
    ASSERT_EQ(voice_stt_by_assistant(s), 0);
    ASSERT_EQ(voice_stt_ready(s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "https://api.groq.com/openai/v1/audio/transcriptions");
    ASSERT_EQ(t.key_from_chat, 0);
    ASSERT_STR_EQ(voice_stt_key(s, &t), "gsk-own");
    ASSERT_EQ(voice_page_has_key(s, 0), 1);
    SET(s->voice_stt_provider, "custom");
    SET(s->voice_stt_url, "http://10.0.0.5/v1");
    s->stt_api_key[0] = '\0';
    ASSERT_EQ(voice_stt_ready(s, &t, err, sizeof err), 1);
    ASSERT_STR_EQ(t.url, "http://10.0.0.5/v1/audio/transcriptions");
    /* reading shares that provider's key */
    SET(s->voice_tts_provider, "custom");
    SET(s->voice_tts_url, "http://10.0.0.5/v1");
    SET(s->stt_api_key, "own");
    SET(s->stt_api_key_for, "custom");
    ASSERT_EQ(voice_ais_key_shared(s), VAIS_KEY_STT);
    /* an assistant that can transcribe, followed or not */
    SET(s->ai_provider, "openai");
    ASSERT_EQ(voice_stt_source(s), VSTT_ASSISTANT);
    ASSERT_EQ(voice_stt_by_assistant(s), 1);
    s->voice_stt_use_ai = 0;
    ASSERT_EQ(voice_stt_source(s), VSTT_OWN);
    free(s);
    TEST_END();
}

/* v1.3.52 wrote use_ai=false at any save when the assistant could not transcribe:
 * with no provider of the user's own that file is a fresh one. */
int test_voice_page_upgrader_opens_as_fresh(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_stt_use_ai = 0;
    VoicePageView v;
    SttTarget t;
    char err[200] = "";
    for (int on = 0; on < 2; on++) {
        s->voice_enabled = on;
        ASSERT_EQ(voice_stt_source(s), VSTT_UNSET);
        voice_page_open(s, &v);
        ASSERT_STR_EQ(v.provider, "mistral");
        ASSERT_EQ(v.follows, 1);
        ASSERT_EQ(v.never_set_up, !on);                 /* on: the file is set up */
        ASSERT_EQ(v.keep_windows, on);
        ASSERT_EQ(v.different, on);
        ASSERT_STR_EQ(v.reader, on ? "windows" : "mistral");
        ASSERT_EQ(voice_stt_ready(s, &t, err, sizeof err), 0);
        ASSERT_STR_EQ(err, "Enter an API key for Mistral in Settings > Voice.");
        VoicePageChoice c = vp_choice(s, &v);
        voice_page_apply(s, &c);                    /* nothing chosen: left as it was */
        ASSERT_EQ(s->voice_stt_use_ai, 0);
        ASSERT_STR_EQ(s->voice_stt_provider, "openai");
        ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    }
    /* a reading key of the user's own is read with, and a missing one names Mistral */
    VoiceAisTarget a;
    s->voice_speech_engine = VOICE_SPEECH_AI;
    ASSERT_EQ(voice_ais_resolve(s, &a, err, sizeof err), 0);
    voice_page_read_msg(s, err, sizeof err);
    ASSERT_STR_EQ(err, "Enter an API key for Mistral in Settings > Voice.");
    /* choosing a reader with its own key while nothing is set up: it is read with */
    voice_page_open(s, &v);
    VoicePageChoice r = vp_choice(s, &v);
    r.different = 1;
    r.reader = "openai";
    voice_page_apply(s, &r);
    ASSERT_STR_EQ(s->voice_tts_provider, "openai");
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    s->voice_stt_use_ai = 0;                    /* no other reader needs it */
    r.reader = "gemini";
    voice_page_apply(s, &r);
    ASSERT_EQ(s->voice_stt_use_ai, 0);
    SET(s->tts_api_key, "sk-read");
    voice_ais_binding(s, s->tts_api_key_for, sizeof s->tts_api_key_for);
    ASSERT_EQ(voice_ais_key_shared(s), VAIS_KEY_OWN);
    ASSERT_EQ(voice_ais_resolve(s, &a, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(s, &a), "sk-read");

    /* an assistant that can transcribe, voice off: as a fresh file, following it */
    free(s);
    s = vp_new("openai");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_stt_use_ai = 0;
    voice_page_open(s, &v);
    ASSERT_EQ(v.follows, 1);
    ASSERT_EQ(v.never_set_up, 1);
    ASSERT_STR_EQ(v.provider, "openai");
    ASSERT_EQ(v.own_key, 0);
    ASSERT_EQ(voice_page_uses_assistant(s, v.provider, v.url, ""), 1);
    VoicePageChoice c = vp_choice(s, &v);
    s->voice_enabled = 1;                           /* ticked on the page */
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_stt_use_ai, 1);
    /* voice was on: not fresh, and the Windows voice stays */
    s->voice_stt_use_ai = 0;
    voice_page_open(s, &v);
    ASSERT_EQ(v.never_set_up, 0);
    ASSERT_EQ(v.follows, 0);
    ASSERT_EQ(v.keep_windows, 1);
    ASSERT_STR_EQ(v.reader, "windows");
    free(s);
    TEST_END();
}

/* Voice on and the page would store something else: Save is on from the start. */
int test_voice_page_unsaved_on_open(void)
{
    TEST_BEGIN();
    Settings *file = vp_new("openai");
    Settings *page = vp_new("openai");
    ASSERT_NOT_NULL(file);
    ASSERT_NOT_NULL(page);
    if (!file || !page) return 1;
    file->voice_enabled = 1;
    file->voice_stt_use_ai = 0;                     /* stored OpenAI, no key */
    *page = *file;
    VoicePageView v;
    voice_page_open(file, &v);
    VoicePageChoice c = vp_choice(file, &v);
    voice_page_apply(page, &c);
    ASSERT_EQ(voice_page_unsaved_on_open(file, page), 1);
    ASSERT_EQ(voice_page_unsaved_on_open(page, page), 0);
    file->voice_enabled = page->voice_enabled = 0;
    ASSERT_EQ(voice_page_unsaved_on_open(file, page), 0);
    file->voice_enabled = page->voice_enabled = 1;
    *page = *file;
    page->scrollback_lines++;                       /* not a voice setting */
    ASSERT_EQ(voice_page_unsaved_on_open(file, page), 0);
    ASSERT_EQ(voice_page_unsaved_on_open(NULL, page), 0);
    ASSERT_EQ(voice_page_unsaved_on_open(file, NULL), 0);
    free(file);
    free(page);
    TEST_END();
}

/* A key kept unreadable: emptying the box by hand gives the assistant's key, and
 * the blob goes with the save. */
int test_voice_page_emptied_box_drops_blob(void)
{
    TEST_BEGIN();
    static const char *const assistants[] = {"openai", "anthropic"};
    for (int i = 0; i < 2; i++) {
        Settings *s = vp_new(assistants[i]);
        Settings *file = vp_new(assistants[i]);
        ASSERT_NOT_NULL(s);
        ASSERT_NOT_NULL(file);
        if (!s || !file) return 1;
        s->voice_enabled = 1;
        s->voice_stt_use_ai = 0;
        SET(s->voice_stt_provider, i ? "groq" : "openai");
        SET(s->stt_api_key_enc_preserved, "$dpapi$v1$foreign");
        SET(s->stt_api_key_for, i ? "groq" : "openai");
        *file = *s;
        VoicePageView v;
        voice_page_open(s, &v);
        VoicePageChoice c = vp_choice(s, &v);
        ASSERT_EQ(voice_page_uses_assistant(s, v.provider, v.url, ""), 0);
        c.key_touched = voice_page_key_touched("", 0, s->stt_api_key_enc_preserved[0] != 0);
        ASSERT_EQ(c.key_touched, 1);
        voice_page_apply(s, &c);
        ASSERT_STR_EQ(s->stt_api_key_enc_preserved, "");
        ASSERT_STR_EQ(s->stt_api_key_for, "");
        ASSERT_EQ(s->voice_stt_use_ai, i ? 0 : 1);
        ASSERT_EQ(voice_page_uses_assistant(s, v.provider, v.url, ""), i ? 0 : 1);
        ASSERT_EQ(voice_page_has_key(s, 0), i ? 0 : 1);
        ASSERT_EQ(settings_same(s, file), 0);       /* so Save is on */
        free(s);
        free(file);
    }
    TEST_END();
}

/* The assistant changed on the AI Provider page while the Voice page follows it,
 * as settings.c does it (voice_assistant_changed, voice_provider_moved). */
static void vp_assistant_changed(Settings *s, const VoicePageView *v, VoicePageChoice *c,
                                 char provider[32], char url[512])
{
    snprintf(provider, 32, "%s", c->provider);
    url[0] = '\0';
    voice_page_follow(s, provider, 32, url, 512);
    const int own_key = voice_page_own_key(s, provider, 1);
    const int moved = strcmp(provider, c->provider) != 0;
    c->provider = provider;
    c->url = url;
    c->key = own_key ? voice_page_saved_key(s, provider) : "";
    c->showed_key = own_key;
    if (!moved) return;
    c->different = voice_page_tick_after_provider(v, provider);
    if (c->different && (v->keep_windows || v->never_set_up)) c->reader = "windows";
}

/* A saved Windows voice with voice on and every default: no save the user did
 * not ask for may hand replies to a provider. */
int test_voice_page_voice_on_keeps_windows_voice(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    Settings *was = (Settings *)malloc(sizeof(*was));
    ASSERT_NOT_NULL(s);
    ASSERT_NOT_NULL(was);
    if (!s || !was) return 1;
    VoicePageView v;
    char provider[32], url[512];
    for (int use_ai = 0; use_ai < 2; use_ai++) {
        config_default_settings(s);
        SET(s->ai_provider, "anthropic");
        SET(s->ai_api_key, "ai-key");
        s->voice_enabled = 1;
        s->voice_stt_use_ai = use_ai;
        memcpy(was, s, sizeof(*s));

        /* as it opens */
        voice_page_open(s, &v);
        ASSERT_STR_EQ(v.reader, "windows");
        ASSERT_EQ(v.keep_windows, 1);
        ASSERT_EQ(v.different, 1);
        ASSERT_STR_EQ(v.provider, "mistral");

        /* saved untouched: nothing changes */
        VoicePageChoice c = vp_choice(s, &v);
        voice_page_apply(s, &c);
        ASSERT_EQ(memcmp(was, s, sizeof(*s)), 0);

        /* the assistant changed to Gemini, then saved */
        c = vp_choice(s, &v);
        SET(s->ai_provider, "gemini");
        vp_assistant_changed(s, &v, &c, provider, url);
        ASSERT_STR_EQ(c.provider, "gemini");
        ASSERT_EQ(c.different, 1);
        voice_page_apply(s, &c);
        ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);

        /* a Mistral key typed for hearing, then saved */
        memcpy(s, was, sizeof(*s));
        voice_page_open(s, &v);
        c = vp_choice(s, &v);
        c.key = "mi-new";
        c.key_touched = 1;
        c.follows = 0;
        voice_page_apply(s, &c);
        ASSERT_STR_EQ(s->stt_api_key, "mi-new");
        ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    }
    /* every assistant: voice on is never "never set up" */
    static const char *const who[] = { "openai", "gemini", "custom", "deepseek", "moonshot" };
    for (size_t i = 0; i < sizeof who / sizeof who[0]; i++) {
        for (int use_ai = 0; use_ai < 2; use_ai++) {
            config_default_settings(s);
            SET(s->ai_provider, who[i]);
            if (strcmp(who[i], "custom") == 0) SET(s->ai_custom_url, CUSTOM_CHAT);
            s->voice_enabled = 1;
            s->voice_stt_use_ai = use_ai;
            voice_page_open(s, &v);
            ASSERT_EQ(v.never_set_up, 0);
            ASSERT_EQ(v.keep_windows, 1);
            ASSERT_STR_EQ(v.reader, "windows");
        }
    }
    free(was);
    free(s);
    TEST_END();
}

/* Accepted: voice ticked in the open window with no key typed saves the Windows
 * voice, and it reopens ticked. */
int test_voice_page_ticked_without_key_reopens_windows(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 0);
    ASSERT_STR_EQ(v.provider, "mistral");
    VoicePageChoice c = vp_choice(s, &v);
    s->voice_enabled = 1;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_enabled, 1);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_WINDOWS);
    voice_page_open(s, &v);
    ASSERT_EQ(v.different, 1);
    ASSERT_STR_EQ(v.reader, "windows");
    /* voice ticked and a key typed in the same window: Mistral reads */
    config_default_settings(s);
    SET(s->ai_provider, "anthropic");
    voice_page_open(s, &v);
    c = vp_choice(s, &v);
    s->voice_enabled = 1;
    c.key = "mi-new";
    c.key_touched = 1;
    c.follows = 0;
    voice_page_apply(s, &c);
    ASSERT_EQ(s->voice_speech_engine, VOICE_SPEECH_AI);
    ASSERT_STR_EQ(s->voice_tts_provider, "mistral");
    free(s);
    TEST_END();
}

/* No hearing key to share: a reading key of the user's own for exactly this
 * address reads. */
int test_voice_page_own_reading_key_when_no_hearing_key(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_enabled = 1;
    SET(s->voice_stt_provider, "mistral");
    s->voice_speech_engine = VOICE_SPEECH_AI;
    SET(s->voice_tts_provider, "mistral");
    SET(s->tts_api_key, "mi-read");
    SET(s->tts_api_key_for, "mistral");
    VoiceAisTarget a;
    char err[200] = "";
    for (int saved = 0; saved < 2; saved++) {
        ASSERT_EQ(voice_ais_key_shared(s), VAIS_KEY_OWN);
        ASSERT_EQ(voice_ais_resolve(s, &a, err, sizeof err), 1);
        ASSERT_STR_EQ(voice_ais_key(s, &a), "mi-read");
        ASSERT_EQ(voice_page_has_key(s, 1), 1);
        VoicePageView v;
        voice_page_open(s, &v);
        VoicePageChoice c = vp_choice(s, &v);
        voice_page_apply(s, &c);
    }
    /* entered for another address: not sent */
    SET(s->tts_api_key_for, "mistral https://proxy.lan:443/v1");
    ASSERT_EQ(voice_ais_resolve(s, &a, err, sizeof err), 0);
    ASSERT_STR_EQ(voice_ais_key(s, &a), "");
    ASSERT_EQ(voice_page_has_key(s, 1), 0);
    /* a hearing key is still the one used */
    SET(s->tts_api_key_for, "mistral");
    SET(s->stt_api_key, "mi-hear");
    SET(s->stt_api_key_for, "mistral");
    ASSERT_EQ(voice_ais_key_shared(s), VAIS_KEY_STT);
    ASSERT_EQ(voice_ais_resolve(s, &a, err, sizeof err), 1);
    ASSERT_STR_EQ(voice_ais_key(s, &a), "mi-hear");
    free(s);
    TEST_END();
}

/* The page shows Mistral over a stored OpenAI that was never set up: OpenAI's
 * models are not Mistral's. */
int test_voice_page_model_not_carried_to_shown_provider(void)
{
    TEST_BEGIN();
    Settings *s = vp_new("anthropic");
    ASSERT_NOT_NULL(s);
    if (!s) return 1;
    s->voice_stt_use_ai = 0;
    SET(s->voice_stt_model, "gpt-transcribe");
    SET(s->voice_stt_live_model, "gpt-live-x");
    VoicePageView v;
    voice_page_open(s, &v);
    ASSERT_STR_EQ(v.provider, "mistral");
    const char *model = voice_page_model_shown(s, v.provider, "mistral", 0);
    const char *live = voice_page_model_shown(s, v.provider, "mistral", 1);
    ASSERT_STR_EQ(model, "");
    ASSERT_STR_EQ(live, "");
    VoicePageChoice c = vp_choice(s, &v);
    c.key = "mi-new";
    c.key_touched = 1;
    c.follows = 0;
    /* the page writes what its boxes show over the copy it saves */
    char m[CFG_STR_MAX], l[CFG_STR_MAX];
    snprintf(m, sizeof m, "%s", model);
    snprintf(l, sizeof l, "%s", live);
    voice_page_apply(s, &c);
    SET(s->voice_stt_model, m);
    SET(s->voice_stt_live_model, l);
    ASSERT_STR_EQ(s->voice_stt_provider, "mistral");
    ASSERT_STR_EQ(s->voice_stt_model, "");
    ASSERT_STR_EQ(s->voice_stt_live_model, "");
    free(s);
    TEST_END();
}
