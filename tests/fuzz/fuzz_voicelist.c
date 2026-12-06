/* libFuzzer target: a provider's model or voice list reply, and the outcome of any reply. The
 * bytes go through voice_list_parse for every provider and row (two passes for SiliconFlow,
 * whole and under a body that is cut at a third), then voice_list_finish and voice_list_merge
 * on what was read, and voice_list_classify with a spread of statuses. Build and run with
 * `make fuzz fuzz-run`. */
#include "voice_lists.h"
#include "secure_zero.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static const char *const k_tts[] = {"mistral", "azure", "elevenlabs", "google", "gemini", "minimax",
                                    "qwen", "openai", "siliconflow", "custom"};
static const char *const k_stt[] = {"openai", "groq", "mistral", "gemini", "custom"};

static void run(const char *prov, VoiceListRow row, const uint8_t *data, size_t size)
{
    VoiceListAsk a;
    memset(&a, 0, sizeof a);
    a.row = row;
    snprintf(a.provider, sizeof a.provider, "%s", prov);
    snprintf(a.base, sizeof a.base, "https://h.example.com/v1");
    snprintf(a.target_url, sizeof a.target_url, "https://h.example.com/v1/x");
    snprintf(a.host, sizeof a.host, "h.example.com");
    snprintf(a.lang, sizeof a.lang, "en-GB");
    VoiceList in, sub, out;
    memset(&in, 0, sizeof in);
    memset(&sub, 0, sizeof sub);
    memset(&out, 0, sizeof out);
    char cur[64];
    int passes = voice_list_passes(&a);
    for (int pass = 0; pass < passes; pass++) {
        (void)voice_list_parse(&a, pass, (const char *)data, size, pass ? &sub : &in, cur, sizeof cur);
        (void)voice_list_parse(&a, pass, (const char *)data, size / 3, pass ? &sub : &in, NULL, 0);
    }
    VoiceListReq r;
    (void)voice_list_plan(&a, 0, cur, &r);
    (void)voice_list_finish(&a, row, &in, passes > 1 ? &sub : NULL, 1800000000LL, &out);
    char buf[2048];
    static const char *const seeds[] = {"seed-a", "seed-b", NULL};
    (void)voice_list_merge(&a, row, &out, seeds, buf, sizeof buf);
    char val[64];
    (void)voice_list_value(buf, val, sizeof val);
    voice_list_free(&in);
    voice_list_free(&sub);
    voice_list_free(&out);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < sizeof k_tts / sizeof k_tts[0]; i++) {
        run(k_tts[i], VL_ROW_TTS_MODEL, data, size);
        run(k_tts[i], VL_ROW_TTS_VOICE, data, size);
    }
    for (size_t i = 0; i < sizeof k_stt / sizeof k_stt[0]; i++) {
        run(k_stt[i], VL_ROW_STT_MODEL, data, size);
        run(k_stt[i], VL_ROW_STT_LIVE, data, size);
    }
    static const int statuses[] = {0, 200, 204, 301, 302, 400, 401, 403, 404, 405, 422, 429, 500, 503};
    static const char *const provs[] = {"minimax", "qwen", "openai"};
    for (size_t p = 0; p < sizeof provs / sizeof provs[0]; p++)
        for (size_t s = 0; s < sizeof statuses / sizeof statuses[0]; s++) {
            VoiceListResult r;
            voice_list_classify(provs[p], statuses[s] == 0 ? -1 : 0, statuses[s], "error text",
                                (const char *)data, size, 0, &r);
            VoiceListAsk a;
            memset(&a, 0, sizeof a);
            snprintf(a.host, sizeof a.host, "h.example.com");
            VoiceListResult res[VL_ROW_COUNT];
            memset(res, 0, sizeof res);
            res[VL_ROW_TTS_MODEL] = r;
            res[VL_ROW_TTS_VOICE] = r;
            char line[256];
            a.row = VL_ROW_TTS_MODEL;
            voice_list_status(&a, res, line, sizeof line);
        }
    return 0;
}
