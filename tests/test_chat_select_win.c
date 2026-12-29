/* tests/test_chat_select_win.c -- make wintest: the real GDI renderer and
 * chat list view behind character selection (spec docs/superpowers/specs/
 * 2026-10-18-ai-panel-text-selection-design.md section 7). A hidden list
 * view is filled with a fixture, painted into a memory DC through
 * WM_PRINTCLIENT at two widths and two DPIs, and its recorded runs checked:
 * cum[] monotonic, the centre of every run hit-tests back into it, every
 * item's measured height equals its painted height, and the painted words
 * equal chat_copy_visible() with whitespace set aside. */

#ifdef _WIN32

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test_framework.h"
#include "clipboard.h"
#include "chat_listview.h"
#include "chat_msg.h"
#include "chat_copy.h"
#include "text_runs.h"
#include "ns_draw.h"
#include "ui_theme.h"
#include "ns_reduced_motion.h"
#include "ai_prompt.h"
#include "ai_agentic.h"
#include "chat_rebuild.h"
#include "cmd_run_log.h"
#include "cmd_batch.h"
#include "tool_decision.h"
#include "ai_panel_layout.h"
#include "thinking_mode.h"
#include "resource.h"
#include "ai_panel_layout.h"
#include "ns_scale.h"
#include "theme.h"
#include "ns_type.h"
#include "icons.h"

/* window.c owns these in the app; this harness links without it. */
static ThemeTokens g_win_tokens;
const ThemeTokens *ns_tokens(void) { return &g_win_tokens; }
int ns_reduced_motion(void) { return 1; }

static const char FIX_USER[] =
    "Can you check disk usage?\n"
    "  indented line kept\n"
    "averyveryveryverylongwordthatcannotfitonanylineofthebubbleatall";

static const char FIX_THINK[] =
    "Plan: run df, then du on /var/log, then summarise.";

static const char FIX_AI[] =
    "## Disk **Usage**\n"
    "I checked the mounts first:\n"
    "[EXEC]df -h / && echo done[/EXEC]\n"
    "Here's what I found on **web-01** with `du`:\n"
    "\n"
    "- Root partition: 42% used\n"
    "1. first\n"
    "1. second, a longer item that wraps at the narrow width for sure\n"
    "\n"
    "> quoted *note*\n"
    "| Mount | Used |\n"
    "|---|--:|\n"
    "| / | 42% |\n"
    "\n"
    "```bash\n"
    "cd /var/log && ls -la | sort -rh | head -3\n"
    "```\n"
    "Gr\xC3\xBC\xC3\x9F" "e \xF0\x9F\x98\x80 done.";

static const char FIX_STATUS[] = "Stream cancelled by user.";

static const char FIX_CARD_CMD[] = "zzcardcmdzz --never-copied";

static LPARAM pt(int x, int y);
static ChatListView *lv_of(HWND lvh);

/* The Thinking row's click tells its parent (IDC_CHAT_THINKING_MODE, lParam =
 * the new ThinkPref); the host records the last one. */
static int g_think_cmds = 0;
static LPARAM g_think_cmd_pref = -1;
/* The Read aloud button's press tells its parent (IDC_CHAT_READ_ALOUD, 4017,
 * lParam = the item id). */
static int g_read_cmds = 0;
static LPARAM g_read_cmd_id = -1;

/* A click on a command row's text or tag posts IDC_CMD_DETAIL, lParam = the
 * item id. */
static int g_detail_cmds = 0;
static LPARAM g_detail_cmd_id = -1;

/* A settings card's Apply and Don't apply post IDC_CMD_APPROVE_SEL and
 * IDC_CMD_CANCEL_ALL; the Undo button posts IDC_CMD_SETTINGS_UNDO (lParam =
 * the status item's id). */
static int g_apply_cmds = 0, g_deny_cmds = 0, g_undo_cmds = 0;
static LPARAM g_undo_cmd_id = -1;

