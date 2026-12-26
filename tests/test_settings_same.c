#include "test_framework.h"
#include "settings_same.h"
#include <stdlib.h>
#include <string.h>

/* Every byte of Settings is in one field of the table, padding aside: a new
 * setting left out of it would leave Save greyed out after a change to it. */
int test_settings_same_table_covers_struct(void)
{
    TEST_BEGIN();
    size_t n = 0;
    const SettingsSameField *f = settings_same_fields(&n);
    unsigned char *seen = (unsigned char *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(seen);
    int twice = 0;
    for (size_t i = 0; i < n; i++)
        for (size_t b = 0; b < f[i].size; b++)
            if (seen[f[i].off + b]++) twice++;
    size_t run = 0, longest = 0;
    for (size_t b = 0; b < sizeof(Settings); b++) {
        run = seen[b] ? 0 : run + 1;
        if (run > longest) longest = run;
    }
    free(seen);
    ASSERT_EQ(twice, 0);
    ASSERT_TRUE(longest < sizeof(int));   /* padding before an int, never a field */
    TEST_END();
}

/* A change to any compared field is seen, and undoing it is seen too. */
int test_settings_same_each_field_counts(void)
{
    TEST_BEGIN();
    Settings *a = (Settings *)calloc(1, sizeof(Settings));
    Settings *b = (Settings *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b);
    config_default_settings(a);
    *b = *a;
    ASSERT_EQ(settings_same(a, b), 1);
    size_t n = 0;
    const SettingsSameField *f = settings_same_fields(&n);
    int wrong = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char *p = (unsigned char *)b + f[i].off;
        unsigned char was = p[0];
        p[0] = (unsigned char)(was ^ 1u);
        if (settings_same(a, b) != (f[i].kind == SAME_SKIP ? 1 : 0)) {
            printf("  %s\n", f[i].name);
            wrong++;
        }
        p[0] = was;
        if (settings_same(a, b) != 1) wrong++;
    }
    ASSERT_EQ(wrong, 0);
    /* the last element of the small arrays, not only the first */
    b->debug_levels[DLOG_CAT_COUNT - 1] ^= 1u;
    ASSERT_EQ(settings_same(a, b), 0);
    free(a); free(b);
    TEST_END();
}

/* What a longer text left behind a string's end is not a change. */
int test_settings_same_ignores_bytes_after_string(void)
{
    TEST_BEGIN();
    Settings *a = (Settings *)calloc(1, sizeof(Settings));
    Settings *b = (Settings *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b);
    strcpy(a->log_dir, "logs");
    strcpy(b->log_dir, "logs-and-more");
    ASSERT_EQ(settings_same(a, b), 0);
    strcpy(b->log_dir, "logs");
    ASSERT_EQ(b->log_dir[5], 'a');
    ASSERT_EQ(settings_same(a, b), 1);
    free(a); free(b);
    TEST_END();
}

/* The provider a speech key belongs to matters only while there is a key. */
int test_settings_same_speech_key_binding(void)
{
    TEST_BEGIN();
    Settings *a = (Settings *)calloc(1, sizeof(Settings));
    Settings *b = (Settings *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b);
    strcpy(b->tts_api_key_for, "mistral");
    ASSERT_EQ(settings_same(a, b), 1);
    strcpy(a->tts_api_key, "k");
    strcpy(b->tts_api_key, "k");
    ASSERT_EQ(settings_same(a, b), 0);
    strcpy(a->tts_api_key_for, "mistral");
    ASSERT_EQ(settings_same(a, b), 1);
    free(a); free(b);
    TEST_END();
}

int test_settings_same_null(void)
{
    TEST_BEGIN();
    Settings *a = (Settings *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(a);
    ASSERT_EQ(settings_same(NULL, a), 0);
    ASSERT_EQ(settings_same(a, NULL), 0);
    ASSERT_EQ(settings_same(NULL, NULL), 0);
    free(a);
    TEST_END();
}

int test_settings_same_stt_key_binding(void)
{
    TEST_BEGIN();
    Settings *a = (Settings *)calloc(1, sizeof(Settings));
    Settings *b = (Settings *)calloc(1, sizeof(Settings));
    ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b);
    strcpy(b->stt_api_key_for, "mistral");
    ASSERT_EQ(settings_same(a, b), 1);
    strcpy(a->stt_api_key, "k");
    strcpy(b->stt_api_key, "k");
    ASSERT_EQ(settings_same(a, b), 0);
    strcpy(a->stt_api_key_for, "mistral");
    ASSERT_EQ(settings_same(a, b), 1);
    free(a); free(b);
    TEST_END();
}
