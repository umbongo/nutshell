#ifndef NUTSHELL_MARKDOWN_H
#define NUTSHELL_MARKDOWN_H

#include <string.h>

/*
 * Lightweight markdown parser for the AI Assist chat display.
 * Pure C, no Win32 dependency — fully testable on Linux.
 *
 * Two levels of parsing:
 *   1. Block-level: classify each line (heading, code fence, rule, list, table, etc.)
 *   2. Inline-level: find bold, italic, code, strikethrough spans within a line.
 */

/* ---- Block-level line classification ---- */

typedef enum {
    MD_LINE_PARAGRAPH,    /* Normal text */
    MD_LINE_HEADING,      /* # / ## / ### */
    MD_LINE_CODE_FENCE,   /* ``` */
    MD_LINE_CODE,         /* Inside a code block */
    MD_LINE_HRULE,        /* --- / *** / ___ */
    MD_LINE_ULIST,        /* - / * / + item */
    MD_LINE_OLIST,        /* 1. item */
    MD_LINE_TABLE,        /* | col | col | */
    MD_LINE_BLOCKQUOTE,   /* > text */
    MD_LINE_EMPTY         /* Blank line */
} MdLineType;

typedef struct {
    MdLineType type;
    int heading_level;    /* 1-3 for headings, 0 otherwise */
    int content_offset;   /* Byte offset where content starts (after marker) */
} MdLineInfo;

/* Classify a single line (no trailing \n or \r\n).
 * `in_code_block`: current code fence state (toggled by CODE_FENCE lines). */