static LRESULT CALLBACK host_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND && LOWORD(w) == IDC_CMD_APPROVE_SEL) { g_apply_cmds++; return 0; }
    if (m == WM_COMMAND && LOWORD(w) == IDC_CMD_CANCEL_ALL) { g_deny_cmds++; return 0; }
    if (m == WM_COMMAND && LOWORD(w) == IDC_CMD_SETTINGS_UNDO) {
        g_undo_cmds++;
        g_undo_cmd_id = l;
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(w) == IDC_CMD_DETAIL) {
        g_detail_cmds++;
        g_detail_cmd_id = l;
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(w) == IDC_CHAT_THINKING_MODE) {
        g_think_cmds++;
        g_think_cmd_pref = l;
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(w) == 4017 /* IDC_CHAT_READ_ALOUD */) {
        g_read_cmds++;
        g_read_cmd_id = l;
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

static HFONT make_font(int pt, int dpi, int weight, const char *face)
{
    return CreateFontA(-MulDiv(pt, dpi, 72), 0, 0, 0, weight, 0, 0, 0,
                       DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
}

/* Strip spaces, tabs and line breaks. */
static void squeeze(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    for (; *in && n + 1 < cap; in++)
        if (*in != ' ' && *in != '\t' && *in != '\n' && *in != '\r')
            out[n++] = *in;
    out[n] = '\0';
}

/* The painted words of one part of an item, in paint order. */
static void painted_text(const ChatMsgItem *it, int part, const char *text,
                         char *out, size_t cap)
{
    size_t n = 0;
    out[0] = '\0';
    for (int i = 0; i < it->runs.n; i++) {
        const TextRun *r = &it->runs.v[i];
        if (r->part != part) continue;
        const char *s = r->synthetic[0] ? r->synthetic : text + r->start;
        size_t k = r->synthetic[0] ? strlen(r->synthetic)
                                   : (size_t)(r->end - r->start);
        if (n + k + 1 > cap) k = cap - 1 - n;
        memcpy(out + n, s, k);
        n += k;
        out[n] = '\0';
    }
}

static int check_item(const ChatMsgItem *it, int markdown, int *checked)
{
    int bad = 0;
    if (it->measured_height <= 0 || it->type == CHAT_ITEM_COMMAND) return 0;
    (*checked)++;
    if (it->painted_height != it->measured_height) {
        printf("  item %d: measured %d, painted %d\n", it->id,
               it->measured_height, it->painted_height);
        bad++;
    }
    if (it->runs.n == 0) {
        printf("  item %d recorded no runs\n", it->id);
        return bad + 1;
    }
    for (int i = 0; i < it->runs.n; i++) {
        const TextRun *r = &it->runs.v[i];
        for (int k = 1; k < r->n_cum; k++) {
            if (it->runs.cum[r->first_cum + k] < it->runs.cum[r->first_cum + k - 1] ||
                it->runs.cum_byte[r->first_cum + k] <= it->runs.cum_byte[r->first_cum + k - 1]) {
                printf("  item %d run %d: cum not monotonic\n", it->id, i);
                bad++;
                break;
            }
        }
        if (r->synthetic[0] || r->w <= 0) continue;
        int part = -1;
        int off = text_runs_hit(&it->runs, r->x + r->w / 2, r->y + r->h / 2,
                                &part);
        if (part != r->part || off < r->start || off > r->end) {
            printf("  item %d run %d [%d,%d): centre hit %d part %d\n",
                   it->id, i, r->start, r->end, off, part);
            bad++;
        }
    }
    /* painted words == copied text, whitespace aside */
    static char painted[8192], copied_sq[8192], painted_sq[8192];
    char *copied = NULL;
    int flags = (it->type == CHAT_ITEM_AI_TEXT)
        ? (CHAT_COPY_EXEC | (markdown ? CHAT_COPY_MD : 0)) : 0;
    chat_copy_visible(it->text, (int)it->text_len, 0, (int)it->text_len,
                      flags, &copied);
    painted_text(it, TR_PART_MAIN, it->text, painted, sizeof(painted));
    squeeze(painted, painted_sq, sizeof(painted_sq));
    squeeze(copied ? copied : "", copied_sq, sizeof(copied_sq));
    if (strcmp(painted_sq, copied_sq) != 0) {
        printf("  item %d: painted \"%s\"\n         copied  \"%s\"\n", it->id,
               painted_sq, copied_sq);
        bad++;
    }
    free(copied);
    if (it->type == CHAT_ITEM_AI_TEXT && it->u.ai.thinking_text) {
        painted_text(it, TR_PART_THINKING, it->u.ai.thinking_text, painted,
                     sizeof(painted));
        squeeze(painted, painted_sq, sizeof(painted_sq));
        squeeze(it->u.ai.thinking_text, copied_sq, sizeof(copied_sq));
        if (strcmp(painted_sq, copied_sq) != 0) {
            printf("  item %d Thinking: painted \"%s\"\n", it->id, painted_sq);
            bad++;
        }
    }
    return bad;
}

/* A hidden host window holding a chat list view over `list`, painted
 * once into a memory DC at `width` x CLV_TEST_H and `dpi`. */
#define CLV_TEST_H 3000
typedef struct {
    HWND host, lv;
    HFONT f, m, b, s;
    int height;             /* the host's and the list's client height */
} TestView;

static int view_open_h(TestView *tv, ChatMsgList *list, int width, int height,
                       int dpi, int markdown)
{
    static int registered = 0;
    HINSTANCE inst = GetModuleHandleA(NULL);
    memset(tv, 0, sizeof(*tv));
    if (!registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = host_proc;
        wc.hInstance = inst;
        wc.lpszClassName = "NsSelTestHost";
        RegisterClassA(&wc);
        chat_listview_register(inst);
        ui_theme_resolve(ui_theme_get(0), &g_win_tokens);
        registered = 1;
    }
    tv->height = height;
    tv->host = CreateWindowA("NsSelTestHost", "", WS_POPUP, 0, 0, width,
                             height, NULL, NULL, inst, NULL);
    if (!tv->host) return 0;
    tv->lv = chat_listview_create(tv->host, 0, 0, width, height, list,
                                  ui_theme_get(0));
    if (!tv->lv) return 0;
    if (dpi != 96) {
        RECT r = { 0, 0, width, height };
        SendMessageA(tv->lv, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), (LPARAM)&r);
    }
    tv->f = make_font(10, dpi, FW_NORMAL, "Segoe UI");
    tv->m = make_font(10, dpi, FW_NORMAL, "Consolas");
    tv->b = make_font(10, dpi, FW_BOLD, "Segoe UI");
    tv->s = make_font(9, dpi, FW_NORMAL, "Segoe UI");
    chat_listview_set_fonts(tv->lv, tv->f, tv->m, tv->b, tv->s);
    chat_listview_set_render_markdown(tv->lv, markdown);
    /* The Thinking row's mode comes from the pref (a finished reply under
     * Automatic is collapsed); these tests read the open body. */
    chat_listview_set_thinking_pref(tv->lv, THINK_PREF_OPEN);
    chat_listview_invalidate(tv->lv);
    return 1;
}

static int view_open(TestView *tv, ChatMsgList *list, int width, int dpi,
                     int markdown)
{
    return view_open_h(tv, list, width, CLV_TEST_H, dpi, markdown);
}

/* Paint the list view into a memory DC (no WM_PAINT reaches a hidden
 * window); the paint records every item's runs. */
static void view_paint(TestView *tv, int width)
{
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, width, tv->height);
    HGDIOBJ old = SelectObject(mem, bmp);
    SendMessageA(tv->lv, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
}

static void view_close(TestView *tv)
{
    if (tv->lv) DestroyWindow(tv->lv);
    if (tv->host) DestroyWindow(tv->host);
    if (tv->f) DeleteObject(tv->f);
    if (tv->m) DeleteObject(tv->m);
    if (tv->b) DeleteObject(tv->b);
    if (tv->s) DeleteObject(tv->s);
}

static void fill_fixture(ChatMsgList *list)
{
    chat_msg_list_init(list);
    chat_msg_append(list, CHAT_ITEM_USER, FIX_USER);
    ChatMsgItem *ai = chat_msg_append(list, CHAT_ITEM_AI_TEXT, FIX_AI);
    chat_msg_set_thinking(ai, FIX_THINK);
    ai->u.ai.thinking_complete = 1;
    /* A command card between two text items: it records no runs. */
    ChatMsgItem *card = chat_msg_append(list, CHAT_ITEM_COMMAND, "");
    chat_msg_set_command(card, FIX_CARD_CMD, CMD_READ, 0);
    chat_msg_set_batch(card, 1);
    chat_msg_append(list, CHAT_ITEM_STATUS, FIX_STATUS);
}

/* One configuration: list width, DPI, markdown on or off. "Off" is a real
 * toggle: laid out and painted with markdown on first, then switched off,
 * which must remeasure every item (a stale height is the bug this catches). */
static int run_config(int width, int dpi, int markdown)
{
    ChatMsgList list;
    fill_fixture(&list);
    TestView tv;
    int bad = 0;
    if (!view_open(&tv, &list, width, dpi, 1)) {
        printf("  could not create the windows (error %lu)\n",
               (unsigned long)GetLastError());
        bad = 1;
    } else {
        view_paint(&tv, width);
        ChatMsgItem *user = list.head, *ai = user->next;
        ChatMsgItem *card = ai->next, *status = card->next;
        int h_on = ai->measured_height;
        if (!markdown) {
            chat_listview_set_render_markdown(tv.lv, 0);
            view_paint(&tv, width);
            if (ai->measured_height == h_on) {
                printf("  AI height still %d after markdown off\n", h_on);
                bad++;
            }
        }
        if (user->measured_height <= 0 || ai->measured_height <= 0 ||
            status->measured_height <= 0) {
            printf("  nothing was laid out (heights %d %d %d)\n",
                   user->measured_height, ai->measured_height,
                   status->measured_height);
            bad++;
        }
        if (card->runs.n != 0) {
            printf("  the command card recorded %d runs\n", card->runs.n);
            bad++;
        }
        int checked = 0;
        for (ChatMsgItem *it = list.head; it; it = it->next)
            bad += check_item(it, markdown, &checked);
        if (checked != 3) {
            printf("  checked %d text items, want 3\n", checked);
            bad++;
        }
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    if (bad) printf("  (width %d, dpi %d, markdown %d)\n", width, dpi, markdown);
    return bad;
}

int test_chat_select_win_runs_match_paint(void)
{
    TEST_BEGIN();
    static const int widths[2] = { 420, 760 };
    static const int dpis[2] = { 96, 144 };
    for (int w = 0; w < 2; w++)
        for (int d = 0; d < 2; d++) {
            int bad = run_config(widths[w], dpis[d], 1);
            ASSERT_EQ(bad, 0);
        }
    int plain_bad = run_config(420, 96, 0);
    ASSERT_EQ(plain_bad, 0);
    TEST_END();
}

/* Paint `tv` into a 32-bit DIB and copy its pixels to a fresh buffer
 * (width x tv->height DWORDs, caller frees); NULL on failure. */
static DWORD *view_pixels(TestView *tv, int width)
{
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -tv->height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    DWORD *copy = NULL;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        SendMessageA(tv->lv, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT);
        GdiFlush();
        size_t n = (size_t)width * (size_t)tv->height;
        copy = (DWORD *)malloc(n * sizeof(DWORD));
        if (copy) memcpy(copy, bits, n * sizeof(DWORD));
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return copy;
}

/* A theme colour (0xRRGGBB) as a COLORREF. */
static COLORREF theme_cr_of(unsigned int rgb)
{
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

/* Pixels that differ between two paints, over the rows [y0, y1). */
static long diff_rows(const DWORD *a, const DWORD *b, int width, int y0, int y1)
{
    long n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = 0; x < width; x++)
            if (a[(size_t)y * (size_t)width + (size_t)x] !=
                b[(size_t)y * (size_t)width + (size_t)x])
                n++;
    return n;
}

/* The pref picks the row's height: collapsed < compact (four lines) < extended (25) < open
 * for a long reasoning text, and the item records the mode it was laid out in. */
int test_chat_select_win_thinking_pref_modes(void)
{
    TEST_BEGIN();
    static const int prefs[4] = { THINK_PREF_COLLAPSED, THINK_PREF_COMPACT,
                                  THINK_PREF_EXTENDED, THINK_PREF_OPEN };
    static const int modes[4] = { THINK_MODE_COLLAPSED, THINK_MODE_COMPACT,
                                  THINK_MODE_EXTENDED, THINK_MODE_OPEN };
    int h[4] = { 0, 0, 0, 0 };
    for (int k = 0; k < 4; k++) {
        ChatMsgList list;
        fill_fixture(&list);
        ChatMsgItem *ai = list.head->next;
        char *longtext = (char *)malloc(4000);
        ASSERT_NOT_NULL(longtext);
        longtext[0] = '\0';
        for (int i = 0; i < 60; i++) {
            char line[40];
            snprintf(line, sizeof(line), "reasoning line %d\n", i);
            strcat(longtext, line);
        }
        chat_msg_set_thinking(ai, longtext);
        free(longtext);
        TestView tv;
        ASSERT_TRUE(view_open(&tv, &list, 420, 96, 1));
        chat_listview_set_thinking_pref(tv.lv, prefs[k]);
        view_paint(&tv, 420);
        h[k] = ai->measured_height;
        ASSERT_EQ(ai->u.ai.thinking_mode, modes[k]);
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    ASSERT_TRUE(h[0] < h[1]);
    ASSERT_TRUE(h[1] < h[2]);
    ASSERT_TRUE(h[2] < h[3]);   /* 25 lines < the 50-line cap on 60 lines */
    TEST_END();
}

/* ---- Thinking row: compact box, Automatic, click ---------------------- */

/* `n` lines "reasoning line K", then `trail` newlines. */
static void set_think_lines(ChatMsgItem *ai, int n, int trail)
{
    char *buf = (char *)malloc((size_t)n * 40 + (size_t)trail + 1);
    if (!buf) return;
    buf[0] = '\0';
    for (int i = 0; i < n; i++) {
        char line[40];
        snprintf(line, sizeof(line), "reasoning line %d%s", i,
                 i + 1 < n ? "\n" : "");
        strcat(buf, line);
    }
    for (int i = 0; i < trail; i++) strcat(buf, "\n");
    chat_msg_set_thinking(ai, buf);
    free(buf);
}

/* One AI reply with `n` reasoning lines (+ `trail` blank lines) under
 * `pref`, laid out and painted; returns the item and leaves the view open. */
static ChatMsgItem *think_view(TestView *tv, ChatMsgList *list, int n,
                               int trail, int pref, int complete)
{
    chat_msg_list_init(list);
    ChatMsgItem *ai = chat_msg_append(list, CHAT_ITEM_AI_TEXT, "answer");
    set_think_lines(ai, n, trail);
    ai->u.ai.thinking_complete = complete;
    if (!view_open(tv, list, 420, 96, 1)) return NULL;
    chat_listview_set_thinking_pref(tv->lv, pref);
    view_paint(tv, 420);
    return ai;
}

int test_chat_select_win_thinking_compact_box(void)
{
    TEST_BEGIN();
    int h60 = 0, h8 = 0, h4 = 0, h2 = 0, h1 = 0, h8trail = 0;
    int lh = 0, full60 = 0, scroll60 = 0, scroll8 = 0, scroll8trail = 0;
    int full8 = 0, full8trail = 0;
    static const int ns[6] = { 60, 8, 4, 2, 1, 8 };
    static const int trails[6] = { 0, 0, 0, 0, 0, 6 };
    for (int k = 0; k < 6; k++) {
        ChatMsgList list;
        TestView tv;
        ChatMsgItem *ai = think_view(&tv, &list, ns[k], trails[k],
                                     THINK_PREF_COMPACT, 1);
        ASSERT_NOT_NULL(ai);
        if (!ai) return 1;
        ASSERT_EQ(ai->u.ai.thinking_mode, THINK_MODE_COMPACT);
        const int hh = ai->measured_height;
        lh = ai->u.ai.think_cache_line_h;
        switch (k) {
        case 0: h60 = hh; full60 = ai->u.ai.think_cache_full_h;
                scroll60 = ai->u.ai.thinking_scroll_y; break;
        case 1: h8 = hh; full8 = ai->u.ai.think_cache_full_h;
                scroll8 = ai->u.ai.thinking_scroll_y; break;
        case 2: h4 = hh; break;
        case 3: h2 = hh; break;
        case 4: h1 = hh; break;
        default: h8trail = hh; full8trail = ai->u.ai.think_cache_full_h;
                 scroll8trail = ai->u.ai.thinking_scroll_y; break;
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    ASSERT_TRUE(lh > 0);
    /* the body is exactly four lines for a long text... */
    ASSERT_EQ(h60, h8);
    ASSERT_EQ(h60, h4);
    /* ...and its own height below that */
    ASSERT_EQ(h4 - h2, 2 * lh);
    ASSERT_EQ(h2 - h1, lh);
    /* the last lines are in view: offset = full - visible */
    ASSERT_EQ(full60, 60 * lh);
    ASSERT_EQ(scroll60, full60 - 4 * lh);
    ASSERT_EQ(scroll8, full8 - 4 * lh);
    /* trailing blank lines do not count: same box, same offset */
    ASSERT_EQ(h8trail, h8);
    ASSERT_EQ(full8trail, full8);
    ASSERT_EQ(scroll8trail, scroll8);
    TEST_END();
}

/* A drag whose pointer is below a long Thinking box scrolls the box by a
 * whole number of lines, within the box's limits. */
int test_chat_select_win_thinking_drag_scrolls(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *ai = think_view(&tv, &list, 60, 0, THINK_PREF_EXTENDED, 1);
    ASSERT_NOT_NULL(ai);
    if (!ai) return 1;
    const int lh = ai->u.ai.think_cache_line_h;
    const int max_scroll = ai->u.ai.thinking_scroll_y;   /* stuck at the end */
    ASSERT_TRUE(lh > 0);
    ASSERT_TRUE(max_scroll > 4 * lh);
    /* released and back at the top, then painted again */
    ai->u.ai.thinking_scroll_y = 0;
    ai->u.ai.thinking_autoscroll = 0;
    chat_listview_invalidate(tv.lv);
    view_paint(&tv, 420);
    const TextRun *first = NULL, *last = NULL;
    for (int i = 0; i < ai->runs.n; i++) {
        const TextRun *r = &ai->runs.v[i];
        if (r->part != TR_PART_THINKING) continue;
        if (!first) first = r;
        last = r;
    }
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(last);
    if (first && last) {
        /* values copied: a repaint may move the run storage */
        const int fx = first->x + 1, fy = first->y + first->h / 2;
        const int below = last->y + last->h + 5 * lh;
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(fx, fy));
        SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(fx, below));
        const int s1 = ai->u.ai.thinking_scroll_y;
        ASSERT_TRUE(s1 > 0);
        ASSERT_EQ(s1 % lh, 0);                       /* whole lines */
        ASSERT_EQ(ai->u.ai.thinking_autoscroll, 0);  /* not at the end yet */
        /* a drag point 5 lines below the last row steps 6 lines: the same offset as
         * before the geometry moved into one helper (measured, not derived) */
        ASSERT_EQ(s1, 6 * lh);
        ASSERT_TRUE(s1 <= max_scroll);
        SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(fx, below));
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* The open box's scroll bar thumb drags the text; its track pages; neither
 * starts a selection. */
int test_chat_select_win_thinking_thumb_drags(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    chat_msg_list_init(&list);
    ChatMsgItem *ai = chat_msg_append(&list, CHAT_ITEM_AI_TEXT, "answer");
    set_think_lines(ai, 200, 0);
    ai->u.ai.thinking_complete = 1;
    ASSERT_TRUE(view_open_h(&tv, &list, 420, 600, 96, 1));
    view_paint(&tv, 420);
    chat_listview_scroll_to_top(tv.lv);
    view_paint(&tv, 420);
    int fx = -1, fy = -1;
    for (int i = 0; i < ai->runs.n; i++) {
        const TextRun *r = &ai->runs.v[i];
        if (r->part != TR_PART_THINKING) continue;
        fx = r->x;
        fy = r->y + r->h / 2;
        break;
    }
    ASSERT_TRUE(fy >= 0);
    ASSERT_TRUE(fx >= 0);
    ai->u.ai.thinking_scroll_y = 0;
    ai->u.ai.thinking_autoscroll = 0;
    view_paint(&tv, 420);
    /* the thumb is at the box's right edge: find it from the list's edge in */
    ChatListView *lv = lv_of(tv.lv);
    int bar_x = -1;
    for (int x = 419; x > fx && bar_x < 0; x--) {
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x, fy));
        if (lv->think_drag_id) bar_x = x;
        else SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(x, fy));
    }
    ASSERT_TRUE(bar_x > 0);
    ASSERT_EQ(lv->sel_active, 0);
    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(bar_x - 80, fy + 60));
    const int s1 = ai->u.ai.thinking_scroll_y;
    ASSERT_TRUE(s1 > 0);
    ASSERT_EQ(lv->sel_active, 0);
    ASSERT_EQ(lv->sel_valid, 0);
    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(bar_x, fy - 500));
    ASSERT_EQ(ai->u.ai.thinking_scroll_y, 0);
    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(bar_x, 5000));
    ASSERT_TRUE(ai->u.ai.thinking_scroll_y > s1);
    ASSERT_EQ(ai->u.ai.thinking_autoscroll, 1);   /* dragged to the end */
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(bar_x, 5000));
    ASSERT_EQ(lv->think_drag_id, 0);
    /* back to the top; a press on the track below the thumb pages down */
    ai->u.ai.thinking_scroll_y = 0;
    view_paint(&tv, 420);
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(bar_x, fy + 150));
    ASSERT_TRUE(ai->u.ai.thinking_scroll_y > 0);
    ASSERT_EQ(lv->think_drag_id, 0);
    ASSERT_EQ(lv->sel_active, 0);
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(bar_x, fy + 150));
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_chat_select_win_thinking_extended_box(void)
{
    TEST_BEGIN();
    int h60 = 0, h30 = 0, h25 = 0, h3 = 0, h2 = 0, h30trail = 0;
    int lh = 0, full60 = 0, scroll60 = 0, scroll30 = 0, scroll30trail = 0;
    int full30 = 0, full30trail = 0;
    static const int ns[6] = { 60, 30, 25, 3, 2, 30 };
    static const int trails[6] = { 0, 0, 0, 0, 0, 6 };
    for (int k = 0; k < 6; k++) {
        ChatMsgList list;
        TestView tv;
        ChatMsgItem *ai = think_view(&tv, &list, ns[k], trails[k],
                                     THINK_PREF_EXTENDED, 1);
        ASSERT_NOT_NULL(ai);
        if (!ai) return 1;
        ASSERT_EQ(ai->u.ai.thinking_mode, THINK_MODE_EXTENDED);
        const int hh = ai->measured_height;
        lh = ai->u.ai.think_cache_line_h;
        switch (k) {
        case 0: h60 = hh; full60 = ai->u.ai.think_cache_full_h;
                scroll60 = ai->u.ai.thinking_scroll_y; break;
        case 1: h30 = hh; full30 = ai->u.ai.think_cache_full_h;
                scroll30 = ai->u.ai.thinking_scroll_y; break;
        case 2: h25 = hh; break;
        case 3: h3 = hh; break;
        case 4: h2 = hh; break;
        default: h30trail = hh; full30trail = ai->u.ai.think_cache_full_h;
                 scroll30trail = ai->u.ai.thinking_scroll_y; break;
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    ASSERT_TRUE(lh > 0);
    /* the body is exactly 25 lines for a long text... */
    ASSERT_EQ(h60, h30);
    ASSERT_EQ(h60, h25);
    /* ...and its own height below that */
    ASSERT_EQ(h25 - h3, 22 * lh);
    ASSERT_EQ(h3 - h2, lh);
    /* the last lines are in view: offset = full - visible */
    ASSERT_EQ(full60, 60 * lh);
    ASSERT_EQ(scroll60, full60 - 25 * lh);
    ASSERT_EQ(scroll30, full30 - 25 * lh);
    /* trailing blank lines do not count: same box, same offset */
    ASSERT_EQ(h30trail, h30);
    ASSERT_EQ(full30trail, full30);
    ASSERT_EQ(scroll30trail, scroll30);
    TEST_END();
}

/* Automatic: extended while the reply streams, collapsed once it finished. */
int test_chat_select_win_thinking_auto_follows_complete(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *ai = think_view(&tv, &list, 12, 0, THINK_PREF_AUTO, 0);
    ASSERT_NOT_NULL(ai);
    if (!ai) return 1;
    ASSERT_EQ(ai->u.ai.thinking_mode, THINK_MODE_EXTENDED);
    const int h_stream = ai->measured_height;
    ai->u.ai.thinking_complete = 1;
    ai->dirty = 1;
    chat_listview_invalidate(tv.lv);
    view_paint(&tv, 420);
    ASSERT_EQ(ai->u.ai.thinking_mode, THINK_MODE_COLLAPSED);
    ASSERT_TRUE(ai->measured_height < h_stream);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

static void pump_messages(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

static int item_top_of(const ChatListView *lv, const ChatMsgItem *target)
{
    int y = lv->msg_gap;
    for (const ChatMsgItem *it = lv->msg_list->head; it; it = it->next) {
        if (it->measured_height <= 0) continue;
        if (it == target) return y;
        y += it->measured_height + lv->msg_gap;
    }
    return -1;
}

/* A Thinking row above the reader changing mode in a layout (Automatic: the
 * reply completes, extended -> collapsed) must not move what is read: the
 * first visible row keeps its screen position.  Stuck to the bottom, the view
 * follows the bottom as before. */
int test_chat_select_win_thinking_mode_change_holds_reader_place(void)
{
    TEST_BEGIN();
    for (int stuck = 0; stuck < 2; stuck++) {
        ChatMsgList list;
        chat_msg_list_init(&list);
        ChatMsgItem *its[6];
        for (int i = 0; i < 6; i++) {
            its[i] = chat_msg_append(&list, CHAT_ITEM_AI_TEXT,
                "answer\nline 2\nline 3\nline 4\nline 5\nline 6\nline 7\nline 8\n"
                "line 9\nline 10\nline 11\nline 12");
            set_think_lines(its[i], 40, 0);
            its[i]->u.ai.thinking_complete = i >= 2;   /* 0 and 1 stream */
        }
        TestView tv;
        ASSERT_TRUE(view_open_h(&tv, &list, 420, 200, 96, 1));
        chat_listview_set_thinking_pref(tv.lv, THINK_PREF_AUTO);
        view_paint(&tv, 420);
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_NOT_NULL(lv);
        if (!lv) return 1;
        ASSERT_EQ(its[0]->u.ai.thinking_mode, THINK_MODE_EXTENDED);
        const int h0 = its[0]->measured_height;

        lv->stick_to_bottom = stuck;
        lv->scroll_y = stuck ? lv->total_height - lv->viewport_height
                             : item_top_of(lv, its[2]) + 5;
        ASSERT_TRUE(lv->scroll_y > 0);
        const int screen_before = item_top_of(lv, its[2]) - lv->scroll_y;

        its[0]->u.ai.thinking_complete = 1;
        its[1]->u.ai.thinking_complete = 1;
        its[0]->dirty = 1;
        its[1]->dirty = 1;
        chat_listview_invalidate(tv.lv);
        view_paint(&tv, 420);

        ASSERT_EQ(its[0]->u.ai.thinking_mode, THINK_MODE_COLLAPSED);
        ASSERT_TRUE(its[0]->measured_height < h0);
        if (stuck) {
            ASSERT_EQ(lv->scroll_y, lv->total_height - lv->viewport_height);
        } else {
            ASSERT_EQ(item_top_of(lv, its[2]) - lv->scroll_y, screen_before);
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    TEST_END();
}

/* ---- Thinking row: the wheel ------------------------------------------ */

/* A list of `rows` Thinking replies (each `n` reasoning lines, `complete`)
 * above six long plain replies, in a 420 x 700 view under `pref`, laid out
 * and painted, then released from the bottom and scrolled to 30 px so the
 * thread has room to move both ways.  Items are returned in its[]. */
static int wheel_view(TestView *tv, ChatMsgList *list, ChatMsgItem **its,
                      int rows, int n, int complete, int pref)
{
    chat_msg_list_init(list);
    for (int i = 0; i < rows; i++) {
        its[i] = chat_msg_append(list, CHAT_ITEM_AI_TEXT, "answer");
        set_think_lines(its[i], n, 0);
        its[i]->u.ai.thinking_complete = complete;
    }
    for (int i = 0; i < 6; i++)
        chat_msg_append(list, CHAT_ITEM_AI_TEXT,
            "filler\nline 2\nline 3\nline 4\nline 5\nline 6\nline 7\nline 8\n"
            "line 9\nline 10\nline 11\nline 12");
    if (!view_open_h(tv, list, 420, 700, 96, 1)) return 0;
    chat_listview_set_thinking_pref(tv->lv, pref);
    view_paint(tv, 420);
    ChatListView *lv = lv_of(tv->lv);
    if (!lv) return 0;
    lv->stick_to_bottom = 0;
    lv->scroll_y = 30;
    return 1;
}

/* A client point inside the middle of a Thinking row's body box, from the
 * same geometry build_thinking_layout() uses at 96 DPI (the item must have
 * been painted so its wrap is cached).  Returns 0 when there is no body. */
static int think_body_point(ChatListView *lv, ChatMsgItem *it, int width,
                            int *x, int *y)
{
    const int side = 8;                       /* BASE_SIDE_PAD */
    const int top = item_top_of(lv, it) - lv->scroll_y;
    const int lh = it->u.ai.think_cache_line_h;
    if (top < -100000 || lh <= 0) return 0;
    NsRect avail = { side + lv->ai_indent, top + 20 + 4,
                     (width - 2 * side) - (side + lv->ai_indent), 0 };
    const int cap = think_mode_body_cap((ThinkMode)it->u.ai.thinking_mode, lh,
                                        ai_thinking_max_body_h(lh));
    ThinkingLayout tl;
    thinking_layout(avail, 1, it->u.ai.think_cache_full_h, cap, 96, &tl);
    if (tl.body.h <= 0) return 0;
    *x = tl.body.x + tl.body.w / 2;
    *y = tl.body.y + tl.body.h / 2;
    return 1;
}

/* One wheel message: positive delta = wheel up.  The list view's client
 * origin is the screen origin here (hidden popup host at 0,0). */
static void send_wheel(HWND lvh, int x, int y, int delta)
{
    SendMessageA(lvh, WM_MOUSEWHEEL, MAKEWPARAM(0, (WORD)(short)delta),
                 MAKELPARAM(x, y));
}

/* Content that fits the box: the thread takes the wheel, the box stays. */
int test_chat_select_win_thinking_wheel_fits_goes_to_thread(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *its[2];
    ASSERT_TRUE(wheel_view(&tv, &list, its, 1, 2, 0, THINK_PREF_COMPACT));
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_NOT_NULL(lv);
    if (!lv) return 1;
    its[0]->u.ai.thinking_complete = 0;   /* streaming, but nothing to scroll */
    int x = 0, y = 0;
    ASSERT_TRUE(think_body_point(lv, its[0], 420, &x, &y));
    const int box_before = its[0]->u.ai.thinking_scroll_y;
    const int before = lv->scroll_y;
    send_wheel(tv.lv, x, y, -120);
    ASSERT_EQ(lv->scroll_y, before + 40);
    ASSERT_EQ(its[0]->u.ai.thinking_scroll_y, box_before);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* A streaming compact box that overflows takes the wheel (the thread stays
 * put) until the thread has just been scrolled; a finished one never does. */
int test_chat_select_win_thinking_wheel_streaming_box_takes_it(void)
{
    TEST_BEGIN();
    for (int complete = 0; complete < 2; complete++) {
        ChatMsgList list;
        TestView tv;
        ChatMsgItem *its[2];
        ASSERT_TRUE(wheel_view(&tv, &list, its, 1, 40, complete,
                               THINK_PREF_COMPACT));
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_NOT_NULL(lv);
        if (!lv) return 1;
        int x = 0, y = 0;
        ASSERT_TRUE(think_body_point(lv, its[0], 420, &x, &y));
        const int box_before = its[0]->u.ai.thinking_scroll_y;
        const int before = lv->scroll_y;
        ASSERT_TRUE(box_before > 0);   /* following the tail of 40 lines */
        send_wheel(tv.lv, x, y, 120);   /* up */
        if (!complete) {
            ASSERT_TRUE(its[0]->u.ai.thinking_scroll_y < box_before);
            ASSERT_EQ(its[0]->u.ai.thinking_autoscroll, 0);
            ASSERT_EQ(lv->scroll_y, before);
            /* the thread scrolled by the wheel (over a filler row, below
             * the box) latches: the box gives the wheel back at once... */
            const int box_now = its[0]->u.ai.thinking_scroll_y;
            send_wheel(tv.lv, 200, 650, -120);
            ASSERT_EQ(lv->scroll_y, before + 40);
            ASSERT_TRUE(think_body_point(lv, its[0], 420, &x, &y));
            send_wheel(tv.lv, x, y, 120);
            ASSERT_EQ(its[0]->u.ai.thinking_scroll_y, box_now);
            ASSERT_EQ(lv->scroll_y, before);
            /* ...and takes it again after 300 ms without thread wheel input */
            Sleep(400);
            ASSERT_TRUE(think_body_point(lv, its[0], 420, &x, &y));
            send_wheel(tv.lv, x, y, 120);
            ASSERT_TRUE(its[0]->u.ai.thinking_scroll_y < box_now);
            ASSERT_EQ(lv->scroll_y, before);
        } else {
            ASSERT_EQ(its[0]->u.ai.thinking_scroll_y, box_before);
            ASSERT_EQ(lv->scroll_y, before > 40 ? before - 40 : 0);
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    TEST_END();
}

/* Extended to open keeps the reader's offset; collapsed then reopened
 * follows the tail again. */
int test_chat_select_win_thinking_wheel_mode_change_place(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *its[2];
    ASSERT_TRUE(wheel_view(&tv, &list, its, 1, 100, 0, THINK_PREF_EXTENDED));
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_NOT_NULL(lv);
    if (!lv) return 1;
    ChatMsgItem *it = its[0];
    int x = 0, y = 0;
    ASSERT_TRUE(think_body_point(lv, it, 420, &x, &y));
    const int lh = it->u.ai.think_cache_line_h;
    const int max_ext = it->u.ai.think_cache_full_h - 25 * lh;
    ASSERT_TRUE(max_ext > 15 * lh);
    /* scroll up to about 10 lines from the top: wheel up by (max - 10 lines) */
    const int want = 10 * lh;
    send_wheel(tv.lv, x, y, ((max_ext - want) * 120) / 40);
    const int y0 = it->u.ai.thinking_scroll_y;
    ASSERT_TRUE(y0 > 0 && y0 < max_ext);
    ASSERT_EQ(it->u.ai.thinking_autoscroll, 0);
    chat_listview_set_thinking_pref(tv.lv, THINK_PREF_OPEN);
    view_paint(&tv, 420);
    ASSERT_EQ(it->u.ai.thinking_mode, THINK_MODE_OPEN);
    ASSERT_EQ(it->u.ai.thinking_scroll_y, y0);       /* place kept */
    ASSERT_EQ(it->u.ai.thinking_autoscroll, 0);
    /* collapse forgets the place; reopened, the box follows the tail */
    chat_listview_set_thinking_pref(tv.lv, THINK_PREF_COLLAPSED);
    view_paint(&tv, 420);
    ASSERT_EQ(it->u.ai.thinking_scroll_y, 0);
    chat_listview_set_thinking_pref(tv.lv, THINK_PREF_COMPACT);
    view_paint(&tv, 420);
    ASSERT_EQ(it->u.ai.thinking_autoscroll, 1);
    ASSERT_EQ(it->u.ai.thinking_scroll_y,
              it->u.ai.think_cache_full_h - 4 * it->u.ai.think_cache_line_h);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Two Thinking rows keep separate follow state: the wheel over one releases
 * only that one. */
int test_chat_select_win_thinking_wheel_rows_keep_own_state(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *its[2];
    ASSERT_TRUE(wheel_view(&tv, &list, its, 2, 40, 0, THINK_PREF_COMPACT));
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_NOT_NULL(lv);
    if (!lv) return 1;
    int x = 0, y = 0;
    ASSERT_TRUE(think_body_point(lv, its[1], 420, &x, &y));
    const int a_before = its[0]->u.ai.thinking_scroll_y;
    const int b_before = its[1]->u.ai.thinking_scroll_y;
    send_wheel(tv.lv, x, y, 120);   /* up over the second row's box */
    ASSERT_EQ(its[1]->u.ai.thinking_autoscroll, 0);
    ASSERT_TRUE(its[1]->u.ai.thinking_scroll_y < b_before);
    ASSERT_EQ(its[0]->u.ai.thinking_autoscroll, 1);
    ASSERT_EQ(its[0]->u.ai.thinking_scroll_y, a_before);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* A click on the row cycles the pref, tells the parent, and (scrolled to
 * the middle) leaves the clicked row at the same screen y although every
 * Thinking row changed height. */
int test_chat_select_win_thinking_click_cycles_and_anchors(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    ChatMsgItem *its[6];
    for (int i = 0; i < 6; i++) {
        its[i] = chat_msg_append(&list, CHAT_ITEM_AI_TEXT, "answer text");
        set_think_lines(its[i], 40, 0);   /* the four modes differ in height */
        its[i]->u.ai.thinking_complete = 1;
    }
    TestView tv;
    ASSERT_TRUE(view_open_h(&tv, &list, 420, 400, 96, 1));
    chat_listview_set_thinking_pref(tv.lv, THINK_PREF_COMPACT);
    view_paint(&tv, 420);
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_NOT_NULL(lv);
    if (!lv) return 1;
    ChatMsgItem *target = its[3];

    /* scrolled to the middle with the target's top 60 px down the view */
    lv->stick_to_bottom = 0;
    lv->scroll_y = item_top_of(lv, target) - 60;
    ASSERT_TRUE(lv->scroll_y > 0);
    ASSERT_TRUE(lv->scroll_y < lv->total_height - lv->viewport_height);
    const int screen_before = item_top_of(lv, target) - lv->scroll_y;
    const int h_before = target->measured_height;

    g_think_cmds = 0;
    g_think_cmd_pref = -1;
    const int row_y = screen_before + 20 + 4 + 6;   /* inside the row */
    const int row_x = 8 + lv->ai_indent + 24;
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(row_x, row_y));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(row_x, row_y));
    pump_messages();

    /* compact -> extended, the sticky pref, and the parent was told */
    ASSERT_EQ(lv->thinking_pref, THINK_PREF_EXTENDED);
    ASSERT_EQ(target->u.ai.thinking_mode, THINK_MODE_EXTENDED);
    ASSERT_EQ(g_think_cmds, 1);
    ASSERT_EQ((int)g_think_cmd_pref, THINK_PREF_EXTENDED);
    ASSERT_TRUE(target->measured_height > h_before);
    const int h_ext = target->measured_height;
    /* the clicked row did not move on screen */
    ASSERT_EQ(item_top_of(lv, target) - lv->scroll_y, screen_before);

    /* next click: extended -> open, still anchored */
    const int screen2 = item_top_of(lv, target) - lv->scroll_y;
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON,
                 pt(row_x, screen2 + 20 + 4 + 6));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(row_x, screen2 + 20 + 4 + 6));
    pump_messages();
    ASSERT_EQ(lv->thinking_pref, THINK_PREF_OPEN);
    ASSERT_EQ(target->u.ai.thinking_mode, THINK_MODE_OPEN);
    ASSERT_EQ(g_think_cmds, 2);
    ASSERT_EQ((int)g_think_cmd_pref, THINK_PREF_OPEN);
    ASSERT_TRUE(target->measured_height > h_ext);   /* 40 lines > 25 */
    ASSERT_EQ(item_top_of(lv, target) - lv->scroll_y, screen2);

    /* next click: open -> collapsed, still anchored */
    const int screen3 = item_top_of(lv, target) - lv->scroll_y;
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON,
                 pt(row_x, screen3 + 20 + 4 + 6));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(row_x, screen3 + 20 + 4 + 6));
    pump_messages();
    ASSERT_EQ(lv->thinking_pref, THINK_PREF_COLLAPSED);
    ASSERT_EQ(g_think_cmds, 3);
    /* held, unless the shorter list cannot scroll that far (clamped to its
     * end: the row then sits lower than it was) */
    ASSERT_TRUE(item_top_of(lv, target) - lv->scroll_y == screen3 ||
                lv->scroll_y == lv->total_height - lv->viewport_height ||
                lv->scroll_y == 0);

    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* The run of `it` (main part) whose text starts with `word`; *wx gets the
 * pixel width of the word itself (trailing blanks excluded). */
static const TextRun *find_word(const ChatMsgItem *it, const char *word,
                                int *wx)
{
    int n = (int)strlen(word);
    for (int i = 0; i < it->runs.n; i++) {
        const TextRun *r = &it->runs.v[i];
        if (r->part != TR_PART_MAIN || r->synthetic[0] || r->end - r->start < n)
            continue;
        if (memcmp(it->text + r->start, word, (size_t)n) != 0) continue;
        *wx = r->w;
        for (int k = 0; k < r->n_cum; k++)
            if (it->runs.cum_byte[r->first_cum + k] == n)
                *wx = it->runs.cum[r->first_cum + k];
        return r;
    }
    return NULL;
}

/* The selection's visible text, as Ctrl+C would copy it. */
static int sel_is(HWND lvh, const ChatMsgList *list, const char *want)
{
    ChatListView *lv = (ChatListView *)GetWindowLongPtrA(lvh, GWLP_USERDATA);
    char *out = NULL;
    if (lv && lv->sel_valid)
        chat_copy_selection(list, lv->sel_anchor, lv->sel_focus,
                            lv->render_markdown, &out);
    int ok = out && strcmp(out, want) == 0;
    if (!ok) printf("  selection \"%s\", want \"%s\"\n", out ? out : "(none)", want);
    free(out);
    return ok;
}

static LPARAM pt(int x, int y) { return MAKELPARAM(x, y); }

/* The mouse paths of section 5 through the real window procedure: a drag
 * across two words, a click that clears, a double-click on a word and on a
 * code token, a triple-click on a list line, Ctrl+A and Escape. */
int test_chat_select_win_mouse_and_keys(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    fill_fixture(&list);
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 1);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        const ChatMsgItem *ai = list.head->next;
        int w1 = 0, w2 = 0, w3 = 0, w4 = 0;
        const TextRun *a = find_word(ai, "mounts", &w1);
        const TextRun *b = find_word(ai, "first:", &w2);
        const TextRun *c = find_word(ai, "partition:", &w3);
        const TextRun *d = find_word(ai, "cd /var/log && ls", &w4);
        ASSERT_NOT_NULL(a); ASSERT_NOT_NULL(b); ASSERT_NOT_NULL(c);
        ASSERT_NOT_NULL(d);
        if (a && b && c && d) {
            int ay = a->y + a->h / 2, by = b->y + b->h / 2;
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(a->x + 1, ay));
            SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(b->x + w2 / 2, by));
            SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(b->x + w2 - 1, by));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(b->x + w2 - 1, by));
            ASSERT_TRUE(sel_is(tv.lv, &list, "mounts first:"));

            /* a click with no movement clears it */
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(a->x + 1, ay));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(a->x + 2, ay));
            ChatListView *lv = (ChatListView *)GetWindowLongPtrA(tv.lv, GWLP_USERDATA);
            ASSERT_TRUE(lv && !lv->sel_valid);

            /* double-click a word, then a third click on the same spot */
            int cy = c->y + c->h / 2;
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(c->x + 2, cy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(c->x + 2, cy));
            SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(c->x + 2, cy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(c->x + 2, cy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "partition:"));
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(c->x + 2, cy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(c->x + 2, cy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "- Root partition: 42% used"));

            /* double-click inside a code line takes the token, not the line */
            int dy = d->y + d->h / 2;
            Sleep(GetDoubleClickTime() + 50);   /* no triple-click this time */
            SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(d->x + w4 - 2, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + w4 - 2, dy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "ls"));

            /* the third click takes the source line */
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(d->x + w4 - 2, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + w4 - 2, dy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "cd /var/log && ls -la | sort -rh | head -3"));

            /* a fourth click is paired into another double-click: the word
             * again, not the line */
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(d->x + w4 - 2, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + w4 - 2, dy));
            SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(d->x + w4 - 2, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + w4 - 2, dy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "ls"));

            /* double-click on the blank between two code tokens: a blank is
             * not a token, so the pointer's nearer neighbour is taken --
             * left of the blank's middle "cd", right of it "/var/log" */
            int wcd = 0, wcds = 0;
            ASSERT_NOT_NULL(find_word(ai, "cd", &wcd));
            ASSERT_NOT_NULL(find_word(ai, "cd ", &wcds));
            ASSERT_TRUE(wcds > wcd);
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(d->x + wcd + 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + wcd + 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(d->x + wcd + 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + wcd + 1, dy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "cd"));
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(d->x + wcds - 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + wcds - 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(d->x + wcds - 1, dy));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(d->x + wcds - 1, dy));
            ASSERT_TRUE(sel_is(tv.lv, &list, "/var/log"));

            /* double-click on a bullet marker's synthetic run selects
             * nothing: the marker is never copied by a double-click */
            SendMessageA(tv.lv, WM_KEYDOWN, VK_ESCAPE, 0);
            ASSERT_TRUE(!lv->sel_valid);
            const TextRun *mk = NULL;
            for (int i = 0; i < ai->runs.n && !mk; i++)
                if (ai->runs.v[i].part == TR_PART_MAIN &&
                    ai->runs.v[i].synthetic[0] && ai->runs.v[i].w > 0)
                    mk = &ai->runs.v[i];
            ASSERT_NOT_NULL(mk);
            if (mk) {
                int mx = mk->x + mk->w / 2, my = mk->y + mk->h / 2;
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(mx, my));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(mx, my));
                SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(mx, my));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(mx, my));
                ASSERT_TRUE(!lv->sel_valid);
            }

            /* a command card records no runs: a hit in its band resolves to
             * the edge of the nearest text item and never copies card text */
            ChatMsgItem *card = ai->next;
            const ChatMsgItem *st = card ? card->next : NULL;
            ASSERT_TRUE(card && card->type == CHAT_ITEM_COMMAND && st);
            if (card && st && lv) {
                int cy0 = lv->msg_gap - lv->scroll_y;
                for (const ChatMsgItem *q = list.head; q != card; q = q->next)
                    cy0 += q->measured_height + lv->msg_gap;
                int sy = st->runs.v[0].y + st->runs.v[0].h / 2;
                int sx = st->runs.v[0].x;
                int swx = st->runs.v[0].w;
                /* down in the lower part of the card's band (nearer the
                 * item below), drag to the end of the status text */
                int low = cy0 + card->measured_height + lv->msg_gap - 1;
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(sx + 1, low));
                SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(sx + swx - 1, sy));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(sx + swx - 1, sy));
                ASSERT_TRUE(lv->sel_valid);
                ASSERT_EQ(lv->sel_anchor.msg_id, st->id);
                ASSERT_EQ(lv->sel_anchor.off, 0);
                char *cardsel = NULL;
                chat_copy_selection(&list, lv->sel_anchor, lv->sel_focus, 1, &cardsel);
                ASSERT_TRUE(cardsel && !strstr(cardsel, "zzcardcmdzz"));
                free(cardsel);
                /* down in the upper part of the band, drag into the status
                 * text: the anchor is the end of the item above */
                int high = cy0 + 1;
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(sx + 1, high));
                SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(sx + swx - 1, sy));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(sx + swx - 1, sy));
                ASSERT_TRUE(lv->sel_valid);
                ASSERT_EQ(lv->sel_anchor.msg_id, ai->id);
                ASSERT_EQ(lv->sel_anchor.off, (int)ai->text_len);
                cardsel = NULL;
                chat_copy_selection(&list, lv->sel_anchor, lv->sel_focus, 1, &cardsel);
                ASSERT_TRUE(cardsel && !strstr(cardsel, "zzcardcmdzz"));
                free(cardsel);
            }

            /* Ctrl+A selects every item; Escape clears */
            BYTE keys[256], saved[256];
            GetKeyboardState(saved);
            memcpy(keys, saved, sizeof(keys));
            keys[VK_CONTROL] = 0x80;
            SetKeyboardState(keys);
            SendMessageA(tv.lv, WM_KEYDOWN, 'A', 0);
            SetKeyboardState(saved);
            char *all = NULL;
            ChatSelPos sa, sb;
            ASSERT_TRUE(chat_sel_all(&list, &sa, &sb));
            chat_copy_selection(&list, sa, sb, 1, &all);
            ASSERT_NOT_NULL(all);
            if (all) ASSERT_TRUE(sel_is(tv.lv, &list, all));
            free(all);
            SendMessageA(tv.lv, WM_KEYDOWN, VK_ESCAPE, 0);
            ASSERT_TRUE(lv && !lv->sel_valid);
        }
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Shift held for one key through the real window procedure (the thread's
 * key state, as the Ctrl+A case does). */
