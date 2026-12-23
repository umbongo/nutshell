/* tests/test_markdown_render.c
 *
 * Tests for the markdown parser (markdown.h) — edge cases not covered by
 * test_ai_chat.c.  md_render_text / md_measure_text require a Win32 HDC and
 * are compiled only for Windows, so rendering itself is verified visually;
 * only the portable parser is tested here.
 */

#include "test_framework.h"
#include "../src/core/markdown.h"
#include <stdio.h>
#include <string.h>

/* ---- md_classify_line: edge cases ---- */

/* Heading with no trailing space — just "#" followed by end of string */
int test_md_classify_hash_only(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("#", 0);
    /* "#" alone with no content after is still a heading (level=1, no content) */
    ASSERT_EQ(info.type, MD_LINE_HEADING);
    ASSERT_EQ(info.heading_level, 1);
    TEST_END();
}

/* Deep heading (#### = 4 hashes) should fall back to PARAGRAPH — parser only
 * handles up to H3. */
int test_md_classify_h4_is_paragraph(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("#### Deep", 0);
    /* heading_level > 3 falls through as paragraph */
    ASSERT_EQ(info.type, MD_LINE_PARAGRAPH);
    TEST_END();
}

/* Inside code block, even markdown-looking lines must stay as MD_LINE_CODE */
int test_md_classify_inside_code_block(void) {
    TEST_BEGIN();
    /* These would normally be classified differently, but in_code_block = 1 */
    MdLineInfo info;
    info = md_classify_line("# looks like a heading", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);

    info = md_classify_line("---", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);

    info = md_classify_line("- list item", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);

    info = md_classify_line("> blockquote", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);
    TEST_END();
}

/* Closing code fence inside a code block is still CODE_FENCE */
int test_md_classify_closing_fence(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("```", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE_FENCE);
    TEST_END();
}

/* "---" is HRULE, "- text" is ULIST (disambiguation) */
int test_md_classify_dash_disambiguation(void) {
    TEST_BEGIN();
    MdLineInfo hr = md_classify_line("---", 0);
    ASSERT_EQ(hr.type, MD_LINE_HRULE);

    MdLineInfo ul = md_classify_line("- text", 0);
    ASSERT_EQ(ul.type, MD_LINE_ULIST);
    TEST_END();
}

/* "***" is HRULE, "* text" is ULIST */
int test_md_classify_star_disambiguation(void) {
    TEST_BEGIN();
    MdLineInfo hr = md_classify_line("***", 0);
    ASSERT_EQ(hr.type, MD_LINE_HRULE);

    MdLineInfo ul = md_classify_line("* text", 0);
    ASSERT_EQ(ul.type, MD_LINE_ULIST);
    TEST_END();
}

/* Ordered list with multi-digit number */
int test_md_classify_olist_multidigit(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("99. item", 0);
    ASSERT_EQ(info.type, MD_LINE_OLIST);
    ASSERT_EQ(info.content_offset, 4); /* "99. " = 4 bytes */
    TEST_END();
}

/* Blockquote: ">" alone (no space, no text following) counts as blockquote */
int test_md_classify_blockquote_no_space(void) {
    TEST_BEGIN();
    /* "> " (with space) → blockquote with content_offset=2 */
    MdLineInfo info = md_classify_line("> ", 0);
    ASSERT_EQ(info.type, MD_LINE_BLOCKQUOTE);
    ASSERT_EQ(info.content_offset, 2);
    /* ">" alone (null terminator) → blockquote with content_offset=1 */
    info = md_classify_line(">", 0);
    ASSERT_EQ(info.type, MD_LINE_BLOCKQUOTE);
    ASSERT_EQ(info.content_offset, 1);
    /* ">text" (no space) → NOT a blockquote per this parser (falls through to paragraph) */
    info = md_classify_line(">text", 0);
    ASSERT_EQ(info.type, MD_LINE_PARAGRAPH);
    TEST_END();
}

/* Table line (starts with |) */
int test_md_classify_table_line(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("| A | B | C |", 0);
    ASSERT_EQ(info.type, MD_LINE_TABLE);
    TEST_END();
}

/* Empty string → EMPTY */
int test_md_classify_empty_string(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("", 0);
    ASSERT_EQ(info.type, MD_LINE_EMPTY);
    TEST_END();
}

