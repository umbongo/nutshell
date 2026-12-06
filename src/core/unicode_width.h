#ifndef UNICODE_WIDTH_H
#define UNICODE_WIDTH_H

#include <stddef.h>
#include <stdint.h>

/* Terminal cell width of a Unicode codepoint (Unicode 16.0.0 tables). */

typedef struct { uint32_t lo, hi; } UcRange;   /* inclusive */

/* 0, 1 or 2 cells. Below U+0300 is always 1 (controls included). */
int uc_width(uint32_t cp);

/* The Unicode version the tables were generated from, e.g. "16.0.0". */
const char *uc_width_unicode_version(void);

/* Width 0 or 2: the sorted table and its length. Any other width: 0, *out NULL. */
size_t uc_width_ranges(int width, const UcRange **out);

#endif