static void send_shift_key(HWND lvh, WPARAM vk)
{
    BYTE keys[256], saved[256];
    GetKeyboardState(saved);
    memcpy(keys, saved, sizeof(keys));
    keys[VK_SHIFT] = 0x80;
    SetKeyboardState(keys);
    SendMessageA(lvh, WM_KEYDOWN, vk, 0);
    SetKeyboardState(saved);
}

/* Drag from byte `from` to byte `to` of the first run holding both, in the
 * main part of `it`. Returns 1 when both points were found. */
static int drag_bytes(TestView *tv, const ChatMsgItem *it, int from, int to)
{
    int x0, y0, h0, x1, y1, h1;
    if (!text_runs_locate(&it->runs, TR_PART_MAIN, from, &x0, &y0, &h0) ||
        !text_runs_locate(&it->runs, TR_PART_MAIN, to, &x1, &y1, &h1))
        return 0;
    SendMessageA(tv->lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x0 + 1, y0 + h0 / 2));
    SendMessageA(tv->lv, WM_MOUSEMOVE, MK_LBUTTON, pt(x1, y1 + h1 / 2));
    SendMessageA(tv->lv, WM_LBUTTONUP, 0, pt(x1, y1 + h1 / 2));
    return 1;
}

/* Shift+Right moves the focus over a whole cluster: "ab" selected in
 * "ab<wave, skin tone>c" grows to "ab<wave, skin tone>". */