/* NULL → EMPTY */
int test_md_classify_null_line(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line(NULL, 0);
    ASSERT_EQ(info.type, MD_LINE_EMPTY);
    TEST_END();
}

/* Plain text → PARAGRAPH */
int test_md_classify_plain_text(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("Hello, world!", 0);
    ASSERT_EQ(info.type, MD_LINE_PARAGRAPH);
    TEST_END();
}

/* Text starting with a pipe inside code block → CODE, not TABLE */
int test_md_classify_table_in_code_block(void) {
    TEST_BEGIN();
    MdLineInfo info = md_classify_line("| col |", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);
    TEST_END();
}

/* ---- md_parse_inline: edge cases ---- */

/* NULL inputs return 0 */
int test_md_inline_null_inputs(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    ASSERT_EQ(md_parse_inline(NULL, 10, spans), 0);
    ASSERT_EQ(md_parse_inline("text", 0, spans), 0);
    ASSERT_EQ(md_parse_inline("text", -1, spans), 0);
    ASSERT_EQ(md_parse_inline("text", 4, NULL), 0);
    TEST_END();
}

/* Backtick with no closing — treated as plain text */
int test_md_inline_unclosed_backtick(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "hello `world";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    /* Should produce at least one TEXT span covering the whole string */
    ASSERT_TRUE(n >= 1);
    /* No CODE spans should be emitted */
    int code_found = 0;
    for (int i = 0; i < n; i++) {
        if (spans[i].type == MD_SPAN_CODE) code_found = 1;
    }
    ASSERT_EQ(code_found, 0);
    TEST_END();
}

/* Strikethrough with no closing — treated as plain text (falls through) */
int test_md_inline_unclosed_strikethrough(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "hello ~~world";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_TRUE(n >= 1);
    int st_found = 0;
    for (int i = 0; i < n; i++) {
        if (spans[i].type == MD_SPAN_STRIKETHROUGH) st_found = 1;
    }
    ASSERT_EQ(st_found, 0);
    TEST_END();
}

/* Plain text with no markdown markers → single TEXT span */
int test_md_inline_no_markers(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "Just plain text with no markers";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_TEXT);
    ASSERT_EQ(spans[0].start, 0);
    ASSERT_EQ(spans[0].end, (int)strlen(line));
    TEST_END();
}

/* Inline code: content offsets are correct */
int test_md_inline_code_offsets(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "`hello`";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_CODE);
    /* start should skip the opening `, end should be before the closing ` */
    ASSERT_EQ(spans[0].start, 1);
    ASSERT_EQ(spans[0].end, 6);
    TEST_END();
}

/* Bold-italic (***text***) produces BOLD_ITALIC span */
int test_md_inline_bold_italic_span(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "***bold-italic***";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_BOLD_ITALIC);
    /* Content is "bold-italic" = 11 chars; starts at offset 3 */
    ASSERT_EQ(spans[0].start, 3);
    ASSERT_EQ(spans[0].end, 14);
    TEST_END();
}

/* Strikethrough offsets: ~~text~~ → start=2, end before closing ~~ */
int test_md_inline_strikethrough_offsets(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "~~struck~~";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_STRIKETHROUGH);
    ASSERT_EQ(spans[0].start, 2);
    ASSERT_EQ(spans[0].end, 8); /* "struck" = 6 chars starting at 2 → end=8 */
    TEST_END();
}

/* Mixed: text + bold + text in sequence */
int test_md_inline_text_bold_text(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "before **bold** after";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 3);
    ASSERT_EQ(spans[0].type, MD_SPAN_TEXT);   /* "before " */
    ASSERT_EQ(spans[1].type, MD_SPAN_BOLD);   /* "bold" */
    ASSERT_EQ(spans[2].type, MD_SPAN_TEXT);   /* " after" */
    TEST_END();
}

/* Italic span: correct content range */
int test_md_inline_italic_offsets(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    const char *line = "*italic*";
    int n = md_parse_inline(line, (int)strlen(line), spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_ITALIC);
    ASSERT_EQ(spans[0].start, 1);
    ASSERT_EQ(spans[0].end, 7); /* "italic" = 6 chars */
    TEST_END();
}

