/* tests/test_voice_ais_shapes.c -- the speech auth lines and shape headers. */
#include "test_framework.h"
#include "voice_aispeech.h"
#include "voice_ais_shapes.h"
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
    }
    TEST_END();
}

int test_vais_shape_headers(void)
{
    TEST_BEGIN();
    const char *h[4];
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_MISTRAL, h, 4), (size_t)1);
    ASSERT_STR_EQ(h[0], "Accept: text/event-stream");
    ASSERT_EQ(voice_ais_shape_headers(VAIS_SHAPE_OPENAI, h, 4), (size_t)0);
    TEST_END();
}