int test_chat_select_shift_right_extends_one_cluster_win(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_msg_append(&list, CHAT_ITEM_USER,
                    "ab\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD" "c");
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 0);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 2));
        ASSERT_TRUE(sel_is(tv.lv, &list, "ab"));
        send_shift_key(tv.lv, VK_RIGHT);
        ASSERT_TRUE(sel_is(tv.lv, &list,
                           "ab\xF0\x9F\x91\x8B\xF0\x9F\x8F\xBD"));
        send_shift_key(tv.lv, VK_LEFT);
        ASSERT_TRUE(sel_is(tv.lv, &list, "ab"));
        /* a drag that ends inside the cluster snaps to its start */
        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 2));
        int x, y, h;
        ASSERT_TRUE(text_runs_locate(&list.head->runs, TR_PART_MAIN, 6, &x, &y, &h));
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x - 40, y + h / 2));
        SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(x, y + h / 2));
        SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(x, y + h / 2));
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_TRUE(lv && lv->sel_focus.off == 2);
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Shift+Down moves the focus to the same x on the next line. */
int test_chat_select_shift_down_extends_a_line_win(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_msg_append(&list, CHAT_ITEM_USER, "first line here\nsecond line here");
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 0);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 5));
        ASSERT_TRUE(sel_is(tv.lv, &list, "first"));
        send_shift_key(tv.lv, VK_DOWN);
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_TRUE(lv && lv->sel_valid);
        if (lv && lv->sel_valid) {
            char *out = NULL;
            chat_copy_selection(&list, lv->sel_anchor, lv->sel_focus, 0, &out);
            ASSERT_TRUE(out && strncmp(out, "first line here\n", 16) == 0);
            ASSERT_TRUE(out && strlen(out) > 16);
            free(out);
            /* and back up again */
            send_shift_key(tv.lv, VK_UP);
            /* same x on line 1 as where the focus started: "first" ends at 5 */
            ASSERT_EQ(lv->sel_focus.off, 5);
        }
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Shift+Down through a short line keeps the column it started from; a step
 * to the side, or a new drag, starts a new one. */
int test_chat_select_shift_down_keeps_the_column_win(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    /* line 1 at 0, "ab" at 17, line 3 at 20: the same letters as line 1 */
    chat_msg_append(&list, CHAT_ITEM_USER,
                    "nnnnnnnnnnnnnnnn\nab\nnnnnnnnnnnnnnnnn");
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 0);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 10));
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_EQ(lv->sel_focus.off, 10);
        send_shift_key(tv.lv, VK_DOWN);
        ASSERT_EQ(lv->sel_focus.off, 19);           /* the end of "ab" */
        send_shift_key(tv.lv, VK_DOWN);
        ASSERT_EQ(lv->sel_focus.off, 20 + 10);
        send_shift_key(tv.lv, VK_UP);
        send_shift_key(tv.lv, VK_UP);
        ASSERT_EQ(lv->sel_focus.off, 10);

        send_shift_key(tv.lv, VK_DOWN);
        send_shift_key(tv.lv, VK_LEFT);             /* after the "a" */
        ASSERT_EQ(lv->sel_focus.off, 18);
        send_shift_key(tv.lv, VK_DOWN);
        ASSERT_TRUE(lv->sel_focus.off < 20 + 4);

        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 10));
        send_shift_key(tv.lv, VK_DOWN);
        ASSERT_TRUE(drag_bytes(&tv, list.head, 0, 19));   /* the same end */
        send_shift_key(tv.lv, VK_DOWN);
        ASSERT_TRUE(lv->sel_focus.off < 20 + 5);
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Shift+Left back to the anchor keeps the anchor and the keys live: one more
 * Shift+Left selects a cluster on the other side, as in an editor. */
int test_chat_select_shift_crosses_the_anchor_win(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_msg_append(&list, CHAT_ITEM_USER, "abcdef");
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 0);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        ASSERT_TRUE(drag_bytes(&tv, list.head, 2, 4));
        ASSERT_TRUE(sel_is(tv.lv, &list, "cd"));
        send_shift_key(tv.lv, VK_RIGHT);
        ASSERT_TRUE(sel_is(tv.lv, &list, "cde"));
        send_shift_key(tv.lv, VK_LEFT);
        send_shift_key(tv.lv, VK_LEFT);
        send_shift_key(tv.lv, VK_LEFT);        /* focus back on the anchor */
        ChatListView *lv = lv_of(tv.lv);
        ASSERT_TRUE(lv && lv->sel_focus.off == 2 && lv->sel_anchor.off == 2);
        send_shift_key(tv.lv, VK_LEFT);        /* across it */
        ASSERT_TRUE(sel_is(tv.lv, &list, "b"));
        ASSERT_TRUE(lv && lv->sel_anchor.off == 2 && lv->sel_focus.off == 1);
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Shift+Down inside an overflowing Thinking box moves line by line, the box
 * scrolling under the focus; it never jumps into the answer while reasoning
 * lines remain. */