/* Number of spans that are not plain text */
static int md_test_styled(const char *line, MdSpan *spans, int *first_type)
{
    int n = md_parse_inline(line, (int)strlen(line), spans);
    int styled = 0;
    *first_type = -1;
    for (int i = 0; i < n; i++) {
        if (spans[i].type != MD_SPAN_TEXT) {
            if (*first_type < 0) *first_type = (int)spans[i].type;
            styled++;
        }
    }
    return styled;
}

/* The text a line renders to: every span's content, concatenated. */
static void md_test_rendered(const char *line, MdSpan *spans, char *out, size_t cap)
{
    int n = md_parse_inline(line, (int)strlen(line), spans);
    size_t o = 0;
    for (int i = 0; i < n; i++)
        for (int k = spans[i].start; k < spans[i].end && o + 1 < cap; k++)
            out[o++] = line[k];
    out[o] = '\0';
}

/* A line that must come out as its own text with no styled span */
static int md_test_literal(const char *line)
{
    MdSpan spans[MD_MAX_SPANS];
    char text[256];
    int ft;
    if (md_test_styled(line, spans, &ft) != 0) return 0;
    md_test_rendered(line, spans, text, sizeof(text));
    return strcmp(text, line) == 0;
}

/* An underscore between two alphanumerics is not emphasis (CommonMark) */
int test_md_inline_intraword_underscore_literal(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    int ft;
    ASSERT_EQ(md_test_styled("snake_case_name", spans, &ft), 0);
    ASSERT_EQ(md_test_styled("a_b_c", spans, &ft), 0);
    ASSERT_EQ(md_test_styled("foo__bar__baz", spans, &ft), 0);
    ASSERT_EQ(md_test_styled("x_1 and y_2", spans, &ft), 0);
    ASSERT_EQ(md_test_styled("foo__bar__", spans, &ft), 0);
    ASSERT_TRUE(md_test_literal("foo__bar__"));
    TEST_END();
}

/* An unclosed opener stays literal: a "__" run inside a word never closes
 * it, and no marker character is lost. */
int test_md_inline_intraword_run_does_not_close(void) {
    TEST_BEGIN();
    ASSERT_TRUE(md_test_literal("_foo snake__case"));
    ASSERT_TRUE(md_test_literal("__a__b"));
    ASSERT_TRUE(md_test_literal("foo__bar__"));
    ASSERT_TRUE(md_test_literal("x__y"));
    ASSERT_TRUE(md_test_literal("trailing**"));
    ASSERT_TRUE(md_test_literal("a**"));
    TEST_END();
}

/* Underscore emphasis at a word boundary still works */
int test_md_inline_underscore_at_boundary(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    int ft;
    ASSERT_EQ(md_test_styled("_emph_", spans, &ft), 1);
    ASSERT_EQ(ft, MD_SPAN_ITALIC);
    ASSERT_EQ(md_test_styled("__bold__", spans, &ft), 1);
    ASSERT_EQ(ft, MD_SPAN_BOLD);
    ASSERT_EQ(md_test_styled("(_emph_)", spans, &ft), 1);
    ASSERT_EQ(ft, MD_SPAN_ITALIC);
    ASSERT_EQ(md_test_styled("_emph_.", spans, &ft), 1);
    ASSERT_EQ(ft, MD_SPAN_ITALIC);
    ASSERT_EQ(md_test_styled("say _hi_ now", spans, &ft), 1);
    /* An intraword underscore inside an emphasis span does not close it */
    int n = md_parse_inline("_foo_bar_", 9, spans);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(spans[0].type, MD_SPAN_ITALIC);
    ASSERT_EQ(spans[0].start, 1);
    ASSERT_EQ(spans[0].end, 8);
    TEST_END();
}

/* '*' is unchanged: it may emphasise inside a word */
int test_md_inline_intraword_star_unchanged(void) {
    TEST_BEGIN();
    MdSpan spans[MD_MAX_SPANS];
    int ft;
    int n = md_parse_inline("*in*word*", 9, spans);
    ASSERT_EQ(n, 2);
    ASSERT_EQ(spans[0].type, MD_SPAN_ITALIC);
    ASSERT_EQ(spans[0].start, 1);
    ASSERT_EQ(spans[0].end, 3);
    ASSERT_EQ(spans[1].type, MD_SPAN_TEXT);
    ASSERT_EQ(md_test_styled("snake*case*name", spans, &ft), 1);
    ASSERT_EQ(ft, MD_SPAN_ITALIC);
    TEST_END();
}

