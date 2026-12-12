/* libFuzzer target: the bounded JSON scanner (json_scan_*) on arbitrary
 * bytes, as it reads a provider reply the tokenizer refuses.  The first
 * byte picks the entry point and path; the rest is the JSON text.  Build and
 * run with `make fuzz fuzz-run`. */
#include "json_scan.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const char *const P_CHOICE[] = { "choices", "[0]", "message", "content", NULL };
    static const char *const P_KEY[]    = { "key", NULL };
    static const char *const P_DEEP[]   = { "a", "[65535]", "b", "[0]", "c", NULL };
    static const char *const P_BAD[]    = { "[01]", NULL };
    static const char *const P_NUM[]    = { "usage", "total_tokens", NULL };
    char *out = NULL;
    size_t out_len = 0;
    long num = 0;

    if (size == 0) return 0;
    uint8_t sel = data[0];
    const char *json = (const char *)data + 1;
    size_t len = size - 1;

    switch (sel % 6) {
    case 0:
        if (json_scan_path_string(json, len, P_CHOICE, 1u << 16, &out, &out_len)) {
            /* Raw bytes pass through, so a NUL inside a string is legal: the
             * contract is length-counted and terminated at out[out_len]. */
            if (out[out_len] != '\0') abort();
        }
        break;
    case 1:
        (void)json_scan_path_string(json, len, P_DEEP, 64, &out, &out_len);
        break;
    case 2:
        (void)json_scan_path_string(json, len, P_BAD, 1u << 16, &out, &out_len);
        break;
    case 3:
        (void)json_scan_path_number(json, len, P_NUM, &num);
        break;
    case 4:
        (void)json_scan_string(json, len, 1, "key", 1u << 16, &out, &out_len);
        break;
    default:
        (void)json_scan_path_string(json, len, P_KEY, 1, &out, &out_len);
        break;
    }
    free(out);
    return 0;
}