int test_chat_select_shift_down_through_clipped_thinking_win(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    TestView tv;
    ChatMsgItem *ai = think_view(&tv, &list, 12, 0, THINK_PREF_COMPACT, 1);
    ASSERT_NOT_NULL(ai);
    if (!ai) return 1;
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_NOT_NULL(lv);
    if (lv) {
        ai->u.ai.thinking_scroll_y = 0;
        ai->u.ai.thinking_autoscroll = 0;
        InvalidateRect(tv.lv, NULL, FALSE);
        view_paint(&tv, 420);
        /* Shown, so the key handler's UpdateWindow really paints. */
        ShowWindow(tv.host, SW_SHOWNOACTIVATE);
        UpdateWindow(tv.host);
        UpdateWindow(tv.lv);
        ChatSelPos a = { ai->id, TR_PART_THINKING, 2 };
        ChatSelPos f = { ai->id, TR_PART_THINKING, 4 };
        chat_listview_set_selection(tv.lv, a, f);
        int prev_line = 0;
        for (int k = 0; k < 9; k++) {
            send_shift_key(tv.lv, VK_DOWN);
            int line = 0;
            for (int i = 0; i < lv->sel_focus.off; i++)
                if (ai->u.ai.thinking_text[i] == '\n') line++;
            ASSERT_EQ(lv->sel_focus.part, TR_PART_THINKING);
            ASSERT_EQ(line, prev_line + 1);
            prev_line = line;
        }
        ASSERT_TRUE(ai->u.ai.thinking_scroll_y > 0);
        /* and back up through the clipped top */
        for (int k = 0; k < 9; k++) {
            send_shift_key(tv.lv, VK_UP);
            int line = 0;
            for (int i = 0; i < lv->sel_focus.off; i++)
                if (ai->u.ai.thinking_text[i] == '\n') line++;
            ASSERT_EQ(lv->sel_focus.part, TR_PART_THINKING);
            ASSERT_EQ(line, prev_line - 1);
            prev_line = line;
        }
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* A selection across two lines is painted without a gap: a pixel column
 * inside it, down the rows between the two lines' text, never shows the
 * list's own background. */
int test_chat_select_highlight_lines_meet_win(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 192 };
    for (int d = 0; d < 2; d++) {
        ChatMsgList list;
        chat_msg_list_init(&list);
        ChatMsgItem *ai = chat_msg_append(&list, CHAT_ITEM_AI_TEXT,
                                          "alpha line\nbeta line");
        TestView tv;
        int opened = view_open(&tv, &list, 760, dpis[d], 1);
        ASSERT_TRUE(opened);
        if (opened) {
            view_paint(&tv, 760);
            ChatSelPos a = { ai->id, TR_PART_MAIN, 0 };
            ChatSelPos b = { ai->id, TR_PART_MAIN, (int)ai->text_len };
            chat_listview_set_selection(tv.lv, a, b);
            DWORD *px = view_pixels(&tv, 760);
            ASSERT_NOT_NULL(px);
            int x0, y0, h0, x1, y1, h1;
            ASSERT_TRUE(text_runs_locate(&ai->runs, TR_PART_MAIN, 0, &x0, &y0, &h0));
            ASSERT_TRUE(text_runs_locate(&ai->runs, TR_PART_MAIN, 11, &x1, &y1, &h1));
            int gap = y1 - (y0 + h0);
            ASSERT_TRUE(gap > 0);
            if (px) {
                DWORD bg = px[(size_t)(y0 + h0) * 760 + 1];
                for (int y = y0 + h0 - 1; y <= y1; y++) {
                    DWORD v = px[(size_t)y * 760 + (size_t)(x0 + 2)];
                    if (v == bg) printf("  bg pixel at y=%d (gap %d..%d)\n", y, y0 + h0, y1);
                    ASSERT_TRUE(v != bg);
                }
            }
            free(px);
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    TEST_END();
}

/* CLV_MSG_QUERY_WORD, the integration harness's way to find a word: off
 * until enabled, then the rect of the run that begins with the word, the
 * width cut at the word's end; the Thinking body through HIWORD = 1. */
int test_chat_select_win_query_word(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    fill_fixture(&list);
    TestView tv;
    int opened = view_open(&tv, &list, 760, 96, 1);
    ASSERT_TRUE(opened);
    if (opened) {
        view_paint(&tv, 760);
        ATOM atom = GlobalAddAtomA("mounts");
        LRESULT off = SendMessageA(tv.lv, CLV_MSG_QUERY_WORD, 1, (LPARAM)atom);
        ASSERT_EQ(off, 0);
        chat_listview_enable_query(tv.lv);
        LRESULT r = SendMessageA(tv.lv, CLV_MSG_QUERY_WORD, 1, (LPARAM)atom);
        int wx = 0;
        const TextRun *run = find_word(list.head->next, "mounts", &wx);
        ASSERT_NOT_NULL(run);
        if (run) {
            ULONG_PTR v = (ULONG_PTR)r;
            ASSERT_EQ((int)(v & 0xFFFF), run->x);
            ASSERT_EQ((int)((v >> 16) & 0xFFFF), run->y);
            ASSERT_EQ((int)((v >> 32) & 0xFFFF), wx);
            ASSERT_EQ((int)((v >> 48) & 0xFFFF), run->h);
            ASSERT_TRUE(wx < run->w);       /* "mounts " less its blank */
        }
        GlobalDeleteAtom(atom);
        ATOM think = GlobalAddAtomA("Plan:");
        LRESULT rt = SendMessageA(tv.lv, CLV_MSG_QUERY_WORD, MAKEWPARAM(1, 1),
                                  (LPARAM)think);
        ASSERT_TRUE(rt != 0);
        GlobalDeleteAtom(think);
        ATOM none = GlobalAddAtomA("zzzz");
        LRESULT rn = SendMessageA(tv.lv, CLV_MSG_QUERY_WORD, 1, (LPARAM)none);
        ASSERT_EQ(rn, 0);
        GlobalDeleteAtom(none);
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* ---- a viewport shorter than the content ------------------------------
 * Every case above paints into a 3000 px list, so none of them has an item
 * below the fold, an edge auto-scroll or a move the list must not take as a
 * drag point. These use a list about 300 px tall (at 96 DPI; scaled with the
 * DPI) over the same fixture, whose reply alone is taller than that. */

#define CLV_SHORT_H 300

static ChatListView *lv_of(HWND lvh)
{
    return (ChatListView *)GetWindowLongPtrA(lvh, GWLP_USERDATA);
}

static LRESULT query_word(HWND lvh, int item, const char *word)
{
    ATOM atom = GlobalAddAtomA(word);
    LRESULT r = SendMessageA(lvh, CLV_MSG_QUERY_WORD, (WPARAM)item,
                             (LPARAM)atom);
    GlobalDeleteAtom(atom);
    return r;
}

/* Open the short list at `dpi`, scrolled to the top and painted. */
static int short_view_open(TestView *tv, ChatMsgList *list, int dpi)
{
    fill_fixture(list);
    if (!view_open_h(tv, list, 760, CLV_SHORT_H * dpi / 96, dpi, 1))
        return 0;
    chat_listview_enable_query(tv->lv);
    chat_listview_scroll_to_top(tv->lv);
    view_paint(tv, 760);
    return 1;
}

/* Hold the button down on one word and move off it with the button up:
 * Windows synthesises such a WM_MOUSEMOVE from the real cursor (wParam 0)
 * when capture changes or the window moves under it. The list must not read
 * it as a drag point: it would auto-scroll by the cursor's distance below the
 * edge and move the selection's focus to wherever the cursor happens to be. */
int test_chat_select_win_drag_ignores_buttonless_move(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 192 };
    for (int d = 0; d < 2; d++) {
        ChatMsgList list;
        TestView tv;
        int opened = short_view_open(&tv, &list, dpis[d]);
        ASSERT_TRUE(opened);
        if (opened) {
            ChatListView *lv = lv_of(tv.lv);
            ASSERT_NOT_NULL(lv);
            int w = 0;
            const TextRun *a = find_word(list.head, "Can", &w);
            ASSERT_NOT_NULL(a);
            if (lv && a) {
                ASSERT_TRUE(lv->total_height > lv->viewport_height);
                int y = a->y + a->h / 2;
                int far_y = lv->viewport_height + 500;
                int before = lv->scroll_y;
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(a->x + 1, y));
                SendMessageA(tv.lv, WM_MOUSEMOVE, 0, pt(a->x + w / 2, far_y));
                ASSERT_EQ(lv->scroll_y, before);
                SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON,
                             pt(a->x + w - 1, y));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(a->x + w - 1, y));
                ASSERT_TRUE(sel_is(tv.lv, &list, "Can"));
                ASSERT_EQ(lv->scroll_y, before);
            }
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    TEST_END();
}

/* The short list: an item that starts below the viewport is not painted and
 * so is not answered; a drag held below the bottom edge auto-scrolls and
 * reaches text that was below the fold; a drag that stays inside does not
 * scroll. */
int test_chat_select_win_short_list(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 192 };
    for (int d = 0; d < 2; d++) {
        ChatMsgList list;
        TestView tv;
        int opened = short_view_open(&tv, &list, dpis[d]);
        ASSERT_TRUE(opened);
        if (opened) {
            ChatListView *lv = lv_of(tv.lv);
            ASSERT_NOT_NULL(lv);
            const ChatMsgItem *ai = list.head->next;
            const ChatMsgItem *status = ai->next->next;
            int wq = 0, wp = 0;
            const TextRun *q = find_word(list.head, "Can", &wq);
            const TextRun *low = find_word(ai, "cd /var/log && ls", &wp);
            ASSERT_NOT_NULL(q);
            ASSERT_NOT_NULL(low);
            if (lv && q && low) {
                if (lv->scroll_y != 0)
                    printf("  precondition: scroll_y=%d, want 0 (dpi %d)\n",
                           lv->scroll_y, dpis[d]);
                ASSERT_EQ(lv->scroll_y, 0);
                if (lv->total_height <= lv->viewport_height)
                    printf("  precondition: total_height=%d <= viewport_height=%d"
                           " (dpi %d)\n", lv->total_height,
                           lv->viewport_height, dpis[d]);
                ASSERT_TRUE(lv->total_height > lv->viewport_height);
                /* preconditions: the target is below the fold, and the last
                 * item (the status line, ordinal 3) was never painted */
                if (low->y < lv->viewport_height)
                    printf("  precondition: low->y=%d < viewport_height=%d"
                           " (dpi %d)\n", low->y, lv->viewport_height,
                           dpis[d]);
                ASSERT_TRUE(low->y >= lv->viewport_height);
                if (status->runs.n != 0)
                    printf("  precondition: status runs.n=%d, want 0 (dpi %d)\n",
                           (int)status->runs.n, dpis[d]);
                ASSERT_EQ(status->runs.n, 0);

                /* (a) unpainted item: no answer. A painted item answers even
                 * for a word below the fold. */
                LRESULT r_unpainted = query_word(tv.lv, 3, "Stream");
                ASSERT_EQ(r_unpainted, 0);
                LRESULT rl = query_word(tv.lv, 1, "cd /var/log");
                ASSERT_TRUE(rl != 0);
                ASSERT_TRUE((int)((rl >> 16) & 0xFFFF) >= lv->viewport_height);
                LRESULT r_top = query_word(tv.lv, 0, "Can");
                ASSERT_TRUE(r_top != 0);

                /* (c) a drag whose last move is exactly on the list's bottom
                 * edge (y = viewport_height) does not scroll: the product
                 * scrolls only when my > viewport_height, by
                 * my - viewport_height. The edge itself is the last point
                 * that must not scroll, so an edge moved in by a pixel or
                 * more (my > viewport_height - 1) fails here; one pixel
                 * short of it would pass that regression. (A `>=` in place
                 * of `>` adds 0 at the edge, so it cannot be seen by
                 * scroll_y at all.) Several moves there, so a scroll that
                 * only accumulates would show. The top item must still be
                 * the first, painted where it was. */
                int y = q->y + q->h / 2;
                int ey = lv->viewport_height;
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(q->x + 1, y));
                SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON,
                             pt(q->x + wq / 2, y));
                for (int i = 0; i < 20; i++)
                    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON,
                                 pt(q->x + wq - 1, ey));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(q->x + wq - 1, ey));
                if (lv->scroll_y != 0)
                    printf("  (c) scroll_y=%d after a drag ending at y=%d, "
                           "viewport_height=%d (dpi %d)\n", lv->scroll_y, ey,
                           lv->viewport_height, dpis[d]);
                ASSERT_EQ(lv->scroll_y, 0);
                LRESULT r_top_after = query_word(tv.lv, 0, "Can");
                ASSERT_EQ(r_top_after, r_top);
                ASSERT_TRUE(lv->sel_valid);

                /* (b) held below the bottom edge: scrolls, and the selection
                 * reaches text that began below the fold */
                SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(q->x + 1, y));
                int ty = lv->viewport_height + 40;
                int tx = low->x + 2;
                for (int i = 1; i <= 4; i++)
                    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON,
                                 pt(q->x + (tx - q->x) * i / 4,
                                    y + (ty - y) * i / 4));
                for (int i = 0; i < 40; i++)
                    SendMessageA(tv.lv, WM_MOUSEMOVE, MK_LBUTTON, pt(tx, ty));
                SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(tx, ty));
                if (lv->scroll_y <= 0)
                    printf("  (b) scroll_y=%d after a hold below the bottom "
                           "edge, want > 0 (dpi %d)\n", lv->scroll_y,
                           dpis[d]);
                ASSERT_TRUE(lv->scroll_y > 0);
                ASSERT_TRUE(lv->sel_valid);
                char *got = NULL;
                if (lv->sel_valid)
                    chat_copy_selection(&list, lv->sel_anchor, lv->sel_focus,
                                        lv->render_markdown, &got);
                ASSERT_NOT_NULL(got);
                if (got) {
                    ASSERT_TRUE(strncmp(got, "Can you check disk usage?", 25) == 0);
                    ASSERT_TRUE(strstr(got, "cd /var/log") != NULL);
                    if (strncmp(got, "Can you check disk usage?", 25) != 0 ||
                        !strstr(got, "cd /var/log"))
                        printf("  copied \"%s\" (dpi %d)\n", got, dpis[d]);
                }
                free(got);
            }
        }
        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    TEST_END();
}

/* ---- Read aloud button (docs/superpowers/specs/2026-11-28-voice-read-aloud-
 * design.md section 2) ------------------------------------------------- */

#define READ_W 760
#define READ_H 2000     /* at 96 DPI: every row paints */

typedef struct { ChatMsgItem *u1, *a1, *c, *a2, *u2, *a3; } ReadFix;

static void fill_read_fixture(ChatMsgList *list, ReadFix *f)
{
    chat_msg_list_init(list);
    f->u1 = chat_msg_append(list, CHAT_ITEM_USER, "Why is eth0 down?");
    f->a1 = chat_msg_append(list, CHAT_ITEM_AI_TEXT, "Let me check the interface:");
    f->c  = chat_msg_append(list, CHAT_ITEM_COMMAND, "");
    chat_msg_set_command(f->c, "ip link", CMD_READ, 0);
    f->c->u.cmd.approved = 1;
    f->c->u.cmd.settled = 1;
    f->c->u.cmd.run = CHAT_RUN_DONE;
    f->a2 = chat_msg_append(list, CHAT_ITEM_AI_TEXT, "Check the cable first.");
    f->u2 = chat_msg_append(list, CHAT_ITEM_USER, "And eth1?");
    f->a3 = chat_msg_append(list, CHAT_ITEM_AI_TEXT, "It is up.");
}

static int read_view_open(TestView *tv, ChatMsgList *list, int dpi, int markdown)
{
    return view_open_h(tv, list, READ_W, READ_H * dpi / 96, dpi, markdown);
}

static const ClvReadHit *read_hit_of(const ChatListView *lv, int item_id)
{
    for (int i = 0; i < lv->n_read_hits; i++)
        if (lv->read_hits[i].item_id == item_id) return &lv->read_hits[i];
    return NULL;
}

int test_chat_read_win_button_rows(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    ReadFix f;
    fill_read_fixture(&list, &f);
    TestView tv;
    ASSERT_TRUE(read_view_open(&tv, &list, 96, 1));
    chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
    view_paint(&tv, READ_W);
    ChatListView *lv = lv_of(tv.lv);
    ASSERT_EQ(f.a1->u.ai.turn_btn, 0);
    ASSERT_EQ(f.a2->u.ai.turn_btn, 1);
    ASSERT_EQ(f.a3->u.ai.turn_btn, 1);
    ASSERT_EQ(lv->n_read_hits, 2);
    for (int i = 0; i < lv->n_read_hits; i++) {
        ASSERT_EQ((int)(lv->read_hits[i].rc.right - lv->read_hits[i].rc.left), 20);
        ASSERT_EQ((int)(lv->read_hits[i].rc.bottom - lv->read_hits[i].rc.top), 20);
    }
    ASSERT_NOT_NULL(read_hit_of(lv, f.a2->id));
    ASSERT_NOT_NULL(read_hit_of(lv, f.a3->id));
    /* Where each glyph sits: at the AI text's left edge, in the row that
     * ends the item (item top + height - row height + the row's top inset);
     * the turn's earlier text row has none. */
    ASSERT_NULL(read_hit_of(lv, f.a1->id));
    int want_left = ns_scale(8 /* BASE_SIDE_PAD */, 96) + lv->ai_indent;
    ASSERT_EQ(lv->ai_indent, ns_scale(30 /* BASE_AI_INDENT */, 96));
    ChatMsgItem *btn[2] = { f.a2, f.a3 };
    for (int i = 0; i < 2; i++) {
        const ClvReadHit *h = read_hit_of(lv, btn[i]->id);
        ASSERT_NOT_NULL(h);
        int top = item_top_of(lv, btn[i]) - lv->scroll_y
                  + btn[i]->measured_height - read_button_row_h(96)
                  + ns_scale(SP_XS, 96);
        ASSERT_EQ((int)h->rc.left, want_left);
        ASSERT_EQ((int)h->rc.top, top);
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_chat_read_win_painted_equals_measured(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 144 };
    for (int d = 0; d < 2; d++) {
        for (int md = 0; md < 2; md++) {
            ChatMsgList list;
            ReadFix f;
            fill_read_fixture(&list, &f);
            TestView tv;
            ASSERT_TRUE(read_view_open(&tv, &list, dpis[d], md));
            chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
            view_paint(&tv, READ_W);
            int checked = 0, bad = 0;
            for (ChatMsgItem *it = list.head; it; it = it->next)
                bad += check_item(it, md, &checked);
            if (bad) printf("  (dpi %d, markdown %d)\n", dpis[d], md);
            ASSERT_EQ(bad, 0);
            ASSERT_EQ(checked, 5);
            ASSERT_EQ(lv_of(tv.lv)->n_read_hits, 2);
            view_close(&tv);
            chat_msg_list_clear(&list);
        }
    }
    TEST_END();
}

static void read_heights(const ChatMsgList *list, int *out)
{
    int n = 0;
    for (const ChatMsgItem *it = list->head; it; it = it->next) out[n++] = it->measured_height;
}

int test_chat_read_win_off_heights_unchanged(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 144 };
    for (int d = 0; d < 2; d++) {
        ChatMsgList la, lb;
        ReadFix fa, fb;
        fill_read_fixture(&la, &fa);
        fill_read_fixture(&lb, &fb);
        TestView ta, tb;
        ASSERT_TRUE(read_view_open(&ta, &la, dpis[d], 1));
        ASSERT_TRUE(read_view_open(&tb, &lb, dpis[d], 1));
        view_paint(&ta, READ_W);           /* never told about Read aloud */
        int ha[8], hon[8], hoff[8];
        read_heights(&la, ha);
        chat_listview_set_read_aloud(tb.lv, 1, 0, 0);
        view_paint(&tb, READ_W);
        read_heights(&lb, hon);
        chat_listview_set_read_aloud(tb.lv, 0, 0, 0);
        view_paint(&tb, READ_W);
        read_heights(&lb, hoff);
        for (int i = 0; i < 6; i++) {
            ASSERT_EQ(ha[i], hoff[i]);
            int want = (i == 3 || i == 5) ? read_button_row_h(dpis[d]) : 0;
            ASSERT_EQ(hon[i] - hoff[i], want);
        }
        ASSERT_EQ(lv_of(tb.lv)->n_read_hits, 0);
        view_close(&ta);
        view_close(&tb);
        chat_msg_list_clear(&la);
        chat_msg_list_clear(&lb);
    }
    TEST_END();
}

