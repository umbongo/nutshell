/* libFuzzer target: the session log's escape stripper, fed a stream in two
 * pieces and whole; both must give the same text.  The first two bytes pick
 * the cut.  Build and run with `make fuzz fuzz-run`. */
#include "string_utils.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 2u) return 0;
    const char *src = (const char *)data + 2;
    size_t len = size - 2u;
    size_t cut = (((size_t)data[0] << 8) | data[1]) % (len + 1u);
    char *whole = (char *)malloc(len + 1u);
    char *split = (char *)malloc(len + 1u);
    if (whole && split) {
        size_t wn = ansi_strip(whole, len + 1u, src, len);
        AnsiStripper st;
        memset(&st, 0, sizeof(st));
        size_t a = ansi_strip_feed(&st, split, len + 1u, src, cut);
        size_t b = ansi_strip_feed(&st, split + a, len + 1u - a, src + cut, len - cut);
        if (a + b != wn || memcmp(whole, split, wn) != 0) abort();
    }
    free(whole);
    free(split);
    return 0;
}