/* ---- md_is_table_separator: edge cases ---- */

/* Minimal separator */
int test_md_table_sep_minimal(void) {
    TEST_BEGIN();
    ASSERT_TRUE(md_is_table_separator("|---|"));
    TEST_END();
}

/* With alignment colons */
int test_md_table_sep_colons(void) {
    TEST_BEGIN();
    ASSERT_TRUE(md_is_table_separator("|:---|"));
    ASSERT_TRUE(md_is_table_separator("|---:|"));
    ASSERT_TRUE(md_is_table_separator("|:---:|"));
    TEST_END();
}

/* Not a separator (contains text) */
int test_md_table_sep_not_separator(void) {
    TEST_BEGIN();
    ASSERT_FALSE(md_is_table_separator("| text |"));
    ASSERT_FALSE(md_is_table_separator("| 123 |"));
    TEST_END();
}

/* NULL input → not a separator */
int test_md_table_sep_null(void) {
    TEST_BEGIN();
    ASSERT_FALSE(md_is_table_separator(NULL));
    TEST_END();
}

/* ---- md_next_word: word-with-trailing-space tokenization ---- */

int test_md_next_word_basic(void) {
    TEST_BEGIN();
    /* "hello world foo" → "hello ", "world ", "foo" */
    const char *line = "hello world foo";
    int len = (int)strlen(line);
    int start = 0, end = 0;
    int n;

    n = md_next_word(line, len, 0, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 0);
    ASSERT_EQ(end, 6);   /* "hello " — includes trailing space */

    n = md_next_word(line, len, 6, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 6);
    ASSERT_EQ(end, 12);  /* "world " */

    n = md_next_word(line, len, 12, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 12);
    ASSERT_EQ(end, 15);  /* "foo" — no trailing space */

    n = md_next_word(line, len, 15, &start, &end);
    ASSERT_EQ(n, 0);     /* end of string */
    TEST_END();
}

int test_md_next_word_leading_space(void) {
    TEST_BEGIN();
    /* Leading whitespace forms its own token so layout can decide
     * whether to keep or drop it after a wrap. */
    const char *line = "   abc";
    int start = 0, end = 0;
    int n = md_next_word(line, (int)strlen(line), 0, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 0);
    ASSERT_EQ(end, 3);   /* "   " — pure whitespace token */

    n = md_next_word(line, (int)strlen(line), 3, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 3);
    ASSERT_EQ(end, 6);   /* "abc" */
    TEST_END();
}

int test_md_next_word_only_spaces(void) {
    TEST_BEGIN();
    const char *line = "   ";
    int start = 0, end = 0;
    int n = md_next_word(line, (int)strlen(line), 0, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 0);
    ASSERT_EQ(end, 3);
    n = md_next_word(line, (int)strlen(line), 3, &start, &end);
    ASSERT_EQ(n, 0);
    TEST_END();
}

int test_md_next_word_empty(void) {
    TEST_BEGIN();
    int start = 0, end = 0;
    ASSERT_EQ(md_next_word("", 0, 0, &start, &end), 0);
    ASSERT_EQ(md_next_word(NULL, 5, 0, &start, &end), 0);
    ASSERT_EQ(md_next_word("abc", 3, 3, &start, &end), 0);  /* offset == len */
    ASSERT_EQ(md_next_word("abc", 3, 99, &start, &end), 0); /* offset past end */
    TEST_END();
}

int test_md_next_word_long_run(void) {
    TEST_BEGIN();
    /* Very long unbreakable word still returns one token */
    const char *line = "/home/thomas/some/very/long/path";
    int start = 0, end = 0;
    int n = md_next_word(line, (int)strlen(line), 0, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 0);
    ASSERT_EQ(end, (int)strlen(line));
    TEST_END();
}

int test_md_next_word_tab_is_whitespace(void) {
    TEST_BEGIN();
    /* Tabs are whitespace too */
    const char *line = "a\tb";
    int start = 0, end = 0;
    int n = md_next_word(line, (int)strlen(line), 0, &start, &end);
    ASSERT_EQ(n, 1);
    ASSERT_EQ(start, 0);
    ASSERT_EQ(end, 2);   /* "a\t" */
    TEST_END();
}