int test_chat_read_win_tail_busy_hides_last(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    ReadFix f;
    fill_read_fixture(&list, &f);
    TestView tv;
    ASSERT_TRUE(read_view_open(&tv, &list, 96, 1));
    chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
    chat_listview_set_tail_busy(tv.lv, 1);
    view_paint(&tv, READ_W);
    ASSERT_EQ(f.a3->u.ai.turn_btn, 0);
    ASSERT_EQ(f.a2->u.ai.turn_btn, 1);
    ASSERT_EQ(lv_of(tv.lv)->n_read_hits, 1);

    /* The busy tail measures as the feature off; clearing the flag brings
     * the button and its row back; setting it again changes nothing. */
    ChatMsgList lo;
    ReadFix fo;
    fill_read_fixture(&lo, &fo);
    TestView to;
    ASSERT_TRUE(read_view_open(&to, &lo, 96, 1));
    view_paint(&to, READ_W);
    int off_h = fo.a3->measured_height;
    ASSERT_EQ(f.a3->measured_height, off_h);
    chat_listview_set_tail_busy(tv.lv, 0);
    view_paint(&tv, READ_W);
    ASSERT_EQ(f.a3->u.ai.turn_btn, 1);
    ASSERT_EQ(f.a3->measured_height, off_h + read_button_row_h(96));
    ASSERT_EQ(lv_of(tv.lv)->n_read_hits, 2);
    chat_listview_set_tail_busy(tv.lv, 1);
    view_paint(&tv, READ_W);
    int busy_h = f.a3->measured_height;
    chat_listview_set_tail_busy(tv.lv, 1);
    view_paint(&tv, READ_W);
    ASSERT_EQ(busy_h, off_h);
    ASSERT_EQ(f.a3->measured_height, busy_h);
    ASSERT_EQ(f.a3->u.ai.turn_btn, 0);
    ASSERT_EQ(lv_of(tv.lv)->n_read_hits, 1);
    view_close(&to);
    chat_msg_list_clear(&lo);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

int test_chat_read_win_tail_busy_off_no_relayout(void)
{
    TEST_BEGIN();
    /* Feature off: a busy flip stores the flag and relays out nothing. A
     * sentinel in total_height survives it (a relayout rewrites it), and no
     * row height moves. */
    ChatMsgList la;
    ReadFix fa;
    fill_read_fixture(&la, &fa);
    TestView ta;
    ASSERT_TRUE(read_view_open(&ta, &la, 96, 1));
    view_paint(&ta, READ_W);
    int h0[8];
    read_heights(&la, h0);
    int total0 = lv_of(ta.lv)->total_height;
    lv_of(ta.lv)->total_height = total0 + 12345;
    chat_listview_set_tail_busy(ta.lv, 1);
    ASSERT_EQ(lv_of(ta.lv)->total_height, total0 + 12345);
    chat_listview_set_tail_busy(ta.lv, 0);
    ASSERT_EQ(lv_of(ta.lv)->total_height, total0 + 12345);
    lv_of(ta.lv)->total_height = total0;
    int h1[8];
    read_heights(&la, h1);
    for (int i = 0; i < 6; i++) ASSERT_EQ(h0[i], h1[i]);

    /* Turning it on after a flip made while off equals flipping after. */
    ChatMsgList lb, lc;
    ReadFix fb, fc;
    fill_read_fixture(&lb, &fb);
    fill_read_fixture(&lc, &fc);
    TestView tb, tc;
    ASSERT_TRUE(read_view_open(&tb, &lb, 96, 1));
    ASSERT_TRUE(read_view_open(&tc, &lc, 96, 1));
    chat_listview_set_tail_busy(tb.lv, 1);          /* while off */
    chat_listview_set_read_aloud(tb.lv, 1, 0, 0);
    view_paint(&tb, READ_W);
    chat_listview_set_read_aloud(tc.lv, 1, 0, 0);
    chat_listview_set_tail_busy(tc.lv, 1);          /* while on */
    view_paint(&tc, READ_W);
    int hb[8], hc[8];
    read_heights(&lb, hb);
    read_heights(&lc, hc);
    for (int i = 0; i < 6; i++) ASSERT_EQ(hb[i], hc[i]);
    ASSERT_EQ(lv_of(tb.lv)->total_height, lv_of(tc.lv)->total_height);
    ASSERT_EQ(fb.a3->u.ai.turn_btn, 0);
    ASSERT_EQ(fb.a3->u.ai.turn_btn, fc.a3->u.ai.turn_btn);
    ASSERT_EQ(lv_of(tb.lv)->n_read_hits, lv_of(tc.lv)->n_read_hits);
    view_close(&ta);
    view_close(&tb);
    view_close(&tc);
    chat_msg_list_clear(&la);
    chat_msg_list_clear(&lb);
    chat_msg_list_clear(&lc);
    TEST_END();
}

int test_chat_read_win_click_posts_id(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    ReadFix f;
    fill_read_fixture(&list, &f);
    TestView tv;
    ASSERT_TRUE(read_view_open(&tv, &list, 96, 1));
    chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
    view_paint(&tv, READ_W);
    g_read_cmds = 0;
    g_read_cmd_id = -1;
    const ClvReadHit *h = read_hit_of(lv_of(tv.lv), f.a3->id);
    ASSERT_NOT_NULL(h);
    int cx = (int)(h->rc.left + h->rc.right) / 2;
    int cy = (int)(h->rc.top + h->rc.bottom) / 2;
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(cx, cy));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(cx, cy));
    pump_messages();
    ASSERT_EQ(g_read_cmds, 1);
    ASSERT_EQ((int)g_read_cmd_id, f.a3->id);

    /* Disabled: the glyph is dim and a press does nothing. */
    chat_listview_set_read_aloud(tv.lv, 1, 0, 1);
    view_paint(&tv, READ_W);
    SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(cx, cy));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(cx, cy));
    pump_messages();
    ASSERT_EQ(g_read_cmds, 1);

    /* A double-click on a disabled glyph does nothing at all: no command,
     * no word selected, no triple-click armed. */
    SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(cx, cy));
    pump_messages();
    ASSERT_EQ(g_read_cmds, 1);
    ASSERT_EQ(lv_of(tv.lv)->dbl_armed, 0);
    ASSERT_EQ(lv_of(tv.lv)->sel_valid, 0);

    /* Enabled: the second press of a quick pair (speaker, then Stop) acts
     * as a press. */
    chat_listview_set_read_aloud(tv.lv, 1, f.a3->id, 0);
    view_paint(&tv, READ_W);
    SendMessageA(tv.lv, WM_LBUTTONDBLCLK, MK_LBUTTON, pt(cx, cy));
    SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(cx, cy));
    pump_messages();
    ASSERT_EQ(g_read_cmds, 2);
    ASSERT_EQ((int)g_read_cmd_id, f.a3->id);
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* Theme colour 0x00RRGGBB to a GDI COLORREF. */
static COLORREF theme_rgb(unsigned int c)
{
    return RGB((c >> 16) & 0xFFu, (c >> 8) & 0xFFu, c & 0xFFu);
}

/* Render `id` in `clr` at `dpi` into a w x h DIB filled with `bg`, the way
 * the list draws a glyph (same rectangle size, colour and DPI); the pixels
 * (0x00RRGGBB) go to `out`. */
static int ref_glyph(NsIconId id, int w, int h, COLORREF bg, COLORREF clr,
                     int dpi, DWORD *out)
{
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    int ok = 0;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        RECT rc = { 0, 0, w, h };
        HBRUSH br = CreateSolidBrush(bg);
        FillRect(mem, &rc, br);
        DeleteObject(br);
        ns_icon_draw(mem, id, &rc, clr, (UINT)dpi);
        GdiFlush();
        memcpy(out, bits, (size_t)w * (size_t)h * sizeof(DWORD));
        SelectObject(mem, old);
        ok = 1;
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return ok;
}

/* Pixels of `rc` in the list's paint `px` that differ from the reference
 * glyph (-1: the reference could not be made). */
static long glyph_diff(const DWORD *px, const RECT *rc, NsIconId id,
                       COLORREF clr, int dpi)
{
    int w = (int)(rc->right - rc->left), h = (int)(rc->bottom - rc->top);
    DWORD *ref = (DWORD *)malloc((size_t)w * (size_t)h * sizeof(DWORD));
    if (!ref) return -1;
    DWORD b = px[(size_t)rc->top * READ_W + (size_t)(rc->left - 1)] & 0xFFFFFFu;
    COLORREF bg = RGB((b >> 16) & 0xFF, (b >> 8) & 0xFF, b & 0xFF);
    long n = -1;
    if (ref_glyph(id, w, h, bg, clr, dpi, ref)) {
        n = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                DWORD a = px[(size_t)(rc->top + y) * (size_t)READ_W
                             + (size_t)(rc->left + x)] & 0xFFFFFFu;
                if (a != (ref[(size_t)y * (size_t)w + (size_t)x] & 0xFFFFFFu)) n++;
            }
    }
    free(ref);
    return n;
}

int test_chat_read_win_reading_draws_stop(void)
{
    TEST_BEGIN();
    static const int dpis[2] = { 96, 144 };
    const ThemeTokens *tok = ns_tokens();
    COLORREF accent = theme_rgb(tok->accent.base);
    COLORREF dim = theme_rgb(tok->text_dim);
    ASSERT_TRUE(ns_icons_init());           /* GDI+, or no glyph is drawn */
    /* half way from the idle colour to the chat's background */
    const ThemeColors *th = ui_theme_get(0);
    COLORREF off = rgb_alpha(dim, theme_rgb(th->bg_primary), 0.5f);
    for (int d = 0; d < 2; d++) {
        int dpi = dpis[d];
        ChatMsgList list;
        ReadFix f;
        fill_read_fixture(&list, &f);
        TestView tv;
        ASSERT_TRUE(read_view_open(&tv, &list, dpi, 1));
        RECT rc;
        DWORD *p;

        /* Idle: the speaker in the dim text colour. */
        chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
        p = view_pixels(&tv, READ_W);
        ASSERT_NOT_NULL(p);
        const ClvReadHit *h = read_hit_of(lv_of(tv.lv), f.a3->id);
        ASSERT_NOT_NULL(h);
        rc = h->rc;
        ASSERT_EQ((int)glyph_diff(p, &rc, NS_ICON_SPEAKER, dim, dpi), 0);
        ASSERT_TRUE(glyph_diff(p, &rc, NS_ICON_STOP, dim, dpi) > 0);
        free(p);

        /* Reading: Stop in the accent colour. */
        chat_listview_set_read_aloud(tv.lv, 1, f.a3->id, 0);
        p = view_pixels(&tv, READ_W);
        ASSERT_NOT_NULL(p);
        h = read_hit_of(lv_of(tv.lv), f.a3->id);
        ASSERT_NOT_NULL(h);
        rc = h->rc;
        ASSERT_EQ((int)glyph_diff(p, &rc, NS_ICON_STOP, accent, dpi), 0);
        ASSERT_TRUE(glyph_diff(p, &rc, NS_ICON_SPEAKER, accent, dpi) > 0);
        free(p);

        /* Disabled: the speaker dimmer than idle. */
        chat_listview_set_read_aloud(tv.lv, 1, 0, 1);
        p = view_pixels(&tv, READ_W);
        ASSERT_NOT_NULL(p);
        h = read_hit_of(lv_of(tv.lv), f.a3->id);
        ASSERT_NOT_NULL(h);
        rc = h->rc;
        ASSERT_EQ((int)glyph_diff(p, &rc, NS_ICON_SPEAKER, off, dpi), 0);
        ASSERT_TRUE(glyph_diff(p, &rc, NS_ICON_SPEAKER, dim, dpi) > 0);
        free(p);

        view_close(&tv);
        chat_msg_list_clear(&list);
    }
    ns_icons_shutdown();
    TEST_END();
}

/* A new assistant text row appended to a finished turn takes the button from
 * the row that had it: the old row loses its hit and its extra height. */
int test_chat_read_win_button_moves_to_new_row(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    ReadFix f;
    fill_read_fixture(&list, &f);
    TestView tv;
    ASSERT_TRUE(read_view_open(&tv, &list, 96, 1));
    chat_listview_set_read_aloud(tv.lv, 1, 0, 0);
    view_paint(&tv, READ_W);
    ChatListView *lv = lv_of(tv.lv);
    int old_h = f.a3->measured_height;
    ASSERT_EQ(f.a3->u.ai.turn_btn, 1);
    ASSERT_NOT_NULL(read_hit_of(lv, f.a3->id));

    ChatMsgItem *a4 = chat_msg_append(&list, CHAT_ITEM_AI_TEXT, "Anything else?");
    ASSERT_NOT_NULL(a4);
    chat_listview_invalidate(tv.lv);
    view_paint(&tv, READ_W);
    ASSERT_EQ(f.a3->u.ai.turn_btn, 0);
    ASSERT_EQ(a4->u.ai.turn_btn, 1);
    ASSERT_EQ(f.a3->measured_height, old_h - read_button_row_h(96));
    ASSERT_TRUE(a4->measured_height >= read_button_row_h(96));
    ASSERT_NULL(read_hit_of(lv, f.a3->id));
    ASSERT_NOT_NULL(read_hit_of(lv, a4->id));
    ASSERT_EQ(lv->n_read_hits, 2);   /* A2 and the new row */
    view_close(&tv);
    chat_msg_list_clear(&list);
    TEST_END();
}

/* A view that had Read aloud switched on and then off paints exactly as one
 * that never had it on. */
int test_chat_read_win_off_paints_as_never_on(void)
{
    TEST_BEGIN();
    ChatMsgList la, lb;
    ReadFix fa, fb;
    fill_read_fixture(&la, &fa);
    fill_read_fixture(&lb, &fb);
    TestView ta, tb;
    ASSERT_TRUE(read_view_open(&ta, &la, 96, 1));
    ASSERT_TRUE(read_view_open(&tb, &lb, 96, 1));
    chat_listview_set_read_aloud(tb.lv, 1, fb.a3->id, 0);
    view_paint(&tb, READ_W);
    chat_listview_set_read_aloud(tb.lv, 0, 0, 0);
    DWORD *pa = view_pixels(&ta, READ_W);
    DWORD *pb = view_pixels(&tb, READ_W);
    ASSERT_NOT_NULL(pa);
    ASSERT_NOT_NULL(pb);
    ASSERT_EQ((int)diff_rows(pa, pb, READ_W, 0, ta.height), 0);
    free(pa);
    free(pb);
    view_close(&ta);
    view_close(&tb);
    chat_msg_list_clear(&la);
    chat_msg_list_clear(&lb);
    TEST_END();
}

/* ---- Finished command and tool cards after a rebuild (decision note
 * 2026-12-05): the settled rows chat_rebuild_replay() draws from a run log
 * keep their copy glyph and their popup. ---------------------------------- */