static inline MdLineInfo md_classify_line(const char *line, int in_code_block)
{
    MdLineInfo info = { MD_LINE_PARAGRAPH, 0, 0 };

    if (!line || !line[0]) {
        info.type = MD_LINE_EMPTY;
        return info;
    }

    /* Code fence: ``` at start of line */
    if (line[0] == '`' && line[1] == '`' && line[2] == '`') {
        info.type = MD_LINE_CODE_FENCE;
        return info;
    }

    /* Inside a code block: everything is code */
    if (in_code_block) {
        info.type = MD_LINE_CODE;
        return info;
    }

    /* Heading: # at start */
    if (line[0] == '#') {
        int level = 0;
        while (level < 6 && line[level] == '#') level++;
        if (level <= 3 && (line[level] == ' ' || line[level] == '\0')) {
            info.type = MD_LINE_HEADING;
            info.heading_level = level;
            info.content_offset = (line[level] == ' ') ? level + 1 : level;
            return info;
        }
    }

    /* Horizontal rule: 3+ of the same char (- * _) with only spaces */
    if (line[0] == '-' || line[0] == '*' || line[0] == '_') {
        char ch = line[0];
        int count = 0;
        int all_match = 1;
        for (int i = 0; line[i]; i++) {
            if (line[i] == ch) count++;
            else if (line[i] != ' ') { all_match = 0; break; }
        }
        if (all_match && count >= 3) {
            /* Disambiguate: "- text" is a list, "---" is a rule */
            if (ch == '-' && line[1] == ' ') {
                /* It's a list item, fall through */
            } else if (ch == '*' && line[1] == ' ') {
                /* It's a list item, fall through */
            } else {
                info.type = MD_LINE_HRULE;
                return info;
            }
        }
    }

    /* Blockquote: > at start */
    if (line[0] == '>' && (line[1] == ' ' || line[1] == '\0')) {
        info.type = MD_LINE_BLOCKQUOTE;
        info.content_offset = (line[1] == ' ') ? 2 : 1;
        return info;
    }

    /* Unordered list: - / * / + followed by space */
    if ((line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ') {
        info.type = MD_LINE_ULIST;
        info.content_offset = 2;
        return info;
    }

    /* Ordered list: digits followed by . and space */
    {
        int i = 0;
        while (line[i] >= '0' && line[i] <= '9') i++;
        if (i > 0 && line[i] == '.' && line[i + 1] == ' ') {
            info.type = MD_LINE_OLIST;
            info.content_offset = i + 2;
            return info;
        }
    }

    /* Table: first non-whitespace character is |. Allow leading spaces or
     * tabs so AI-emitted tables with light indentation still render as a
     * table block instead of falling through to PARAGRAPH. */
    {
        int ti = 0;
        while (line[ti] == ' ' || line[ti] == '\t') ti++;
        if (line[ti] == '|') {
            info.type = MD_LINE_TABLE;
            return info;
        }
    }

    return info;
}

/* ---- Ordered list numbers ---- */

/* The list being walked; start it zeroed. */
typedef struct {
    int on;               /* 1 = inside an ordered list */
    int num;              /* the last item's number */
} MdOlist;

/* Feed every line to this, in order, with its type and text; an ordered item
 * returns the number it shows, any other line 0. A list starts at its first
 * item's own number and counts up from there, whatever the later items say.
 * A blank line or a code block between items does not end the list; every
 * other kind of line does. */
static inline int md_olist_step(MdOlist *ol, MdLineType type, const char *line)
{
    enum { MD_OLIST_MAX = 999999999 };    /* nine digits, as in CommonMark */

    if (type == MD_LINE_EMPTY || type == MD_LINE_CODE_FENCE ||
        type == MD_LINE_CODE)
        return 0;
    if (type != MD_LINE_OLIST) {
        ol->on = 0;
        return 0;
    }
    if (ol->on) {
        if (ol->num < MD_OLIST_MAX) ol->num++;
        return ol->num;
    }
    ol->on = 1;
    ol->num = 0;
    for (; *line >= '0' && *line <= '9'; line++) {
        if (ol->num > MD_OLIST_MAX / 10) {
            ol->num = MD_OLIST_MAX;
            break;
        }
        ol->num = ol->num * 10 + (*line - '0');
    }
    return ol->num;
}

/* ---- Inline span parsing ---- */

typedef enum {
    MD_SPAN_TEXT,         /* Plain text */
    MD_SPAN_BOLD,         /* **text** or __text__ */
    MD_SPAN_ITALIC,       /* *text* or _text_ */
    MD_SPAN_BOLD_ITALIC,  /* ***text*** */
    MD_SPAN_CODE,         /* `text` */
    MD_SPAN_STRIKETHROUGH /* ~~text~~ */
} MdSpanType;

typedef struct {
    MdSpanType type;
    int start;            /* Byte offset of content start (after markers) */
    int end;              /* Byte offset of content end (before closing markers) */
} MdSpan;

#define MD_MAX_SPANS 128

/* What stands beside a run of '*' or '_', as CommonMark's flanking rules see
 * it: white space (the line's ends too), punctuation, or anything else. */
typedef enum { MD_CH_SPACE, MD_CH_PUNCT, MD_CH_WORD } MdCharClass;

/* The class of the character that starts at p (p < len) or, with before set,
 * the one that ends at p - 1 (p > 0). Beyond the line is white space. Of
 * the non-ASCII characters only the common spaces and punctuation are told
 * apart (U+00A0..BF, the U+2000 and U+3000 blocks); the rest are letters.
 * Never reads outside line[0..len). */
static inline MdCharClass md_char_class(const char *line, int len, int p, int before)
{
    if (before) {
        if (p <= 0) return MD_CH_SPACE;
        int back = 1;
        p--;
        while (p > 0 && back < 4 && ((unsigned char)line[p] & 0xC0) == 0x80) {
            p--;
            back++;
        }
    }
    if (p < 0 || p >= len) return MD_CH_SPACE;
    const unsigned char c = (unsigned char)line[p];
    if (c < 0x80) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return MD_CH_SPACE;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') || c < 0x20 || c == 0x7F)
            return MD_CH_WORD;
        return MD_CH_PUNCT;
    }
    const unsigned char c1 = p + 1 < len ? (unsigned char)line[p + 1] : 0;
    const unsigned char c2 = p + 2 < len ? (unsigned char)line[p + 2] : 0;
    if (c == 0xC2)                                  /* U+0080..U+00BF */
        return c1 == 0xA0 ? MD_CH_SPACE
             : (c1 == 0xA1 || c1 == 0xAB || c1 == 0xBB || c1 == 0xBF)
                   ? MD_CH_PUNCT : MD_CH_WORD;
    if (c == 0xE2 && c1 == 0x80)                    /* U+2000..U+203F */
        return (c2 <= 0x8A || c2 == 0xAF) ? MD_CH_SPACE : MD_CH_PUNCT;
    if (c == 0xE3 && c1 == 0x80)                    /* U+3000..U+303F */
        return c2 == 0x80 ? MD_CH_SPACE : MD_CH_PUNCT;
    return MD_CH_WORD;
}