/* ---- table-line detection: leading whitespace ---- */

int test_md_classify_table_with_leading_spaces(void) {
    TEST_BEGIN();
    /* Two leading spaces before | should still classify as TABLE. */
    MdLineInfo info = md_classify_line("  | A | B |", 0);
    ASSERT_EQ(info.type, MD_LINE_TABLE);
    TEST_END();
}

int test_md_classify_table_with_leading_tab(void) {
    TEST_BEGIN();
    /* Tab before | should still classify as TABLE. */
    MdLineInfo info = md_classify_line("\t| A | B |", 0);
    ASSERT_EQ(info.type, MD_LINE_TABLE);
    TEST_END();
}

int test_md_classify_table_indented_in_code_block(void) {
    TEST_BEGIN();
    /* Inside code block, even an indented |…| stays as CODE. */
    MdLineInfo info = md_classify_line("  | col |", 1);
    ASSERT_EQ(info.type, MD_LINE_CODE);
    TEST_END();
}

int test_md_classify_indented_plain_text(void) {
    TEST_BEGIN();
    /* Leading whitespace without | → paragraph, not table.
     * Guards against future regressors loosening the | check. */
    MdLineInfo info = md_classify_line("  hello world", 0);
    ASSERT_EQ(info.type, MD_LINE_PARAGRAPH);
    TEST_END();
}

int test_md_table_sep_with_leading_spaces(void) {
    TEST_BEGIN();
    ASSERT_TRUE(md_is_table_separator("  |---|"));
    ASSERT_TRUE(md_is_table_separator("\t|:--:|"));
    TEST_END();
}

int test_md_table_sep_leading_spaces_not_separator(void) {
    TEST_BEGIN();
    /* Leading spaces with text after | is still NOT a separator. */
    ASSERT_FALSE(md_is_table_separator("  | text |"));
    TEST_END();
}

/* CommonMark flanking: what is emphasis and what stays as typed. `styled` is
 * the text of the emphasised spans joined by '|', `type` the first one's. */
int test_md_inline_flanking_table(void)
{
    static const struct { const char *line; const char *styled; int type; } k[] = {
        { "the variables are snake_case_name and foo__bar__ and _x_", "x", MD_SPAN_ITALIC },
        { "_x_", "x", MD_SPAN_ITALIC },
        { "*x*", "x", MD_SPAN_ITALIC },
        { "__x__", "x", MD_SPAN_BOLD },
        { "**x**", "x", MD_SPAN_BOLD },
        { "***x***", "x", MD_SPAN_BOLD_ITALIC },
        { "___x___", "x", MD_SPAN_BOLD_ITALIC },
        { "__init__", "init", MD_SPAN_BOLD },
        { "(_x_), then", "x", MD_SPAN_ITALIC },
        { "**Note:** text", "Note:", MD_SPAN_BOLD },
        { "**call f()**now", "call f()", MD_SPAN_BOLD },
        { "a *b c* d", "b c", MD_SPAN_ITALIC },
        { "un*believ*able", "believ", MD_SPAN_ITALIC },
        { "_foo_bar_", "foo_bar", MD_SPAN_ITALIC },
        { "_a _ b_", "a _ b", MD_SPAN_ITALIC },
        { "*a * b*", "a * b", MD_SPAN_ITALIC },
        { "**a ** b**", "a ** b", MD_SPAN_BOLD },
        { "\xE2\x80\x9C_x_\xE2\x80\x9D", "x", MD_SPAN_ITALIC },     /* curly quotes */
        { "foo__bar__", "", -1 },
        { "foo__bar__ and", "", -1 },
        { "a_b and c_d", "", -1 },
        { "snake_case_", "", -1 },
        { "_leading and trailing_x", "", -1 },
        { "_ x_", "", -1 },
        { "_x _", "", -1 },
        { "* x*", "", -1 },
        { "*x *", "", -1 },
        { "** x**", "", -1 },
        { "**x **", "", -1 },
        { "__ x__", "", -1 },
        { "2 * 3 * 4", "", -1 },
        { "ls *.c and *.h", "", -1 },
        { "a _ b _ c", "", -1 },
        { "set foo_ and bar_ now", "", -1 },
        { "the _ and _ keys", "", -1 },
        { "\xD0\xB0_\xD0\xB1_\xD0\xB2", "", -1 },     /* a word in Cyrillic */
        { "\xC3\xA9__x__", "", -1 },
        { "*", "", -1 }, { "**", "", -1 }, { "***", "", -1 }, { "____", "", -1 },
    };
    TEST_BEGIN();
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        const char *line = k[i].line;
        MdSpan spans[MD_MAX_SPANS];
        int n = md_parse_inline(line, (int)strlen(line), spans);
        char got[256] = "";
        int first = -1;
        for (int j = 0; j < n; j++) {
            if (spans[j].type == MD_SPAN_TEXT) continue;
            if (first < 0) first = (int)spans[j].type;
            size_t o = strlen(got);
            snprintf(got + o, sizeof(got) - o, "%s%.*s", o ? "|" : "",
                     spans[j].end - spans[j].start, line + spans[j].start);
        }
        if (strcmp(got, k[i].styled) != 0 || first != k[i].type)
            printf("  flanking case %d [%s]: styled [%s]\n", (int)i, line, got);
        ASSERT_STR_EQ(got, k[i].styled);
        ASSERT_EQ(first, k[i].type);
        if (!k[i].styled[0]) ASSERT_TRUE(md_test_literal(line));
    }
    TEST_END();
}

