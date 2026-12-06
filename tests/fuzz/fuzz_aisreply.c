/* libFuzzer target: the WHOLE-JSON speech reply, and Qwen's SSE lines (sse_line_feed into
 * voice_ais_qwen_line, whole and in two pieces). The bytes go into voice_ais_whole_feed for every
 * WHOLE shape, whole and in two pieces, under a small limit so the over path runs too, and one past the reader's first block so it grows, and then
 * through voice_ais_whole_audio. Build and run with `make fuzz fuzz-run`. */
#include "voice_ais_shapes.h"
#include "voice_aispeech.h"
#include "sse_line.h"
#include "secure_zero.h"

#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void run(VoiceAisShape shape, size_t limit, const uint8_t *data, size_t size, size_t cut)
{
    VoiceAisWhole w;
    voice_ais_whole_init(&w, shape, limit);
    if (!voice_ais_whole_feed(&w, (const char *)data, cut))
        voice_ais_whole_feed(&w, (const char *)data + cut, size - cut);
    size_t len = 0;
    long hr = 0;
    unsigned char *audio = voice_ais_whole_audio(&w, &len, &hr);
    if (audio) { secure_zero(audio, len); free(audio); }
    voice_ais_whole_free(&w);
}

static int qwen_on_line(const char *line, size_t len, void *ctx)
{
    VoiceAisEv ev;
    voice_ais_qwen_line((VoiceAisSse *)ctx, line, len, &ev);
    if (ev.audio) { secure_zero(ev.audio, ev.audio_len); free(ev.audio); }
    return 0;
}

static void run_qwen(const uint8_t *data, size_t size, size_t cut)
{
    VoiceAisSse st;
    SseLine sl;
    voice_ais_sse_init(&st);
    sse_line_init(&sl);
    sse_line_feed(&sl, (const char *)data, cut, qwen_on_line, &st);
    sse_line_feed(&sl, (const char *)data + cut, size - cut, qwen_on_line, &st);
    sse_line_free(&sl);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    run_qwen(data, size, size);
    run_qwen(data, size, size / 2);
    static const VoiceAisShape whole[] = { VAIS_SHAPE_GOOGLE, VAIS_SHAPE_GEMINI, VAIS_SHAPE_MINIMAX };
    for (size_t i = 0; i < sizeof whole / sizeof whole[0]; i++) {
        run(whole[i], 4096, data, size, size);
        run(whole[i], 4096, data, size, size / 2);
        run(whole[i], 64, data, size, size);
        run(whole[i], 1u << 16, data, size, size / 3);   /* past the first 4,096-byte block: the growth path */
    }
    return 0;
}
