/* src/core/utf8_cut.c */
#include "utf8_cut.h"
#include <string.h>

void utf8_cut_copy(char *dst, size_t cap, const char *src, int ellipsis)
{
    if (!dst || cap == 0) return;
    if (!src) src = "";
    size_t len = strlen(src);
    size_t max = cap - 1;
    if (len <= max) {
        memcpy(dst, src, len + 1);
        return;
    }
    size_t keep = max;
    int dots = ellipsis && max >= 3;
    if (dots) keep = max - 3;
    /* src[keep] is the first byte that does not fit: back up while it is a
     * UTF-8 continuation byte so no character is split. */
    while (keep > 0 && ((unsigned char)src[keep] & 0xC0) == 0x80) keep--;
    memcpy(dst, src, keep);
    if (dots) {
        memcpy(dst + keep, "\xE2\x80\xA6", 3);
        keep += 3;
    }
    dst[keep] = '\0';
}