/* May the marker run line[pos, pos + runlen) open (closing 0) or close
 * (closing 1) emphasis? An opener is not followed by white space and a closer
 * is not preceded by it. '_' follows CommonMark's whole flanking rule, so it
 * never opens or closes inside a word; '*' may. */
static inline int md_run_can(const char *line, int len, int pos, int runlen,
                             int closing)
{
    const MdCharClass prev = md_char_class(line, len, pos, 1);
    const MdCharClass next = md_char_class(line, len, pos + runlen, 0);
    if (line[pos] != '_')
        return (closing ? prev : next) != MD_CH_SPACE;
    const int left = next != MD_CH_SPACE &&
                     (next != MD_CH_PUNCT || prev != MD_CH_WORD);
    const int right = prev != MD_CH_SPACE &&
                      (prev != MD_CH_PUNCT || next != MD_CH_WORD);
    return closing ? right && (!left || next == MD_CH_PUNCT)
                   : left && (!right || prev == MD_CH_PUNCT);
}

/* Parse inline spans in a line. Returns the number of spans found.
 * Spans are written to `out` (caller provides array of MD_MAX_SPANS). */
static inline int md_parse_inline(const char *line, int len, MdSpan *out)
{
    if (!line || len <= 0 || !out) return 0;

    int count = 0;
    int i = 0;
    int text_start = 0;

    while (i < len && count < MD_MAX_SPANS - 1) {
        /* Backtick: inline code */
        if (line[i] == '`') {
            /* Emit preceding plain text */
            if (i > text_start) {
                out[count].type = MD_SPAN_TEXT;
                out[count].start = text_start;
                out[count].end = i;
                count++;
            }
            int close = i + 1;
            while (close < len && line[close] != '`') close++;
            if (close < len) {
                out[count].type = MD_SPAN_CODE;
                out[count].start = i + 1;
                out[count].end = close;
                count++;
                i = close + 1;
                text_start = i;
                continue;
            }
            /* No closing backtick — treat as text */
            i++;
            continue;
        }

        /* Strikethrough: ~~ */
        if (line[i] == '~' && i + 1 < len && line[i + 1] == '~') {
            if (i > text_start) {
                out[count].type = MD_SPAN_TEXT;
                out[count].start = text_start;
                out[count].end = i;
                count++;
            }
            int start = i + 2;
            int close = start;
            while (close + 1 < len && !(line[close] == '~' && line[close + 1] == '~'))
                close++;
            if (close + 1 < len) {
                out[count].type = MD_SPAN_STRIKETHROUGH;
                out[count].start = start;
                out[count].end = close;
                count++;
                i = close + 2;
                text_start = i;
                continue;
            }
            i += 2;
            continue;
        }

        /* Bold/italic: * or _ */
        if (line[i] == '*' || line[i] == '_') {
            char marker = line[i];
            int stars = 0;
            while (i + stars < len && line[i + stars] == marker) stars++;

            /* A run that cannot open is plain text. */
            if (!md_run_can(line, len, i, stars, 0)) {
                i += stars;
                continue;
            }

            if (stars >= 2) {
                /* Bold (**) or bold+italic (***) */
                int is_bold_italic = (stars >= 3);
                int open_len = is_bold_italic ? 3 : 2;
                MdSpanType stype = is_bold_italic ? MD_SPAN_BOLD_ITALIC : MD_SPAN_BOLD;

                /* Find closing markers */
                int start = i + open_len;
                int close = start;
                while (close < len) {
                    if (line[close] == marker) {
                        int cstars = 0;
                        while (close + cstars < len && line[close + cstars] == marker)
                            cstars++;
                        if (!md_run_can(line, len, close, cstars, 1)) {
                            close += cstars;
                            continue;
                        }
                        if (cstars >= open_len) {
                            /* Found closing */
                            if (i > text_start) {
                                out[count].type = MD_SPAN_TEXT;
                                out[count].start = text_start;
                                out[count].end = i;
                                count++;
                            }
                            out[count].type = stype;
                            out[count].start = start;
                            out[count].end = close;
                            count++;
                            i = close + open_len;
                            text_start = i;
                            goto next_char;
                        }
                    }
                    close++;
                }
                /* No closing — fall through to try single * italic */
            }

            if (stars >= 1) {
                /* Italic (*) */
                int start = i + 1;
                int close = start;
                while (close < len) {
                    if (line[close] == marker) {
                        /* A run that cannot close is skipped whole. */
                        int cstars = 0;
                        while (close + cstars < len && line[close + cstars] == marker)
                            cstars++;
                        int cfrom = close;
                        while (cfrom > start && line[cfrom - 1] == marker) cfrom--;
                        if (!md_run_can(line, len, cfrom, close + cstars - cfrom, 1)) {
                            close += cstars;
                            continue;
                        }
                    }
                    /* close > start: an empty span would swallow the markers. */
                    if (line[close] == marker && close > start &&
                        (close + 1 >= len || line[close + 1] != marker)) {
                        /* Found single closing marker */
                        if (i > text_start) {
                            out[count].type = MD_SPAN_TEXT;
                            out[count].start = text_start;
                            out[count].end = i;
                            count++;
                        }
                        out[count].type = MD_SPAN_ITALIC;
                        out[count].start = start;
                        out[count].end = close;
                        count++;
                        i = close + 1;
                        text_start = i;
                        goto next_char;
                    }
                    close++;
                }
            }

            /* No closing marker — treat as regular text */
            i += stars;
            continue;
        }

        i++;
        next_char: ;
    }

    /* Emit trailing plain text */
    if (text_start < len && count < MD_MAX_SPANS) {
        out[count].type = MD_SPAN_TEXT;
        out[count].start = text_start;
        out[count].end = len;
        count++;
    }

    return count;
}