/* The number an ordered item shows: a list starts at its first item's own
 * number and counts up; blank lines and code blocks do not end it, any other
 * line does. */
static int olist_nums_are(const char *text, const int *want, int n)
{
    MdOlist ol = {0, 0};
    int in_code = 0, k = 0;
    char line[64];
    while (*text) {
        size_t len = strcspn(text, "\n");
        if (len >= sizeof(line)) return 0;
        memcpy(line, text, len);
        line[len] = '\0';
        MdLineInfo info = md_classify_line(line, in_code);
        if (info.type == MD_LINE_CODE_FENCE) in_code = !in_code;
        int num = md_olist_step(&ol, info.type, line);
        if (info.type == MD_LINE_OLIST && (k >= n || num != want[k++])) return 0;
        text += len + (text[len] == '\n');
    }
    return k == n;
}

int test_md_olist_blank_line_keeps_the_count(void) {
    TEST_BEGIN();
    const int want[] = {1, 2, 3};
    ASSERT_TRUE(olist_nums_are("1. a\n2. b\n3. c", want, 3));
    ASSERT_TRUE(olist_nums_are("1. a\n\n2. b\n\n3. c", want, 3));
    ASSERT_TRUE(olist_nums_are("1. a\n\n\n1. b\n\n1. c", want, 3));
    ASSERT_TRUE(olist_nums_are("1. a\n```\n1. x\n```\n1. b\n1. c", want, 3));
    TEST_END();
}

int test_md_olist_starts_at_its_first_number(void) {
    TEST_BEGIN();
    const int three[] = {3, 4};
    ASSERT_TRUE(olist_nums_are("3. a\n4. b", three, 2));
    /* a detail paragraph between numbered steps */
    const int steps[] = {1, 2, 3};
    ASSERT_TRUE(olist_nums_are("1. a\n   more\n\n2. b\n\ntext\n\n3. c", steps, 3));
    const int zero[] = {0, 1};
    ASSERT_TRUE(olist_nums_are("0. a\n0. b", zero, 2));
    TEST_END();
}

int test_md_olist_other_blocks_end_the_list(void) {
    TEST_BEGIN();
    const int ones[] = {1, 1};
    static const char *const between[] = {
        "text", "# Heading", "- bullet", "> quote", "---", "| a | b |"
    };
    for (int i = 0; i < (int)(sizeof(between) / sizeof(between[0])); i++) {
        char t[64];
        snprintf(t, sizeof(t), "1. a\n\n%s\n\n1. b", between[i]);
        ASSERT_TRUE(olist_nums_are(t, ones, 2));
    }
    TEST_END();
}

/* More digits than an int holds stop at nine of them. */
int test_md_olist_huge_number_is_bounded(void) {
    TEST_BEGIN();
    const int big[] = {999999999, 999999999};
    ASSERT_TRUE(olist_nums_are("99999999999999999999. a\n1. b", big, 2));
    TEST_END();
}