#define REPLAY_W 760
#define REPLAY_H 900

/* The text on the clipboard (UTF-8, "" when none). */
static void clip_text(HWND owner, char *out, size_t cap)
{
    out[0] = '\0';
    if (!clip_open(owner)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *w = (const wchar_t *)GlobalLock(h);
        if (w) {
            WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

static void clip_clear(HWND owner)
{
    if (clip_open(owner)) {
        EmptyClipboard();
        CloseClipboard();
    }
}

/* Click across the row's middle, left to right: the first x whose click puts
 * `want` on the clipboard is the copy glyph, and the first that posts
 * IDC_CMD_DETAIL for the item is its text. Returns 1 when both exist. */
static int probe_command_row(TestView *tv, const ChatMsgItem *it,
                             const char *want, int *copy_x, int *text_x)
{
    ChatListView *lv = lv_of(tv->lv);
    const int top = item_top_of(lv, it) - lv->scroll_y;
    *copy_x = *text_x = -1;
    for (int y = top + 2; y < top + it->measured_height - 1; y += 6) {
        for (int x = 2; x < REPLAY_W; x += 4) {
            char got[512];
            clip_clear(tv->host);
            g_detail_cmds = 0;
            g_detail_cmd_id = -1;
            SendMessageA(tv->lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x, y));
            SendMessageA(tv->lv, WM_LBUTTONUP, 0, pt(x, y));
            pump_messages();
            clip_text(tv->host, got, sizeof(got));
            if (*copy_x < 0 && strcmp(got, want) == 0) *copy_x = x;
            if (*text_x < 0 && g_detail_cmds == 1 && g_detail_cmd_id == it->id)
                *text_x = x;
            if (*copy_x >= 0 && *text_x >= 0) return 1;
        }
    }
    printf("  row id %d (tool %d) top %d h %d: copy x %d, text x %d, sticky %d\n",
           it->id, it->u.cmd.tool, top, it->measured_height, *copy_x, *text_x,
           lv->sticky_bottom);
    return 0;
}

/* Pixels of exactly colour `c` (a COLORREF) in a view_pixels() copy. */
static long count_colour(const DWORD *a, int width, int height, COLORREF c)
{
    const DWORD want = ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) |
                       (DWORD)GetBValue(c);
    long n = 0;
    for (size_t i = 0; i < (size_t)width * (size_t)height; i++)
        if ((a[i] & 0xFFFFFFu) == want) n++;
    return n;
}

static DWORD *callout_paint(TestView *tv, int width, ChatMsgItem *card,
                            ChatMsgItem *done, const char *callout)
{
    chat_msg_set_callout(card, callout);
    chat_msg_set_callout(done, callout);
    chat_listview_invalidate(tv->lv);
    view_paint(tv, width);
    return view_pixels(tv, width);
}

/* One width/DPI, a card (its row held when `held`) and a settled row:
 * - the call-out adds to both heights, and "" takes it away again to the pixel;
 * - `*lead_ink` and `*whole_ink` get the solid pixels of the lead painted alone
 *   and of the whole call-out: the caller checks that a narrow panel, which
 *   wraps them, paints as many;
 * - a click on the line of the card's row opens that row's details. */
static int callout_config(int width, int dpi, int held, long *lead_ink,
                          long *whole_ink)
{
    int bad = 0;
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_msg_append(&list, CHAT_ITEM_USER, "ask");
    ChatMsgItem *card = chat_msg_append(&list, CHAT_ITEM_COMMAND, "");
    chat_msg_set_command(card, "cat /etc/shadow", CMD_SENSITIVE, held);
    chat_msg_set_batch(card, 1);
    ChatMsgItem *done = chat_msg_append(&list, CHAT_ITEM_COMMAND, "");
    chat_msg_set_command(done, "cat ~/.ssh/id_rsa", CMD_SENSITIVE, 0);
    chat_msg_set_batch(done, 2);
    done->u.cmd.approved = 1;
    done->u.cmd.settled = 1;
    chat_msg_append(&list, CHAT_ITEM_STATUS, "end");

    TestView tv;
    if (!view_open(&tv, &list, width, dpi, 1)) {
        printf("  could not create the windows\n");
        chat_msg_list_clear(&list);
        return 1;
    }
    DWORD *plain = callout_paint(&tv, width, card, done, "");
    const int h_card = card->measured_height, h_done = done->measured_height;
    DWORD *lead = callout_paint(&tv, width, card, done, "Exposes secrets:");
    DWORD *whole = callout_paint(&tv, width, card, done,
                                 "Exposes secrets: reads the environment");
    const int grew = card->measured_height - h_card;
    /* three lines at most, then an ellipsis */
    const int grew_done = done->measured_height - h_done;
    free(callout_paint(&tv, width, card, done,
                       "Exposes secrets: reads the environment; opens a network share: "
                       "files.example.org and another one with a name as long as this"));
    const int most = ns_scale(12, dpi) * 3 * 2;
    if (card->measured_height - h_card < grew || done->measured_height - h_done < grew_done ||
        card->measured_height - h_card > most || done->measured_height - h_done > most) {
        printf("  a long call-out added %d to the card and %d to the settled row\n",
               card->measured_height - h_card, done->measured_height - h_done);
        bad++;
    }
    free(callout_paint(&tv, width, card, done, "Exposes secrets: reads the environment"));
    if (grew <= 0 || done->measured_height <= h_done) {
        printf("  the call-out added %d to the card and %d to the settled row\n",
               grew, done->measured_height - h_done);
        bad++;
    }

    /* A click anywhere on the row's lines opens its details: the strip that does,
     * down one column of the command text, is as tall as all of them. */
    ChatListView *lv = lv_of(tv.lv);
    const int top = item_top_of(lv, card) - lv->scroll_y;
    int strip = 0;
    for (int dy = 0; dy < card->measured_height; dy++) {
        g_detail_cmds = 0;
        g_detail_cmd_id = -1;
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(width / 3, top + dy));
        SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(width / 3, top + dy));
        pump_messages();
        if (g_detail_cmds == 1 && g_detail_cmd_id == card->id) strip++;
    }
    if (width >= 400 && strip != ns_scale(SZ_CTRL_H, dpi) + grew) {
        printf("  %d px of the row open its details, not %d\n", strip,
               ns_scale(SZ_CTRL_H, dpi) + grew);
        bad++;
    }

    DWORD *cleared = callout_paint(&tv, width, card, done, "");
    if (!plain || !lead || !whole || !cleared) {
        printf("  no pixels\n");
        bad++;
    } else {
        const ThemeTokens *tok = &g_win_tokens;
        const COLORREF on_card = theme_cr_of(theme_role_color(
            tok->warning.base, tok->bg_secondary.base, tok->text_main));
        if (diff_rows(plain, cleared, width, 0, tv.height) != 0) {
            printf("  clearing the call-out left something\n");
            bad++;
        }
        *lead_ink = count_colour(lead, width, tv.height, on_card) -
                    count_colour(plain, width, tv.height, on_card);
        *whole_ink = count_colour(whole, width, tv.height, on_card) -
                     count_colour(plain, width, tv.height, on_card);
    }
    free(plain); free(lead); free(whole); free(cleared);
    view_close(&tv);
    chat_msg_list_clear(&list);
    if (bad) printf("  (width %d, dpi %d, held %d)\n", width, dpi, held);
    return bad;
}

/* A text that needs a fourth line ends in an ellipsis. Word by word the line
 * gains the ink of one word, until it is cut: an ellipsis changes the ink by
 * something else there, a bare cut leaves it as the last whole word did. */
int test_chat_select_win_callout_ellipsis(void)
{
    TEST_BEGIN();
    enum { WORDS = 30 };
    const int width = 192;
    ChatMsgList list;
    chat_msg_list_init(&list);
    ChatMsgItem *card = chat_msg_append(&list, CHAT_ITEM_COMMAND, "");
    chat_msg_set_command(card, "cat /etc/shadow", CMD_SENSITIVE, 0);
    chat_msg_set_batch(card, 1);
    TestView tv;
    ASSERT_TRUE(view_open(&tv, &list, width, 96, 1));
    const ThemeTokens *tok = &g_win_tokens;
    const COLORREF ink_colour = theme_cr_of(theme_role_color(
        tok->warning.base, tok->bg_secondary.base, tok->text_main));
    long ink[WORDS] = { 0 };
    char text[CMD_CALLOUT_MAX] = "Exposes secrets:";
    for (int i = 0; i < WORDS; i++) {
        DWORD *px = callout_paint(&tv, width, card, card, text);
        if (px) ink[i] = count_colour(px, width, tv.height, ink_colour);
        free(px);
        (void)snprintf(text + strlen(text), sizeof(text) - strlen(text), " HH");
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    const long word = ink[2] - ink[1];
    int cut = WORDS - 1;
    while (cut > 0 && ink[cut - 1] == ink[WORDS - 1]) cut--;
    ASSERT_TRUE(word > 0);
    ASSERT_TRUE(cut > 3 && cut < WORDS - 1);
    ASSERT_TRUE(ink[cut] != ink[cut - 1] + word);
    TEST_END();
}

int test_chat_select_win_callout_line(void)
{
    TEST_BEGIN();
    /* 128: the panel at its smallest share (AI_DOCK_MIN_PCT) of a 1280 window */
    static const int widths[4] = { 760, 420, 192, 128 };
    static const int dpis[3] = { 96, 144, 192 };
    for (int d = 0; d < 3; d++)
        for (int held = 0; held < 2; held++) {
            long ink[4] = { 0, 0, 0, 0 }, whole[4] = { 0, 0, 0, 0 };
            for (int w = 0; w < 4; w++) {
                int bad = callout_config(MulDiv(widths[w], dpis[d], 96), dpis[d],
                                         held, &ink[w], &whole[w]);
                ASSERT_EQ(bad, 0);
                ASSERT_TRUE(ink[w] > 0);
                ASSERT_EQ((int)ink[w], (int)ink[0]);
                /* wrapped, never cut: every width paints all of it */
                ASSERT_EQ((int)whole[w], (int)whole[0]);
            }
        }
    TEST_END();
}

int test_chat_replay_win_command_and_tool_rows_click(void)
{
    TEST_BEGIN();
    static const char CMD[] = "ls -la /var/replay-probe";
    static const char TOOL_ROW[] =
        "using tool: doc_fetch - https://replay.example/probe";

    AiConversation conv;
    ai_conv_init(&conv, "m");
    ai_conv_add(&conv, AI_ROLE_SYSTEM, "SYSTEM PROMPT");
    ai_conv_add(&conv, AI_ROLE_USER, "go");
    char reply[160];
    snprintf(reply, sizeof(reply), "Checking. [EXEC]%s[/EXEC]", CMD);
    ai_conv_add(&conv, AI_ROLE_ASSISTANT, reply);
    const int idx = conv.msg_count - 1;
    ai_conv_add(&conv, AI_ROLE_USER, "and fetch it");
    AiToolCall call;
    memset(&call, 0, sizeof(call));
    snprintf(call.id, sizeof(call.id), "t1");
    snprintf(call.name, sizeof(call.name), "doc_fetch");
    snprintf(call.input_json, sizeof(call.input_json),
             "{\"url\":\"https://replay.example/probe\"}");
    AiToolResult res;
    memset(&res, 0, sizeof(res));
    snprintf(res.tool_use_id, sizeof(res.tool_use_id), "t1");
    res.content = _strdup("page");
    res.content_len = 4;
    agentic_add_assistant_tool_msg(&conv, "", &call, 1);
    agentic_add_tool_results(&conv, conv.messages[conv.msg_count - 1].tool_calls,
                             &res, 1);
    free(res.content);

    /* The run log: the command batch, as finished, and the approved card. */
    CmdBatchSet set;
    cmd_batch_set_init(&set);
    CmdBatch *cb = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(cb);
    const int ei = chat_approval_add(&cb->q, CMD, CMD_PLATFORM_LINUX);
    ASSERT_TRUE(ei >= 0);
    chat_approval_set_note(&cb->q, ei, "lists the folder");
    cb->q.entries[ei].status = APPROVE_COMPLETED;
    cb->reply_msg = idx;
    const AiMessage *rm = &conv.messages[idx];
    cb->reply_hash = cmd_run_log_reply_hash(ai_msg_content(rm), rm->content_len,
                                            NULL, 0);
    CmdRunLog log;
    cmd_run_log_init(&log);
    ASSERT_EQ(cmd_run_log_record(&log, cb, cb->reply_hash, 0), 0);
    CmdBatch *tb = cmd_batch_add(&set, NULL, NULL);
    ASSERT_NOT_NULL(tb);
    tb->tool_stream_id = 4;
    tb->tool_gen = 1;
    snprintf(tb->tool_call_id, sizeof(tb->tool_call_id), "t1");
    ASSERT_TRUE(chat_approval_add_tool(&tb->q, TOOL_ROW,
                                       "Address to fetch:\nhttps://replay.example/probe",
                                       CMD_READ) >= 0);
    chat_approval_approve(&tb->q, 0);
    ASSERT_EQ(cmd_run_log_record_tool(&log, tb, (int)TOOL_DECISION_APPROVED), 0);

    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_rebuild_replay(&list, &conv, NULL, 0, &log, NULL);
    ChatMsgItem *cmd_row = NULL, *tool_row = NULL;
    for (ChatMsgItem *it = list.head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND) {
            if (it->u.cmd.tool) tool_row = it; else cmd_row = it;
        }
    ASSERT_NOT_NULL(cmd_row);
    ASSERT_NOT_NULL(tool_row);

    TestView tv;
    ASSERT_TRUE(view_open_h(&tv, &list, REPLAY_W, REPLAY_H, 96, 1));
    view_paint(&tv, REPLAY_W);
    ASSERT_TRUE(cmd_row->measured_height > 0);
    ASSERT_TRUE(tool_row->measured_height > 0);

    int cx = -1, tx = -1;
    ASSERT_TRUE(probe_command_row(&tv, cmd_row, CMD, &cx, &tx));
    ASSERT_TRUE(probe_command_row(&tv, tool_row, TOOL_ROW, &cx, &tx));

    view_close(&tv);
    chat_msg_list_clear(&list);
    cmd_run_log_free(&log);
    cmd_batch_set_free(&set);
    ai_conv_reset(&conv);
    TEST_END();
}

/* ---- Task 8: a settings card and the Undo row (spec 6.6) --------------------
 * The card paints in two tones (B the ordinary card, C with the warning
 * intent's border), its two buttons post the existing card commands, and the
 * "Settings changed" row carries an Undo button whose hit is the painted
 * rect. The same under two themes. */

#define SC_W 760
#define SC_H 900

typedef struct { ChatMsgItem *user, *card, *status; } SettingsFix;

/* Paint into a memory DC and report whether `want` is on the row y of the
 * card's left border (x 4..40). */
static int paint_has_border(TestView *tv, int width, int y, COLORREF want)
{
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, width, tv->height);
    HGDIOBJ old = SelectObject(mem, bmp);
    SendMessageA(tv->lv, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT);
    int found = 0;
    for (int x = 4; x < 40 && !found; x++)
        if (GetPixel(mem, x, y) == want) found = 1;
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(NULL, screen);
    return found;
}

static void settings_fixture(ChatMsgList *list, CmdBatchSet *set, int tone,
                             SettingsFix *f)
{
    chat_msg_list_init(list);
    cmd_batch_set_init(set);
    f->user = chat_msg_append(list, CHAT_ITEM_USER, "turn on auto-approve");
    CmdBatch *b = cmd_batch_add(set, NULL, NULL);
    b->tool_stream_id = 5;
    b->tool_gen = 1;
    b->settings_card = 1;
    b->settings_tone = tone;
    if (tone == CHAT_SETTINGS_TONE_WIDENS)
        snprintf(b->settings_opening, sizeof b->settings_opening, "%s",
                 "This lets the AI do more:");
    chat_approval_add_tool(&b->q, "Change settings: turn on Auto-approve at Write",
                           "Auto-approve on at Write: commands run at once.", CMD_READ);
    chat_msg_append_batch_items(list, b);
    f->card = f->user->next;
    f->status = chat_msg_append(list, CHAT_ITEM_STATUS,
                                "Settings changed: Font Size 10 -> 14");
    chat_msg_set_undo(f->status, "call-1", CHAT_UNDO_SHOWN);
}