/* Helper: check if a table separator line (|---|---|) */
static inline int md_is_table_separator(const char *line)
{
    if (!line) return 0;
    int i = 0;
    while (line[i] == ' ' || line[i] == '\t') i++;
    if (line[i] != '|') return 0;
    for (i = i + 1; line[i]; i++) {
        if (line[i] != '-' && line[i] != '|' && line[i] != ' ' && line[i] != ':')
            return 0;
    }
    return 1;
}

/* Find the next token starting at `offset` in `line[0..len)`.
 * Two modes:
 *   - Whitespace-start: emit a pure whitespace run (spaces/tabs only).
 *   - Non-whitespace-start: emit the word AND any immediately following
 *     whitespace, so the layouter can drop the trailing space at a wrap
 *     boundary without losing the word content.
 *
 * Returns 1 and writes [start, end) of the token; returns 0 if no more
 * tokens. Whitespace = ' ' or '\t' (not newline — caller has already
 * split on \n; \r is stripped upstream in ai_chat_stream.c).
 */
static inline int md_next_word(const char *line, int len, int offset,
                               int *out_start, int *out_end)
{
    if (!line || len <= 0 || offset < 0 || offset >= len
            || !out_start || !out_end) return 0;

    int i = offset;

    if (line[i] == ' ' || line[i] == '\t') {
        /* Pure whitespace token: consume all consecutive whitespace. */
        while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;
    } else {
        /* Non-whitespace token: consume non-whitespace then any trailing whitespace.
         * This keeps a word and its following space(s) together as one piece so
         * the layouter can drop the space at a line-wrap boundary without losing
         * the next word's content. */
        while (i < len && line[i] != ' ' && line[i] != '\t') i++;
        while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;
    }

    *out_start = offset;
    *out_end   = i;
    return 1;
}

#endif /* NUTSHELL_MARKDOWN_H */
