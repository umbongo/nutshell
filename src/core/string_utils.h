#ifndef NUTSHELL_CORE_STRING_UTILS_H
#define NUTSHELL_CORE_STRING_UTILS_H

#include <stddef.h>
#include <stdint.h>

char *str_dup(const char *s);
void str_cat(char *dst, size_t dst_size, const char *src);
void str_trim(char *s);
int str_starts_with(const char *s, const char *prefix);
int str_ends_with(const char *s, const char *suffix);

/* Append a formatted string to buf at offset *len, capped at cap bytes
 * (including the NUL terminator). On success, advances *len past the
 * appended text and returns 1; buf is always NUL-terminated at (the new,
 * or on failure the original) *len.
 *
 * On failure -- the formatted text would not fit in the remaining space,
 * or a bad argument was passed -- buf and *len are left exactly as they
 * were before the call (buf is re-terminated at the original *len, in
 * case vsnprintf wrote a truncated prefix past that point). This is the
 * `bp += snprintf(...)` accumulation pattern from C3/L3, but safe: the
 * caller never needs to check the return of snprintf itself, just stop
 * appending once this returns 0. */
int str_append_fmt(char *buf, size_t cap, size_t *len, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(gnu_printf, 4, 5))) /* gnu_printf: MinGW's "printf" is the MSVCRT dialect (no %zu) */
#endif
    ;

/* Encode a Unicode codepoint as UTF-8 into buf (must have room for 4 bytes).
 * Returns the number of bytes written, or 0 for invalid codepoints. */
int utf8_encode(uint32_t cp, char *buf);

/* Count the Unicode codepoints (not bytes) in the first `len` bytes of a
 * UTF-8 string: every byte that is not a continuation byte (0x80-0xBF)
 * starts a new codepoint. A malformed sequence still counts its lead byte
 * once, same as a well-formed one -- this is a display character count for
 * a UI label (the paste-confirm dialog's "(N chars)"), not a validator. A
 * NULL `s` counts as zero. */
size_t utf8_codepoint_count(const char *s, size_t len);

/* Hardening: sanitise a terminal cell codepoint before it leaves the
 * terminal buffer as text (selection copy, clipboard, AI context). A
 * well-behaved emulator never stores a control character in a cell, but
 * nothing should rely on that holding under a hostile or buggy remote --
 * this is the one place selection_copy_text() and term_extract_*() both
 * call before emitting a cell. Maps the empty-cell sentinel (0), any C0
 * control (U+0000-U+001F), DEL (U+007F) and any C1 control
 * (U+0080-U+009F) to a plain space; every other codepoint passes through
 * unchanged. */
uint32_t cell_text_codepoint(uint32_t cp);

/* The longest escape sequence (CSI, OSC, DCS and the other strings) that is
 * still waited for, counted in bytes after its ESC. One that has not ended by then is given up: what follows is
 * text again, so a stray "ESC ]" cannot swallow the rest of a session log. It
 * is the size of one read, so no sequence that fits in a read is cut short. */
#define ANSI_SEQ_MAX 4096u

/* Where a stripper is in a stream that arrives in pieces. All zero = the
 * start of a stream. */
typedef struct {
    unsigned char state;    /* private to string_utils.c */
    size_t        seq_len;  /* bytes of the current sequence after its ESC */
} AnsiStripper;

/* Strip ANSI/VT escape sequences from the next piece of a stream: a sequence
 * cut anywhere between two calls with the same `st` is removed as if the
 * stream had arrived whole. Writes into dst (capacity dst_size; output is never
 * longer than the input), always null-terminates it, and returns the number of
 * bytes written (excluding the null terminator). */
size_t ansi_strip_feed(AnsiStripper *st, char *dst, size_t dst_size,
                       const char *src, size_t src_len);

/* The same for a text that is whole: nothing is carried to another call. */
size_t ansi_strip(char *dst, size_t dst_size, const char *src, size_t src_len);

#endif