static int settings_card_run(int theme, int dpi, int tone)
{
    int bad = 0;
    ChatMsgList list;
    CmdBatchSet set;
    SettingsFix f;
    settings_fixture(&list, &set, tone, &f);
    TestView tv;
    if (!view_open_h(&tv, &list, SC_W, SC_H * dpi / 96, dpi, 1)) return 1;
    ui_theme_resolve(ui_theme_get(theme), &g_win_tokens);
    chat_listview_set_theme(tv.lv, ui_theme_get(theme));
    view_paint(&tv, SC_W);
    ChatListView *lv = lv_of(tv.lv);

    /* the card item is a settings card and the rebuild kept its opening */
    if (!f.card->u.cmd.settings || f.card->u.cmd.settings_tone != tone ||
        (tone == CHAT_SETTINGS_TONE_WIDENS) != (f.card->u.cmd.settings_opening[0] != '\0')) {
        printf("  card flags: settings %d tone %d opening \"%s\"\n",
               f.card->u.cmd.settings, f.card->u.cmd.settings_tone,
               f.card->u.cmd.settings_opening);
        bad++;
    }

    /* the border: the warning token for tone C, the ordinary card border for B */
    const int mid = item_top_of(lv, f.card) - lv->scroll_y + f.card->measured_height / 2;
    const unsigned want_c = tone == CHAT_SETTINGS_TONE_WIDENS
        ? g_win_tokens.warning.base : g_win_tokens.border;
    const COLORREF want = theme_rgb(want_c);
    const COLORREF other = theme_rgb(tone == CHAT_SETTINGS_TONE_WIDENS
        ? g_win_tokens.border : g_win_tokens.warning.base);
    if (!paint_has_border(&tv, SC_W, mid, want)) {
        printf("  theme %d tone %d: the expected border colour is not painted\n", theme, tone);
        bad++;
    }
    if (want != other && paint_has_border(&tv, SC_W, mid, other)) {
        printf("  theme %d tone %d: the other tone's border colour is painted\n", theme, tone);
        bad++;
    }

    /* Don't apply (left) and Apply (right): the first clicks that post each command */
    const int top = item_top_of(lv, f.card) - lv->scroll_y;
    int deny_x = -1, apply_x = -1, apply_y = -1;
    for (int y = top + f.card->measured_height - 4; y > top + f.card->measured_height / 2 &&
                                                    (deny_x < 0 || apply_x < 0); y -= 3)
        for (int x = 2; x < SC_W && (deny_x < 0 || apply_x < 0); x += 3) {
            g_apply_cmds = g_deny_cmds = 0;
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x, y));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(x, y));
            pump_messages();
            if (deny_x < 0 && g_deny_cmds == 1) deny_x = x;
            if (apply_x < 0 && g_apply_cmds == 1) { apply_x = x; apply_y = y; }
        }
    if (deny_x < 0 || apply_x < 0 || deny_x >= apply_x) {
        printf("  buttons: Don't apply x %d, Apply x %d (y %d)\n", deny_x, apply_x, apply_y);
        bad++;
    }

    /* the Undo row: its button is a recorded rect, and a click on it posts the item id */
    if (lv->n_undo_hits != 1 || lv->undo_hits[0].item_id != f.status->id) {
        printf("  undo hits: %d\n", lv->n_undo_hits);
        bad++;
    } else {
        const RECT r = lv->undo_hits[0].rc;
        const int top_s = item_top_of(lv, f.status) - lv->scroll_y;
        if (r.top < top_s || r.bottom > top_s + f.status->measured_height ||
            r.right > SC_W || r.left < SC_W / 2) {
            printf("  undo rect %ld,%ld-%ld,%ld outside the row (top %d h %d)\n", r.left, r.top,
                   r.right, r.bottom, top_s, f.status->measured_height);
            bad++;
        }
        const int cx = (int)(r.left + r.right) / 2, cy = (int)(r.top + r.bottom) / 2;
        g_undo_cmds = 0;
        g_undo_cmd_id = -1;
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(cx, cy));
        SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(cx, cy));
        pump_messages();
        if (g_undo_cmds != 1 || (int)g_undo_cmd_id != f.status->id) {
            printf("  undo click posted %d (id %d)\n", g_undo_cmds, (int)g_undo_cmd_id);
            bad++;
        }
        /* the row measures what it paints, with the button and without */
        if (f.status->painted_height != f.status->measured_height) {
            printf("  status row: measured %d, painted %d\n", f.status->measured_height,
                   f.status->painted_height);
            bad++;
        }
        /* after Undo: the button goes, the text becomes the Undo row's, a click does nothing */
        chat_msg_set_text(f.status, "Undone: Font Size 14 -> 10");
        chat_msg_set_undo(f.status, NULL, CHAT_UNDO_DONE);
        chat_listview_invalidate(tv.lv);
        view_paint(&tv, SC_W);
        if (lv->n_undo_hits != 0) { printf("  undo hit left after Undo\n"); bad++; }
        g_undo_cmds = 0;
        SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(cx, cy));
        SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(cx, cy));
        pump_messages();
        if (g_undo_cmds != 0) { printf("  a click after Undo posted\n"); bad++; }
        if (f.status->painted_height != f.status->measured_height) {
            printf("  status row after: measured %d, painted %d\n", f.status->measured_height,
                   f.status->painted_height);
            bad++;
        }
    }
    view_close(&tv);
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    return bad;
}

int test_clv_settings_card_paint(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(ns_icons_init());           /* GDI+, or no box is drawn */
    for (int theme = 0; theme < 2; theme++) {
        ASSERT_EQ(settings_card_run(theme, 96, 1), 0);
        ASSERT_EQ(settings_card_run(theme, 96, CHAT_SETTINGS_TONE_WIDENS), 0);
    }
    ASSERT_EQ(settings_card_run(0, 144, CHAT_SETTINGS_TONE_WIDENS), 0);
    ns_icons_shutdown();
    TEST_END();
}

/* The box round commands at work: the colour of bg_secondary from the first row
 * to the last, between them too, and also when the first is scrolled away;
 * gone once the last command is done. */
static int cmd_box_run(int theme, int dpi)
{
    int bad = 0;
    ChatMsgList list;
    chat_msg_list_init(&list);
    chat_msg_append(&list, CHAT_ITEM_USER, "restart nginx");
    ChatMsgItem *row[3];
    for (int i = 0; i < 3; i++) {
        row[i] = chat_msg_append(&list, CHAT_ITEM_COMMAND, "");
        chat_msg_set_command(row[i], "nginx -t", CMD_READ, 0);
        chat_msg_set_batch(row[i], 7);
        row[i]->u.cmd.approved = 1;
        row[i]->u.cmd.settled = 1;
        row[i]->u.cmd.run = i == 0 ? CHAT_RUN_DONE : i == 1 ? CHAT_RUN_RUNNING
                                                            : CHAT_RUN_NONE;
    }
    const int width = 400 * dpi / 96;
    TestView tv;
    if (!view_open_h(&tv, &list, width, 400 * dpi / 96, dpi, 1)) return 1;
    ui_theme_resolve(ui_theme_get(theme), &g_win_tokens);
    chat_listview_set_theme(tv.lv, ui_theme_get(theme));
    chat_listview_invalidate(tv.lv);
    ChatListView *lv = lv_of(tv.lv);
    const DWORD in = g_win_tokens.bg_secondary.base, out_c = g_win_tokens.bg_primary.base;
    const int x = 22 * dpi / 96;    /* inside the box, left of the text */
    const int top = item_top_of(lv, row[0]) - lv->scroll_y;
    const int bot = item_top_of(lv, row[2]) - lv->scroll_y + row[2]->measured_height;
    const int gap = item_top_of(lv, row[1]) - lv->scroll_y - lv->msg_gap / 2;
    DWORD *px = view_pixels(&tv, width);
    if (!px) bad++;
    else {
        #define PX(y) (px[(y) * width + x] & 0xFFFFFF)
        if (PX(top + 4) != in || PX(gap) != in || PX(bot - 4) != in) {
            printf("  theme %d dpi %d: box %06lX %06lX %06lX\n", theme, dpi,
                   PX(top + 4), PX(gap), PX(bot - 4));
            bad++;
        }
        if (PX(top - 3) != out_c || PX(bot + 3) != out_c) bad++;
        if ((px[(top) * width + 16 * dpi / 96] & 0xFFFFFF) == in) bad++;  /* round corner */
        free(px);
    }

    /* the first row above the view: the box is still under the others */
    lv->stick_to_bottom = 0;
    lv->scroll_y = item_top_of(lv, row[2]) - 2;
    px = view_pixels(&tv, width);
    if (!px) bad++;
    else {
        if (PX(row[2]->measured_height / 2 + 2) != in &&
            lv->sticky_bottom <= row[2]->measured_height / 2 + 2) bad++;
        free(px);
    }

    /* done: one folded line, no box */
    row[1]->u.cmd.run = row[2]->u.cmd.run = CHAT_RUN_DONE;
    lv->scroll_y = 0;
    chat_listview_invalidate(tv.lv);
    px = view_pixels(&tv, width);
    if (!px) bad++;
    else {
        for (int y = 0; y < tv.height; y++)
            if (PX(y) == in) { bad++; break; }
        #undef PX
        free(px);
    }
    if (row[0]->u.cmd.fold != CHAT_FOLD_CLOSED) bad++;
    view_close(&tv);
    chat_msg_list_clear(&list);
    return bad;
}

int test_clv_cmd_box_while_running(void)
{
    TEST_BEGIN();
    ASSERT_TRUE(ns_icons_init());           /* GDI+, or no box is drawn */
    for (int theme = 0; theme < NUM_UI_THEMES; theme++) {
        ASSERT_EQ(cmd_box_run(theme, 96), 0);
        ASSERT_EQ(cmd_box_run(theme, 144), 0);
    }
    ns_icons_shutdown();
    TEST_END();
}

/* A settings card of three changes has no tick boxes: a click where a box would
 * sit changes nothing, every row stays as it was, and Apply stays enabled (it
 * applies the whole card; Don't apply none of it, spec 6.3). */
int test_clv_settings_multirow_card_has_no_tick_boxes(void)
{
    TEST_BEGIN();
    ChatMsgList list;
    CmdBatchSet set;
    chat_msg_list_init(&list);
    cmd_batch_set_init(&set);
    chat_msg_append(&list, CHAT_ITEM_USER, "tidy up");
    CmdBatch *b = cmd_batch_add(&set, NULL, NULL);
    b->tool_stream_id = 5;
    b->tool_gen = 1;
    b->settings_card = 1;
    b->settings_tone = 1;
    ASSERT_TRUE(chat_approval_add_tool(&b->q, "Change settings: raise approval to Write", "d1", CMD_READ) >= 0);
    ASSERT_TRUE(chat_approval_add_tool(&b->q, "Change settings: font size 14", "d2", CMD_READ) >= 0);
    ASSERT_TRUE(chat_approval_add_tool(&b->q, "Change settings: colour scheme", "d3", CMD_READ) >= 0);
    chat_msg_append_batch_items(&list, b);
    ChatMsgItem *rows[3];
    int nrows = 0;
    for (ChatMsgItem *it = list.head; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND && nrows < 3) rows[nrows++] = it;
    ASSERT_EQ(nrows, 3);

    TestView tv;
    ASSERT_TRUE(view_open_h(&tv, &list, SC_W, SC_H, 96, 1));
    view_paint(&tv, SC_W);
    ChatListView *lv = lv_of(tv.lv);
    const int top = item_top_of(lv, rows[0]) - lv->scroll_y;
    const int bottom = top + rows[0]->measured_height;

    /* every point of the card's left strip, where a tick box would sit */
    g_apply_cmds = g_deny_cmds = 0;
    int changed = 0;
    for (int y = top; y < bottom; y += 2)
        for (int x = 0; x < 90; x += 2) {
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x, y));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(x, y));
            /* after every click, not only at the end: two toggles would cancel out */
            for (int i = 0; i < 3; i++)
                if (rows[i]->u.cmd.selected != 1 || rows[i]->u.cmd.approved != -1) changed++;
        }
    pump_messages();
    ASSERT_EQ(changed, 0);
    ASSERT_EQ(g_apply_cmds, 0);
    ASSERT_EQ(g_deny_cmds, 0);

    /* Apply is still there and posts the one answer for the whole card */
    int apply_x = -1;
    for (int y = bottom - 4; y > bottom - 80 && apply_x < 0; y -= 3)
        for (int x = SC_W - 4; x > SC_W / 2 && apply_x < 0; x -= 3) {
            g_apply_cmds = 0;
            SendMessageA(tv.lv, WM_LBUTTONDOWN, MK_LBUTTON, pt(x, y));
            SendMessageA(tv.lv, WM_LBUTTONUP, 0, pt(x, y));
            pump_messages();
            if (g_apply_cmds == 1) apply_x = x;
        }
    ASSERT_TRUE(apply_x > 0);
    for (int i = 0; i < 3; i++) ASSERT_EQ(rows[i]->u.cmd.selected, 1);

    view_close(&tv);
    chat_msg_list_clear(&list);
    cmd_batch_set_free(&set);
    TEST_END();
}

/* The risk tag is a fixed width in the card (ns_layout.c): every level's word
 * fits it, clear of the pill's ends, in the panel's own small font (Segoe UI
 * 8 pt bold, ai_chat.c) at every DPI and in the narrowest card the tag still
 * has room in. */
int test_chat_select_win_risk_tag_words_fit(void)
{
    TEST_BEGIN();
    static const int dpis[] = { 96, 120, 144, 168, 192, 240, 288 };
    static const int cards[] = { 600, 320, 200, 140 };
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    int have_face = 0;
    for (size_t d = 0; d < sizeof dpis / sizeof dpis[0]; d++) {
        const int dpi = dpis[d];
        HFONT f = make_font(8, dpi, FW_BOLD, "Segoe UI");
        HGDIOBJ old = SelectObject(dc, f);
        char face[64] = "";
        GetTextFaceA(dc, (int)sizeof face, face);
        if (strcmp(face, "Segoe UI") == 0) have_face = 1;
        for (size_t c = 0; have_face && c < sizeof cards / sizeof cards[0]; c++) {
            NsRect r = { 0, 0, ns_scale(cards[c], dpi), 800 };
            int widths[1] = { 5000 };
            ApprovalCardLayout l;
            approval_card_layout(r, 1, widths, NULL, NULL, ns_scale(16, dpi), dpi, &l);
            for (int k = CMD_READ; k <= CMD_CRITICAL; k++) {
                const char *word = chatlv_safety_tag_text((CmdSafetyLevel)k);
                SIZE sz = { 0, 0 };
                GetTextExtentPoint32A(dc, word, (int)strlen(word), &sz);
                int room = l.rows[0].tag.w - 2 * ns_scale(SP_XS, dpi);
                if (sz.cx > room)
                    printf("  %s is %ld px in a tag with room for %d (%d dpi)\n",
                           word, (long)sz.cx, room, dpi);
                ASSERT_TRUE(sz.cx <= room);
            }
        }
        SelectObject(dc, old);
        DeleteObject(f);
    }
    DeleteDC(dc);
    if (!have_face) TEST_SKIP("no Segoe UI here");
    ASSERT_STR_EQ(chatlv_safety_tag_text(CMD_SENSITIVE), "SENSITIVE");
    TEST_END();
}

#endif /* _WIN32 */
