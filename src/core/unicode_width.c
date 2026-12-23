#include "unicode_width.h"

#include <stddef.h>
#include <stdint.h>

#include "unicode_width_table.h"

#define UC_COUNT(a) (sizeof(a) / sizeof((a)[0]))

static int in_table(const UcRange *t, size_t n, uint32_t cp)
{
    size_t lo = 0;
    size_t hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cp < t[mid].lo) {
            hi = mid;
        } else if (cp > t[mid].hi) {
            lo = mid + 1;
        } else {
            return 1;
        }
    }
    return 0;
}

int uc_width(uint32_t cp)
{
    if (cp < 0x300u) return 1;
    if (in_table(UC_ZERO_WIDTH, UC_COUNT(UC_ZERO_WIDTH), cp)) return 0;
    if (in_table(UC_WIDE, UC_COUNT(UC_WIDE), cp)) return 2;
    return 1;
}

uint32_t uc_hangul_compose(uint32_t base, uint32_t jamo)
{
    if (base >= 0x1100u && base <= 0x1112u && jamo >= 0x1161u && jamo <= 0x1175u)
        return 0xAC00u + ((base - 0x1100u) * 21u + (jamo - 0x1161u)) * 28u;
    if (base >= 0xAC00u && base <= 0xD7A3u && (base - 0xAC00u) % 28u == 0u &&
        jamo >= 0x11A8u && jamo <= 0x11C2u)
        return base + (jamo - 0x11A7u);
    return 0;
}

const char *uc_width_unicode_version(void)
{
    return UC_WIDTH_UNICODE_VERSION;
}

size_t uc_width_ranges(int width, const UcRange **out)
{
    if (width == 0) {
        *out = UC_ZERO_WIDTH;
        return UC_COUNT(UC_ZERO_WIDTH);
    }
    if (width == 2) {
        *out = UC_WIDE;
        return UC_COUNT(UC_WIDE);
    }
    *out = NULL;
    return 0;
}
