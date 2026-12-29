/* src/ui/chat_listview.c — Owner-drawn chat message list with virtual scroll.
 *
 * Registers a custom window class "NutshellChatList" that paints ChatMsgItem
 * entries using GDI.  Scroll state is maintained internally; the parent only
 * needs to call chat_listview_invalidate() when the underlying list changes.
 */

#ifdef _WIN32

#include "chat_listview.h"
#include "chat_activity.h"
#include "resource.h"
#include "custom_scrollbar.h"
#include "dpi_util.h"
#include "md_render.h"
#include "icons.h"
#include "ns_draw.h"
#include "ns_key.h"
#include "ns_scale.h"
#include "ns_type.h"
#include "ns_layout.h"
#include "ns_tokens.h"
#include "ns_hover.h"
#include "ns_tip.h"
#include "cmd_policy.h"
#include "ns_reduced_motion.h"
#include "chat_approval.h"
#include "chat_msg.h"
#include "chat_turn.h"
#include "tool_decision.h"
#include "clipboard.h"
#include "md_blocks.h"
#include "ai_panel_layout.h"
#include "ai_panel_states.h"
#include "ai_prompt.h"
#include "ns_font.h"
#include "stick_scroll.h"
#include "thinking_mode.h"
#include "theme.h"
#include "main_chord_win.h"
#include "chat_exec.h"
#include "chat_copy.h"
#include "grapheme.h"
#include "selection.h"
#include "chat_cursor.h"
#include "text_runs.h"
#include "secure_zero.h"
#include <windowsx.h>
#include <commctrl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ── Window class name ──────────────────────────────────────────────── */

static const char *CHATLIST_CLASS = "NutshellChatList";

/* ── Colour helper: theme stores 0x00RRGGBB, GDI wants 0x00BBGGRR ── */

#define RGB_FROM_THEME(c) \
    RGB(((c) >> 16) & 0xFF, ((c) >> 8) & 0xFF, (c) & 0xFF)

/* ── DPI-aware pixel scaling ────────────────────────────────────────── */

/* Integer DPI for ns_scale()/ns_draw_*() calls; ChatListView only keeps a
 * float dpi_scale (1.0 = 96 DPI) today. The old CLV_SCALE(lv, px) macro has
 * been replaced throughout by ns_scale(px, CLV_DPI(lv)) -- the one
 * DPI-scaling helper for the whole UI (Design-System Foundation, task 10). */
#define CLV_DPI(lv) ((int)((lv)->dpi_scale * 96.0f + 0.5f))

/* ── Base layout constants (96 DPI) ─────────────────────────────────── */

#define BASE_MSG_GAP      12
#define BASE_USER_PAD_H   10
#define BASE_USER_PAD_V    8
#define BASE_AI_INDENT    30
#define BASE_CODE_PAD      6
#define BASE_ICON_SIZE    20   /* AI avatar circle diameter */
#define BASE_SIDE_PAD      8   /* Left/right margin for the whole panel */

/* The Thinking disclosure's row/chevron/label/summary/body geometry comes
 * from ai_panel_layout's thinking_layout() (Design-System Foundation +
 * AI Assist Panel, task 1/2) — see build_thinking_layout() below. */

/* ── Command container chrome constants (96 DPI) ─────────────────────
 * Row/tag/button/gap sizing for the approval card itself now comes from
 * ns_layout's approval_card_layout(); only the outer container chrome
 * (border box, scrollbar) is still local to this file. */

#define BASE_SCROLLBAR_W    6   /* Custom scrollbar width */

/* Colours for the approval card and chat text now come from ns_tokens()
 * (Design-System Foundation, task 5) — see paint_cmd_row/paint_cmd_container
 * and draw_ai_text_with_exec/paint_activity_indicator below. */

/* Height of the inline activity indicator line (96 DPI base) */
#define BASE_ACTIVITY_H   28
#define BASE_DOT_SIZE       8

/* ── ns_hover element ids ─────────────────────────────────────────────
 * One NsHover per list view (lv->hover) tracks every painted, clickable
 * element: approval-card rows, the card-wide Deny all / Run N selected
 * actions, the [Retry] link in the activity indicator, and every AI
 * item's Thinking disclosure row. Ids are shared between paint (which
 * knows what it just drew) and the hover hit-test (which re-derives the
 * same geometry via approval_card_layout/approval_card_hit or
 * build_thinking_layout() -- see chatlv_hover_hit() / chatlv_hover_rect_for_id()
 * below), so the two can never drift apart.
 *
 * Pending command batches: any number of command containers can be
 * showing at once (one per run of consecutive unsettled command items
 * sharing a batch id -- see cmd_container_measure()), so a row/card-action
 * id must also say *which* container it belongs to. That's `ci`, a 0-based
 * "container index" counting containers in list order (oldest first) --
 * NOT the batch id, which is unbounded over a session's lifetime; ci is
 * bounded by how many containers can ever be showing simultaneously
 * (CmdBatchSet caps live batches at CMD_BATCH_MAX = 8), well under
 * CLV_CMD_MAX_CONTAINERS below. cmd_container_at_y() assigns ci while
 * walking containers for a hit-test; cmd_container_by_index() looks one
 * back up from ci alone (chatlv_hover_rect_for_id(), recomputing the rect
 * of a container that may no longer be under the cursor).
 *
 *   row element     -> CLV_CMD_ROW_HIT_ID(ci, row, hit), hit is HIT_TAG/
 *                      HIT_TEXT/HIT_CHECKBOX
 *   card action     -> CLV_CMD_CARD_HIT_ID(ci, hit), hit is HIT_DENY_ALL/
 *                      HIT_RUN_SELECTED (no row -- approval_card_hit
 *                      reports -1)
 *   [Retry] link    -> CLV_HOVER_RETRY, clear of every CLV_CMD_* id
 *                      (ci < CLV_CMD_MAX_CONTAINERS bounds that range)
 *   Thinking row    -> CLV_THINK_HOVER_ID(item->id), clear of every id above
 *                      (ChatMsgItem ids are unique and only ever grow, so a
 *                      fixed base above CLV_HOVER_RETRY never collides)
 *
 * Within a container's CLV_CMD_CONTAINER_STRIDE-wide slot, the low 4 bits
 * are always the HIT_* type (row and card-action hits never overlap
 * numerically, same as the single-container v1 scheme this replaces), so
 * `id % CLV_CMD_ROW_SLOTS` still reads off the hit type regardless of
 * which container or row produced it -- see chatlv_hit_is_actionable(). */
#define CLV_CMD_ROW_SLOTS         16   /* room for HIT_* (0..6) */
#define CLV_CMD_CONTAINER_STRIDE  ((APPROVAL_MAX_CMDS + 1) * CLV_CMD_ROW_SLOTS)
#define CLV_CMD_MAX_CONTAINERS    16   /* generous cap; CMD_BATCH_MAX (8) bounds reality */
#define CLV_CMD_ROW_HIT_ID(ci, row, hit) \
    ((ci) * CLV_CMD_CONTAINER_STRIDE + (row) * CLV_CMD_ROW_SLOTS + (hit))
#define CLV_CMD_CARD_HIT_ID(ci, hit) \
    ((ci) * CLV_CMD_CONTAINER_STRIDE + APPROVAL_MAX_CMDS * CLV_CMD_ROW_SLOTS + (hit))
#define CLV_CMD_ID_CEILING        (CLV_CMD_MAX_CONTAINERS * CLV_CMD_CONTAINER_STRIDE)
#define CLV_HOVER_RETRY           CLV_CMD_ID_CEILING
#define CLV_THINK_HOVER_BASE      (CLV_HOVER_RETRY + 1)
#define CLV_THINK_HOVER_ID(iid)   (CLV_THINK_HOVER_BASE + (iid))

/* Empty/no-key/no-session state (ai_panel_states.h) -- three suggestion
 * chips or a single action button, painted by paint_empty_state() only
 * when the message list has zero items. No other painted element can
 * exist while this one shows (the list is empty), so a dedicated range
 * far above every id above never collides with it. */
#define CLV_STATE_CHIP_BASE      0x10000
#define CLV_STATE_CHIP_HIT(i)    (CLV_STATE_CHIP_BASE + (i))
#define CLV_STATE_BUTTON_HIT     (CLV_STATE_CHIP_BASE + 100)

/* Two more ranges, far above every id above (the Thinking range is
 * CLV_THINK_HOVER_BASE + item id and item ids only ever grow, so nothing
 * "just above" it is safe; it would reach 0x20000000 only after half a
 * billion items):
 *
 *   settled command row -> CLV_SETTLED_HIT_ID(item id, HIT_*)
 *                          = 0x20000000 + item id * 16 + hit. The hit type
 *                          is the low 4 bits (HIT_COPY is 9, so the spec's
 *                          "* 8" would not have fitted). Unique for item
 *                          ids below 0x2000000 (33 million); the range ends
 *                          where the next one starts.
 *   code-block copy glyph -> CLV_CODE_COPY_ID(item id, block)
 *                          = 0x40000000 + item id * 16 + block, block 0..15.
 *                          Unique for item ids below 0x3FFFFFF (67 million),
 *                          which keeps the id inside a signed int. Blocks
 *                          past the 15th in one reply get no glyph.
 *
 *   Read aloud button     -> CLV_READ_BTN_ID(item id)
 *                          = 0x60000000 + item id, for item ids below
 *                          CLV_ITEM_ID_LIMIT. The code-copy decode has no
 *                          upper bound, so this range is always tested
 *                          BEFORE it.
 *
 * All are decoded by chatlv_hover_hit/chatlv_hover_rect_for_id and are
 * always actionable (hand cursor). */
#define CLV_SETTLED_HIT_BASE      0x20000000
#define CLV_SETTLED_HIT_ID(iid, hit) \
    (CLV_SETTLED_HIT_BASE + (iid) * 16 + (hit))
#define CLV_CODE_COPY_BASE        0x40000000
#define CLV_CODE_BLOCKS_PER_ITEM  16
/* Item ids at or above this get no settled/code ids (see the bounds above);
 * far beyond anything one session reaches. */
#define CLV_ITEM_ID_LIMIT         0x2000000
#define CLV_CODE_COPY_ID(iid, blk) \
    (CLV_CODE_COPY_BASE + (iid) * CLV_CODE_BLOCKS_PER_ITEM + (blk))
#define CLV_READ_BTN_BASE         0x60000000
/* A turn button is shown (measured and painted) only for an item id a hit
 * can be recorded for. */
#define clv_read_btn_shown(it) \
    ((it)->u.ai.turn_btn && (it)->id >= 0 && (it)->id < CLV_ITEM_ID_LIMIT)
#define CLV_READ_BTN_ID(iid)      (CLV_READ_BTN_BASE + (iid))
/*   Undo button on a "Settings changed" row -> CLV_UNDO_BTN_ID(item id)
 *                          = 0x70000000 + item id; tested BEFORE the read
 *                          range (its decode has no upper bound). */
#define CLV_UNDO_BTN_BASE         0x70000000
#define CLV_UNDO_BTN_ID(iid)      (CLV_UNDO_BTN_BASE + (iid))

/* Geometry for the empty/no-key/no-session state, shared by
 * paint_empty_state() and chatlv_empty_state_hit()/
 * chatlv_hover_rect_for_id() so painting and hit-testing never drift
 * apart. Built fresh from ai_panel_state()/ai_panel_state_body() on every
 * call -- cheap, and always correct after a resize or state change. */
typedef struct {
    RECT icon;
    RECT title;
    RECT body;
    int  is_button;   /* 1 = single action button (NO_KEY/NO_SESSION) */
    RECT button;
    int  n_chips;     /* 0..3, only when !is_button (AI_STATE_EMPTY) */
    RECT chip[3];
} EmptyStateLayout;

/* ── Forward declarations ───────────────────────────────────────────── */

static LRESULT CALLBACK ChatListWndProc(HWND, UINT, WPARAM, LPARAM);
static void     recalc_layout(ChatListView *lv);
static void     recalc_dpi_constants(ChatListView *lv);
static void     update_scrollbar(ChatListView *lv);
static void     clv_held_tip_hide(ChatListView *lv);
static int      measure_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                             int width);
static int      paint_user_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                                RECT *rc, int pinned);
static int      paint_ai_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                               RECT *rc);
static int      paint_cmd_container(ChatListView *lv, HDC hdc,
                                    ChatMsgItem *first, int container_idx,
                                    RECT *rc);
static void     build_thinking_layout(ChatListView *lv, HDC hdc,
                              ChatMsgItem *item, int box_left, int box_right,
                              int content_top, ThinkingLayout *out,
                              int *out_full_body_h);
static void     paint_cmd_row(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                              const ApprovalRowLayout *row, int container_idx,
                              int row_idx);
static int      paint_cmd_settled_row(ChatListView *lv, HDC hdc,
                              ChatMsgItem *item, RECT *rc);
static int      paint_status_item(ChatListView *lv, HDC hdc,
                                  ChatMsgItem *item, RECT *rc);
static void     build_empty_state_layout(ChatListView *lv, HDC hdc,
                                         const RECT *client_rc,
                                         EmptyStateLayout *out);
static void     paint_empty_state(ChatListView *lv, HDC hdc,
                                  const RECT *client_rc);
static int      chatlv_empty_state_hit(ChatListView *lv, int mx, int my,
                                       RECT *out_rc);
static int      chatlv_list_empty(const ChatListView *lv);
static int      clv_sel_ordered(const ChatListView *lv, ChatSelPos *a,
                                ChatSelPos *b);

/* command_index_of and is_last_command removed — no longer needed
 * with the container-based command rendering approach. is_first_command()
 * (v1's single-container "is this the container" check) is gone too: with
 * multiple containers, any unsettled command item that survived the h==0
 * skip already *is* its container's first item by construction (see
 * recalc_layout's Pass 2 and cmd_container_measure() below) -- no extra
 * list walk needed to confirm it. */

/* ── UTF-8 → UTF-16 helper (caller must free returned buffer) ───── */

static wchar_t *utf8_to_wide(const char *utf8, int *out_len)
{
    if (!utf8 || !*utf8) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (len <= 0) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    wchar_t *buf = (wchar_t *)malloc((size_t)len * sizeof(wchar_t));
    if (!buf) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, buf, len);
    if (out_len) *out_len = len - 1;   /* exclude NUL */
    return buf;
}

/* ── Draw multiline text (UTF-8 source) and return height ────────── */

static int draw_text_utf8(HDC hdc, const char *text, RECT *rc, UINT flags)
{
    int wlen;
    wchar_t *w = utf8_to_wide(text, &wlen);
    if (!w) return 0;
    int h = DrawTextW(hdc, w, wlen, rc, flags);
    free(w);
    return h;
}

/* ── Fonts and text widths shared by measure and paint ─────────────── */

static HFONT clv_font(const ChatListView *lv)
{
    return lv->hFont ? lv->hFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}

static HFONT clv_mono(const ChatListView *lv)
{
    return lv->hMonoFont ? lv->hMonoFont
                         : (HFONT)GetStockObject(ANSI_FIXED_FONT);
}

static HFONT clv_small(const ChatListView *lv)
{
    return lv->hSmallFont ? lv->hSmallFont
                          : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}

/* Text widths at list width `width` (the client width). One function per
 * item kind, called by measure_item() and by the paint routine alike, so
 * the layouter always measures at the width it paints at. */
static int clv_user_text_w(const ChatListView *lv, int width)
{
    int text_w = (width * 3) / 4 - 2 * lv->user_pad_h;
    return text_w < 40 ? 40 : text_w;
}

static int clv_status_text_w(const ChatListView *lv, int width)
{
    int text_w = width - 4 * ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    return text_w < 40 ? 40 : text_w;
}

/* The Undo button of a "Settings changed" row (small, at the row's right). */
static int clv_undo_shown(const ChatMsgItem *item)
{
    return item->type == CHAT_ITEM_STATUS &&
           item->u.status.undo_state == CHAT_UNDO_SHOWN &&
           item->id >= 0 && item->id < CLV_ITEM_ID_LIMIT;
}

static int clv_undo_btn_w(const ChatListView *lv)
{
    return ns_scale(SZ_ICON * 2 + SP_SM, CLV_DPI(lv));
}

static int clv_undo_btn_h(const ChatListView *lv)
{
    return ns_scale(SZ_TAG_H, CLV_DPI(lv)) + ns_key_depth(CLV_DPI(lv));   /* face + lip + shadow */
}

/* A status row's text width: the row's, less the Undo button and its gap. */
static int clv_status_item_w(const ChatListView *lv, const ChatMsgItem *item, int width)
{
    int w = clv_status_text_w(lv, width);
    if (clv_undo_shown(item)) {
        w -= clv_undo_btn_w(lv) + ns_scale(SP_SM, CLV_DPI(lv));
        if (w < 40) w = 40;
    }
    return w;
}

/* A status row's height: its text and 8 px of slack, never under the button's. */
static int clv_status_item_h(const ChatListView *lv, const ChatMsgItem *item, int text_h)
{
    int h = text_h + ns_scale(8, CLV_DPI(lv));
    if (clv_undo_shown(item)) {
        int bh = clv_undo_btn_h(lv) + ns_scale(SP_XS, CLV_DPI(lv));
        if (h < bh) h = bh;
    }
    return h;
}

static int clv_ai_text_w(const ChatListView *lv, int width)
{
    int text_w = width - lv->ai_indent - 3 * ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    return text_w < 40 ? 40 : text_w;
}

/* MD_MODE_PLAIN height of `text` at `width` in `font`. */
static int clv_plain_height(const ChatListView *lv, HDC hdc, const char *text,
                            int width, HFONT font)
{
    return md_render_ex(hdc, text ? text : "", 0, 0, width, font, font, font,
                        lv->theme, MD_MODE_PLAIN, 0, 0, NULL, NULL);
}

/* The first `n` bytes of `text` as a NUL-terminated string for the layouter:
 * `text` itself when n covers it all, else a malloc'd copy the caller frees
 * through *owned. NULL on allocation failure. */
static const char *clv_text_prefix(const char *text, size_t n, char **owned)
{
    *owned = NULL;
    if (strlen(text) <= n) return text;
    char *c = (char *)malloc(n + 1);
    if (!c) return NULL;
    memcpy(c, text, n);
    c[n] = '\0';
    *owned = c;
    return c;
}

/* The Thinking text a mode shows: compact ends at the last non-blank text
 * (a reasoning that ends in newlines would otherwise show blank last lines);
 * the open box shows everything. */
static size_t clv_think_shown_len(const char *tt, ThinkMode mode)
{
    size_t n = strlen(tt);
    return think_mode_follows_tail(mode) ? think_trimmed_len(tt, n) : n;
}

/* ── Safety tag colour ──────────────────────────────────────────────── */

/* Safety tag chip colours, from ns_tokens() per the design spec's table:
 * READ -> text_dim, SENSITIVE -> info ("needs attention, not yet alarming"),
 * WRITE -> warning, CRITICAL -> danger. */
void chatlv_safety_tag_colors(CmdSafetyLevel level, COLORREF *bg, COLORREF *fg)
{
    const ThemeTokens *tok = ns_tokens();
    switch (level) {
    case CMD_SENSITIVE:
        *bg = RGB_FROM_THEME(tok->info.base);
        *fg = RGB_FROM_THEME(tok->info.label);
        break;
    case CMD_WRITE:
        *bg = RGB_FROM_THEME(tok->warning.base);
        *fg = RGB_FROM_THEME(tok->warning.label);
        break;
    case CMD_CRITICAL:
        *bg = RGB_FROM_THEME(tok->danger.base);
        *fg = RGB_FROM_THEME(tok->danger.label);
        break;
    default:
        *bg = RGB_FROM_THEME(tok->text_dim);
        *fg = RGB_FROM_THEME(tok->text_dim_label);
        break;
    }
}

const char *chatlv_safety_tag_text(CmdSafetyLevel level)
{
    switch (level) {
    case CMD_SENSITIVE: return "SENSITIVE";
    case CMD_WRITE:     return "WRITE";
    case CMD_CRITICAL:  return "CRITICAL";
    default:            return "READ";
    }
}

/* The key state of a painted key from the hover tracker: ns_hover_press makes
 * it PRESSED for as long as the button is held, the cursor makes it HOVER;
 * a key that is not `enabled` is flat DISABLED whatever the tracker says. */
static NsKeyState clv_key_state(const ChatListView *lv, int id, int enabled)
{
    if (!enabled) return NS_KEY_DISABLED;
    switch (ns_hover_state_for(&lv->hover, id)) {
    case 2:  return NS_KEY_PRESSED;
    case 1:  return NS_KEY_HOVER;
    default: return NS_KEY_REST;
    }
}

/* The copy glyph on an approval row (card or settled) or a code block:
 * NS_ICON_COPY at text_dim; while `hit_id` is hovered or held it is a raised
 * key on `on_colour` (the colour behind the glyph), so it reads as pressable.
 * `r` is the glyph's rect (the key adds its depth below); a zero-size rect (dropped on a narrow
 * row) draws nothing. */
static void paint_copy_glyph(ChatListView *lv, HDC hdc, const NsRect *r,
                             int hit_id, unsigned int on_colour)
{
    if (!r || r->w <= 0 || r->h <= 0) return;
    const ThemeTokens *tok = ns_tokens();
    int hot = hit_id >= 0 && ns_hover_state_for(&lv->hover, hit_id);
    if (hot) {
        /* A key only while hot (or held): the glyph's own rect plus the
         * key's lip and shadow below it, so the face is the glyph's size. */
        RECT krc = { r->x, r->y, r->x + r->w,
                     r->y + r->h + ns_key_depth(CLV_DPI(lv)) };
        /* The glyph sits inset on the face, not edge to edge. */
        int glyph_px = r->h - 2 * ns_scale(2, CLV_DPI(lv));
        if (glyph_px < ns_scale(8, CLV_DPI(lv))) glyph_px = r->h;
        ns_draw_icon_key(hdc, &krc, tok, &tok->raised, NS_KEY_KIND_TEXT,
                         on_colour, clv_key_state(lv, hit_id, 1), 0,
                         NS_ICON_COPY, glyph_px, CLV_DPI(lv));
        return;
    }
    RECT grc = { r->x, r->y, r->x + r->w, r->y + r->h };
    ns_icon_draw(hdc, NS_ICON_COPY, &grc, RGB_FROM_THEME(tok->text_dim),
                 (UINT)CLV_DPI(lv));
}

/* ── Thinking disclosure geometry ──────────────────────────────────────
 * Wraps ai_panel_layout's thinking_layout() with the two things it can't
 * know on its own: the wrapped reasoning text's measured height at the
 * body box's width, and the box's height cap. thinking_layout() needs the
 * measured height as an input (to clamp it to max_body_h and compute
 * total_h), but the body box's width is itself an output of
 * thinking_layout() -- so this calls it twice when expanded: once to learn
 * body.w (any body_text_h works for that, since row/chevron/label/summary/
 * body.x/body.w never depend on it), then again with the real measured
 * height. The cap is THINKING_MAX_LINES (50) lines of lv->hFont's own
 * measured line height via ai_thinking_max_body_h() (src/core/
 * ai_panel_layout.h) -- collapsed by default, but up to 50 lines and
 * smart-scrollable once opened (maintainer request, 2026-09-24). Shared by
 * measure_item(), paint_ai_item(), the click/hover hit-tests and the
 * wheel-scroll handler so they can never disagree about where the row and
 * body actually are. */
static void build_thinking_layout(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                                  int box_left, int box_right, int content_top,
                                  ThinkingLayout *out, int *out_full_body_h)
{
    int dpi = CLV_DPI(lv);
    NsRect avail = { box_left, content_top, box_right - box_left, 0 };

    /* The row's mode comes from the saved pref and from whether the reply
     * has finished (AUTO: extended while it streams, collapsed after).  It is
     * written back so copy and the wheel handler read the same answer; a
     * change drops the cached wrap, which depends on the mode (the compact
     * box has no scrollbar gutter). */
    ThinkMode mode = think_mode_effective((ThinkPref)lv->thinking_pref,
                                          !item->u.ai.thinking_complete);
    if ((int)mode != item->u.ai.thinking_mode) {
        item->u.ai.thinking_mode = (int)mode;
        item->u.ai.think_cache_len = -1;
        lv->think_mode_changed = 1;
    }
    int expanded = mode != THINK_MODE_COLLAPSED;

    int line_h = ns_scale(20, dpi);  /* fallback if hdc is unavailable */
    if (hdc) {
        HGDIOBJ old = SelectObject(hdc, clv_font(lv));
        TEXTMETRICA tm;
        GetTextMetricsA(hdc, &tm);
        line_h = tm.tmHeight;
        SelectObject(hdc, old);
    }
    int max_body_h = think_mode_body_cap(mode, line_h,
                                         ai_thinking_max_body_h(line_h));
    if (max_body_h < 1) max_body_h = 1;

    thinking_layout(avail, expanded, 0, max_body_h, dpi, out);

    int full_h = 0;
    if (expanded && out->body.w > 0) {
        /* The wrapped height, laid out by the plain layouter at the width
         * the body is painted at: the box less its SP_XS inset and, when
         * the text overflows the box, less the scrollbar too. Cached per
         * (text length, box width, line height) so hover and click
         * hit-tests cost no layout (spec 2026-10-18 section 3). */
        const char *tt = item->u.ai.thinking_text ? item->u.ai.thinking_text
                                                  : "";
        const size_t shown = clv_think_shown_len(tt, mode);
        int tlen = (int)shown;   /* the cache key: what is measured */
        int have = 0;   /* full_h is known (cache hit or freshly laid out) */
        if (item->u.ai.think_cache_len == tlen &&
            item->u.ai.think_cache_w == out->body.w &&
            item->u.ai.think_cache_line_h == line_h) {
            full_h = item->u.ai.think_cache_full_h;
            have = 1;
        } else if (hdc) {
            int tw = out->body.w - ns_scale(SP_XS, dpi);
            if (tw < 1) tw = 1;
            char *owned = NULL;
            const char *mt = clv_text_prefix(tt, shown, &owned);
            if (!mt) mt = "";
            full_h = clv_plain_height(lv, hdc, mt, tw, clv_font(lv));
            int sb_w = ns_scale(6, dpi);
            if (mode == THINK_MODE_OPEN && full_h > max_body_h &&
                tw - sb_w >= 1) {
                tw -= sb_w;
                full_h = clv_plain_height(lv, hdc, mt, tw, clv_font(lv));
            }
            free(owned);
            item->u.ai.think_cache_len = tlen;
            item->u.ai.think_cache_w = out->body.w;
            item->u.ai.think_cache_line_h = line_h;
            item->u.ai.think_cache_full_h = full_h;
            item->u.ai.think_cache_text_w = tw;
            have = 1;
        }

        /* No hdc and a cold cache: the height is unknown, so leave the
         * layout and the persisted scroll offset alone -- settling it
         * against a zero height would reset the scroll position. */
        if (have) {
            thinking_layout(avail, expanded, full_h, max_body_h, dpi, out);

            /* Smart scroll: settle this item's persisted scroll offset now
             * that the real content height (full_h) and visible box height
             * (out->body.h) are known -- reuses stick_scroll_on_layout()
             * (src/core/stick_scroll.c), the same "stuck vs released" logic
             * the outer chat list uses for its own stick-to-bottom
             * behaviour. While thinking_autoscroll (this item's "stuck"
             * bit, updated by the wheel handler below on every user scroll)
             * is set, this snaps to the new bottom on every call -- i.e. it
             * keeps following freshly streamed text; otherwise it just
             * re-clamps the existing position into range, so scrolling up
             * stops following and stays put, and collapsing/re-expanding
             * (which resets scroll_y to 0 and thinking_autoscroll to 1 --
             * see the click handler) starts back at the bottom instead of
             * an out-of-range offset. Idempotent, so running it from every
             * geometry recompute (measure, paint, hover, hit-test) is
             * harmless. */
            int vis_h = out->body.h;
            /* Compact, extended and open all follow the same rule: stuck
             * (the default) shows the last lines, released holds the
             * reader's place. */
            item->u.ai.thinking_scroll_y = think_box_settle_scroll(
                mode, item->u.ai.thinking_autoscroll,
                item->u.ai.thinking_scroll_y, full_h, vis_h);
        }
    }
    if (out_full_body_h) *out_full_body_h = full_h;
}

/* A small down-pointing "v" stroke -- the expanded state of the Thinking
 * disclosure's chevron. NS_ICON_CHEV_RIGHT (collapsed) has no rotated/
 * down-pointing counterpart in the icon set, so this draws one directly
 * with two line segments per the design spec. */
static void draw_chevron_down(HDC hdc, const RECT *rc, COLORREF colour)
{
    int cx = (rc->left + rc->right) / 2;
    int top = rc->top + (rc->bottom - rc->top) / 3;
    int bot = rc->bottom - (rc->bottom - rc->top) / 3;
    int half_w = (rc->right - rc->left) / 3;
    if (half_w < 2) half_w = 2;

    HPEN pen = CreatePen(PS_SOLID, STROKE_RULE, colour);
    HGDIOBJ old_pen = SelectObject(hdc, pen);
    MoveToEx(hdc, cx - half_w, top, NULL);
    LineTo(hdc, cx, bot);
    LineTo(hdc, cx + half_w, top);
    SelectObject(hdc, old_pen);
    DeleteObject(pen);
}

/* ── Selection: hit-test the list (spec 2026-10-18 sections 4 and 5) ── */

/* The text of part `part` of `it` and its length. */
static const char *clv_part_text(const ChatMsgItem *it, int part, int *len)
{
    const char *t = it->text;
    if (part == TR_PART_THINKING && it->type == CHAT_ITEM_AI_TEXT)
        t = it->u.ai.thinking_text;
    if (!t) t = "";
    *len = (t == it->text) ? (int)it->text_len : (int)strlen(t);
    return t;
}

/* The first (end = 0) or last (end = 1) offset of an item that has runs. */
static ChatSelPos clv_item_edge(const ChatMsgItem *it, int end)
{
    ChatSelPos p = { it->id, TR_PART_MAIN, 0 };
    int part = TR_PART_MAIN;
    int off = end ? text_runs_hit(&it->runs, 0, INT_MAX / 2, &part)
                  : text_runs_hit(&it->runs, INT_MIN / 2, INT_MIN / 2, &part);
    p.part = part;
    p.off = off < 0 ? 0 : off;
    return p;
}

/* Map a client point to a selection end. The pinned copy of a user bubble
 * answers for the band it covers; otherwise the item whose band (its rect
 * and the gap below it, laid out as on_paint() lays them) holds the point
 * answers through its runs. An item with no runs there -- a command card,
 * or an item this frame did not paint -- resolves to the nearer edge of the
 * nearest item that has runs; below every item, the end of the last one.
 * Returns 0 when no painted item has text. */
static int clv_hit_raw(ChatListView *lv, int mx, int my, ChatSelPos *out)
{
    if (!lv->msg_list) return 0;

    if (lv->pinned_id && my < lv->sticky_bottom) {
        ChatMsgItem *pu = chat_msg_find(lv->msg_list, lv->pinned_id);
        if (pu && pu->pinned_runs.n > 0) {
            int part = TR_PART_MAIN;
            int off = text_runs_hit(&pu->pinned_runs, mx, my, &part);
            if (off >= 0) {
                out->msg_id = pu->id;
                out->part = part;
                out->off = off;
                return 1;
            }
        }
    }

    ChatMsgItem *band = NULL, *last = NULL;
    int band_top = 0, band_bot = 0;
    int y = lv->msg_gap - lv->scroll_y;
    for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next) {
        int h = it->measured_height;
        if (h == 0) continue;
        if (!band && my < y + h + lv->msg_gap) {
            band = it;
            band_top = y;
            band_bot = y + h + lv->msg_gap;
        }
        if (it->runs.n > 0) last = it;
        y += h + lv->msg_gap;
    }
    if (!last) return 0;
    if (!band) {
        *out = clv_item_edge(last, 1);
        return 1;
    }
    if (band->runs.n > 0) {
        int part = TR_PART_MAIN;
        int off = text_runs_hit(&band->runs, mx, my, &part);
        out->msg_id = band->id;
        out->part = part;
        out->off = off < 0 ? 0 : off;
        return 1;
    }
    ChatMsgItem *prev = band->prev, *next = band->next;
    while (prev && prev->runs.n == 0) prev = prev->prev;
    while (next && next->runs.n == 0) next = next->next;
    if (prev && (!next || my - band_top < band_bot - my))
        *out = clv_item_edge(prev, 1);
    else if (next)
        *out = clv_item_edge(next, 0);
    else
        *out = clv_item_edge(last, 1);
    return 1;
}

/* clv_hit() with the offset moved back to the start of the cluster that
 * holds it, so a selection edge never splits a combining sequence, a
 * surrogate pair or an emoji sequence. */
static int clv_hit(ChatListView *lv, int mx, int my, ChatSelPos *out)
{
    if (!clv_hit_raw(lv, mx, my, out)) return 0;
    ChatMsgItem *it = chat_msg_find(lv->msg_list, out->msg_id);
    if (it) {
        int len = 0;
        const char *t = clv_part_text(it, out->part, &len);
        out->off = (int)grapheme_floor(t, (size_t)len, (size_t)out->off);
    }
    return 1;
}

/* The run under the point and the item it belongs to -- the pinned copy
 * first, where it covers the list. NULL when the point is on no run. */
static ChatMsgItem *clv_run_at(ChatListView *lv, int mx, int my,
                               const TextRuns **runs, const TextRun **run)
{
    if (!lv->msg_list) return NULL;
    if (lv->pinned_id && my < lv->sticky_bottom) {
        ChatMsgItem *pu = chat_msg_find(lv->msg_list, lv->pinned_id);
        int ri = pu ? text_runs_run_at(&pu->pinned_runs, mx, my) : -1;
        if (ri < 0) return NULL;
        *runs = &pu->pinned_runs;
        *run = &pu->pinned_runs.v[ri];
        return pu;
    }
    for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next) {
        int ri = text_runs_run_at(&it->runs, mx, my);
        if (ri >= 0) {
            *runs = &it->runs;
            *run = &it->runs.v[ri];
            return it;
        }
    }
    return NULL;
}

static void clv_set_sel(ChatListView *lv, int id, int part, int s, int e)
{
    lv->sel_anchor.msg_id = id;
    lv->sel_anchor.part = part;
    lv->sel_anchor.off = s;
    lv->sel_focus.msg_id = id;
    lv->sel_focus.part = part;
    lv->sel_focus.off = e;
    lv->sel_valid = e > s;
    lv->sel_active = 0;
    InvalidateRect(lv->hwnd, NULL, FALSE);
}

/* Double-click: the word under the point (a prose run less its trailing
 * blanks, or the whitespace-delimited token in a code line). Returns 1
 * when it selected something. */
static int clv_select_word(ChatListView *lv, int mx, int my)
{
    const TextRuns *runs = NULL;
    const TextRun *run = NULL;
    ChatMsgItem *it = clv_run_at(lv, mx, my, &runs, &run);
    if (!it || !run || run->synthetic[0]) return 0;
    int part = run->part;
    int off = text_runs_hit(runs, mx, my, &part);
    int len = 0;
    const char *text = clv_part_text(it, run->part, &len);
    int s = 0, e = 0;
    text_runs_word(text, len, run, off, &s, &e);
    if (e <= s) return 0;
    clv_set_sel(lv, it->id, run->part, s, e);
    return 1;
}

/* Triple-click: the source line under the point -- a paragraph, as every
 * source newline is a hard break. Returns 1 when it selected something. */
static int clv_select_line(ChatListView *lv, int mx, int my)
{
    ChatSelPos p;
    if (!clv_hit(lv, mx, my, &p)) return 0;
    ChatMsgItem *it = chat_msg_find(lv->msg_list, p.msg_id);
    if (!it) return 0;
    int len = 0;
    const char *text = clv_part_text(it, p.part, &len);
    int s = 0, e = 0;
    text_line_at(text, len, p.off, &s, &e);
    if (e <= s) return 0;
    clv_set_sel(lv, it->id, p.part, s, e);
    return 1;
}

/* Drag: the focus follows the point. The runs must be current, so any
 * paint a scroll, wheel, resize or stream left pending happens first. */
static void clv_drag_to(ChatListView *lv, int mx, int my)
{
    UpdateWindow(lv->hwnd);
    /* The paint may have dropped the selection (an id vanished mid-drag). */
    if (!lv->sel_active) return;
    ChatSelPos p;
    if (clv_hit(lv, mx, my, &p)) lv->sel_focus = p;
    lv->sel_valid = chat_sel_cmp(lv->sel_anchor, lv->sel_focus) != 0;
    InvalidateRect(lv->hwnd, NULL, FALSE);
}

/* ── Selection: copy the visible text to the clipboard ──────────────── */

/* Ctrl+C, the context menu and Edit > Copy: the visible text of the
 * selection (chat_copy_selection), heap-sized, no cap. Returns 1 when the
 * clipboard now holds it. */
static int sel_copy_to_clipboard(ChatListView *lv)
{
    ChatSelPos a, b;
    if (!clv_sel_ordered(lv, &a, &b)) return 0;
    char *buf = NULL;
    size_t n = chat_copy_selection(lv->msg_list, a, b, lv->render_markdown,
                                   &buf);
    int ok = 0;
    if (buf && n > 0) ok = clip_copy_utf8(lv->hwnd, buf, n);
    if (buf) {
        secure_zero(buf, n);
        free(buf);
    }
    return ok;
}

/* ── Selection: select all items ──────────────────────────────────── */

static void sel_select_all(ChatListView *lv)
{
    ChatSelPos a, b;
    if (!chat_sel_all(lv->msg_list, &a, &b)) return;
    lv->sel_anchor = a;
    lv->sel_focus = b;
    lv->sel_valid = 1;
    lv->sel_active = 0;
    InvalidateRect(lv->hwnd, NULL, FALSE);
}

/* ── Selection: clear selection ───────────────────────────────────── */

static void sel_clear(ChatListView *lv)
{
    lv->sel_keys = 0;
    lv->sel_col_on = 0;
    if (lv->sel_valid || lv->sel_active) {
        lv->sel_valid = 0;
        lv->sel_active = 0;
        InvalidateRect(lv->hwnd, NULL, FALSE);
    }
}

/* ══════════════════════════════════════════════════════════════════════
 *  Registration
 * ══════════════════════════════════════════════════════════════════════ */

void chat_listview_register(HINSTANCE hInstance)
{
    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = ChatListWndProc;
    wc.hInstance      = hInstance;
    wc.hCursor        = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground  = NULL;          /* We paint everything ourselves */
    wc.lpszClassName  = CHATLIST_CLASS;
    RegisterClassExA(&wc);
}

/* ══════════════════════════════════════════════════════════════════════
 *  Creation
 * ══════════════════════════════════════════════════════════════════════ */

HWND chat_listview_create(HWND parent, int x, int y, int w, int h,
                          ChatMsgList *msg_list, const ThemeColors *theme)
{
    ChatListView *lv = (ChatListView *)calloc(1, sizeof(ChatListView));
    if (!lv) return NULL;

    lv->msg_list = msg_list;
    lv->theme    = theme;
    lv->dpi_scale = 1.0f;
    lv->render_markdown = 1;
    lv->thinking_pref = THINK_PREF_AUTO;
    lv->state_id = -1;
    lv->stick_to_bottom = 1;
    ns_hover_init(&lv->hover);

    /* Compute scaled layout constants */
    lv->msg_gap    = ns_scale(BASE_MSG_GAP, CLV_DPI(lv));
    lv->user_pad_h = ns_scale(BASE_USER_PAD_H, CLV_DPI(lv));
    lv->user_pad_v = ns_scale(BASE_USER_PAD_V, CLV_DPI(lv));
    lv->ai_indent  = ns_scale(BASE_AI_INDENT, CLV_DPI(lv));
    lv->code_pad   = ns_scale(BASE_CODE_PAD, CLV_DPI(lv));

    HWND hwnd = CreateWindowExA(
        0, CHATLIST_CLASS, NULL,
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        x, y, w, h,
        parent, NULL, GetModuleHandle(NULL), lv);

    if (!hwnd) { free(lv); return NULL; }
    return hwnd;
}

/* ══════════════════════════════════════════════════════════════════════
 *  Public API helpers
 * ══════════════════════════════════════════════════════════════════════ */

static ChatListView *lv_from_hwnd(HWND hwnd)
{
    return (ChatListView *)GetWindowLongPtr(hwnd, GWLP_USERDATA);
}

void chat_listview_set_fonts(HWND hwnd, HFONT font, HFONT mono,
                             HFONT bold, HFONT small_font)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->hFont     = font;
    lv->hMonoFont = mono;
    lv->hBoldFont = bold;
    lv->hSmallFont = small_font;
    /* Fonts changed — mark all dirty for full remeasure, and forget every
     * cached Thinking layout (laid out in the old font). */
    {
        ChatMsgItem *fi = lv->msg_list ? lv->msg_list->head : NULL;
        while (fi) {
            fi->dirty = 1;
            if (fi->type == CHAT_ITEM_AI_TEXT) fi->u.ai.think_cache_len = -1;
            fi = fi->next;
        }
    }
    recalc_layout(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

void chat_listview_set_theme(HWND hwnd, const ThemeColors *theme)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->theme = theme;
    InvalidateRect(hwnd, NULL, TRUE);
}

void chat_listview_set_activity(HWND hwnd, ActivityState *activity)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->activity = activity;
}

void chat_listview_set_pulse(HWND hwnd, int toggle)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->pulse_toggle = toggle;
}

void chat_listview_toggle_cmd_expand(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    /* No longer collapse/expand — reset every pending container's scroll
     * instead (v1 had exactly one container; now there can be several). */
    ChatMsgItem *it = lv->msg_list ? lv->msg_list->head : NULL;
    while (it) {
        if (it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled)
            it->u.cmd.container_scroll = 0;
        it = it->next;
    }
    recalc_layout(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

void chat_listview_reset_cmd_expand(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    if (!lv->msg_list) return;

    /* Newest container = the run of unsettled command items ending at the
     * last such item in the list; find that item from the tail, then walk
     * back to the start of its run (its batch's first item). */
    ChatMsgItem *it = lv->msg_list->tail;
    while (it && !(it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled))
        it = it->prev;
    if (!it) return;

    int batch = it->u.cmd.batch;
    while (it->prev && it->prev->type == CHAT_ITEM_COMMAND &&
           !it->prev->u.cmd.settled && it->prev->u.cmd.batch == batch)
        it = it->prev;

    it->u.cmd.container_scroll = 0;
}

void chat_listview_set_scrollbar(HWND hwnd, HWND scrollbar)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->ext_scrollbar = scrollbar;
}

void chat_listview_set_model(HWND hwnd, const char *model)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    if (model)
        snprintf(lv->model_name, sizeof(lv->model_name), "%s", model);
    else
        lv->model_name[0] = '\0';
    InvalidateRect(hwnd, NULL, FALSE);
}

void chat_listview_set_render_markdown(HWND hwnd, int enabled)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    int v = enabled ? 1 : 0;
    if (lv->render_markdown == v) return;   /* no-op */
    lv->render_markdown = v;
    /* Layout heights change with the new mode: every item must be measured
     * again (recalc_layout() only remeasures dirty items), then redraw. */
    for (ChatMsgItem *it = lv->msg_list ? lv->msg_list->head : NULL; it;
         it = it->next)
        it->dirty = 1;
    chat_listview_invalidate(hwnd);
}

static int  clv_item_top(const ChatListView *lv, const ChatMsgItem *target);
static void update_scrollbar(ChatListView *lv);

/* Store the pref and make every row measure again (recalc_layout() only
 * remeasures dirty items).  The mode of each row follows from the pref, so
 * the scroll state of the rows is settled here too: a mode change keeps the
 * reader's place, a row going to or from collapsed forgets it. */
static void clv_apply_thinking_pref(ChatListView *lv, int pref,
                                    const ChatMsgItem *anchor)
{
    if (pref < THINK_PREF_AUTO || pref > THINK_PREF_MAX) pref = THINK_PREF_AUTO;
    lv->thinking_pref = pref;
    for (ChatMsgItem *it = lv->msg_list ? lv->msg_list->head : NULL; it;
         it = it->next) {
        if (it->type != CHAT_ITEM_AI_TEXT) continue;
        if (pref == THINK_PREF_COLLAPSED) it->u.ai.thinking_scroll_y = 0;
        /* A mode change keeps the reader's place; a row going to or coming
         * from collapsed forgets it and follows the tail. */
        it->u.ai.thinking_autoscroll = think_autoscroll_on_pref(
            it->u.ai.thinking_autoscroll, (ThinkMode)it->u.ai.thinking_mode,
            (ThinkPref)pref);
        it->dirty = 1;
    }
    /* A click re-lays out every Thinking row. Not pinned to the bottom, the
     * clicked row stays at the same screen y (the fold click's rule);
     * pinned, the view keeps following the bottom. */
    if (anchor && !lv->stick_to_bottom) {
        const int screen_y = clv_item_top(lv, anchor) - lv->scroll_y;
        recalc_layout(lv);
        const int max_scroll = lv->total_height - lv->viewport_height;
        lv->scroll_y = stick_scroll_hold_row(
            screen_y, clv_item_top(lv, anchor), max_scroll);
        lv->stick_to_bottom =
            stick_scroll_after_user(lv->scroll_y, max_scroll);
        update_scrollbar(lv);
        return;
    }
    recalc_layout(lv);
}

void chat_listview_set_thinking_pref(HWND hwnd, int pref)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    if (pref < THINK_PREF_AUTO || pref > THINK_PREF_MAX) pref = THINK_PREF_AUTO;
    if (lv->thinking_pref == pref) return;   /* no-op */
    clv_apply_thinking_pref(lv, pref, NULL);
    chat_listview_invalidate(hwnd);
}

void chat_listview_set_read_aloud(HWND hwnd, int on, int reading_id, int disabled)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    on = on != 0;
    disabled = disabled != 0;
    if (lv->read_on == on && lv->read_id == reading_id &&
        lv->read_disabled == disabled)
        return;
    int relayout = lv->read_on != on;
    lv->read_on = on;
    lv->read_id = reading_id;
    lv->read_disabled = disabled;
    if (relayout) {
        recalc_layout(lv);
        update_scrollbar(lv);
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

void chat_listview_set_tail_busy(HWND hwnd, int busy)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    busy = busy != 0;
    if (lv->tail_busy == busy) return;
    lv->tail_busy = busy;
    if (!lv->read_on) return;   /* kept; chat_listview_set_read_aloud(1) relays out with it */
    recalc_layout(lv);
    update_scrollbar(lv);
    InvalidateRect(hwnd, NULL, FALSE);
}

void chat_listview_set_state(HWND hwnd, int state_id, int context_lines)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->state_id = state_id;
    lv->state_context_lines = context_lines;
    InvalidateRect(hwnd, NULL, FALSE);
}

void chat_listview_set_state_hint(HWND hwnd, const char *hint_utf8)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    char next[sizeof(lv->state_hint)];
    snprintf(next, sizeof(next), "%s", hint_utf8 ? hint_utf8 : "");
    if (strcmp(next, lv->state_hint) == 0) return;
    memcpy(lv->state_hint, next, sizeof(next));
    InvalidateRect(hwnd, NULL, FALSE);
}

void chat_listview_enable_query(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (lv) lv->query_enabled = 1;
}

void chat_listview_set_selection(HWND hwnd, ChatSelPos a, ChatSelPos b)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->sel_anchor = a;
    lv->sel_focus = b;
    lv->sel_active = 0;
    lv->sel_valid = chat_sel_cmp(a, b) != 0;
    InvalidateRect(hwnd, NULL, FALSE);
}

int chat_listview_copy_selection(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv || GetFocus() != hwnd || !lv->sel_valid) return 0;
    sel_copy_to_clipboard(lv);
    return 1;
}

void chat_listview_invalidate(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    recalc_layout(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

void chat_listview_scroll_to_bottom(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    int max_scroll = lv->total_height - lv->viewport_height;
    if (max_scroll < 0) max_scroll = 0;
    /* A programmatic jump to bottom (sending a prompt, opening the panel,
     * Retry) is a deliberate "go to bottom" action -- re-engage stick. */
    lv->stick_to_bottom = 1;
    lv->scroll_y = max_scroll;
    update_scrollbar(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

void chat_listview_scroll_to_top(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    lv->stick_to_bottom = 0;
    lv->scroll_y = 0;
    update_scrollbar(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

int chat_listview_is_near_bottom(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return 1;
    /* Kept for API compatibility -- now just reports the stick-to-bottom
     * bit (set by after_user_scroll() on every user-driven scroll). */
    return lv->stick_to_bottom;
}

void chat_listview_relayout(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    lv->viewport_height = rc.bottom - rc.top;
    /* Mark all items dirty — width changed, heights need recalculating */
    ChatMsgItem *ri = lv->msg_list ? lv->msg_list->head : NULL;
    while (ri) { ri->dirty = 1; ri = ri->next; }
    recalc_layout(lv);
    InvalidateRect(hwnd, NULL, TRUE);
}

/* A child window never receives WM_DPICHANGED under Per-Monitor v2, so the
 * owner calls this when its monitor's scale changes. Every gap, padding, chip
 * and icon follows; every row is measured again (its cached height and any
 * cached Thinking layout are in the old scale). */
void chat_listview_set_dpi(HWND hwnd, UINT dpi)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (!lv) return;
    if (dpi == 0) dpi = 96;
    lv->dpi_scale = (float)dpi / 96.0f;
    recalc_dpi_constants(lv);
    for (ChatMsgItem *di = lv->msg_list ? lv->msg_list->head : NULL;
         di; di = di->next) {
        di->dirty = 1;
        if (di->type == CHAT_ITEM_AI_TEXT) di->u.ai.think_cache_len = -1;
    }
    InvalidateRect(hwnd, NULL, TRUE);
}

/* ══════════════════════════════════════════════════════════════════════
 *  Layout: measure all items, compute total_height
 * ══════════════════════════════════════════════════════════════════════ */

/* The call-out under a command that exposes secrets ("Exposes secrets: reads
 * credentials"), in the caption font: the width of the lead, which the row
 * keeps before anything else, and the height of one line. Both 0 for any other
 * row. clv_callout_fit() then settles the height for the width the row gives it.
 * The one measurement behind the row's height, its painting and its hit-test. */
static ApprovalCallout clv_callout_measure(ChatListView *lv, HDC hdc,
                                           const ChatMsgItem *item)
{
    ApprovalCallout co = { 0, 0 };
    if (!hdc || item->type != CHAT_ITEM_COMMAND || !item->u.cmd.callout[0])
        return co;
    int dpi = CLV_DPI(lv);
    HGDIOBJ old = SelectObject(hdc, ns_font(FONT_CAPTION, dpi));
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(hdc, item->u.cmd.callout,
                          (int)cmd_callout_lead_len(item->u.cmd.callout), &sz);
    TEXTMETRICA tm;
    GetTextMetricsA(hdc, &tm);
    SelectObject(hdc, old);
    co.lead_w = sz.cx > 0 ? sz.cx : 1;
    co.h = tm.tmHeight + ns_scale(SP_XS, dpi);
    return co;
}

/* How the call-out is measured and painted: the same flags, so that both break
 * the lines at the same words. DT_EDITCONTROL: a word wider than the line is
 * broken too, and without it DrawText cuts after the last line with no ellipsis. */
#define CLV_CALLOUT_FLAGS (DT_WORDBREAK | DT_EDITCONTROL | DT_TOP | DT_NOPREFIX | DT_LEFT)

/* The lines a call-out needs at `width`, up to three; a longer one is cut there. */
static void clv_callout_fit(ChatListView *lv, HDC hdc, const ChatMsgItem *item,
                            int width, ApprovalCallout *co)
{
    if (co->lead_w <= 0 || width <= 0) return;
    const int gap = ns_scale(SP_XS, CLV_DPI(lv));
    RECT rc = { 0, 0, width, 0 };
    HGDIOBJ old = SelectObject(hdc, ns_font(FONT_CAPTION, CLV_DPI(lv)));
    draw_text_utf8(hdc, item->u.cmd.callout, &rc, CLV_CALLOUT_FLAGS | DT_CALCRECT);
    SelectObject(hdc, old);
    co->h = approval_callout_height(rc.bottom, co->h - gap, gap);
}

/* ── The summary line under a batch (spec 2026-11-05 run-command tool,
 *    decision 21 (d)) ────────────────────────────────────────────────
 * One caption line, "<n> commands: 1 ran, 1 running, 2 queued", directly
 * under a batch's LAST item in list order: its last settled row, or the
 * card when that item is a row still on the card. The text is built by
 * chat_msg_batch_counts() + chat_batch_summary_text() from the batch's rows,
 * so it changes exactly when a chip does. It is counted per batch id: a live
 * batch (positive id) and a replayed one (negative, see
 * ai_chat_rebuild_display()) each get their own. Drawn only -- no hit-test,
 * no hover, no timer; the caption's height is part of the row's (or card's)
 * measured height. */
#define CLV_SUMMARY_MAX 192

/* 1 and the line in `buf` when `item` is a command row that is the last of
 * its batch and the batch has a summary (two or more rows, one decided). */
static int clv_batch_summary_text(const ChatListView *lv, const ChatMsgItem *item,
                                  char *buf, size_t cap)
{
    if (buf && cap > 0) buf[0] = '\0';
    if (!lv || !lv->msg_list || !item || !buf || cap == 0) return 0;
    if (item->type != CHAT_ITEM_COMMAND || item->u.cmd.tool ||
        item->u.cmd.batch == 0)
        return 0;
    const int batch = item->u.cmd.batch;
    for (const ChatMsgItem *it = item->next; it; it = it->next)
        if (it->type == CHAT_ITEM_COMMAND && it->u.cmd.batch == batch)
            return 0;   /* a later row of the batch carries the line */
    /* A folded group (its fold row, open or closed, already shows the same
     * counts) draws no summary line; its rows may be split by other rows. */
    if (chat_msg_batch_is_folded(lv->msg_list, batch)) return 0;
    ChatBatchCounts c;
    chat_msg_batch_counts(lv->msg_list, batch, &c);
    return chat_batch_summary_text(&c, buf, cap) > 0;
}

/* The summary line's height: SP_XS above the caption-font line. */
static int clv_batch_summary_h(ChatListView *lv, HDC hdc)
{
    int dpi = CLV_DPI(lv);
    HGDIOBJ old = SelectObject(hdc, ns_font(FONT_CAPTION, dpi));
    TEXTMETRICA tm;
    GetTextMetricsA(hdc, &tm);
    SelectObject(hdc, old);
    return ns_scale(SP_XS, dpi) + tm.tmHeight;
}

/* Draw `text` as the summary line in the strip [top, top + summary_h) of the
 * item, its left edge at `left`, ellipsised at `right`. */
static void paint_batch_summary(ChatListView *lv, HDC hdc, const char *text,
                                int left, int right, int top, int bottom)
{
    int dpi = CLV_DPI(lv);
    RECT rc = { left, top + ns_scale(SP_XS, dpi), right, bottom };
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    int saved = SaveDC(hdc);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB_FROM_THEME(ns_tokens()->text_dim));
    SelectObject(hdc, ns_font(FONT_CAPTION, dpi));
    draw_text_utf8(hdc, text, &rc, DT_SINGLELINE | DT_TOP | DT_NOPREFIX |
                                   DT_LEFT | DT_END_ELLIPSIS);
    RestoreDC(hdc, saved);
}

/* Height of an approval row's command line at the current DPI, whatever the
 * card's width (see ns_layout.h). A call-out adds its own line below. */
static int clv_cmd_row_h(ChatListView *lv, int text_h)
{
    return approval_row_height(text_h, CLV_DPI(lv));
}

/* A row in the box of a batch at work: as tall as what it shows, so that with
 * the list's gap between items its rows stand about as close as the card's. */
static int clv_panel_row_h(ChatListView *lv, int text_h)
{
    const int dpi = CLV_DPI(lv);
    int h = clv_cmd_row_h(lv, text_h) - lv->msg_gap;
    if (h < text_h) h = text_h;
    if (h < ns_scale(SZ_TAG_H, dpi)) h = ns_scale(SZ_TAG_H, dpi);
    if (h < ns_scale(SZ_ICON, dpi)) h = ns_scale(SZ_ICON, dpi);
    return h;
}

/* The box's border and padding above its first row and below its last. */
static int clv_panel_pad(ChatListView *lv)
{
    return ns_scale(STROKE_HAIRLINE, CLV_DPI(lv)) + ns_scale(SP_MD, CLV_DPI(lv));
}

/* The warning colour as text in the box: Sage & Sand's own amber is too dark to
 * read on it, so it is lightened just enough; the others are as they are. */
static COLORREF clv_box_warn_text(void)
{
    const ThemeTokens *tok = ns_tokens();
    return RGB_FROM_THEME(theme_role_color(tok->warning.base, tok->bg_secondary.base,
                                           tok->text_main));
}

/* The box round commands, one step lighter than the panel: the same while they
 * wait for approval and while they run. */
static void paint_cmd_box(ChatListView *lv, HDC hdc, const RECT *box, COLORREF border)
{
    const int dpi = CLV_DPI(lv), radius = ns_scale(R_CARD, dpi);
    ns_draw_round_fill(hdc, box, radius,
                       RGB_FROM_THEME(ns_tokens()->bg_secondary.base), 255);
    ns_draw_round_stroke(hdc, box, radius, border, ns_scale(STROKE_HAIRLINE, dpi));
}

/* ── Per-container geometry, computed on demand ───────────────────────
 * Pending command batches: a "container" is a run of consecutive
 * unsettled CHAT_ITEM_COMMAND items sharing a batch id, drawn as one
 * scrollable card by its first item (which alone carries the container's
 * measured_height and container_scroll -- see chat_msg.h). This struct is
 * the container's geometry (row count, per-row measured text width, row/
 * total/visible heights), always derived fresh from `first` rather than
 * cached on ChatListView, so recalc_layout's Pass 2 (heights),
 * build_cmd_card_geometry (row layout) and the wheel handler (scroll
 * clamping) can never drift apart -- same principle clv_cmd_row_h() itself
 * already followed for the single-container v1 design. */
typedef struct {
    ChatMsgItem *first;                    /* container's first item */
    int batch;
    int n;                                 /* item/row count, <= APPROVAL_MAX_CMDS */
    ChatMsgItem *items[APPROVAL_MAX_CMDS];
    int text_w[APPROVAL_MAX_CMDS];         /* full unellipsised command text width, px */
    ApprovalCallout callouts[APPROVAL_MAX_CMDS]; /* what each row says below its command */
    int text_h;                            /* command font line height, px */
    int row_h;                             /* one row of a card that scrolls: there
                                            * every row is as tall as the tallest,
                                            * so the scroll steps by whole rows */
    int total_h;                           /* all n rows */
    int visible_h;                         /* the first APPROVAL_VISIBLE_MAX rows */
    int summary_h;                         /* the batch summary line under the card
                                            * (0 when the card's last row is not
                                            * its batch's last, or it has none) */
} CmdContainerInfo;

/* The left and right edge of a settled row's own content. `left`/`right` are the
 * item rect's: the panel inset by BASE_SIDE_PAD each side. In the box of a batch
 * at work the insets are those of the live card's rows. */
static void clv_settled_edges(ChatListView *lv, const ChatMsgItem *item,
                              int left, int right, int *box_left, int *box_right)
{
    const int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    const int pad = side_pad + clv_panel_pad(lv);
    *box_left  = left + (item->u.cmd.panel ? pad : lv->ai_indent);
    *box_right = right - (item->u.cmd.panel ? pad : side_pad);
    if (*box_right < *box_left) *box_right = *box_left;
}

/* A settled row's call-out: its rect with the top at `y`, and its size in `*co`
 * (both 0 without one). On a narrow panel it takes the item's full width, inside
 * the border of a batch's box. */
static NsRect clv_settled_callout(ChatListView *lv, HDC hdc, const ChatMsgItem *item,
                                  int left, int right, int y, ApprovalCallout *co)
{
    NsRect none = { 0, 0, 0, 0 };
    *co = clv_callout_measure(lv, hdc, item);
    if (co->lead_w <= 0) return none;
    const int dpi = CLV_DPI(lv);
    const int in = item->u.cmd.panel
        ? ns_scale(BASE_SIDE_PAD, dpi) + ns_scale(STROKE_BAR, dpi) : 0;
    int box_left, box_right;
    clv_settled_edges(lv, item, left, right, &box_left, &box_right);
    NsRect r = approval_callout_rect(box_left, box_right, left + in, right - in,
                                     co->lead_w, y, 0);
    clv_callout_fit(lv, hdc, item, r.w, co);
    r.h = co->h;
    return r;
}

/* The rect approval_card_layout_ex() lays a card of `n` rows out in: inside the
 * box's border, less the scrollbar of a card that scrolls. x and w only; `cw` is
 * the client width. */
static NsRect clv_card_body(const ChatListView *lv, int cw, int n)
{
    const int dpi = CLV_DPI(lv);
    const int left = 2 * ns_scale(BASE_SIDE_PAD, dpi) + ns_scale(1, dpi);
    int right = cw - left;
    if (n > APPROVAL_VISIBLE_MAX)
        right -= ns_scale(BASE_SCROLLBAR_W, dpi) + ns_scale(3, dpi);
    NsRect r = { left, 0, right - left, 0 };
    return r;
}

static void cmd_container_measure(ChatListView *lv, HDC hdc_for_measure,
                                  ChatMsgItem *first, CmdContainerInfo *out)
{
    memset(out, 0, sizeof(*out));
    if (!first || first->type != CHAT_ITEM_COMMAND || first->u.cmd.settled)
        return;

    out->first = first;
    out->batch = first->u.cmd.batch;

    HGDIOBJ old_font = NULL;
    if (hdc_for_measure) {
        old_font = SelectObject(hdc_for_measure, lv->hMonoFont ? lv->hMonoFont
                                     : GetStockObject(ANSI_FIXED_FONT));
        TEXTMETRICA tm;
        GetTextMetricsA(hdc_for_measure, &tm);
        out->text_h = tm.tmHeight;
    }

    int n = 0;
    ChatMsgItem *it = first;
    while (it && n < APPROVAL_MAX_CMDS &&
           it->type == CHAT_ITEM_COMMAND && !it->u.cmd.settled &&
           it->u.cmd.batch == out->batch) {
        out->items[n] = it;
        if (hdc_for_measure) {
            const char *cmd_text = it->u.cmd.command ? it->u.cmd.command : it->text;
            SIZE sz = { 0, 0 };
            if (cmd_text && *cmd_text)
                GetTextExtentPoint32A(hdc_for_measure, cmd_text, (int)strlen(cmd_text), &sz);
            out->text_w[n] = sz.cx;
            out->callouts[n] = clv_callout_measure(lv, hdc_for_measure, it);
        }
        n++;
        it = it->next;
    }
    if (hdc_for_measure && old_font) SelectObject(hdc_for_measure, old_font);

    out->n = n;
    if (hdc_for_measure && n > 0) {
        char summary[CLV_SUMMARY_MAX];
        if (clv_batch_summary_text(lv, out->items[n - 1], summary, sizeof(summary)))
            out->summary_h = clv_batch_summary_h(lv, hdc_for_measure);
    }
    const int line_h = clv_cmd_row_h(lv, out->text_h);
    const int tick_boxes = !(first->u.cmd.tool && first->u.cmd.settings);
    RECT client;
    GetClientRect(lv->hwnd, &client);
    const NsRect body = clv_card_body(lv, client.right, n);
    int callout_h = 0;
    for (int i = 0; i < n; i++) {
        ApprovalCallout *co = &out->callouts[i];
        clv_callout_fit(lv, hdc_for_measure, out->items[i],
                        approval_card_callout_rect(body, tick_boxes, co->lead_w,
                                                   CLV_DPI(lv), 0, 0).w, co);
        if (co->h > callout_h) callout_h = co->h;
    }
    out->row_h = line_h + callout_h;
    for (int i = 0; i < n; i++) {
        if (n > APPROVAL_VISIBLE_MAX) out->callouts[i].h = callout_h;
        out->total_h += line_h + out->callouts[i].h;
        if (i < APPROVAL_VISIBLE_MAX) out->visible_h = out->total_h;
    }

    /* Clamp the container's persisted scroll offset into range, same as
     * v1's lv->cmd_scroll_y clamp in recalc_layout used to. */
    int max_scroll = out->total_h - out->visible_h;
    if (max_scroll < 0) max_scroll = 0;
    if (first->u.cmd.container_scroll > max_scroll)
        first->u.cmd.container_scroll = max_scroll;
    if (first->u.cmd.container_scroll < 0)
        first->u.cmd.container_scroll = 0;
}

static void recalc_layout(ChatListView *lv)
{
    if (!lv || !lv->hwnd) return;

    RECT rc;
    GetClientRect(lv->hwnd, &rc);
    int width = rc.right - rc.left;
    if (width <= 0) return;

    HDC hdc = GetDC(lv->hwnd);
    if (!hdc) return;

    /* Folding a finished command card (chat_msg_fold_refresh()) is derived
     * here, at every layout, from the rows' own state. Not pinned to the
     * bottom, a fold above the reader must not move what they are reading:
     * note the first visible item (from the heights of the last layout)
     * and put the view back on it after Pass 3. A click on the fold row
     * refreshes first itself, so it finds no change and does not anchor. */
    int fold_changed = 0;
    int turn_changed = 0;
    int anchor_id = -1, anchor_old_top = 0;
    if (lv->msg_list) {
        fold_changed = chat_msg_fold_refresh(lv->msg_list);
        /* Which rows carry the Read aloud button: one pass, and a row whose
         * flag changed is marked dirty so it measures again. It anchors the
         * view like a fold change. */
        turn_changed = chat_turn_refresh(lv->msg_list, lv->read_on,
                                         lv->tail_busy);
        if ((fold_changed > 0 || turn_changed > 0) && !lv->stick_to_bottom) {
            /* The heights are still the last layout's here. A row that has
             * just been hidden anchors on its group's first row, at its top
             * (offset 0), instead of on the rows it hid. */
            int n = 0;
            for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next) n++;
            int *hts = (int *)malloc((size_t)(n > 0 ? n : 1) * sizeof(int) * 2);
            ChatMsgItem **ids = (ChatMsgItem **)malloc(
                (size_t)(n > 0 ? n : 1) * sizeof(ChatMsgItem *));
            if (hts && ids) {
                int *redirect = hts + n;
                int k = 0, head_k = -1;
                for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next, k++) {
                    ids[k] = it;
                    hts[k] = it->measured_height;
                    if (it->type == CHAT_ITEM_COMMAND &&
                        it->u.cmd.fold != CHAT_FOLD_NONE)
                        head_k = k;
                    redirect[k] = (it->type == CHAT_ITEM_COMMAND &&
                                   it->u.cmd.fold_hidden) ? head_k : -1;
                    /* A head whose own fold changed: anchor on itself at 0. */
                    if (it->type == CHAT_ITEM_COMMAND &&
                        it->u.cmd.fold != CHAT_FOLD_NONE &&
                        it->u.cmd.fold_changed)
                        redirect[k] = k;
                }
                int offset = 0;
                int ai = stick_scroll_pick_anchor(hts, redirect, n,
                                                  lv->msg_gap, lv->scroll_y,
                                                  &offset);
                if (ai >= 0) {
                    anchor_id = ids[ai]->id;
                    anchor_old_top = lv->scroll_y - offset;
                }
            }
            free(hts);
            free(ids);
        }
    }

    /* A Thinking row whose mode a layout re-derives (Automatic: the reply
     * completed, extended -> collapsed) changes height, possibly above the
     * reader. Not pinned to the bottom, note the heights of the last layout
     * now and hold the first visible item after Pass 1 found a change. */
    int *old_hts = NULL, old_n = 0;
    lv->think_mode_changed = 0;
    if (lv->msg_list && !lv->stick_to_bottom && anchor_id < 0) {
        for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next) old_n++;
        old_hts = (int *)malloc((size_t)(old_n > 0 ? old_n : 1) * sizeof(int) * 2);
        if (old_hts) {
            int k = 0;
            for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next, k++) {
                old_hts[k] = it->measured_height;
                old_hts[old_n + k] = -1;   /* no redirect */
            }
        }
    }

    /* Pass 1: measure items (only dirty items need remeasuring).
     * Exception: unsettled command items are always remeasured because
     * Pass 2 overwrites their measured_height with the container height,
     * and we need the original card height for cmd_heights[]. A fold change
     * marks its group dirty (chat_msg_fold_refresh()), and measure_item()
     * already returns the folded heights. */
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int force = (item->type == CHAT_ITEM_COMMAND && !item->u.cmd.settled);
        if (item->dirty || item->measured_height == 0 || force)
            item->measured_height = measure_item(lv, hdc, item, width);
        item->dirty = 0;
        item = item->next;
    }
    ReleaseDC(lv->hwnd, hdc);

    int think_anchored = 0;
    if (old_hts && lv->think_mode_changed) {
        int offset = 0;
        int ai = stick_scroll_pick_anchor(old_hts, old_hts + old_n, old_n,
                                          lv->msg_gap, lv->scroll_y, &offset);
        if (ai >= 0) {
            ChatMsgItem *it = lv->msg_list->head;
            for (int k = 0; k < ai && it; k++) it = it->next;
            if (it) {
                anchor_id = it->id;
                anchor_old_top = lv->scroll_y - offset;
                think_anchored = 1;
            }
        }
    }
    free(old_hts);

    /* Pass 2: compute one scrollable container per run of consecutive
     * unsettled command items sharing a batch id (see cmd_container_measure()
     * above -- pending command batches). Each row is one line (checkbox +
     * ellipsised command text + risk tag), with the call-out below it for
     * a command that exposes secrets, laid out by
     * ns_layout's approval_card_layout(); see paint_cmd_container() and
     * build_cmd_card_geometry() below. */
    {
        HDC hdc2 = GetDC(lv->hwnd);

        item = lv->msg_list ? lv->msg_list->head : NULL;
        while (item) {
            if (item->type == CHAT_ITEM_COMMAND && !item->u.cmd.settled) {
                CmdContainerInfo ci;
                cmd_container_measure(lv, hdc2, item, &ci);

                /* Interior = header row + gap + visible rows + gap + actions
                 * row, exactly matching approval_card_layout's own geometry
                 * (see build_cmd_card_geometry) so scroll maths never drifts
                 * from what is painted. */
                int pad        = ns_scale(SP_MD, CLV_DPI(lv));
                int gap_sm     = ns_scale(SP_SM, CLV_DPI(lv));
                int ctrl_h     = ns_scale(SZ_CTRL_H, CLV_DPI(lv));
                int border_w   = ns_scale(1, CLV_DPI(lv));
                int interior_h = 2 * pad + 2 * ctrl_h + 2 * gap_sm + ci.visible_h
                                 + ns_key_depth(CLV_DPI(lv));   /* the action keys' lip + shadow */
                /* + the summary line under the card, when its batch has one
                 * (build_cmd_card_geometry takes it back off the box). */
                int container_h = 2 * border_w + interior_h + ci.summary_h;

                /* First command absorbs the full container height; the
                 * rest of this container's items (already known from the
                 * measurement above) are hidden -- painted by the
                 * container instead. */
                item->measured_height = container_h;
                for (int k = 1; k < ci.n; k++)
                    ci.items[k]->measured_height = 0;

                item = (ci.n > 0) ? ci.items[ci.n - 1]->next : item->next;
                continue;
            }
            item = item->next;
        }

        if (hdc2) ReleaseDC(lv->hwnd, hdc2);
    }

    /* Pass 3: compute total height (skip h=0 items) */
    int y = lv->msg_gap;
    int anchor_new_top = 0, anchor_new_h = 0;
    item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        if (item->measured_height > 0) {
            if (anchor_id >= 0 && item->id == anchor_id) {
                anchor_new_top = y;
                anchor_new_h = item->measured_height;
            }
            y += item->measured_height + lv->msg_gap;
        }
        item = item->next;
    }

    /* Reserve space for the activity indicator when active */
    if (lv->activity && lv->activity->phase != ACTIVITY_IDLE)
        y += ns_scale(BASE_ACTIVITY_H, CLV_DPI(lv)) + lv->msg_gap;

    lv->total_height = y;
    lv->viewport_height = rc.bottom - rc.top;

    /* Content/viewport change: follow the bottom while stuck, otherwise
     * keep the current position (re-clamped to the new valid range). */
    int max_scroll = lv->total_height - lv->viewport_height;
    if ((fold_changed > 0 || turn_changed > 0 || think_anchored) &&
        anchor_id >= 0 &&
        anchor_new_h > 0)
        lv->scroll_y = stick_scroll_anchor(lv->stick_to_bottom, lv->scroll_y,
                                           anchor_old_top, anchor_new_top,
                                           anchor_new_h);
    lv->scroll_y = stick_scroll_on_layout(lv->stick_to_bottom, lv->scroll_y,
                                           max_scroll);

    update_scrollbar(lv);
}

/* Height-only twin of draw_ai_segment() (defined below, near paint_ai_item):
 * same layouter, same fonts, paint = 0. Kept as the single source of truth
 * for a prose segment's height so measure_item() and paint_ai_item() can
 * never drift apart. */
static int measure_ai_segment(ChatListView *lv, HDC hdc, const char *text,
                              int width)
{
    if (lv->render_markdown) {
        return md_measure_text(hdc, text, width,
                               lv->hFont, lv->hMonoFont, lv->hBoldFont,
                               lv->theme);
    }
    return clv_plain_height(lv, hdc, text, width, clv_font(lv));
}

/* One chat_exec_split() segment as its own NUL-terminated string, for the
 * painters and the measurer. Caller frees. NULL when the segment is empty or
 * the allocation fails; both callers then skip it (an empty command paints
 * nothing). */
static char *chat_seg_dup(const char *text, const ChatSeg *seg)
{
    int n = seg->end - seg->start;
    if (n <= 0) return NULL;
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) return NULL;
    memcpy(s, text + seg->start, (size_t)n);
    s[n] = '\0';
    return s;
}

/* Height-only twin of draw_ai_text_with_exec() (near paint_ai_item): walks
 * the same chat_exec_split() segments -- prose through measure_ai_segment(),
 * commands through the plain layouter in the mono font -- so the two can
 * never disagree about an [EXEC]-bearing message's height. */
static int measure_ai_text_with_exec(ChatListView *lv, HDC hdc,
                                     const char *text, int width)
{
    int len = (int)strlen(text);
    int pos = 0, total_h = 0;
    ChatSeg seg;
    while (chat_exec_split(text, len, &pos, &seg)) {
        char *s = chat_seg_dup(text, &seg);
        if (!s) continue;
        if (seg.kind == CHAT_SEG_PROSE)
            total_h += measure_ai_segment(lv, hdc, s, width);
        else
            total_h += clv_plain_height(lv, hdc, s, width, clv_mono(lv));
        secure_zero(s, strlen(s));      /* a copy of message text */
        free(s);
    }
    return total_h;
}

/* ── Measure a single item ──────────────────────────────────────────── */

static int measure_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                        int width)
{
    int text_w;
    HGDIOBJ old_font;

    /* An item with no text measures as a bare gap -- except a command (its
     * text lives in u.cmd.command) and an AI reply that already carries
     * thinking text: while reasoning streams, the reply text is still empty
     * but the Thinking header and box are painted, so it must measure as
     * an AI item or the list under-counts it by the whole box and stops
     * following the stream (v1.1.6 fix). */
    int ai_with_thinking = (item->type == CHAT_ITEM_AI_TEXT &&
                            item->u.ai.thinking_text &&
                            item->u.ai.thinking_text[0]);
    if ((!item->text || item->text_len == 0) &&
        !(item->type == CHAT_ITEM_COMMAND && item->u.cmd.command) &&
        !ai_with_thinking)
        return lv->msg_gap;

    switch (item->type) {
    case CHAT_ITEM_USER:
        /* User bubble: the plain layouter at clv_user_text_w(), the width
         * paint_user_item() lays the text out at. */
        return clv_plain_height(lv, hdc, item->text,
                                clv_user_text_w(lv, width), clv_font(lv))
               + 2 * lv->user_pad_v;

    case CHAT_ITEM_AI_TEXT: {
        /* AI text: left-indented, at clv_ai_text_w() -- the width
         * paint_ai_item() lays it out at. */
        text_w = clv_ai_text_w(lv, width);

        /* Mirrors paint_ai_item's draw_ai_text_with_exec() segment-by-
         * segment exactly (see measure_ai_text_with_exec()'s comment) so
         * an [EXEC]-bearing message never measures a different height
         * than it paints. */
        int h = measure_ai_text_with_exec(lv, hdc, item->text, text_w);

        /* Icon row + gap before content (must match paint_ai_item layout) */
        int total = h + ns_scale(BASE_ICON_SIZE, CLV_DPI(lv)) + ns_scale(4, CLV_DPI(lv));

        /* Thinking disclosure height — a clickable row plus, when
         * expanded, a body box capped at half the thread height. Box
         * position doesn't matter for a height-only measurement, so
         * box_left/content_top are just 0. */
        if (item->u.ai.thinking_text && item->u.ai.thinking_text[0]) {
            ThinkingLayout tl;
            build_thinking_layout(lv, hdc, item, 0, text_w, 0, &tl, NULL);
            total += tl.total_h + ns_scale(SP_SM, CLV_DPI(lv));
        }

        /* Read aloud button row (the stored flag; paint_ai_item adds the
         * same row). */
        if (clv_read_btn_shown(item)) total += read_button_row_h(CLV_DPI(lv));

        return total;
    }

    case CHAT_ITEM_COMMAND: {
        /* Settled commands paint as one compact inline row (command text +
         * outcome chip, no card/checkbox) via paint_cmd_settled_row() --
         * see build_cmd_card_geometry's caller in on_paint. Row height
         * matches approval_row_height() exactly like an unsettled row so
         * scroll maths and the container never need to special-case it. */
        if (item->u.cmd.settled) {
            /* A finished card folded to one row (chat_msg_fold_refresh()):
             * a closed group's first row is the fold row alone and its other
             * rows take no height; an open group's first row is the fold row
             * above its own row. Folding marks the group dirty, so this is
             * measured again exactly when it changes. */
            const int fold_h = ns_scale(SZ_CTRL_H, CLV_DPI(lv));
            if (item->u.cmd.fold_hidden) return 0;
            if (item->u.cmd.fold == CHAT_FOLD_CLOSED) return fold_h;
            int text_line_h;
            old_font = SelectObject(hdc, lv->hMonoFont ? lv->hMonoFont
                                                        : GetStockObject(ANSI_FIXED_FONT));
            {
                TEXTMETRICA tm;
                GetTextMetricsA(hdc, &tm);
                text_line_h = tm.tmHeight;
            }
            SelectObject(hdc, old_font);
            int row_h = item->u.cmd.panel ? clv_panel_row_h(lv, text_line_h)
                                          : clv_cmd_row_h(lv, text_line_h);
            {
                RECT client;
                GetClientRect(lv->hwnd, &client);
                const int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
                ApprovalCallout co;
                (void)clv_settled_callout(lv, hdc, item, side_pad,
                                          client.right - side_pad, 0, &co);
                row_h += co.h;
            }
            if (item->u.cmd.panel & CHAT_PANEL_FIRST) row_h += clv_panel_pad(lv);
            if (item->u.cmd.panel & CHAT_PANEL_LAST)  row_h += clv_panel_pad(lv);
            char summary[CLV_SUMMARY_MAX];
            if (clv_batch_summary_text(lv, item, summary, sizeof(summary)))
                row_h += clv_batch_summary_h(lv, hdc);
            if (item->u.cmd.fold == CHAT_FOLD_OPEN) row_h += fold_h;
            return row_h;
        }
        /* Unsettled commands are grouped by recalc_layout's Pass 2 into a
         * single scrollable container (first item absorbs the container
         * height, the rest go to 0), so the exact value returned here is
         * always overwritten. One fixed-height row, matching
         * approval_card_layout's row height, keeps Pass 1 from treating
         * this item as needing another remeasure. */
        {
            int text_line_h;
            old_font = SelectObject(hdc, lv->hMonoFont ? lv->hMonoFont
                                                        : GetStockObject(ANSI_FIXED_FONT));
            {
                TEXTMETRICA tm;
                GetTextMetricsA(hdc, &tm);
                text_line_h = tm.tmHeight;
            }
            SelectObject(hdc, old_font);
            return clv_cmd_row_h(lv, text_line_h);
        }
    }

    case CHAT_ITEM_TOOL_CALL:
    case CHAT_ITEM_TOOL_RESULT:
    case CHAT_ITEM_STATUS:
        /* The plain layouter in the small font at clv_status_text_w(), the
         * width paint_status_item() uses, plus 8 px of slack. */
        return clv_status_item_h(lv, item,
                                 clv_plain_height(lv, hdc, item->text,
                                                  clv_status_item_w(lv, item, width),
                                                  clv_small(lv)));

    default:
        return lv->msg_gap;
    }
}

/* ══════════════════════════════════════════════════════════════════════
 *  Scrollbar management
 * ══════════════════════════════════════════════════════════════════════ */

static void update_scrollbar(ChatListView *lv)
{
    /* Every scroll-position change ends here: one the reader did not make
     * (a new message following the bottom, a re-layout, a programmatic jump)
     * moves the box the held tip points at as well. */
    if (lv->held_tip && lv->scroll_y != lv->held_tip_scroll_y)
        clv_held_tip_hide(lv);
    if (lv->ext_scrollbar) {
        int max_val = lv->total_height > 0 ? lv->total_height - 1 : 0;
        csb_set_range(lv->ext_scrollbar, 0, max_val, lv->viewport_height);
        csb_set_pos(lv->ext_scrollbar, lv->scroll_y);
    }
}

static void clamp_scroll(ChatListView *lv)
{
    int max_scroll = lv->total_height - lv->viewport_height;
    if (max_scroll < 0) max_scroll = 0;
    if (lv->scroll_y > max_scroll) lv->scroll_y = max_scroll;
    if (lv->scroll_y < 0) lv->scroll_y = 0;
}

/* Call after any user-driven scroll change (wheel, scrollbar, keyboard,
 * selection-drag auto-scroll) once lv->scroll_y has been set/clamped to
 * its final value for the event. Recomputes stick_to_bottom from the
 * resulting position -- reaching the bottom re-engages stick, anything
 * else releases it -- and refreshes the scrollbar + repaint. */
static void after_user_scroll(ChatListView *lv)
{
    clv_held_tip_hide(lv);   /* the box it points at has moved */
    int max_scroll = lv->total_height - lv->viewport_height;
    if (max_scroll < 0) max_scroll = 0;
    lv->stick_to_bottom = stick_scroll_after_user(lv->scroll_y, max_scroll);
    update_scrollbar(lv);
    InvalidateRect(lv->hwnd, NULL, FALSE);
}

/* ── Recalculate scaled layout constants from current dpi_scale ─────── */

static void recalc_dpi_constants(ChatListView *lv)
{
    lv->msg_gap    = ns_scale(BASE_MSG_GAP, CLV_DPI(lv));
    lv->user_pad_h = ns_scale(BASE_USER_PAD_H, CLV_DPI(lv));
    lv->user_pad_v = ns_scale(BASE_USER_PAD_V, CLV_DPI(lv));
    lv->ai_indent  = ns_scale(BASE_AI_INDENT, CLV_DPI(lv));
    lv->code_pad   = ns_scale(BASE_CODE_PAD, CLV_DPI(lv));
}

/* ── Character selection: the selection in reading order ───────────── */

/* The current selection as an ordered pair (a before b). Returns 0 when
 * there is none or it is empty. */
static int clv_sel_ordered(const ChatListView *lv, ChatSelPos *a, ChatSelPos *b)
{
    if (!lv->sel_valid) return 0;
    *a = lv->sel_anchor;
    *b = lv->sel_focus;
    if (chat_sel_cmp(*a, *b) > 0) {
        ChatSelPos t = *a;
        *a = *b;
        *b = t;
    }
    return chat_sel_cmp(*a, *b) < 0;
}

/* ── Selection: keys and the Thinking box under a drag ─────────────── */

/* The client y of the top of `target`'s band, or INT_MIN when it is not in
 * the list (the walk on_paint() and clv_hit() use). */
static int clv_item_top_y(const ChatListView *lv, const ChatMsgItem *target)
{
    int y = lv->msg_gap - lv->scroll_y;
    if (!lv->msg_list) return INT_MIN;
    for (const ChatMsgItem *it = lv->msg_list->head; it; it = it->next) {
        int h = it->measured_height;
        if (h == 0) continue;
        if (it == target) return y;
        y += h + lv->msg_gap;
    }
    return INT_MIN;
}

/* The Thinking box's layout for `it` at list y `top`: the one place the box
 * edges and the content top are worked out from the client width and the DPI,
 * so the wheel handler and the selection code read the same geometry.
 * `full_h` gets the wrapped text's height (build_thinking_layout() keeps it
 * cached per item by text length, box width and line height, so a call with
 * nothing changed measures no text). */
static void clv_think_geometry(ChatListView *lv, HDC dc, ChatMsgItem *it,
                               int top, ThinkingLayout *tl, int *full_h)
{
    int dpi = CLV_DPI(lv);
    int side_pad = ns_scale(BASE_SIDE_PAD, dpi);
    RECT crc;
    GetClientRect(lv->hwnd, &crc);
    build_thinking_layout(lv, dc, it, side_pad + lv->ai_indent,
                          (crc.right - crc.left) - 2 * side_pad,
                          top + ns_scale(BASE_ICON_SIZE, dpi) + ns_scale(4, dpi),
                          tl, full_h);
}

/* The visible body rect of `it`'s Thinking box (the geometry the wheel
 * handler uses) and the wrapped text's full height. Returns 0 when the
 * item has no scrollable Thinking box. */
static int clv_think_body(ChatListView *lv, ChatMsgItem *it, RECT *body,
                          int *full_h, int *line_h)
{
    if (it->type != CHAT_ITEM_AI_TEXT || !it->u.ai.thinking_text ||
        !it->u.ai.thinking_text[0] ||
        !think_mode_wheel_scrolls((ThinkMode)it->u.ai.thinking_mode))
        return 0;
    int top = clv_item_top_y(lv, it);
    if (top == INT_MIN) return 0;
    HDC dc = GetDC(lv->hwnd);
    if (!dc) return 0;
    ThinkingLayout tl;
    int fh = 0;
    clv_think_geometry(lv, dc, it, top, &tl, &fh);
    HGDIOBJ old = SelectObject(dc, clv_font(lv));
    TEXTMETRIC tm;
    GetTextMetrics(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(lv->hwnd, dc);
    SetRect(body, tl.body.x, tl.body.y, tl.body.x + tl.body.w,
            tl.body.y + tl.body.h);
    *full_h = fh;
    *line_h = tm.tmHeight > 0 ? tm.tmHeight : ns_scale(16, CLV_DPI(lv));
    return 1;
}

/* Move the Thinking body by `lines` lines (negative: up) given its geometry
 * already worked out. Returns 1 when it moved. */
static int clv_think_scroll_apply(ChatListView *lv, ChatMsgItem *it, int lines,
                                  int full_h, int body_h, int line_h)
{
    int max_scroll = full_h - body_h;
    if (max_scroll <= 0) return 0;
    int old_sy = it->u.ai.thinking_scroll_y;
    int sy = think_scroll_lines(old_sy, lines, line_h, full_h, body_h);
    if (sy == old_sy) return 0;
    it->u.ai.thinking_scroll_y = sy;
    it->u.ai.thinking_autoscroll = stick_scroll_after_user(sy, max_scroll);
    InvalidateRect(lv->hwnd, NULL, FALSE);
    return 1;
}

/* Scroll the Thinking body by `lines` lines (negative: up). Returns 1 when
 * it moved. */
static int clv_think_scroll_by(ChatListView *lv, ChatMsgItem *it, int lines)
{
    RECT body;
    int full_h = 0, line_h = 0;
    if (!clv_think_body(lv, it, &body, &full_h, &line_h)) return 0;
    return clv_think_scroll_apply(lv, it, lines, full_h,
                                  body.bottom - body.top, line_h);
}

/* The open Thinking box whose scroll bar is at (mx, my): the thumb's column,
 * a couple of pixels either side. NULL when there is none there; else its
 * body, text height and line height. */
static ChatMsgItem *clv_think_bar_at(ChatListView *lv, int mx, int my,
                                     RECT *body, int *full_h, int *line_h)
{
    if (!lv->msg_list || my < lv->sticky_bottom) return NULL;
    const int dpi = CLV_DPI(lv);
    for (ChatMsgItem *it = lv->msg_list->head; it; it = it->next) {
        if (it->type != CHAT_ITEM_AI_TEXT || !it->measured_height ||
            it->u.ai.thinking_mode != THINK_MODE_OPEN ||
            !clv_think_body(lv, it, body, full_h, line_h))
            continue;
        if (my >= body->top && my < body->bottom &&
            mx >= body->right - ns_scale(8, dpi) &&
            mx < body->right + ns_scale(2, dpi) &&
            *full_h > body->bottom - body->top)
            return it;
    }
    return NULL;
}

/* A button-down on that scroll bar: the thumb starts a drag, the track above
 * or below it pages. Returns 1 when the press was the scroll bar's, so no
 * text selection starts. */
static int clv_think_bar_press(ChatListView *lv, int mx, int my)
{
    RECT body;
    int full_h = 0, line_h = 0, y = 0, h = 0;
    ChatMsgItem *it = clv_think_bar_at(lv, mx, my, &body, &full_h, &line_h);
    if (!it) return 0;
    const int vis_h = body.bottom - body.top;
    if (!think_thumb(vis_h, full_h, ns_scale(20, CLV_DPI(lv)),
                     it->u.ai.thinking_scroll_y, &y, &h))
        return 0;
    const int at = my - body.top;
    if (at >= y && at < y + h) {
        lv->think_drag_id = it->id;
        lv->think_drag_grab = at - y;
        SetCapture(lv->hwnd);
    } else {
        int page = vis_h / line_h;
        if (page < 1) page = 1;
        clv_think_scroll_apply(lv, it, at < y ? -page : page, full_h, vis_h,
                               line_h);
    }
    return 1;
}

/* The held thumb follows the pointer. The geometry is read afresh: the text
 * may still be arriving. */
static void clv_think_thumb_drag(ChatListView *lv, int my)
{
    ChatMsgItem *it = chat_msg_find(lv->msg_list, lv->think_drag_id);
    RECT body;
    int full_h = 0, line_h = 0, y = 0, h = 0;
    if (!it || !clv_think_body(lv, it, &body, &full_h, &line_h)) return;
    const int vis_h = body.bottom - body.top;
    if (!think_thumb(vis_h, full_h, ns_scale(20, CLV_DPI(lv)),
                     it->u.ai.thinking_scroll_y, &y, &h))
        return;
    const int sy = think_thumb_scroll(vis_h, full_h, h,
                                      my - lv->think_drag_grab - body.top);
    it->u.ai.thinking_scroll_y = sy;
    it->u.ai.thinking_autoscroll = stick_scroll_after_user(sy, full_h - vis_h);
    InvalidateRect(lv->hwnd, NULL, FALSE);
}

/* A drag whose pointer is above or below the Thinking box the focus is
 * in scrolls that box by selection_autoscroll_step() lines per drag event,
 * as the list does at its own edges. */
static void clv_drag_think_scroll(ChatListView *lv, int my)
{
    ChatMsgItem *it = NULL;
    if (lv->sel_focus.part != TR_PART_THINKING) return;
    it = chat_msg_find(lv->msg_list, lv->sel_focus.msg_id);
    if (!it) return;
    RECT body;
    int full_h = 0, line_h = 0;
    if (!clv_think_body(lv, it, &body, &full_h, &line_h)) return;
    int step = selection_autoscroll_step(my, body.top, body.bottom, line_h);
    if (step != 0)   /* the geometry just read serves the scroll too */
        clv_think_scroll_apply(lv, it, step, full_h, body.bottom - body.top, line_h);
}

/* After the focus moved: scroll the list (and the Thinking box the focus is
 * in) until the focus's line is on screen. `dir` is the direction the focus
 * travelled, for a line the box has clipped away. */
static void clv_focus_into_view(ChatListView *lv, int dir)
{
    for (int tries = 0; tries < 6; tries++) {
        UpdateWindow(lv->hwnd);                 /* current runs */
        if (!lv->sel_valid && !lv->sel_keys) return;
        ChatMsgItem *it = chat_msg_find(lv->msg_list, lv->sel_focus.msg_id);
        if (!it) return;
        int x = 0, y = 0, h = 0;
        if (!text_runs_locate(&it->runs, lv->sel_focus.part,
                              lv->sel_focus.off, &x, &y, &h)) {
            /* Not painted: a line the Thinking box clips away, or an item
             * outside the viewport. */
            if (lv->sel_focus.part == TR_PART_THINKING &&
                clv_think_scroll_by(lv, it, dir < 0 ? -1 : 1))
                continue;
            int top = clv_item_top_y(lv, it);
            int ih = it->measured_height;
            if (top == INT_MIN) return;
            int old = lv->scroll_y;
            if (top < 0 || ih >= lv->viewport_height)
                lv->scroll_y += top - lv->msg_gap;
            else
                lv->scroll_y += top + ih + lv->msg_gap - lv->viewport_height;
            clamp_scroll(lv);
            if (lv->scroll_y == old) return;
            after_user_scroll(lv);
            continue;
        }
        int old = lv->scroll_y;
        if (y < lv->sticky_bottom) lv->scroll_y += y - lv->sticky_bottom;
        else if (y + h > lv->viewport_height)
            lv->scroll_y += y + h - lv->viewport_height;
        clamp_scroll(lv);
        if (lv->scroll_y != old) after_user_scroll(lv);
        return;
    }
}

/* clv_hit() for the item content only: the pinned copy of a user bubble,
 * which covers the top of the list, does not answer. */
static int clv_hit_content(ChatListView *lv, int mx, int my, ChatSelPos *out)
{
    int pinned = lv->pinned_id;
    lv->pinned_id = 0;
    int ok = clv_hit(lv, mx, my, out);
    lv->pinned_id = pinned;
    return ok;
}

/* Shift+arrow with a selection: move the focus by a cluster (Left, Right)
 * or a line (Up, Down), the latter in the column the first of them started
 * from, so a short line on the way does not lose it. Returns 1 when the key
 * was taken. */
static int clv_shift_arrow(ChatListView *lv, WPARAM vk)
{
    if (!(lv->sel_valid || lv->sel_keys) || lv->sel_active || !lv->msg_list)
        return 0;
    int dir = (vk == VK_LEFT || vk == VK_UP) ? -1 : 1;
    ChatSelPos np = lv->sel_focus;
    int col_x = 0, col_on = 0;      /* the column of a move by a line */
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        np = chat_sel_step_char(lv->msg_list, lv->sel_focus, dir);
    } else {
        UpdateWindow(lv->hwnd);                 /* hit-test against current runs */
        ChatMsgItem *it = chat_msg_find(lv->msg_list, lv->sel_focus.msg_id);
        if (!it) return 1;
        for (int tries = 0; tries < 2; tries++) {
            int x = 0, y = 0, h = 0;
            if (!text_runs_locate(&it->runs, lv->sel_focus.part,
                                  lv->sel_focus.off, &x, &y, &h))
                break;
            int pitch = text_runs_line_pitch(&it->runs, lv->sel_focus.part, y);
            if (pitch <= 0) pitch = h > 0 ? h : 1;
            int ty = y + h / 2 + dir * pitch;
            if (lv->sel_focus.part == TR_PART_THINKING && tries == 0) {
                /* Runs exist only for the rows the box shows: with none
                 * further in the direction of travel, the box scrolls one
                 * line first. */
                int row_there = 0;          /* a painted row in that direction */
                for (int i = 0; i < it->runs.n && !row_there; i++) {
                    const TextRun *r = &it->runs.v[i];
                    if (r->part == TR_PART_THINKING &&
                        (dir > 0 ? r->y > y : r->y < y))
                        row_there = 1;
                }
                RECT body;
                int full_h = 0, line_h = 0;
                if (!row_there &&
                    clv_think_body(lv, it, &body, &full_h, &line_h) &&
                    clv_think_scroll_by(lv, it, dir)) {
                    UpdateWindow(lv->hwnd);
                    if (!lv->sel_valid && !lv->sel_keys) return 1;
                    continue;               /* locate the focus again */
                }
            }
            ChatSelPos hit;
            col_x = (lv->sel_col_on &&
                     chat_sel_cmp(lv->sel_col_at, lv->sel_focus) == 0)
                    ? lv->sel_col_x : x;
            if (clv_hit_content(lv, col_x, ty, &hit) &&
                chat_sel_cmp(hit, lv->sel_focus) * dir > 0) {
                np = hit;
                col_on = 1;
            }
            break;
        }
        if (chat_sel_cmp(np, lv->sel_focus) == 0)   /* no line there: a step */
            np = chat_sel_step_char(lv->msg_list, lv->sel_focus, dir);
    }
    if (chat_sel_cmp(np, lv->sel_focus) == 0) return 1;
    lv->sel_focus = np;
    lv->sel_col_on = col_on;
    lv->sel_col_x = col_x;
    lv->sel_col_at = np;
    lv->sel_valid = chat_sel_cmp(lv->sel_anchor, lv->sel_focus) != 0;
    lv->sel_keys = !lv->sel_valid;      /* back on the anchor: still live */
    InvalidateRect(lv->hwnd, NULL, FALSE);
    clv_focus_into_view(lv, dir);
    return 1;
}

/* The run context for painting part `part` (part_len bytes) of `item`:
 * runs go to `runs`, text[0] of what is painted is source offset `base`,
 * and the selection range is the part of the current selection that lies
 * in this part. `surface` is the colour the text sits on. */
static void clv_run_ctx(const ChatListView *lv, MdRunCtx *rc,
                        const ChatMsgItem *item, int part, int part_len,
                        TextRuns *runs, int base, COLORREF surface)
{
    memset(rc, 0, sizeof(*rc));
    rc->runs = runs;
    rc->base = base;
    rc->part = part;
    rc->focus = RGB_FROM_THEME(ui_theme_sel_hue(ns_tokens(), 0));
    rc->surface = surface;
    ChatSelPos a, b;
    int s = 0, e = 0;
    if (clv_sel_ordered(lv, &a, &b) &&
        chat_sel_part_range(a, b, item->id, part, part_len, &s, &e)) {
        rc->sel_start = s;
        rc->sel_end = e;
    }
}

/* ══════════════════════════════════════════════════════════════════════
 *  Paint routines
 * ══════════════════════════════════════════════════════════════════════ */

/* Paint a user bubble. `pinned` paints the copy pinned at the top of the
 * list: its runs go to item->pinned_runs, so a hit on the pin resolves to
 * the text under the pointer (spec 2026-10-18 section 3). */
static int paint_user_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                           RECT *rc, int pinned)
{
    const ThemeChatColors *tc = &lv->theme->chat;
    int cw = (rc->right - rc->left) + 2 * ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));

    /* Right-align the bubble */
    int bubble_w = (rc->right - rc->left);
    int max_w = (cw * 3) / 4;
    if (bubble_w > max_w) bubble_w = max_w;

    RECT bubble;
    bubble.right  = rc->right;
    bubble.left   = rc->right - bubble_w;
    bubble.top    = rc->top;
    bubble.bottom = rc->bottom;

    /* Draw bubble background */
    COLORREF bubble_clr = RGB_FROM_THEME(tc->user_bubble);
    ns_draw_round_fill(hdc, &bubble, ns_scale(R_CARD, CLV_DPI(lv)),
                       bubble_clr, 255);

    /* Text: the plain layouter at the width measure_item() used. */
    MdRunCtx urc;
    clv_run_ctx(lv, &urc, item, TR_PART_MAIN, (int)item->text_len,
                pinned ? &item->pinned_runs : &item->runs, 0, bubble_clr);
    /* The bubble is filled with the accent the focus hue is drawn from, so
     * the highlight is black or white, whichever pushes away from the
     * bubble's own text colour (ui_theme_sel_hue). */
    urc.focus = RGB_FROM_THEME(ui_theme_sel_hue(ns_tokens(), 1));
    HFONT f = clv_font(lv);
    int text_h = md_render_ex(hdc, item->text ? item->text : "",
                              bubble.left + lv->user_pad_h,
                              bubble.top + lv->user_pad_v,
                              clv_user_text_w(lv, cw), f, f, f, lv->theme,
                              MD_MODE_PLAIN, 1, RGB_FROM_THEME(tc->user_text),
                              NULL, &urc);
    if (!pinned) item->painted_height = text_h + 2 * lv->user_pad_v;

    return rc->bottom - rc->top;
}

/* Render one AI text segment. Markdown when lv->render_markdown is on,
 * plain word-wrapped UTF-8 in lv->hFont otherwise. The [EXEC] purple
 * monospace path is handled by draw_ai_text_with_exec — segments passed
 * here never contain [EXEC] markers. Returns height consumed in pixels. */
/* Forget last frame's code-block copy glyphs (and free their text). */
static void clv_code_hits_clear(ChatListView *lv)
{
    for (int i = 0; i < lv->n_code_hits; i++) {
        free(lv->code_hits[i].text);
        lv->code_hits[i].text = NULL;
    }
    lv->n_code_hits = 0;
}

/* Cap on the text one code-block copy glyph carries, in bytes. */
#define CLV_CODE_COPY_MAX 65536

/* After a markdown segment was rendered with `bo` asking for its fenced
 * blocks: pair every block's painted rect with its body span from
 * md_code_blocks() (run on `text` exactly as the renderer saw it), draw a
 * copy glyph in the margin the renderer kept free, and remember it for
 * hover and click. If the two counts disagree the segment gets no glyphs --
 * never a glyph that copies the wrong block. A block with an empty body, or
 * narrower than two icons, gets none either. `*blk_next` numbers the item's
 * blocks across its [EXEC]-split segments; blocks past the 15th get no
 * glyph. */
static void paint_code_copy_glyphs(ChatListView *lv, HDC hdc,
                                   const char *text, int item_id,
                                   const MdBlockOut *bo, int *blk_next)
{
    int dpi = CLV_DPI(lv);
    MdCodeSpan spans[CLV_CODE_BLOCKS_PER_ITEM];
    int n_spans = md_code_blocks(text, strlen(text), spans,
                                 CLV_CODE_BLOCKS_PER_ITEM);
    int n = bo->count < CLV_CODE_BLOCKS_PER_ITEM ? bo->count
                                                 : CLV_CODE_BLOCKS_PER_ITEM;
    int first = *blk_next;
    *blk_next += n;
    if (n_spans != bo->count) return;

    int icon = ns_scale(SZ_ICON, dpi);
    int inset = ns_scale(SP_XS, dpi);
    for (int i = 0; i < n; i++) {
        int blk = first + i;
        if (blk >= CLV_CODE_BLOCKS_PER_ITEM) break;
        if (spans[i].end <= spans[i].start) continue;      /* empty body */
        const NsRect *r = &bo->rects[i];
        if (r->w < 2 * icon || r->h <= 0) continue;
        if (lv->n_code_hits >= CLV_CODE_HITS_MAX) break;

        NsRect g;
        g.w = icon;
        g.h = icon;
        g.x = r->x + r->w - inset - icon;
        g.y = r->h >= icon ? r->y : r->y + (r->h - icon) / 2;

        ClvCodeHit *h = &lv->code_hits[lv->n_code_hits];
        /* Copy a few bytes past the cap so utf8_cut_at() can tell whether
         * the cap would split a multi-byte character. */
        size_t blen = spans[i].end - spans[i].start;
        if (blen > CLV_CODE_COPY_MAX + 4) blen = CLV_CODE_COPY_MAX + 4;
        h->text = (char *)malloc(blen + 1);
        if (!h->text) continue;
        memcpy(h->text, text + spans[i].start, blen);
        h->text[blen] = '\0';
        h->len = utf8_cut_at(h->text, CLV_CODE_COPY_MAX + 1);
        h->item_id = item_id;
        h->block = blk;
        SetRect(&h->rc, g.x, g.y, g.x + g.w, g.y + g.h);
        lv->n_code_hits++;

        paint_copy_glyph(lv, hdc, &g, CLV_CODE_COPY_ID(item_id, blk),
                         lv->theme->chat.cmd_bg);
    }
}

static int draw_ai_segment(ChatListView *lv, HDC hdc, const char *text,
                           int x, int y, int width, int item_id,
                           int *blk_next, MdRunCtx *rc)
{
    if (lv->render_markdown) {
        int want = blk_next && item_id >= 0 && item_id < CLV_ITEM_ID_LIMIT;
        NsRect rects[CLV_CODE_BLOCKS_PER_ITEM];
        MdBlockOut bo = { rects, CLV_CODE_BLOCKS_PER_ITEM,
                          ns_scale(SZ_ICON, CLV_DPI(lv))
                              + ns_scale(SP_XS, CLV_DPI(lv)), 0 };
        int h = md_render_ex(hdc, text, x, y, width,
                             lv->hFont, lv->hMonoFont, lv->hBoldFont,
                             lv->theme, MD_MODE_MARKDOWN, 1, 0,
                             want ? &bo : NULL, rc);
        if (want && bo.count > 0)
            paint_code_copy_glyphs(lv, hdc, text, item_id, &bo, blk_next);
        return h;
    }
    HFONT f = clv_font(lv);
    return md_render_ex(hdc, text, x, y, width, f, f, f, lv->theme,
                        MD_MODE_PLAIN, 1,
                        RGB_FROM_THEME(lv->theme->text_main), NULL, rc);
}

/* Draw an AI reply's text: the chat_exec_split() segments one under the
 * other -- prose through draw_ai_segment(), each command in the mono font
 * and the md code colour (ns_tokens()->md_code) through the plain layouter.
 * Every segment records its runs into item->runs at its own source offset.
 * Returns the height painted. */
static int draw_ai_text_with_exec(ChatListView *lv, HDC hdc,
                                  ChatMsgItem *item, const RECT *rc)
{
    const char *text = item->text ? item->text : "";
    int len = (int)item->text_len;
    int blk = 0;   /* code-block number within this item, across segments */
    /* The command text is selectable, so it takes the md code colour, walked
     * until it reads on bg_primary and under the selection tint over it. */
    COLORREF exec_clr = RGB_FROM_THEME(ns_tokens()->md_code);
    COLORREF surface = RGB_FROM_THEME(lv->theme->bg_primary);
    HFONT mono = clv_mono(lv);
    int width = rc->right - rc->left;
    int y = rc->top, pos = 0;
    ChatSeg seg;

    while (chat_exec_split(text, len, &pos, &seg)) {
        char *s = chat_seg_dup(text, &seg);
        if (!s) continue;
        MdRunCtx mrc;
        clv_run_ctx(lv, &mrc, item, TR_PART_MAIN, len, &item->runs,
                    seg.start, surface);
        if (seg.kind == CHAT_SEG_PROSE)
            y += draw_ai_segment(lv, hdc, s, rc->left, y, width, item->id,
                                 &blk, &mrc);
        else
            y += md_render_ex(hdc, s, rc->left, y, width, mono, mono, mono,
                              lv->theme, MD_MODE_PLAIN, 1, exec_clr, NULL,
                              &mrc);
        secure_zero(s, strlen(s));      /* a copy of message text */
        free(s);
    }
    return y - rc->top;
}

static int paint_ai_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                          RECT *rc)
{
    const ThemeChatColors *tc = &lv->theme->chat;
    const ThemeTokens *tok = ns_tokens();
    int icon_sz = ns_scale(BASE_ICON_SIZE, CLV_DPI(lv));
    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));

    /* AI avatar circle */
    HBRUSH avatar_br = CreateSolidBrush(RGB_FROM_THEME(tc->ai_accent));
    HGDIOBJ old_br = SelectObject(hdc, avatar_br);
    HPEN null_pen = CreatePen(PS_SOLID, 1, RGB_FROM_THEME(tc->ai_accent));
    HGDIOBJ old_pen = SelectObject(hdc, null_pen);
    Ellipse(hdc, rc->left, rc->top,
            rc->left + icon_sz, rc->top + icon_sz);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_br);
    DeleteObject(null_pen);
    DeleteObject(avatar_br);

    /* Sparkle glyph inset into the avatar circle */
    {
        int pad = ns_scale(4, CLV_DPI(lv));
        RECT spark_rc = { rc->left + pad, rc->top + pad,
                          rc->left + icon_sz - pad,
                          rc->top + icon_sz - pad };
        ns_icon_draw(hdc, NS_ICON_SPARKLE, &spark_rc,
                     RGB_FROM_THEME(ns_tokens()->accent.label),
                     (UINT)(96.0f * lv->dpi_scale));
    }

    /* "AI" label next to avatar */
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB_FROM_THEME(tc->ai_accent));
    HGDIOBJ old_font = SelectObject(hdc, lv->hBoldFont ? lv->hBoldFont
                                        : GetStockObject(DEFAULT_GUI_FONT));
    RECT label_rc;
    label_rc.left   = rc->left + icon_sz + ns_scale(6, CLV_DPI(lv));
    label_rc.top    = rc->top;
    label_rc.right  = rc->right;
    label_rc.bottom = rc->top + icon_sz;
    DrawTextA(hdc, "AI", 2, &label_rc,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    /* Model name after "AI" label in smaller font */
    if (lv->model_name[0]) {
        SIZE ai_sz;
        GetTextExtentPoint32A(hdc, "AI", 2, &ai_sz);
        SelectObject(hdc, lv->hSmallFont ? lv->hSmallFont
                         : GetStockObject(DEFAULT_GUI_FONT));
        char model_label[80];
        snprintf(model_label, sizeof(model_label), " \xC2\xB7 %s", lv->model_name);
        RECT model_rc = label_rc;
        model_rc.left += ai_sz.cx;
        draw_text_utf8(hdc, model_label, &model_rc,
                       DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        /* Restore font for content rendering below */
        SelectObject(hdc, lv->hFont ? lv->hFont
                          : GetStockObject(DEFAULT_GUI_FONT));
    }

    int content_top = rc->top + icon_sz + ns_scale(4, CLV_DPI(lv));

    /* ── Thinking disclosure: chevron + "Thinking" + a dimmed summary, and
     * (when expanded) the full reasoning on bg_secondary with an accent
     * bar down the left, scrollable inside a box capped at half the
     * thread height. Geometry from ai_panel_layout's thinking_layout() via
     * build_thinking_layout() -- shared with measure_item() and the
     * click/hover/wheel handlers so painting never drifts from hit-testing.
     * See docs/superpowers/specs/2026-09-07-ai-assist-panel-design.md
     * "Thought process". ─────────────────────────────────────────────── */
    if (item->u.ai.thinking_text && item->u.ai.thinking_text[0]) {
        int box_left  = rc->left + lv->ai_indent;
        int box_right = rc->right - side_pad;

        ThinkingLayout tl;
        int full_h = 0;
        build_thinking_layout(lv, hdc, item, box_left, box_right,
                              content_top, &tl, &full_h);
        const ThinkMode tmode = (ThinkMode)item->u.ai.thinking_mode;
        const int expanded = tmode != THINK_MODE_COLLAPSED;

        COLORREF dim_clr = RGB_FROM_THEME(tok->text_dim);

        /* Chevron: CHEV_RIGHT collapsed, a hand-drawn down "v" otherwise --
         * no down-pointing icon exists in the icon set. */
        RECT chev_rc = { tl.chevron.x, tl.chevron.y,
                         tl.chevron.x + tl.chevron.w,
                         tl.chevron.y + tl.chevron.h };
        if (expanded)
            draw_chevron_down(hdc, &chev_rc, dim_clr);
        else
            ns_icon_draw(hdc, NS_ICON_CHEV_RIGHT, &chev_rc, dim_clr,
                        (UINT)(96.0f * lv->dpi_scale));

        /* "Thinking" label (FONT_BODY), coloured by the row's mode */
        RECT think_label_rc = { tl.label.x, tl.label.y,
                                tl.label.x + tl.label.w, tl.label.y + tl.label.h };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB_FROM_THEME(
            think_mode_label_colour(&lv->theme->chat, tmode)));
        SelectObject(hdc, lv->hFont ? lv->hFont : GetStockObject(DEFAULT_GUI_FONT));
        /* Light themes: a pastel pill behind the label (the label itself is
         * text_main there).  Painted only over the label's own rectangle
         * grown by a pixel or two into the padding around it; no layout
         * rectangle changes.  0 = no pill (dark themes). */
        {
            const unsigned int pill =
                think_mode_pill_colour(&lv->theme->chat, tmode);
            if (pill) {
                SIZE tsz = { 0, 0 };
                GetTextExtentPoint32A(hdc, "Thinking", 8, &tsz);
                const int gx = ns_scale(2, CLV_DPI(lv));
                const int gy = ns_scale(1, CLV_DPI(lv));
                const int tw = tsz.cx < tl.label.w ? (int)tsz.cx : tl.label.w;
                RECT pill_rc = { think_label_rc.left - gx,
                                 think_label_rc.top - gy,
                                 think_label_rc.left + tw + gx,
                                 think_label_rc.bottom + gy };
                ns_draw_round_fill(hdc, &pill_rc,
                    ns_type_pill(pill_rc.bottom - pill_rc.top),
                    RGB_FROM_THEME(pill), 255);
            }
        }
        DrawTextA(hdc, "Thinking", -1, &think_label_rc,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

        /* Summary: "\xC2\xB7 N words" or "\xC2\xB7 streaming\xE2\x80\xA6", text_dim */
        {
            char summary_buf[32];
            ai_thinking_summary(ai_word_count(item->u.ai.thinking_text),
                                !item->u.ai.thinking_complete,
                                summary_buf, sizeof(summary_buf));
            RECT summary_rc = { tl.summary.x, tl.summary.y,
                                tl.summary.x + tl.summary.w,
                                tl.summary.y + tl.summary.h };
            SetTextColor(hdc, dim_clr);
            draw_text_utf8(hdc, summary_buf, &summary_rc,
                           DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX
                           | DT_END_ELLIPSIS);
        }

        if (expanded && tl.body.h > 0) {
            RECT body_rc = { tl.body.x, tl.body.y,
                             tl.body.x + tl.body.w, tl.body.y + tl.body.h };
            int pad_sm = ns_scale(SP_SM, CLV_DPI(lv));

            /* Accent bar down the left, STROKE_BAR wide (fixed px, not
             * DPI-scaled -- see ns_type.h). */
            RECT bar_rc = { box_left + pad_sm, body_rc.top,
                            box_left + pad_sm + STROKE_BAR, body_rc.bottom };
            HBRUSH accent_br = CreateSolidBrush(RGB_FROM_THEME(tok->accent.base));
            FillRect(hdc, &bar_rc, accent_br);
            DeleteObject(accent_br);

            /* Body background */
            HBRUSH bg_br2 = CreateSolidBrush(RGB_FROM_THEME(tok->bg_secondary.base));
            FillRect(hdc, &body_rc, bg_br2);
            DeleteObject(bg_br2);

            int vis_h = tl.body.h;
            /* Only the open box has a scrollbar; the compact and extended
             * boxes scroll by the wheel without one (the offset
             * build_thinking_layout settled) and reach the full text width. */
            const int scrolls = tmode == THINK_MODE_OPEN && full_h > vis_h;
            int sb_w = scrolls ? ns_scale(6, CLV_DPI(lv)) : 0;
            RECT clip_rc = body_rc;
            clip_rc.left += ns_scale(SP_XS, CLV_DPI(lv));
            clip_rc.right -= sb_w;

            int max_scroll = (full_h > vis_h) ? full_h - vis_h : 0;
            int eff_scroll = item->u.ai.thinking_scroll_y;
            if (eff_scroll > max_scroll) eff_scroll = max_scroll;
            if (eff_scroll < 0) eff_scroll = 0;

            HRGN clip_rgn = CreateRectRgnIndirect(&clip_rc);
            SelectClipRgn(hdc, clip_rgn);

            /* The body through the plain layouter at the width it was
             * measured at (build_thinking_layout's think_cache_text_w,
             * which is this clip's width); a run is recorded only where it
             * shows inside the clip. */
            const char *tt_full = item->u.ai.thinking_text;
            const size_t shown_len = clv_think_shown_len(tt_full, tmode);
            char *tt_owned = NULL;
            const char *tt = clv_text_prefix(tt_full, shown_len, &tt_owned);
            if (!tt) tt = "";
            MdRunCtx trc;
            clv_run_ctx(lv, &trc, item, TR_PART_THINKING, (int)shown_len,
                        &item->runs, 0,
                        RGB_FROM_THEME(tok->bg_secondary.base));
            trc.clip_top = clip_rc.top;
            trc.clip_bottom = clip_rc.bottom;
            HFONT tfont = clv_font(lv);
            md_render_ex(hdc, tt, clip_rc.left, clip_rc.top - eff_scroll,
                         item->u.ai.think_cache_text_w, tfont, tfont, tfont,
                         lv->theme, MD_MODE_PLAIN, 1, dim_clr, NULL, &trc);

            SelectClipRgn(hdc, NULL);
            DeleteObject(clip_rgn);
            free(tt_owned);

            /* Scrollbar thumb when the open box's content overflows */
            int thumb_y = 0, thumb_h = 0;
            if (scrolls && think_thumb(vis_h, full_h, ns_scale(20, CLV_DPI(lv)),
                                       eff_scroll, &thumb_y, &thumb_h)) {
                int sb_x = body_rc.right - sb_w;
                RECT thumb_rc = { sb_x, body_rc.top + thumb_y,
                                  sb_x + sb_w, body_rc.top + thumb_y + thumb_h };
                ns_draw_round_fill(hdc, &thumb_rc, sb_w / 2, dim_clr, 255);
            }
        }

        content_top += tl.total_h + ns_scale(SP_SM, CLV_DPI(lv));
    }

    /* Main AI text content */
    SetTextColor(hdc, RGB_FROM_THEME(lv->theme->text_main));
    SelectObject(hdc, lv->hFont ? lv->hFont
                                : GetStockObject(DEFAULT_GUI_FONT));
    RECT text_rc;
    text_rc.left   = rc->left + lv->ai_indent;
    text_rc.top    = content_top;
    text_rc.right  = text_rc.left
                     + clv_ai_text_w(lv, (rc->right - rc->left) + 2 * side_pad);
    text_rc.bottom = rc->bottom;
    int text_h = draw_ai_text_with_exec(lv, hdc, item, &text_rc);
    SelectObject(hdc, old_font);

    /* Actual painted extent, not just the measured one -- see the Activity
     * indicator overlap fix's on_paint()/painted_bottom tracking. Normally
     * equal to rc's own height, but a message can legitimately paint
     * taller than measure_item() predicted for it (very rare after the
     * measure_ai_text_with_exec() fix, but on_paint() must still cope). */
    int painted_h = (content_top - rc->top) + text_h;

    /* Read aloud button, in the row measure_item() reserved under the text
     * (the stored flag only; no turn walk while painting). */
    if (clv_read_btn_shown(item)) {
        ReadButtonLayout rb;
        read_button_layout(text_rc.left, content_top + text_h, CLV_DPI(lv), &rb);
        painted_h += rb.row.h;
        RECT grc = { rb.glyph.x, rb.glyph.y, rb.glyph.x + rb.glyph.w,
                     rb.glyph.y + rb.glyph.h };
        int reading = item->id == lv->read_id;
        NsIconId icon = reading ? NS_ICON_STOP : NS_ICON_SPEAKER;
        COLORREF clr;
        if (reading)
            clr = RGB_FROM_THEME(tok->accent.base);
        else if (lv->read_disabled)
            /* half way from the idle colour to the background: the
             * text_disabled token is brighter than text_dim */
            clr = rgb_alpha(RGB_FROM_THEME(tok->text_dim),
                            RGB_FROM_THEME(lv->theme->bg_primary), 0.5f);
        else
            clr = RGB_FROM_THEME(
                ns_hover_state_for(&lv->hover, CLV_READ_BTN_ID(item->id))
                    ? tok->text_main : tok->text_dim);
        /* No glyph where no hit can be recorded (table full). */
        if (lv->n_read_hits < CLV_READ_HITS_MAX) {
            ns_icon_draw(hdc, icon, &grc, clr, (UINT)CLV_DPI(lv));
            lv->read_hits[lv->n_read_hits].item_id = item->id;
            lv->read_hits[lv->n_read_hits].rc = grc;
            lv->n_read_hits++;
        }
    }
    item->painted_height = painted_h;
    return painted_h > (rc->bottom - rc->top) ? painted_h : (rc->bottom - rc->top);
}

/* Draw a command row's text in `text_rc`: one line of the mono font,
 * vertically centred. `flags` are the DrawText flags (the caller decides about
 * the ellipsis). */
static void paint_cmd_text(ChatListView *lv, HDC hdc, const char *cmd_text,
                           const RECT *text_rc, COLORREF text_clr, UINT flags)
{
    RECT cmd_rc = *text_rc;
    SetTextColor(hdc, text_clr);
    HGDIOBJ old_f = SelectObject(hdc, lv->hMonoFont ? lv->hMonoFont
                                      : GetStockObject(ANSI_FIXED_FONT));
    draw_text_utf8(hdc, cmd_text, &cmd_rc, flags);
    SelectObject(hdc, old_f);
}

/* Draw a row's call-out, one to three lines: caption font, the warning colour made
 * readable on `under`, the surface below the row. `r` is zero-size for a row
 * without one. */
static void paint_cmd_callout(ChatListView *lv, HDC hdc, const ChatMsgItem *item,
                              const NsRect *r, unsigned int under)
{
    if (r->w <= 0 || r->h <= 0 || !item->u.cmd.callout[0]) return;
    const ThemeTokens *tok = ns_tokens();
    /* Whole lines only: the gap below them would show the top of another. */
    RECT rc = { r->x, r->y, r->x + r->w, r->y + r->h - ns_scale(SP_XS, CLV_DPI(lv)) };
    HGDIOBJ old_f = SelectObject(hdc, ns_font(FONT_CAPTION, CLV_DPI(lv)));
    SetTextColor(hdc, RGB_FROM_THEME(theme_role_color(tok->warning.base, under,
                                                      tok->text_main)));
    draw_text_utf8(hdc, item->u.cmd.callout, &rc, CLV_CALLOUT_FLAGS | DT_END_ELLIPSIS);
    SelectObject(hdc, old_f);
}

/* ── Paint one approval-card v2 row: checkbox, command text (FONT_MONO,
 *    ellipsised per row->ellipsis), risk chip. No per-row Allow/Deny --
 *    decisions are card-wide now (Deny all / Run N selected). A held
 *    (blocked) row's checkbox paints disabled and its text dims. ────── */

static void paint_cmd_row(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                          const ApprovalRowLayout *row, int container_idx,
                          int row_idx)
{
    const ThemeChatColors *tc = &lv->theme->chat;
    const ThemeTokens *tok = ns_tokens();
    int dpi = CLV_DPI(lv);

    /* Risk chip */
    if (row->tag.w > 0 && row->tag.h > 0) {
        RECT tag_rc = { row->tag.x, row->tag.y,
                        row->tag.x + row->tag.w, row->tag.y + row->tag.h };
        COLORREF tbg, tfg;
        chatlv_safety_tag_colors(item->u.cmd.safety, &tbg, &tfg);
        ns_draw_chip(hdc, &tag_rc, tbg, tfg, lv->hSmallFont,
                    chatlv_safety_tag_text(item->u.cmd.safety));
    }

    /* A quoted marker (shown as code in the reply, never run): the row says
     * so itself, in a dim chip just left of the copy glyph -- the label
     * chat_cmd_label() gives the settled row too -- and the command text
     * gives up that room. The risk tag keeps its place; it still tells how
     * risky the command would be. */
    int text_right = row->text.x + row->text.w;
    int text_shortened = 0;
    if (item->u.cmd.quoted && row->text.w > 0 && row->text.h > 0) {
        ChatCmdIntent qintent = CHAT_CMD_INTENT_DIM;
        const char *qlabel = chat_cmd_label(item->u.cmd.approved,
                                            item->u.cmd.blocked, 1,
                                            item->u.cmd.run, &qintent);
        HGDIOBJ old_sf = SelectObject(hdc, lv->hSmallFont ? lv->hSmallFont
                                           : GetStockObject(DEFAULT_GUI_FONT));
        SIZE qsz = { 0, 0 };
        GetTextExtentPoint32A(hdc, qlabel, (int)strlen(qlabel), &qsz);
        SelectObject(hdc, old_sf);

        int gap = ns_scale(SP_XS, dpi);
        int q_right = row->copy.w > 0 ? row->copy.x - gap
                    : row->tag.w > 0  ? row->tag.x - gap
                                      : text_right;
        int q_left = q_right - (qsz.cx + 2 * ns_scale(SP_SM, dpi));
        if (q_left < row->text.x) q_left = row->text.x;
        int q_top = row->tag.h > 0 ? row->tag.y : row->text.y;
        int q_bot = q_top + (row->tag.h > 0 ? row->tag.h : row->text.h);
        RECT q_rc = { q_left, q_top, q_right, q_bot };
        COLORREF dim = RGB_FROM_THEME(tok->text_dim);
        if (q_right > q_left)
            ns_draw_chip(hdc, &q_rc,
                         rgb_alpha(dim, RGB_FROM_THEME(tok->bg_secondary.base),
                                   UI_DIM_TINT_ALPHA),
                         dim, lv->hSmallFont, qlabel);
        text_right = q_left - gap;
        text_shortened = 1;
    }

    /* Command text (single line, ellipsised when it doesn't fit) */
    if (row->text.w > 0 && row->text.h > 0 && text_right > row->text.x) {
        RECT text_rc = { row->text.x, row->text.y,
                         text_right, row->text.y + row->text.h };
        const char *cmd_text = item->u.cmd.command ? item->u.cmd.command
                                                   : item->text;
        /* Hovering the text brightens it to text_main; the click opens the
         * details popup. */
        int text_hot = ns_hover_state_for(&lv->hover,
                           CLV_CMD_ROW_HIT_ID(container_idx, row_idx, HIT_TEXT));
        COLORREF text_clr = text_hot ? RGB_FROM_THEME(tok->text_main)
                          : row->held ? RGB_FROM_THEME(tok->text_dim)
                                      : RGB_FROM_THEME(tc->cmd_text);
        UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT;
        if (row->ellipsis || text_shortened) flags |= DT_END_ELLIPSIS;
        paint_cmd_text(lv, hdc, cmd_text, &text_rc, text_clr, flags);
    }
    paint_cmd_callout(lv, hdc, item, &row->callout, tok->bg_secondary.base);

    /* Copy glyph between the text and the chip */
    paint_copy_glyph(lv, hdc, &row->copy,
                     CLV_CMD_ROW_HIT_ID(container_idx, row_idx, HIT_COPY),
                     tok->bg_secondary.base);

    /* Selection checkbox */
    if (row->checkbox.w > 0 && row->checkbox.h > 0) {
        RECT chk_rc = { row->checkbox.x, row->checkbox.y,
                        row->checkbox.x + row->checkbox.w,
                        row->checkbox.y + row->checkbox.h };
        if (row->held) {
            /* Disabled look -- held rows can't be checked. */
            ns_draw_round_stroke(hdc, &chk_rc, ns_scale(R_CTRL, dpi),
                                 RGB_FROM_THEME(tok->text_dim), STROKE_HAIRLINE);
        } else {
            int chk_hover = ns_hover_state_for(&lv->hover,
                                CLV_CMD_ROW_HIT_ID(container_idx, row_idx, HIT_CHECKBOX));
            if (item->u.cmd.selected) {
                COLORREF fill = chk_hover ? RGB_FROM_THEME(tok->success.hover)
                                          : RGB_FROM_THEME(tok->success.base);
                ns_draw_round_fill(hdc, &chk_rc, ns_scale(R_CTRL, dpi), fill, 255);
                SetTextColor(hdc, RGB_FROM_THEME(tok->success.label));
                DrawTextW(hdc, L"\x2713", 1, &chk_rc,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                COLORREF stroke = chk_hover ? RGB_FROM_THEME(tok->accent.base)
                                            : rgb_alpha(RGB_FROM_THEME(tok->text_dim),
                                                        RGB_FROM_THEME(tok->bg_secondary.base),
                                                        UI_CHECK_REST_ALPHA);
                ns_draw_round_stroke(hdc, &chk_rc, ns_scale(R_CTRL, dpi),
                                     stroke, STROKE_HAIRLINE);
            }
        }
    }
}

/* ── Paint a settled command as one compact inline row: command text on
 *    the left, an outcome chip ("ran"/"running"/"queued"/"not run"/
 *    "held"/"denied"/"skipped", from chat_cmd_label()) right-
 *    aligned. No card, no header, no checkbox, no buttons -- the command
 *    has already been decided and (for approved ones) already ran; this
 *    is just a record of what happened, matching the AI text's own
 *    [EXEC]-derived history. Geometry from ns_layout's settled_row_layout()
 *    so painting and measure_item() can never disagree about the row's
 *    height. ───────────────────────────────────────────────────────────── */

/* Geometry of one settled command row, shared by paint_cmd_settled_row()
 * and the hover/click hit-tests so they can never disagree. `left`/`right`
 * are the item rect's edges (on_paint's item_rc: the panel inset by
 * BASE_SIDE_PAD each side), `top` its top. Measures with `hdc`. */
typedef struct {
    ApprovalRowLayout layout;
    const char *cmd_text;
    const char *label;       /* outcome chip text */
    ChatCmdIntent intent;
    /* A finished card folded to one row (chat_msg_fold_refresh()): the first
     * row of the group carries the fold row, laid out like a collapsed
     * Thinking row. Closed, it is all there is (layout stays zero); open,
     * the row itself follows it at row_top. */
    int has_fold;
    ThinkingLayout fold;
    int row_top;             /* top of the command row proper */
    int row_bot;             /* and its bottom; the summary line may follow */
} SettledGeom;

/* The fold row's rect/chevron/label at (box_left..box_right, top): a
 * collapsed Thinking row's layout, so the two disclosures line up. */
static void clv_fold_layout(ChatListView *lv, int box_left, int box_right,
                            int top, ThinkingLayout *tl)
{
    NsRect avail = { box_left, top, box_right - box_left, 0 };
    thinking_layout(avail, 0, 0, 1, CLV_DPI(lv), tl);
}

static void settled_row_geometry(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                                 int left, int right, int top, SettledGeom *g)
{
    int dpi = CLV_DPI(lv);
    int side_pad = ns_scale(BASE_SIDE_PAD, dpi);

    /* Left/right edges match paint_ai_item's box -- the item rect is
     * already inset by side_pad on both sides (on_paint), so only the AI
     * indent and one more side_pad (matching paint_ai_item's box_right) are
     * needed here. */
    int box_left, box_right;
    clv_settled_edges(lv, item, left, right, &box_left, &box_right);

    memset(g, 0, sizeof(*g));
    g->row_top = top;
    if (item->u.cmd.fold != CHAT_FOLD_NONE) {
        const int fold_left = left + lv->ai_indent;
        const int fold_right = right - side_pad > fold_left ? right - side_pad : fold_left;
        clv_fold_layout(lv, fold_left, fold_right, top, &g->fold);
        g->has_fold = 1;
        if (item->u.cmd.fold == CHAT_FOLD_CLOSED) return;   /* no row */
        g->row_top = top + g->fold.total_h;
    }
    if (item->u.cmd.panel & CHAT_PANEL_FIRST) g->row_top += clv_panel_pad(lv);

    /* Outcome -> label + intent from chat_cmd_label() (src/core/chat_msg.c),
     * the single, natively tested place where the (approved, blocked, run)
     * triple becomes words: "held" for a blocked row, "denied", "skipped"
     * for one superseded before it was decided, and -- for an approved one
     * -- "queued" / "running" / "ran" / "not run" from u.cmd.run, which
     * chat_msg_batch_sync_run() keeps in step with the batch's
     * ApprovalQueue. */
    g->intent = CHAT_CMD_INTENT_DIM;
    if (item->u.cmd.tool) {
        /* A tool call's row: the outcome of the decision slot, not a run
         * state (nothing is ever sent to the terminal for it). */
        const ToolDecision outcome = (ToolDecision)item->u.cmd.tool_outcome;
        g->label = item->u.cmd.settings ? chat_settings_chip_label((int)outcome)
                                        : tool_decision_row_label(outcome);
        if (outcome == TOOL_DECISION_APPROVED)
            g->intent = CHAT_CMD_INTENT_INFO;
        else if (outcome == TOOL_DECISION_EXPIRED ||
                 outcome == TOOL_DECISION_CANCELLED)
            g->intent = CHAT_CMD_INTENT_WARNING;
    } else {
        g->label = chat_cmd_label(item->u.cmd.approved, item->u.cmd.blocked,
                                  item->u.cmd.quoted, item->u.cmd.run,
                                  &g->intent);
    }

    /* Chip label width, measured with the small font: label width plus
     * SP_SM padding on both sides. */
    HGDIOBJ old_sf = SelectObject(hdc, lv->hSmallFont ? lv->hSmallFont
                                       : GetStockObject(DEFAULT_GUI_FONT));
    SIZE lsz = { 0, 0 };
    GetTextExtentPoint32A(hdc, g->label, (int)strlen(g->label), &lsz);
    SelectObject(hdc, old_sf);
    int chip_w = lsz.cx + 2 * ns_scale(SP_SM, dpi);

    /* Command text width and line height, measured with the mono font
     * (same font used to paint it) -- matches build_cmd_card_geometry's
     * own measurement so ellipsis/height agree with the live card's rows. */
    g->cmd_text = item->u.cmd.command ? item->u.cmd.command : item->text;
    HGDIOBJ old_mf = SelectObject(hdc, lv->hMonoFont ? lv->hMonoFont
                                       : GetStockObject(ANSI_FIXED_FONT));
    SIZE csz = { 0, 0 };
    if (g->cmd_text && *g->cmd_text)
        GetTextExtentPoint32A(hdc, g->cmd_text, (int)strlen(g->cmd_text), &csz);
    TEXTMETRICA tm;
    GetTextMetricsA(hdc, &tm);
    SelectObject(hdc, old_mf);

    const int full_h = approval_row_height(tm.tmHeight, dpi);
    const int row_h = item->u.cmd.panel ? clv_panel_row_h(lv, tm.tmHeight) : full_h;
    g->row_bot = g->row_top + row_h;
    /* The layout centres everything in a full row's height. */
    NsRect row_r = { box_left, g->row_top - (full_h - row_h) / 2,
                     box_right - box_left, full_h };
    settled_row_layout(row_r, csz.cx, chip_w, tm.tmHeight, dpi, &g->layout);

    ApprovalCallout co;
    g->layout.callout = clv_settled_callout(lv, hdc, item, left, right, g->row_bot, &co);
    g->row_bot += co.h;
}

/* The fold row of a finished card, painted like the Thinking row: chevron
 * (right closed, down open), the label in text_main, then the counts in
 * text_dim -- warning when anything is unfinished, not run or held. */
static void paint_fold_row(ChatListView *lv, HDC hdc, const ChatMsgItem *item,
                           const SettledGeom *sg)
{
    const ThemeTokens *tok = ns_tokens();
    const ThinkingLayout *tl = &sg->fold;
    const int expanded = item->u.cmd.fold == CHAT_FOLD_OPEN;

    char label[48], summary[CLV_SUMMARY_MAX];
    int warn = 0;
    ChatBatchCounts c;
    chat_msg_batch_counts(lv->msg_list, item->u.cmd.batch, &c);
    if (!chat_batch_fold_text(&c, label, sizeof(label), summary,
                              sizeof(summary), &warn)) {
        snprintf(label, sizeof(label), "commands");
        summary[0] = '\0';
    }

    COLORREF dim_clr = RGB_FROM_THEME(tok->text_dim);
    RECT chev_rc = { tl->chevron.x, tl->chevron.y,
                     tl->chevron.x + tl->chevron.w,
                     tl->chevron.y + tl->chevron.h };
    if (expanded)
        draw_chevron_down(hdc, &chev_rc, dim_clr);
    else
        ns_icon_draw(hdc, NS_ICON_CHEV_RIGHT, &chev_rc, dim_clr,
                     (UINT)(96.0f * lv->dpi_scale));

    int saved = SaveDC(hdc);
    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, lv->hFont ? lv->hFont : GetStockObject(DEFAULT_GUI_FONT));
    SIZE lsz = { 0, 0 };
    GetTextExtentPoint32A(hdc, label, (int)strlen(label), &lsz);
    RECT label_rc = { tl->label.x, tl->label.y,
                      tl->label.x + lsz.cx, tl->label.y + tl->label.h };
    SetTextColor(hdc, RGB_FROM_THEME(tok->text_main));
    DrawTextA(hdc, label, -1, &label_rc,
              DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

    int right = tl->row.x + tl->row.w;
    RECT sum_rc = { label_rc.right + ns_scale(SP_SM, CLV_DPI(lv)), tl->row.y,
                    right, tl->row.y + tl->row.h };
    if (summary[0] && sum_rc.right > sum_rc.left) {
        SetTextColor(hdc, warn ? RGB_FROM_THEME(tok->warning.base) : dim_clr);
        draw_text_utf8(hdc, summary, &sum_rc,
                       DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX |
                       DT_END_ELLIPSIS);
    }
    RestoreDC(hdc, saved);
}

static int paint_cmd_settled_row(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                                 RECT *rc)
{
    const ThemeTokens *tok = ns_tokens();

    SettledGeom sg;
    settled_row_geometry(lv, hdc, item, rc->left, rc->right, rc->top, &sg);
    if (sg.has_fold) {
        paint_fold_row(lv, hdc, item, &sg);
        /* Closed: the fold row is the whole item -- no row, no copy glyph,
         * no summary line. */
        if (item->u.cmd.fold == CHAT_FOLD_CLOSED)
            return rc->bottom - rc->top;
    }
    const char *label = sg.label;
    const char *cmd_text = sg.cmd_text;

    /* Only the intent -> token mapping is decided here; no colour is chosen
     * from the outcome itself. */
    COLORREF chip_bg, chip_fg, text_clr;
    COLORREF dim = RGB_FROM_THEME(tok->text_dim);
    const unsigned int under = item->u.cmd.panel ? tok->bg_secondary.base
                                                 : tok->bg_primary.base;

    switch (sg.intent) {
    case CHAT_CMD_INTENT_SUCCESS:
        chip_bg = RGB_FROM_THEME(tok->success.base);
        chip_fg = RGB_FROM_THEME(tok->success.label);
        text_clr = RGB_FROM_THEME(tok->text_main);
        break;
    case CHAT_CMD_INTENT_INFO:
        chip_bg = RGB_FROM_THEME(tok->info.base);
        chip_fg = RGB_FROM_THEME(tok->info.label);
        text_clr = RGB_FROM_THEME(tok->text_main);
        break;
    case CHAT_CMD_INTENT_WARNING:
        chip_bg = RGB_FROM_THEME(tok->warning.base);
        chip_fg = RGB_FROM_THEME(tok->warning.label);
        text_clr = dim;
        break;
    case CHAT_CMD_INTENT_DIM:
    default:
        chip_bg = rgb_alpha(dim, RGB_FROM_THEME(under), UI_DIM_TINT_ALPHA);
        chip_fg = dim;
        text_clr = dim;
        break;
    }

    /* Hovering the text brightens it to text_main, the same cue the live
     * card gives; the click opens the details popup. */
    int id_ok = item->id >= 0 && item->id < CLV_ITEM_ID_LIMIT;
    if (id_ok && ns_hover_state_for(&lv->hover,
                    CLV_SETTLED_HIT_ID(item->id, HIT_TEXT)))
        text_clr = RGB_FROM_THEME(tok->text_main);

    const ApprovalRowLayout layout = sg.layout;

    /* Command text (single line, ellipsised when it doesn't fit) */
    if (layout.text.w > 0 && layout.text.h > 0) {
        RECT text_rc = { layout.text.x, layout.text.y,
                         layout.text.x + layout.text.w,
                         layout.text.y + layout.text.h };
        UINT flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT;
        if (layout.ellipsis) flags |= DT_END_ELLIPSIS;
        paint_cmd_text(lv, hdc, cmd_text, &text_rc, text_clr, flags);
    }
    paint_cmd_callout(lv, hdc, item, &layout.callout, under);

    /* Outcome chip */
    if (layout.tag.w > 0 && layout.tag.h > 0) {
        RECT tag_rc = { layout.tag.x, layout.tag.y,
                        layout.tag.x + layout.tag.w,
                        layout.tag.y + layout.tag.h };
        ns_draw_chip(hdc, &tag_rc, chip_bg, chip_fg, lv->hSmallFont, label);
    }

    /* Copy glyph, left of the chip (zero-size when the row is too narrow) */
    paint_copy_glyph(lv, hdc, &layout.copy,
                     id_ok ? CLV_SETTLED_HIT_ID(item->id, HIT_COPY) : -1,
                     under);

    /* The batch summary line, under the row when this is its batch's last
     * item: measure_item() added its height to the row's, so it fills the
     * rest of rc, at the command text's inset. */
    char summary[CLV_SUMMARY_MAX];
    if (clv_batch_summary_text(lv, item, summary, sizeof(summary)))
        paint_batch_summary(lv, hdc, summary,
                            layout.text.x > 0 ? layout.text.x
                                              : rc->left + lv->ai_indent,
                            item->u.cmd.panel ? layout.tag.x + layout.tag.w : rc->right,
                            sg.row_bot, rc->bottom);

    /* Single-line row height (plus the summary line, when drawn) -- exactly
     * what measure_item() returned, never wraps. */
    return rc->bottom - rc->top;
}

/* ── Shared geometry for the live command queue container, computed once
 *    and used by both paint_cmd_container() and on_lbuttondown() so the
 *    two can never drift apart. ───────────────────────────────────────── */

typedef struct {
    ApprovalCardLayout layout;
    ChatMsgItem *cmd_items[APPROVAL_MAX_CMDS];
    ChatMsgItem *first;    /* this container's first item (owns container_scroll) */
    int n;
    int held_count;      /* blocked by the policy ceiling; excludes quoted rows */
    int quoted_count;    /* markers quoted in code: never run, not "held" */
    int checked_count;   /* checked && !held, over ALL n commands */
    int run_enabled;      /* checked_count > 0 */
    int first_row;
    int box_left, box_top, box_right, box_bot;
    int clip_left, clip_top, clip_right, clip_bot;
    int card_right;
    int needs_scroll;
    int border_w;
    int total_h, visible_h, row_h;   /* container geometry, for scrollbar/wheel maths */
    int summary_h;       /* the batch summary line under the box (0: none) */
} CmdCardGeometry;

/* `first` must be a container's first item (see cmd_container_measure()).
 * `y`/`h` are its current paint position/height (from measure_item's
 * container-absorbed height); `cw` is the client width. */
static void build_cmd_card_geometry(ChatListView *lv, HDC hdc_for_measure,
                                    ChatMsgItem *first, int y, int h, int cw,
                                    CmdCardGeometry *g)
{
    memset(g, 0, sizeof(*g));
    g->first = first;

    CmdContainerInfo cinfo;
    cmd_container_measure(lv, hdc_for_measure, first, &cinfo);
    g->summary_h = cinfo.summary_h;

    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    int border_w = ns_scale(1, CLV_DPI(lv));

    g->border_w  = border_w;
    g->box_left  = side_pad + side_pad;
    g->box_right = cw - side_pad - side_pad;
    g->box_top   = y;
    g->box_bot   = y + h - cinfo.summary_h;   /* the summary line is under the box */

    g->clip_left  = g->box_left + border_w;
    g->clip_right = g->box_right - border_w;
    g->clip_top   = g->box_top + border_w;
    g->clip_bot   = g->box_bot - border_w;

    int checked_arr[APPROVAL_MAX_CMDS], held_arr[APPROVAL_MAX_CMDS];
    int n = cinfo.n;
    /* A settings card has no tick boxes: Apply applies all of it. */
    const int settings_card = first && first->u.cmd.tool && first->u.cmd.settings;
    for (int i = 0; i < n; i++) {
        g->cmd_items[i] = cinfo.items[i];
        checked_arr[i] = (settings_card || cinfo.items[i]->u.cmd.selected) ? 1 : 0;
        held_arr[i] = cinfo.items[i]->u.cmd.blocked ? 1 : 0;
        if (cinfo.items[i]->u.cmd.quoted) g->quoted_count++;
        else if (held_arr[i]) g->held_count++;
        if (checked_arr[i] && !held_arr[i]) g->checked_count++;
    }
    g->n = n;
    g->run_enabled = settings_card ? 1 : g->checked_count > 0;
    g->total_h = cinfo.total_h;
    g->visible_h = cinfo.visible_h;
    g->row_h = cinfo.row_h;

    g->needs_scroll = (cinfo.total_h > cinfo.visible_h);
    const NsRect card = clv_card_body(lv, cw, n);
    g->card_right = card.x + card.w;

    int scroll = first ? first->u.cmd.container_scroll : 0;
    int first_row = (cinfo.row_h > 0) ? (scroll / cinfo.row_h) : 0;
    int max_first = n - APPROVAL_VISIBLE_MAX;
    if (max_first < 0) max_first = 0;
    if (first_row > max_first) first_row = max_first;
    if (first_row < 0) first_row = 0;
    g->first_row = first_row;

    /* run_enabled/checked_count above are over ALL n commands (not just
     * the visible slice below) -- see ns_layout.h's note on scrolled-out
     * rows still being able to enable Run selected. */
    int rem_n = n - first_row;
    NsRect body = { g->clip_left, g->clip_top,
                   g->card_right - g->clip_left, g->clip_bot - g->clip_top };
    approval_card_layout_ex(body, rem_n, &cinfo.text_w[first_row],
                            &checked_arr[first_row], &held_arr[first_row],
                            cinfo.text_h, CLV_DPI(lv), settings_card ? 0 : 1,
                            &cinfo.callouts[first_row], &g->layout);
}

/* ── Paint the grouped command container: outer box, header ("N commands
 *    · M held"), scrollable rows, themed scrollbar, and the card-wide
 *    Deny all / Run N selected actions. `container_idx` is this
 *    container's 0-based position among containers currently in the list
 *    (see the CLV_CMD_* id-scheme comment near the top of the file) --
 *    the caller (on_paint) tracks it while walking. ────────────────────── */

static int paint_cmd_container(ChatListView *lv, HDC hdc, ChatMsgItem *first,
                               int container_idx, RECT *rc)
{
    const ThemeTokens *tok = ns_tokens();
    int dpi = CLV_DPI(lv);

    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);
    int cw = client_rc.right - client_rc.left;

    CmdCardGeometry g;
    build_cmd_card_geometry(lv, hdc, first, rc->top, rc->bottom - rc->top, cw, &g);

    RECT box = { g.box_left, g.box_top, g.box_right, g.box_bot };

    /* A settings card that lets the AI do more (tier C) carries the warning
     * intent: its border and header. Any other card is the ordinary one. */
    const int settings_card = g.first && g.first->u.cmd.tool && g.first->u.cmd.settings;
    const int warn_card = settings_card &&
                          g.first->u.cmd.settings_tone == CHAT_SETTINGS_TONE_WIDENS;
    paint_cmd_box(lv, hdc, &box, RGB_FROM_THEME(warn_card ? tok->warning.base
                                                          : tok->border));

    SetBkMode(hdc, TRANSPARENT);

    /* ── Header: "N commands · M held · Q quoted" [— above the allowed
     *    ceiling, only when something is held] ── */
    {
        RECT hdr_rc = { g.layout.header.x, g.layout.header.y,
                        g.layout.header.x + g.layout.header.w,
                        g.layout.header.y + g.layout.header.h };
        char hdr_buf[64];
        chat_card_header_text(settings_card ? "settings change"
                              : (g.first && g.first->u.cmd.tool ? "tool call" : NULL),
                              g.n, g.held_count, g.quoted_count,
                              hdr_buf, sizeof(hdr_buf));

        SetTextColor(hdc, warn_card ? clv_box_warn_text() : RGB_FROM_THEME(tok->text_main));
        HGDIOBJ hf = SelectObject(hdc, lv->hBoldFont ? lv->hBoldFont
                                       : GetStockObject(DEFAULT_GUI_FONT));
        RECT calc_rc = hdr_rc;
        draw_text_utf8(hdc, hdr_buf, &calc_rc,
                       DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_CALCRECT);
        draw_text_utf8(hdc, hdr_buf, &hdr_rc,
                       DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
        SelectObject(hdc, hf);

        if (warn_card && g.first->u.cmd.settings_opening[0]) {
            /* The opening line ("This lets the AI do more:") beside the title,
             * in the warning colour; the details popup holds it whole. */
            char open_buf[sizeof(g.first->u.cmd.settings_opening) + 8];
            snprintf(open_buf, sizeof(open_buf), " \xE2\x80\x94 %s",
                     g.first->u.cmd.settings_opening);
            RECT open_rc = hdr_rc;
            open_rc.left = calc_rc.right;
            SetTextColor(hdc, clv_box_warn_text());
            HGDIOBJ of = SelectObject(hdc, lv->hFont ? lv->hFont
                                           : GetStockObject(DEFAULT_GUI_FONT));
            draw_text_utf8(hdc, open_buf, &open_rc,
                           DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT
                           | DT_END_ELLIPSIS);
            SelectObject(hdc, of);
        }

        if (g.held_count > 0) {
            RECT reason_rc = hdr_rc;
            reason_rc.left = calc_rc.right;
            SetTextColor(hdc, RGB_FROM_THEME(tok->text_dim));
            HGDIOBJ rf = SelectObject(hdc, lv->hFont ? lv->hFont
                                           : GetStockObject(DEFAULT_GUI_FONT));
            draw_text_utf8(hdc, " \xE2\x80\x94 above the allowed ceiling", &reason_rc,
                           DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT
                           | DT_END_ELLIPSIS);
            SelectObject(hdc, rf);
        }
    }

    /* ── Clipped scroll region for rows ────────────────────────────── */
    int saved_dc = SaveDC(hdc);
    IntersectClipRect(hdc, g.clip_left, g.clip_top, g.card_right, g.clip_bot);

    for (int i = 0; i < g.layout.n_rows; i++) {
        const ApprovalRowLayout *rowl = &g.layout.rows[i];
        if (rowl->tag.w <= 0 && rowl->text.w <= 0) continue;
        ChatMsgItem *citem = g.cmd_items[g.first_row + i];
        if (!citem) continue;
        paint_cmd_row(lv, hdc, citem, rowl, container_idx, i);
    }

    RestoreDC(hdc, saved_dc);

    /* ── Themed scrollbar (inside box, right edge) ────────────────── */
    if (g.needs_scroll) {
        int sb_w = ns_scale(BASE_SCROLLBAR_W, dpi);
        int track_left  = g.box_right - g.border_w - sb_w - ns_scale(2, dpi);
        int track_top   = g.clip_top;
        int track_bot   = g.clip_bot;
        int track_h     = track_bot - track_top;

        RECT track_rc = { track_left, track_top, track_left + sb_w, track_bot };
        ns_draw_round_fill(hdc, &track_rc, sb_w / 2,
                           RGB_FROM_THEME(tok->border), 255);

        int max_cmd_scroll = g.total_h - g.visible_h;
        if (max_cmd_scroll < 1) max_cmd_scroll = 1;
        int thumb_h = track_h * g.visible_h / g.total_h;
        if (thumb_h < ns_scale(20, dpi)) thumb_h = ns_scale(20, dpi);
        int scroll = first ? first->u.cmd.container_scroll : 0;
        int thumb_y = track_top +
            (scroll * (track_h - thumb_h)) / max_cmd_scroll;
        RECT thumb_rc = { track_left, thumb_y, track_left + sb_w, thumb_y + thumb_h };
        ns_draw_round_fill(hdc, &thumb_rc, sb_w / 2,
                           RGB_FROM_THEME(lv->theme->accent), 255);
    }

    /* ── Card-wide actions: Deny all (raised key) | Run N selected (success key) ── */
    {
        RECT deny_rc = { g.layout.deny_all.x, g.layout.deny_all.y,
                         g.layout.deny_all.x + g.layout.deny_all.w,
                         g.layout.deny_all.y + g.layout.deny_all.h };
        RECT run_rc  = { g.layout.run_selected.x, g.layout.run_selected.y,
                         g.layout.run_selected.x + g.layout.run_selected.w,
                         g.layout.run_selected.y + g.layout.run_selected.h };

        HFONT key_font = lv->hSmallFont ? lv->hSmallFont
                                        : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        const unsigned int card_bg = tok->bg_secondary.base;   /* what the keys sit on */

        ns_draw_key(hdc, &deny_rc, tok, &tok->raised, NS_KEY_KIND_TEXT, card_bg,
                    clv_key_state(lv, CLV_CMD_CARD_HIT_ID(container_idx, HIT_DENY_ALL), 1),
                    0, chat_card_deny_label(settings_card), key_font, dpi);

        char run_label[32];
        (void)chat_card_run_label(settings_card, g.checked_count, run_label,
                                  sizeof(run_label));
        ns_draw_key(hdc, &run_rc, tok, &tok->success, NS_KEY_KIND_TEXT, card_bg,
                    clv_key_state(lv, CLV_CMD_CARD_HIT_ID(container_idx, HIT_RUN_SELECTED),
                                  g.run_enabled),
                    0, run_label, key_font, dpi);
    }

    /* The container's own height is fully determined by recalc_layout()'s
     * Pass 2 (first_cmd->measured_height) before this ever paints, and
     * build_cmd_card_geometry() above derives every row from that same
     * geometry -- so the box always exactly fills rc less the summary line
     * below it, never taller. */
    if (g.summary_h > 0) {
        char summary[CLV_SUMMARY_MAX];
        ChatMsgItem *last_row = g.n > 0 ? g.cmd_items[g.n - 1] : NULL;
        if (clv_batch_summary_text(lv, last_row, summary, sizeof(summary)))
            paint_batch_summary(lv, hdc, summary, g.layout.header.x,
                                g.box_right, g.box_bot, rc->bottom);
    }
    return rc->bottom - rc->top;
}

static int paint_status_item(ChatListView *lv, HDC hdc, ChatMsgItem *item,
                             RECT *rc)
{
    const ThemeChatColors *tc = &lv->theme->chat;
    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    int cw = (rc->right - rc->left) + 2 * side_pad;

    /* The plain layouter in the small font at the width measure_item()
     * used (clv_status_text_w), one side_pad in from the item rect. */
    MdRunCtx prc;
    clv_run_ctx(lv, &prc, item, TR_PART_MAIN, (int)item->text_len,
                &item->runs, 0, RGB_FROM_THEME(lv->theme->bg_primary));
    HFONT f = clv_small(lv);
    int text_h = md_render_ex(hdc, item->text ? item->text : "",
                              rc->left + side_pad, rc->top,
                              clv_status_item_w(lv, item, cw), f, f, f, lv->theme,
                              MD_MODE_PLAIN, 1, RGB_FROM_THEME(tc->status_text),
                              NULL, &prc);
    item->painted_height = clv_status_item_h(lv, item, text_h);

    /* The Undo button of a "Settings changed" row, at the row's right (the
     * hit is recorded here, like the Read aloud glyph's). Hover through
     * ns_hover; no hit is recorded where the table is full. */
    if (clv_undo_shown(item) && lv->n_undo_hits < CLV_READ_HITS_MAX) {
        const ThemeTokens *tok = ns_tokens();
        const int dpi = CLV_DPI(lv);
        RECT brc;
        brc.right = rc->right - side_pad;
        brc.left = brc.right - clv_undo_btn_w(lv);
        brc.top = rc->top + ns_scale(1, dpi);
        brc.bottom = brc.top + clv_undo_btn_h(lv);
        ns_draw_key(hdc, &brc, tok, &tok->raised, NS_KEY_KIND_TEXT,
                    lv->theme->bg_primary,
                    clv_key_state(lv, CLV_UNDO_BTN_ID(item->id), 1), 0,
                    "Undo", lv->hSmallFont, dpi);
        lv->undo_hits[lv->n_undo_hits].item_id = item->id;
        lv->undo_hits[lv->n_undo_hits].rc = brc;
        lv->n_undo_hits++;
    }
    return rc->bottom - rc->top;
}

/* ── Empty/no-key/no-session state (ai_panel_states.h) ────────────────
 * Painted by on_paint() in place of the normal item walk whenever the
 * message list has zero items and a state has been set via
 * chat_listview_set_state() -- see AI Assist Panel task 4's "Empty and
 * blocked states" section. ─────────────────────────────────────────── */

static int chatlv_list_empty(const ChatListView *lv)
{
    return !lv || !lv->msg_list || lv->msg_list->count == 0;
}

/* The state's body, plus (AI_STATE_EMPTY only) the voice hint on its own line
 * while one is set -- measured and painted from the same text. */
static void empty_state_body(const ChatListView *lv, char *buf, size_t cap)
{
    ai_panel_state_body(lv->state_id, lv->state_context_lines, buf, cap);
    if (lv->state_id == AI_STATE_EMPTY && lv->state_hint[0]) {
        size_t n = strlen(buf);
        if (n < cap) snprintf(buf + n, cap - n, "\n%s", lv->state_hint);
    }
}

/* Lay out the glyph circle, title, body and the chip row / action button
 * centred in `client_rc`. Cheap (no allocation, no caching) so painting
 * and hit-testing can each call it fresh and never disagree. */
static void build_empty_state_layout(ChatListView *lv, HDC hdc,
                                     const RECT *client_rc,
                                     EmptyStateLayout *out)
{
    memset(out, 0, sizeof(*out));
    if (!lv || lv->state_id < 0) return;

    const AiPanelState *st = ai_panel_state(lv->state_id);
    if (!st) return;

    int dpi = CLV_DPI(lv);
    int cw = client_rc->right - client_rc->left;
    int ch = client_rc->bottom - client_rc->top;
    int side_pad = ns_scale(BASE_SIDE_PAD, dpi);

    char body_buf[384];
    empty_state_body(lv, body_buf, sizeof(body_buf));

    /* Wrap width: ~28 characters of FONT_BODY, clamped to what actually
     * fits so a narrow docked panel never clips instead of wrapping. */
    int max_w = cw - 2 * side_pad;
    if (max_w < ns_scale(40, dpi)) max_w = cw > 0 ? cw : ns_scale(200, dpi);
    int wrap_w = max_w;
    HFONT body_font = ns_font(FONT_BODY, dpi);
    HFONT title_font = ns_font(FONT_TITLE, dpi);
    {
        HGDIOBJ old = SelectObject(hdc, body_font);
        TEXTMETRICA tm;
        GetTextMetricsA(hdc, &tm);
        int chars_w = tm.tmAveCharWidth * 28;
        if (chars_w > 0 && chars_w < wrap_w) wrap_w = chars_w;
        SelectObject(hdc, old);
    }

    /* Measure title (single line) and body (wrapped) heights */
    RECT title_calc = { 0, 0, wrap_w, 0 };
    HGDIOBJ old_tf = SelectObject(hdc, title_font);
    draw_text_utf8(hdc, st->title, &title_calc,
                   DT_CENTER | DT_NOPREFIX | DT_WORDBREAK | DT_CALCRECT);
    SelectObject(hdc, old_tf);

    RECT body_calc = { 0, 0, wrap_w, 0 };
    HGDIOBJ old_bf = SelectObject(hdc, body_font);
    draw_text_utf8(hdc, body_buf, &body_calc,
                   DT_CENTER | DT_NOPREFIX | DT_WORDBREAK | DT_CALCRECT);
    SelectObject(hdc, old_bf);

    int icon_d = ns_scale(SZ_ICON, dpi) * 2;
    int gap_icon_title  = ns_scale(SP_MD, dpi);
    int gap_title_body  = ns_scale(SP_XS, dpi);
    int gap_body_action = ns_scale(SP_LG, dpi);

    int title_w = title_calc.right - title_calc.left;
    int title_h = title_calc.bottom - title_calc.top;
    int body_w  = body_calc.right - body_calc.left;
    int body_h  = body_calc.bottom - body_calc.top;

    /* ── Action row: three chips (EMPTY) or one button (NO_KEY/NO_SESSION) */
    int action_h;
    int chip_w[3] = {0, 0, 0};
    int n_chips = 0;
    HFONT chip_font = ns_font(FONT_CAPTION, dpi);
    int pad_chip = ns_scale(SP_MD, dpi);
    int gap_chip = ns_scale(SP_SM, dpi);
    int chip_h = ns_scale(SZ_CTRL_H, dpi);
    int btn_w = 0, btn_h = 0;

    out->is_button = !st->has_suggestions;

    if (out->is_button) {
        HFONT btn_font = ns_font(FONT_BODY, dpi);
        SIZE sz = {0, 0};
        if (st->action_label) {
            HGDIOBJ old = SelectObject(hdc, btn_font);
            GetTextExtentPoint32A(hdc, st->action_label,
                                  (int)strlen(st->action_label), &sz);
            SelectObject(hdc, old);
        }
        btn_h = ns_scale(SZ_CTRL_H, dpi) + ns_key_depth(dpi);   /* face + lip + shadow */
        btn_w = sz.cx + 2 * ns_scale(SP_LG, dpi);
        int min_btn_w = ns_scale(SZ_BTN_MIN_W, dpi);
        if (btn_w < min_btn_w) btn_w = min_btn_w;
        action_h = btn_h;
    } else {
        int count;
        const char *const *sugg = ai_panel_suggestions(&count);
        n_chips = count < 3 ? count : 3;
        HGDIOBJ old = SelectObject(hdc, chip_font);
        for (int i = 0; i < n_chips; i++) {
            SIZE sz = {0, 0};
            GetTextExtentPoint32A(hdc, sugg[i], (int)strlen(sugg[i]), &sz);
            chip_w[i] = sz.cx + 2 * pad_chip;
        }
        SelectObject(hdc, old);
        action_h = chip_h;   /* one row unless it has to wrap (below) */
    }

    /* Chip rows: try to fit all n_chips on one row; fall back to
     * one-per-row when the docked panel is too narrow. Only two shapes
     * are possible for 3 chips, so a small cascade covers every case. */
    int chip_rows[3][3];   /* chip_rows[row][slot] = chip index, -1 = end */
    int n_rows = 0;
    if (!out->is_button) {
        int all_w = 0;
        for (int i = 0; i < n_chips; i++) all_w += chip_w[i];
        all_w += gap_chip * (n_chips > 0 ? n_chips - 1 : 0);

        if (n_chips == 0) {
            n_rows = 0;
        } else if (all_w <= max_w) {
            n_rows = 1;
            for (int i = 0; i < n_chips; i++) chip_rows[0][i] = i;
            for (int i = n_chips; i < 3; i++) chip_rows[0][i] = -1;
        } else if (n_chips == 3 &&
                  (chip_w[0] + gap_chip + chip_w[1]) <= max_w) {
            n_rows = 2;
            chip_rows[0][0] = 0; chip_rows[0][1] = 1; chip_rows[0][2] = -1;
            chip_rows[1][0] = 2; chip_rows[1][1] = -1; chip_rows[1][2] = -1;
        } else {
            n_rows = n_chips;
            for (int i = 0; i < n_chips; i++) {
                chip_rows[i][0] = i;
                chip_rows[i][1] = -1;
                chip_rows[i][2] = -1;
            }
        }
        action_h = n_rows > 0
            ? n_rows * chip_h + (n_rows - 1) * gap_chip
            : 0;
    }

    int total_h = icon_d + gap_icon_title + title_h + gap_title_body +
                  body_h + gap_body_action + action_h;
    int top = (ch - total_h) / 2;
    if (top < side_pad) top = side_pad;

    int cx = client_rc->left + cw / 2;

    out->icon.left   = cx - icon_d / 2;
    out->icon.top    = top;
    out->icon.right  = out->icon.left + icon_d;
    out->icon.bottom = out->icon.top + icon_d;

    out->title.left   = cx - title_w / 2;
    out->title.top    = out->icon.bottom + gap_icon_title;
    out->title.right  = out->title.left + title_w;
    out->title.bottom = out->title.top + title_h;

    out->body.left   = cx - body_w / 2;
    out->body.top    = out->title.bottom + gap_title_body;
    out->body.right  = out->body.left + body_w;
    out->body.bottom = out->body.top + body_h;

    int action_top = out->body.bottom + gap_body_action;

    if (out->is_button) {
        out->button.left   = cx - btn_w / 2;
        out->button.top    = action_top;
        out->button.right  = out->button.left + btn_w;
        out->button.bottom = out->button.top + btn_h;
    } else {
        out->n_chips = n_chips;
        for (int r = 0; r < n_rows; r++) {
            int row_w = 0, row_n = 0;
            for (int s = 0; s < 3 && chip_rows[r][s] >= 0; s++) {
                row_w += chip_w[chip_rows[r][s]];
                row_n++;
            }
            row_w += gap_chip * (row_n > 0 ? row_n - 1 : 0);
            int x = cx - row_w / 2;
            int y = action_top + r * (chip_h + gap_chip);
            for (int s = 0; s < row_n; s++) {
                int idx = chip_rows[r][s];
                out->chip[idx].left   = x;
                out->chip[idx].top    = y;
                out->chip[idx].right  = x + chip_w[idx];
                out->chip[idx].bottom = y + chip_h;
                x += chip_w[idx] + gap_chip;
            }
        }
    }
}

static void paint_empty_state(ChatListView *lv, HDC hdc, const RECT *client_rc)
{
    const AiPanelState *st = ai_panel_state(lv->state_id);
    if (!st) return;

    const ThemeTokens *tok = ns_tokens();
    int dpi = CLV_DPI(lv);

    EmptyStateLayout el;
    build_empty_state_layout(lv, hdc, client_rc, &el);

    SetBkMode(hdc, TRANSPARENT);

    /* Glyph in a border-stroked circle, accent foreground */
    int icon_d = el.icon.right - el.icon.left;
    ns_draw_round_stroke(hdc, &el.icon, icon_d / 2,
                         RGB_FROM_THEME(tok->border), STROKE_HAIRLINE);
    {
        int inner_d = ns_scale(SZ_ICON, dpi);
        RECT glyph_rc = {
            el.icon.left + (icon_d - inner_d) / 2,
            el.icon.top  + (icon_d - inner_d) / 2,
            0, 0
        };
        glyph_rc.right  = glyph_rc.left + inner_d;
        glyph_rc.bottom = glyph_rc.top + inner_d;
        ns_icon_draw(hdc, NS_ICON_AI, &glyph_rc,
                    RGB_FROM_THEME(tok->accent.base), (UINT)dpi);
    }

    /* Title (FONT_TITLE, text_main) */
    SetTextColor(hdc, RGB_FROM_THEME(tok->text_main));
    {
        HGDIOBJ old = SelectObject(hdc, ns_font(FONT_TITLE, dpi));
        RECT title_rc = el.title;
        draw_text_utf8(hdc, st->title, &title_rc,
                       DT_CENTER | DT_NOPREFIX | DT_WORDBREAK);
        SelectObject(hdc, old);
    }

    /* Body (FONT_BODY, text_dim) */
    {
        char body_buf[384];
        empty_state_body(lv, body_buf, sizeof(body_buf));
        SetTextColor(hdc, RGB_FROM_THEME(tok->text_dim));
        HGDIOBJ old = SelectObject(hdc, ns_font(FONT_BODY, dpi));
        RECT body_rc = el.body;
        draw_text_utf8(hdc, body_buf, &body_rc,
                       DT_CENTER | DT_NOPREFIX | DT_WORDBREAK);
        SelectObject(hdc, old);
    }

    if (el.is_button) {
        ns_draw_key(hdc, &el.button, tok, &tok->accent, NS_KEY_KIND_TEXT,
                    tok->bg_primary.base,
                    clv_key_state(lv, CLV_STATE_BUTTON_HIT, 1), 0,
                    st->action_label, ns_font(FONT_BODY, dpi), dpi);
    } else {
        int count;
        const char *const *sugg = ai_panel_suggestions(&count);
        HFONT chip_font = ns_font(FONT_CAPTION, dpi);
        for (int i = 0; i < el.n_chips && i < count; i++) {
            int hover = ns_hover_state_for(&lv->hover, CLV_STATE_CHIP_HIT(i));
            COLORREF bg = hover ? RGB_FROM_THEME(tok->raised.hover)
                                : RGB_FROM_THEME(tok->raised.base);
            ns_draw_chip(hdc, &el.chip[i], bg, RGB_FROM_THEME(tok->text_main),
                        chip_font, sugg[i]);
        }
    }
}

/* Hit-test the empty/no-key/no-session state for hover and click purposes.
 * Returns CLV_STATE_CHIP_HIT(i) / CLV_STATE_BUTTON_HIT, or -1 when nothing
 * hittable is under (mx, my). Only meaningful while chatlv_list_empty()
 * and lv->state_id >= 0 -- callers are expected to check that first. */
static int chatlv_empty_state_hit(ChatListView *lv, int mx, int my, RECT *out_rc)
{
    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);

    EmptyStateLayout el;
    HDC hdc = GetDC(lv->hwnd);
    build_empty_state_layout(lv, hdc, &client_rc, &el);
    if (hdc) ReleaseDC(lv->hwnd, hdc);

    if (el.is_button) {
        if (mx >= el.button.left && mx < el.button.right &&
            my >= el.button.top && my < el.button.bottom) {
            if (out_rc) *out_rc = el.button;
            return CLV_STATE_BUTTON_HIT;
        }
        return -1;
    }

    for (int i = 0; i < el.n_chips; i++) {
        if (mx >= el.chip[i].left && mx < el.chip[i].right &&
            my >= el.chip[i].top && my < el.chip[i].bottom) {
            if (out_rc) *out_rc = el.chip[i];
            return CLV_STATE_CHIP_HIT(i);
        }
    }
    return -1;
}

/* ── Activity indicator colour from health status ───────────────────── */

static COLORREF activity_health_color(const ChatListView *lv, HealthStatus h)
{
    const ThemeChatColors *tc = &lv->theme->chat;
    switch (h) {
    case HEALTH_YELLOW: return RGB_FROM_THEME(tc->indicator_yellow);
    case HEALTH_RED:    return RGB_FROM_THEME(tc->indicator_red);
    default:            return RGB_FROM_THEME(tc->indicator_green);
    }
}

/* Blend colour towards background for half-pulse effect */
static COLORREF blend_with_bg(COLORREF fg, COLORREF bg_clr)
{
    int r = (GetRValue(fg) + GetRValue(bg_clr)) / 2;
    int g = (GetGValue(fg) + GetGValue(bg_clr)) / 2;
    int b = (GetBValue(fg) + GetBValue(bg_clr)) / 2;
    return RGB(r, g, b);
}

/* Paint the inline activity indicator below the last message.
 * Returns the height consumed (0 if idle). */
static int paint_activity_indicator(ChatListView *lv, HDC hdc,
                                     int y, int cw)
{
    if (!lv->activity || lv->activity->phase == ACTIVITY_IDLE
        || lv->activity->phase == ACTIVITY_THINKING)
        return 0;

    int act_h  = ns_scale(BASE_ACTIVITY_H, CLV_DPI(lv));
    int dot_sz = ns_scale(BASE_DOT_SIZE, CLV_DPI(lv));
    int pad    = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    int indent = ns_scale(BASE_AI_INDENT, CLV_DPI(lv));

    COLORREF bg_clr = RGB_FROM_THEME(lv->theme->bg_primary);
    /* Only the dot pulses; the status text keeps the steady health colour,
     * the same one the AI header's activity word uses. */
    const COLORREF text_clr = activity_health_color(lv, lv->activity->health);
    COLORREF dot_clr = text_clr;
    if (lv->pulse_toggle && !ns_reduced_motion())
        dot_clr = blend_with_bg(dot_clr, bg_clr);

    /* Draw pulsing dot */
    int dot_x = pad + indent;
    int dot_y = y + (act_h - dot_sz) / 2;
    HBRUSH dot_br = CreateSolidBrush(dot_clr);
    HPEN   dot_pen = CreatePen(PS_SOLID, 1, dot_clr);
    HGDIOBJ old_br  = SelectObject(hdc, dot_br);
    HGDIOBJ old_pen = SelectObject(hdc, dot_pen);
    Ellipse(hdc, dot_x, dot_y, dot_x + dot_sz, dot_y + dot_sz);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_br);
    DeleteObject(dot_pen);
    DeleteObject(dot_br);

    /* Draw status text */
    char status_buf[128];
    float now = (float)GetTickCount() / 1000.0f;
    chat_activity_format(lv->activity, now, status_buf, sizeof(status_buf));

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text_clr);
    HGDIOBJ old_font = SelectObject(hdc, lv->hSmallFont
                                         ? lv->hSmallFont
                                         : GetStockObject(DEFAULT_GUI_FONT));
    RECT text_rc;
    text_rc.left   = dot_x + dot_sz + ns_scale(6, CLV_DPI(lv));
    text_rc.top    = y;
    text_rc.right  = cw - pad;
    text_rc.bottom = y + act_h;
    DrawTextA(hdc, status_buf, -1, &text_rc,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    /* Draw [Retry] link when stalled -- underlined while hot (ns_hover) */
    if (lv->activity->health == HEALTH_RED) {
        static const char retry_text[] = "[Retry]";
        SIZE sz;
        GetTextExtentPoint32A(hdc, status_buf, (int)strlen(status_buf), &sz);
        int retry_x = text_rc.left + sz.cx + ns_scale(10, CLV_DPI(lv));
        SetTextColor(hdc, RGB_FROM_THEME(ns_tokens()->link.base));
        RECT retry_rc;
        retry_rc.left   = retry_x;
        retry_rc.top    = y;
        retry_rc.right  = cw - pad;
        retry_rc.bottom = y + act_h;
        DrawTextA(hdc, retry_text, -1, &retry_rc,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

        if (ns_hover_state_for(&lv->hover, CLV_HOVER_RETRY) > 0) {
            SIZE rsz;
            GetTextExtentPoint32A(hdc, retry_text, (int)strlen(retry_text), &rsz);
            int text_top = y + (act_h - rsz.cy) / 2;
            int underline_y = text_top + rsz.cy - 1;
            HPEN u_pen = CreatePen(PS_SOLID, 1, RGB_FROM_THEME(ns_tokens()->link.base));
            HGDIOBJ old_u = SelectObject(hdc, u_pen);
            MoveToEx(hdc, retry_x, underline_y, NULL);
            LineTo(hdc, retry_x + rsz.cx, underline_y);
            SelectObject(hdc, old_u);
            DeleteObject(u_pen);
        }
    }

    SelectObject(hdc, old_font);
    return act_h;
}

/* ══════════════════════════════════════════════════════════════════════
 *  WM_PAINT: double-buffered, virtual-scroll painting
 * ══════════════════════════════════════════════════════════════════════ */

/* Paint the whole list into `hdc` (WM_PAINT's, or the DC WM_PRINTCLIENT
 * hands over). */
static void paint_frame(ChatListView *lv, HDC hdc)
{
    /* Copy glyphs on code blocks are re-recorded by this paint. */
    clv_code_hits_clear(lv);
    lv->n_read_hits = 0;
    lv->n_undo_hits = 0;
    lv->sticky_bottom = 0;

    /* Character selection: every item's runs are re-recorded by this paint
     * too. Reset all of them -- an item not painted this frame must have
     * none, so no rect from an older width or scroll position survives
     * (spec 2026-10-18 section 3). */
    lv->pinned_id = 0;
    for (ChatMsgItem *ri = lv->msg_list ? lv->msg_list->head : NULL; ri;
         ri = ri->next) {
        text_runs_reset(&ri->runs);
        text_runs_reset(&ri->pinned_runs);
        ri->painted_height = 0;
    }
    /* A selection whose message is gone (session switch, stream cancel)
     * is dropped: ends are resolved by id on every use. */
    if ((lv->sel_valid || lv->sel_active) && lv->msg_list &&
        (!chat_msg_find(lv->msg_list, lv->sel_anchor.msg_id) ||
         !chat_msg_find(lv->msg_list, lv->sel_focus.msg_id))) {
        lv->sel_valid = 0;
        lv->sel_keys = 0;
        lv->sel_active = 0;
    }

    RECT client;
    GetClientRect(lv->hwnd, &client);
    int cw = client.right - client.left;
    int ch = client.bottom - client.top;

    /* Double-buffer: paint to offscreen bitmap */
    HDC mem_dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, cw, ch);
    HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

    /* Clear background */
    COLORREF bg = RGB_FROM_THEME(lv->theme->bg_primary);
    HBRUSH bg_br = CreateSolidBrush(bg);
    FillRect(mem_dc, &client, bg_br);
    DeleteObject(bg_br);

    /* A fresh memory DC starts OPAQUE and md_render_ex() restores the mode
     * it found, so every painter in the frame starts from TRANSPARENT. */
    SetBkMode(mem_dc, TRANSPARENT);

    /* Empty/no-key/no-session state: replaces the normal item walk
     * entirely while the list has zero items and a state is set (AI
     * Assist Panel task 4). */
    if (chatlv_list_empty(lv) && lv->state_id >= 0) {
        paint_empty_state(lv, mem_dc, &client);

        BitBlt(hdc, 0, 0, cw, ch, mem_dc, 0, 0, SRCCOPY);
        SelectObject(mem_dc, old_bmp);
        DeleteObject(bmp);
        DeleteDC(mem_dc);
        return;
    }

    /* Walk items, skip those above viewport, stop after those below */
    int y = lv->msg_gap - lv->scroll_y;
    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));

    /* Track last user message for sticky pinning */
    ChatMsgItem *last_user = NULL;
    int last_user_y = 0;
    int last_user_h = 0;

    /* Actual painted bottom, tracked independently of the measured-height
     * walk above -- a paint_*() call can legitimately paint taller than
     * measure_item() predicted (see paint_ai_item()'s EXEC-path comment),
     * and the activity indicator must never land on top of that overflow
     * (Activity indicator overlap fix). Starts one msg_gap below the
     * initial y so that, with zero items painted, max(y, painted_bottom +
     * msg_gap) below reduces to plain y -- unchanged from before this
     * tracking existed. */
    int painted_bottom = y - lv->msg_gap;

    /* 0-based position among command containers painted so far, in list
     * order -- feeds the hover-id scheme (see CLV_CMD_* near the top of
     * the file). */
    int cmd_container_idx = 0;

    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int h = item->measured_height;

        /* Skip hidden items (h=0 command items absorbed by container) */
        if (h == 0) {
            item = item->next;
            continue;
        }

        /* Track the most recent user message position */
        if (item->type == CHAT_ITEM_USER) {
            last_user = item;
            last_user_y = y;
            last_user_h = h;
        }

        /* The box of a batch at work goes down before the first of its rows,
         * which may itself be above the viewport. */
        if (item->type == CHAT_ITEM_COMMAND &&
            (item->u.cmd.panel & CHAT_PANEL_FIRST)) {
            RECT box = { 2 * side_pad, y, cw - 2 * side_pad, y };
            for (const ChatMsgItem *it = item; it; it = it->next) {
                box.bottom += it->measured_height;
                if (it->u.cmd.panel & CHAT_PANEL_LAST) break;
                box.bottom += lv->msg_gap;
            }
            if (box.bottom > 0 && box.top < ch)
                paint_cmd_box(lv, mem_dc, &box, RGB_FROM_THEME(ns_tokens()->border));
        }

        /* Skip items entirely above viewport */
        if (y + h > 0 && y < ch) {
            RECT item_rc;
            item_rc.left   = side_pad;
            item_rc.top    = y;
            item_rc.right  = cw - side_pad;
            item_rc.bottom = y + h;

            int painted_h = h;
            switch (item->type) {
            case CHAT_ITEM_USER:
                painted_h = paint_user_item(lv, mem_dc, item, &item_rc, 0);
                break;
            case CHAT_ITEM_AI_TEXT:
                painted_h = paint_ai_item(lv, mem_dc, item, &item_rc);
                break;
            case CHAT_ITEM_COMMAND:
                /* A settled command paints as its own compact inline row.
                 * An unsettled one is a container's first item (painted as
                 * the whole container -- see build_cmd_card_geometry); any
                 * number of containers can be pending at once now (pending
                 * command batches), each numbered by cmd_container_idx in
                 * list order for the hover-id scheme (see CLV_CMD_* near
                 * the top of the file). Both settled_row_layout() and
                 * approval_card_layout() are recomputed straight from
                 * recalc_layout()'s measured heights on every settle
                 * (settle_all_commands calls chat_listview_invalidate,
                 * which recalcs), so item_rc's height here always matches
                 * what's about to be painted. */
                if (item->u.cmd.settled)
                    painted_h = paint_cmd_settled_row(lv, mem_dc, item, &item_rc);
                else
                    painted_h = paint_cmd_container(lv, mem_dc, item,
                                                    cmd_container_idx++, &item_rc);
                break;
            case CHAT_ITEM_TOOL_CALL:
            case CHAT_ITEM_TOOL_RESULT:
            case CHAT_ITEM_STATUS:
                painted_h = paint_status_item(lv, mem_dc, item, &item_rc);
                break;
            }

            int this_bottom = y + painted_h;
            if (this_bottom > painted_bottom) painted_bottom = this_bottom;
        }

        /* Stop if we've gone past the viewport */
        if (y > ch) break;

        y += h + lv->msg_gap;
        item = item->next;
    }

    /* Sticky user message: if the last user message has scrolled above
     * the viewport, re-paint it pinned to the top so the user always
     * sees the question the AI is addressing. */
    if (last_user && last_user_y + last_user_h <= 0) {
        /* Clear the sticky area with background */
        RECT sticky_bg;
        SetRect(&sticky_bg, 0, 0, cw, last_user_h + ns_scale(2, CLV_DPI(lv)));
        lv->sticky_bottom = sticky_bg.bottom;
        HBRUSH sbr = CreateSolidBrush(bg);
        FillRect(mem_dc, &sticky_bg, sbr);
        DeleteObject(sbr);

        /* Paint the user bubble at y=0 */
        RECT sticky_rc;
        sticky_rc.left   = side_pad;
        sticky_rc.top    = 0;
        sticky_rc.right  = cw - side_pad;
        sticky_rc.bottom = last_user_h;
        paint_user_item(lv, mem_dc, last_user, &sticky_rc, 1);
        lv->pinned_id = last_user->id;

        /* Subtle bottom shadow line to separate from scrolling content */
        HPEN shadow_pen = CreatePen(PS_SOLID, 1,
                                     RGB_FROM_THEME(lv->theme->chat.cmd_border));
        HGDIOBJ old_sp = SelectObject(mem_dc, shadow_pen);
        MoveToEx(mem_dc, 0, last_user_h + 1, NULL);
        LineTo(mem_dc, cw, last_user_h + 1);
        SelectObject(mem_dc, old_sp);
        DeleteObject(shadow_pen);
    }

    /* Paint inline activity indicator below the last message -- at
     * max(layout y, painted_bottom + msg_gap) so it never lands on top of
     * an item that painted taller than it measured (Activity indicator
     * overlap fix). Cached in lv->indicator_y so hover/click hit-testing
     * for the [Retry] link (chatlv_items_bottom_y()) can never disagree
     * with where this actually drew it. recalc_layout() already reserves
     * BASE_ACTIVITY_H + msg_gap in total_height whenever activity is
     * active, so a list stuck to the bottom keeps this y within the
     * viewport -- the same "if (y <= ch)" gate below still applies to the
     * (rarer) painted_bottom-driven position too. */
    int indicator_y = y;
    if (painted_bottom + lv->msg_gap > indicator_y)
        indicator_y = painted_bottom + lv->msg_gap;
    lv->indicator_y = indicator_y;
    if (indicator_y <= ch)
        paint_activity_indicator(lv, mem_dc, indicator_y, cw);

    /* Blit to screen */
    BitBlt(hdc, 0, 0, cw, ch, mem_dc, 0, 0, SRCCOPY);

    SelectObject(mem_dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem_dc);
}

static void on_paint(ChatListView *lv)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(lv->hwnd, &ps);
    paint_frame(lv, hdc);
    EndPaint(lv->hwnd, &ps);
}

/* ══════════════════════════════════════════════════════════════════════
 *  Hover hit-testing: same geometry as clicks, but never triggers an
 *  action -- only identifies the painted element (if any) under the
 *  cursor and its rect, for ns_hover_move() and targeted invalidation.
 * ══════════════════════════════════════════════════════════════════════ */

/* Find the command container whose current [y, y+h) span (viewport
 * coordinates) contains `my`, walking every container in the list (not
 * just the first -- any number can be pending at once, see pending
 * command batches). Only a container's first item ever carries its full
 * measured_height (the rest are absorbed with h = 0 -- see
 * build_cmd_card_geometry's caller in on_paint), so this mirrors the walk
 * there. *out_index receives the container's 0-based position in list
 * order (the same numbering on_paint assigns via cmd_container_idx),
 * capped below CLV_CMD_MAX_CONTAINERS -- see the CLV_CMD_* id-scheme
 * comment near the top of the file. Returns NULL if no container's span
 * contains `my` right now. */
static ChatMsgItem *cmd_container_at_y(ChatListView *lv, int my,
                                       int *out_y, int *out_h, int *out_index)
{
    int y = lv->msg_gap - lv->scroll_y;
    int idx = 0;
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int h = item->measured_height;
        if (h == 0) { item = item->next; continue; }
        if (item->type == CHAT_ITEM_COMMAND && !item->u.cmd.settled) {
            if (my >= y && my < y + h) {
                if (out_y) *out_y = y;
                if (out_h) *out_h = h;
                if (out_index) *out_index = (idx < CLV_CMD_MAX_CONTAINERS) ? idx : -1;
                return item;
            }
            idx++;
        }
        y += h + lv->msg_gap;
        item = item->next;
    }
    return NULL;
}

/* Find the container at 0-based position `index` among containers
 * currently in the list (same order cmd_container_at_y() counts in).
 * Used to recompute a stale hover id's rect after the cursor has moved
 * off it -- see chatlv_hover_rect_for_id(). Returns NULL if that many
 * containers don't exist right now. */
static ChatMsgItem *cmd_container_by_index(ChatListView *lv, int index,
                                           int *out_y, int *out_h)
{
    if (index < 0) return NULL;
    int y = lv->msg_gap - lv->scroll_y;
    int idx = 0;
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int h = item->measured_height;
        if (h == 0) { item = item->next; continue; }
        if (item->type == CHAT_ITEM_COMMAND && !item->u.cmd.settled) {
            if (idx == index) {
                if (out_y) *out_y = y;
                if (out_h) *out_h = h;
                return item;
            }
            idx++;
        }
        y += h + lv->msg_gap;
        item = item->next;
    }
    return NULL;
}

/* The y coordinate just below the last visible item -- where the inline
 * activity indicator (and its [Retry] link) paints. Returns on_paint()'s
 * cached lv->indicator_y rather than re-deriving it from measured_height,
 * so hover/click hit-testing can never disagree with what was actually
 * painted (a message that painted taller than it measured pushes the
 * indicator further down than a measured-height-only walk would predict
 * -- see the Activity indicator overlap fix). */
static int chatlv_items_bottom_y(ChatListView *lv)
{
    return lv->indicator_y;
}

/* Rect of the [Retry] link, matching paint_activity_indicator's layout.
 * Returns 0 (leaving *out untouched) when there is no stalled activity
 * to retry right now. The right edge deliberately matches the generous
 * hit area on_lbuttondown already accepts for a click (the whole
 * horizontal band to the right margin), so hover and click never
 * disagree about whether the link is present. */
static int activity_retry_rect(ChatListView *lv, HDC hdc, int y, int cw,
                               RECT *out)
{
    if (!lv->activity || lv->activity->phase == ACTIVITY_IDLE ||
        lv->activity->health != HEALTH_RED)
        return 0;

    int act_h  = ns_scale(BASE_ACTIVITY_H, CLV_DPI(lv));
    int dot_sz = ns_scale(BASE_DOT_SIZE, CLV_DPI(lv));
    int pad    = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    int indent = ns_scale(BASE_AI_INDENT, CLV_DPI(lv));
    int dot_x  = pad + indent;
    int text_left = dot_x + dot_sz + ns_scale(6, CLV_DPI(lv));

    char status_buf[128];
    float now = (float)GetTickCount() / 1000.0f;
    chat_activity_format(lv->activity, now, status_buf, sizeof(status_buf));

    HGDIOBJ old_font = SelectObject(hdc, lv->hSmallFont ? lv->hSmallFont
                                         : GetStockObject(DEFAULT_GUI_FONT));
    SIZE sz;
    GetTextExtentPoint32A(hdc, status_buf, (int)strlen(status_buf), &sz);
    SelectObject(hdc, old_font);

    out->left   = text_left + sz.cx + ns_scale(10, CLV_DPI(lv));
    out->top    = y;
    out->right  = cw - pad;
    out->bottom = y + act_h;
    return 1;
}

/* Decode a row-element id back into the rect approval_card_layout gave
 * it. Shared by chatlv_hover_hit() (current position) and
 * chatlv_hover_rect_for_id() (the previously-hot element, which may no
 * longer be under the cursor). */
static int cmd_card_rect_for_hit(const ApprovalCardLayout *l, int hit,
                                 int row, RECT *out)
{
    NsRect nr;
    if (hit == HIT_DENY_ALL) {
        nr = l->deny_all;
    } else if (hit == HIT_RUN_SELECTED) {
        nr = l->run_selected;
    } else if (hit == HIT_HEADER) {
        nr = l->header;
    } else if (row >= 0 && row < l->n_rows) {
        const ApprovalRowLayout *rl = &l->rows[row];
        switch (hit) {
        case HIT_TAG:      nr = rl->tag;      break;
        case HIT_COPY:     nr = rl->copy;     break;
        case HIT_TEXT:     nr = rl->text;     break;
        case HIT_CHECKBOX: nr = rl->checkbox; break;
        default: return 0;
        }
    } else {
        return 0;
    }
    if (nr.w <= 0 || nr.h <= 0) return 0;
    if (out) {
        out->left = nr.x; out->top = nr.y;
        out->right = nr.x + nr.w; out->bottom = nr.y + nr.h;
    }
    return 1;
}

static void clv_nrect_to_rect(const NsRect *r, RECT *out)
{
    out->left = r->x;
    out->top = r->y;
    out->right = r->x + r->w;
    out->bottom = r->y + r->h;
}

/* The rect of element `hit` (HIT_COPY / HIT_TAG / HIT_TEXT) of a settled
 * row, or 0 when it has no size (dropped on a narrow row). */
static int settled_elem_rect(const ApprovalRowLayout *l, int hit, RECT *out)
{
    const NsRect *r;
    switch (hit) {
    case HIT_COPY: r = &l->copy; break;
    case HIT_TAG:  r = &l->tag;  break;
    case HIT_TEXT: r = &l->text; break;
    default: return 0;
    }
    if (r->w <= 0 || r->h <= 0) return 0;
    if (out) clv_nrect_to_rect(r, out);
    return 1;
}

/* A copy key is its glyph's rect plus the lip and shadow below it, and the
 * hit zone is the whole key: otherwise the key vanishes as the pointer moves
 * onto its own lip. Is (mx, my) inside `r` extended down by the key depth? */
static int chatlv_in_copy_key(const ChatListView *lv, const RECT *r, int mx,
                              int my)
{
    return mx >= r->left && mx < r->right && my >= r->top &&
           my < r->bottom + ns_key_depth(CLV_DPI(lv));
}

/* approval_card_hit(), with each row's copy key taken at its full height
 * (the glyph and the lip under it). */
static int chatlv_card_hit(const ChatListView *lv, const ApprovalCardLayout *l,
                           int mx, int my, int *row_out)
{
    int hit = approval_card_hit(l, mx, my, row_out);
    if (hit != HIT_NONE) return hit;
    int n = l->n_rows;
    if (n > APPROVAL_MAX_CMDS) n = APPROVAL_MAX_CMDS;
    for (int i = 0; i < n; i++) {
        const NsRect *c = &l->rows[i].copy;
        if (c->w <= 0 || c->h <= 0) continue;
        RECT cr = { c->x, c->y, c->x + c->w, c->y + c->h };
        if (chatlv_in_copy_key(lv, &cr, mx, my)) {
            if (row_out) *row_out = i;
            return HIT_COPY;
        }
    }
    return HIT_NONE;
}

/* Which element of a settled command row is under (mx, my)? Returns 1 and
 * the item, the HIT_* type and the element's rect, or 0. Same geometry as
 * paint_cmd_settled_row() via settled_row_geometry(). Order matches
 * approval_card_hit(): copy, tag, text. */
static int chatlv_settled_row_hit(ChatListView *lv, int mx, int my,
                                  ChatMsgItem **out_item, int *out_hit,
                                  RECT *out_rc)
{
    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);
    int cw = client_rc.right - client_rc.left;

    /* The pinned user bubble is painted over the list: nothing under it. */
    if (my < lv->sticky_bottom) return 0;

    int y = lv->msg_gap - lv->scroll_y;
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int h = item->measured_height;
        if (h == 0) { item = item->next; continue; }
        /* Rows in a box are only as tall as what they show: the gap below one
         * is still its own, with the lip of its copy key. */
        const int own_gap = item->type == CHAT_ITEM_COMMAND &&
            item->u.cmd.panel && !(item->u.cmd.panel & CHAT_PANEL_LAST);
        if (item->type == CHAT_ITEM_COMMAND && item->u.cmd.settled &&
            my >= y && my < y + h + (own_gap ? lv->msg_gap : 0)) {
            if (item->id < 0 || item->id >= CLV_ITEM_ID_LIMIT) return 0;
            HDC hdc = GetDC(lv->hwnd);
            if (!hdc) return 0;
            SettledGeom sg;
            settled_row_geometry(lv, hdc, item, side_pad, cw - side_pad, y, &sg);
            ReleaseDC(lv->hwnd, hdc);

            /* The fold row of a finished card: the whole row toggles it. */
            if (sg.has_fold && sg.fold.row.w > 0 && sg.fold.row.h > 0 &&
                mx >= sg.fold.row.x && mx < sg.fold.row.x + sg.fold.row.w &&
                my >= sg.fold.row.y && my < sg.fold.row.y + sg.fold.row.h) {
                if (out_item) *out_item = item;
                if (out_hit) *out_hit = HIT_HEADER;
                if (out_rc) clv_nrect_to_rect(&sg.fold.row, out_rc);
                return 1;
            }

            static const int order[3] = { HIT_COPY, HIT_TAG, HIT_TEXT };
            for (int k = 0; k < 3; k++) {
                RECT er;
                if (!settled_elem_rect(&sg.layout, order[k], &er)) continue;
                int in = (order[k] == HIT_COPY)
                    ? chatlv_in_copy_key(lv, &er, mx, my)
                    : (mx >= er.left && mx < er.right &&
                       my >= er.top && my < er.bottom);
                if (!in && order[k] == HIT_TEXT) {
                    const NsRect *c = &sg.layout.callout;   /* the lines below the command */
                    in = mx >= c->x && mx < c->x + c->w && my >= c->y && my < c->y + c->h;
                }
                if (in) {
                    if (out_item) *out_item = item;
                    if (out_hit) *out_hit = order[k];
                    if (out_rc) *out_rc = er;
                    return 1;
                }
            }
            return 0;
        }
        y += h + lv->msg_gap;
        item = item->next;
    }
    return 0;
}

/* The code-block copy glyph under (mx, my), as recorded by the last paint. */
static const ClvCodeHit *chatlv_code_hit_at(const ChatListView *lv, int mx,
                                            int my)
{
    /* The pinned user bubble covers whatever is drawn beneath it. */
    if (my < lv->sticky_bottom) return NULL;
    for (int i = 0; i < lv->n_code_hits; i++) {
        const RECT *r = &lv->code_hits[i].rc;
        if (chatlv_in_copy_key(lv, r, mx, my))
            return &lv->code_hits[i];
    }
    return NULL;
}

/* The Read aloud glyph under (mx, my), as recorded by the last paint, or -1.
 * A disabled glyph is found only with include_disabled (to swallow its press
 * and double-click); the hover and the press ask without. */
static int chatlv_read_rect_at(const ChatListView *lv, int mx, int my,
                               int include_disabled, RECT *out_rc)
{
    if (lv->read_disabled && !include_disabled) return -1;
    if (my < lv->sticky_bottom) return -1;
    for (int i = 0; i < lv->n_read_hits; i++) {
        const RECT *r = &lv->read_hits[i].rc;
        if (mx >= r->left && mx < r->right && my >= r->top && my < r->bottom) {
            if (out_rc) *out_rc = *r;
            return lv->read_hits[i].item_id;
        }
    }
    return -1;
}

static int chatlv_read_hit_at(const ChatListView *lv, int mx, int my,
                              RECT *out_rc)
{
    return chatlv_read_rect_at(lv, mx, my, 0, out_rc);
}

/* The Undo button under (mx, my): its item id, or -1. */
static int chatlv_undo_hit_at(const ChatListView *lv, int mx, int my, RECT *out_rc)
{
    if (my < lv->sticky_bottom) return -1;
    for (int i = 0; i < lv->n_undo_hits; i++) {
        const RECT *r = &lv->undo_hits[i].rc;
        if (mx >= r->left && mx < r->right && my >= r->top && my < r->bottom) {
            if (out_rc) *out_rc = *r;
            return lv->undo_hits[i].item_id;
        }
    }
    return -1;
}

/* Ask the panel to undo the settings change `item_id`'s row names. */
static void chatlv_undo_post(const ChatListView *lv, int item_id)
{
    PostMessage(GetParent(lv->hwnd), WM_COMMAND,
                MAKEWPARAM(IDC_CMD_SETTINGS_UNDO, 0), (LPARAM)item_id);
}

/* Ask the panel to read (or stop reading) item_id's turn. */
static void chatlv_read_post(const ChatListView *lv, int item_id)
{
    PostMessage(GetParent(lv->hwnd), WM_COMMAND,
                MAKEWPARAM(4017 /* IDC_CHAT_READ_ALOUD */, 0),
                (LPARAM)item_id);
}

/* What a click on a command row's text, tag or copy glyph does: the glyph
 * copies the command (no trailing newline) to the clipboard, the text and
 * the tag ask the panel to open the details popup. Posted rather than run
 * here, like every other card action -- the panel looks the item up by id
 * (lParam) and the popup copies what it needs. */
static void chatlv_command_click(ChatListView *lv, const ChatMsgItem *citem,
                                 int hit)
{
    if (!citem) return;
    if (hit == HIT_COPY) {
        const char *cmd = citem->u.cmd.command ? citem->u.cmd.command
                                               : citem->text;
        if (cmd && *cmd) clip_copy_utf8(lv->hwnd, cmd, strlen(cmd));
        return;
    }
    HWND par = GetParent(lv->hwnd);
    if (par)
        PostMessage(par, WM_COMMAND, MAKEWPARAM(IDC_CMD_DETAIL, 0),
                    (LPARAM)citem->id);
}

/* Find the Thinking disclosure row (if any) under (mx, my), across every
 * AI item in the list -- not just the one the cursor's vertical span
 * belongs to would suggest, since a collapsed row is short but its item
 * may still be tall (reply text below it). Returns 0 when nothing
 * hittable is under the cursor. */
static int chatlv_thinking_row_hit(ChatListView *lv, int mx, int my,
                                   RECT *out_rc, int *out_item_id)
{
    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);
    int box_left  = side_pad + lv->ai_indent;
    int box_right = (client_rc.right - client_rc.left) - 2 * side_pad;

    int y = lv->msg_gap - lv->scroll_y;
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    while (item) {
        int h = item->measured_height;
        if (h == 0) { item = item->next; continue; }
        if (item->type == CHAT_ITEM_AI_TEXT && item->u.ai.thinking_text &&
            item->u.ai.thinking_text[0] && my >= y && my < y + h) {
            int content_top = y + ns_scale(BASE_ICON_SIZE, CLV_DPI(lv))
                               + ns_scale(4, CLV_DPI(lv));
            ThinkingLayout tl;
            HDC hdc = GetDC(lv->hwnd);
            build_thinking_layout(lv, hdc, item, box_left, box_right,
                                  content_top, &tl, NULL);
            if (hdc) ReleaseDC(lv->hwnd, hdc);

            if (mx >= tl.row.x && mx < tl.row.x + tl.row.w &&
                my >= tl.row.y && my < tl.row.y + tl.row.h) {
                if (out_rc)
                    SetRect(out_rc, tl.row.x, tl.row.y,
                           tl.row.x + tl.row.w, tl.row.y + tl.row.h);
                if (out_item_id) *out_item_id = item->id;
                return 1;
            }
            return 0;
        }
        y += h + lv->msg_gap;
        item = item->next;
    }
    return 0;
}

/* Hit-test the whole list view for hover purposes only -- never posts a
 * command, only reports which element (if any) is under (mx, my) via a
 * CLV_CMD_ROW_HIT_ID/CLV_CMD_CARD_HIT_ID/CLV_HOVER_RETRY/CLV_THINK_HOVER_ID id,
 * plus its rect for invalidation. Returns -1 when nothing hittable is
 * under the cursor. */
static int chatlv_hover_hit(ChatListView *lv, int mx, int my, RECT *out_rc)
{
    if (chatlv_list_empty(lv) && lv->state_id >= 0)
        return chatlv_empty_state_hit(lv, mx, my, out_rc);

    int cy, ch, cidx = -1;
    ChatMsgItem *citem = cmd_container_at_y(lv, my, &cy, &ch, &cidx);
    if (citem && cidx >= 0) {
        RECT client_rc;
        GetClientRect(lv->hwnd, &client_rc);
        int cw = client_rc.right - client_rc.left;

        HDC mdc = GetDC(lv->hwnd);
        CmdCardGeometry g;
        build_cmd_card_geometry(lv, mdc, citem, cy, ch, cw, &g);
        if (mdc) ReleaseDC(lv->hwnd, mdc);

        int row_out = -1;
        int hit = chatlv_card_hit(lv, &g.layout, mx, my, &row_out);
        if (hit != HIT_NONE &&
            cmd_card_rect_for_hit(&g.layout, hit, row_out, out_rc)) {
            return (row_out >= 0) ? CLV_CMD_ROW_HIT_ID(cidx, row_out, hit)
                                  : CLV_CMD_CARD_HIT_ID(cidx, hit);
        }
    }

    RECT think_rc;
    int think_item_id = -1;
    if (chatlv_thinking_row_hit(lv, mx, my, &think_rc, &think_item_id)) {
        if (out_rc) *out_rc = think_rc;
        return CLV_THINK_HOVER_ID(think_item_id);
    }

    /* Settled command rows: copy glyph, outcome chip, command text */
    {
        ChatMsgItem *sitem = NULL;
        int shit = HIT_NONE;
        RECT src;
        if (chatlv_settled_row_hit(lv, mx, my, &sitem, &shit, &src)) {
            if (out_rc) *out_rc = src;
            return CLV_SETTLED_HIT_ID(sitem->id, shit);
        }
    }

    /* Copy glyphs on fenced code blocks in replies */
    {
        const ClvCodeHit *ch_hit = chatlv_code_hit_at(lv, mx, my);
        if (ch_hit) {
            if (out_rc) *out_rc = ch_hit->rc;
            return CLV_CODE_COPY_ID(ch_hit->item_id, ch_hit->block);
        }
    }

    /* Undo button on a "Settings changed" row */
    {
        RECT urc;
        int uid = chatlv_undo_hit_at(lv, mx, my, &urc);
        if (uid >= 0) {
            if (out_rc) *out_rc = urc;
            return CLV_UNDO_BTN_ID(uid);
        }
    }

    /* Read aloud button under a finished turn */
    {
        RECT rrc;
        int rid = chatlv_read_hit_at(lv, mx, my, &rrc);
        if (rid >= 0) {
            if (out_rc) *out_rc = rrc;
            return CLV_READ_BTN_ID(rid);
        }
    }

    /* [Retry] link, below all items */
    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);
    int cw = client_rc.right - client_rc.left;
    int y = chatlv_items_bottom_y(lv);
    HDC hdc = GetDC(lv->hwnd);
    RECT retry_rc;
    int has_retry = activity_retry_rect(lv, hdc, y, cw, &retry_rc);
    if (hdc) ReleaseDC(lv->hwnd, hdc);
    if (has_retry && mx >= retry_rc.left && mx < retry_rc.right &&
        my >= retry_rc.top && my < retry_rc.bottom) {
        if (out_rc) *out_rc = retry_rc;
        return CLV_HOVER_RETRY;
    }

    return -1;
}

/* Recompute the rect for a previously-reported hover id -- used to
 * invalidate the element the cursor just left, which chatlv_hover_hit()
 * (keyed by the *new* position) cannot report any more. Returns 0 (rect
 * left untouched) if the element no longer exists, e.g. its container
 * was dismissed between hover events; the caller should fall back to a
 * full invalidate in that rare case. */
static int chatlv_hover_rect_for_id(ChatListView *lv, int id, RECT *out)
{
    if (id < 0) return 0;

    /* Before the read and code-copy decodes below, which have no upper bound. */
    if (id >= CLV_UNDO_BTN_BASE) {
        int item_id = id - CLV_UNDO_BTN_BASE;
        for (int i = 0; i < lv->n_undo_hits; i++) {
            if (lv->undo_hits[i].item_id == item_id) {
                *out = lv->undo_hits[i].rc;
                return 1;
            }
        }
        return 0;
    }

    if (id >= CLV_READ_BTN_BASE) {
        int item_id = id - CLV_READ_BTN_BASE;
        for (int i = 0; i < lv->n_read_hits; i++) {
            if (lv->read_hits[i].item_id == item_id) {
                *out = lv->read_hits[i].rc;
                return 1;
            }
        }
        return 0;
    }

    if (id >= CLV_CODE_COPY_BASE) {
        int item_id = (id - CLV_CODE_COPY_BASE) / CLV_CODE_BLOCKS_PER_ITEM;
        int blk = (id - CLV_CODE_COPY_BASE) % CLV_CODE_BLOCKS_PER_ITEM;
        for (int i = 0; i < lv->n_code_hits; i++) {
            if (lv->code_hits[i].item_id == item_id &&
                lv->code_hits[i].block == blk) {
                *out = lv->code_hits[i].rc;
                return 1;
            }
        }
        return 0;
    }

    if (id >= CLV_SETTLED_HIT_BASE) {
        int item_id = (id - CLV_SETTLED_HIT_BASE) / 16;
        int hit = (id - CLV_SETTLED_HIT_BASE) % 16;
        int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
        RECT client_rc;
        GetClientRect(lv->hwnd, &client_rc);
        int cw = client_rc.right - client_rc.left;
        int y = lv->msg_gap - lv->scroll_y;
        ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
        while (item) {
            int h = item->measured_height;
            if (h == 0) { item = item->next; continue; }
            if (item->id == item_id && item->type == CHAT_ITEM_COMMAND &&
                item->u.cmd.settled) {
                HDC hdc = GetDC(lv->hwnd);
                if (!hdc) return 0;
                SettledGeom sg;
                settled_row_geometry(lv, hdc, item, side_pad, cw - side_pad,
                                     y, &sg);
                ReleaseDC(lv->hwnd, hdc);
                if (hit == HIT_HEADER) {
                    if (!sg.has_fold) return 0;
                    clv_nrect_to_rect(&sg.fold.row, out);
                    return 1;
                }
                return settled_elem_rect(&sg.layout, hit, out);
            }
            y += h + lv->msg_gap;
            item = item->next;
        }
        return 0;
    }

    if (id >= CLV_STATE_CHIP_BASE) {
        if (!chatlv_list_empty(lv) || lv->state_id < 0) return 0;
        RECT client_rc;
        GetClientRect(lv->hwnd, &client_rc);
        EmptyStateLayout el;
        HDC hdc = GetDC(lv->hwnd);
        build_empty_state_layout(lv, hdc, &client_rc, &el);
        if (hdc) ReleaseDC(lv->hwnd, hdc);

        if (id == CLV_STATE_BUTTON_HIT) {
            if (!el.is_button) return 0;
            *out = el.button;
            return 1;
        }
        int i = id - CLV_STATE_CHIP_BASE;
        if (el.is_button || i < 0 || i >= el.n_chips) return 0;
        *out = el.chip[i];
        return 1;
    }

    if (id == CLV_HOVER_RETRY) {
        RECT client_rc;
        GetClientRect(lv->hwnd, &client_rc);
        int cw = client_rc.right - client_rc.left;
        int y = chatlv_items_bottom_y(lv);
        HDC hdc = GetDC(lv->hwnd);
        int ok = activity_retry_rect(lv, hdc, y, cw, out);
        if (hdc) ReleaseDC(lv->hwnd, hdc);
        return ok;
    }

    if (id >= CLV_THINK_HOVER_BASE) {
        int item_id = id - CLV_THINK_HOVER_BASE;
        int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));
        RECT client_rc;
        GetClientRect(lv->hwnd, &client_rc);
        int box_left  = side_pad + lv->ai_indent;
        int box_right = (client_rc.right - client_rc.left) - 2 * side_pad;

        int y = lv->msg_gap - lv->scroll_y;
        ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
        while (item) {
            int h = item->measured_height;
            if (h == 0) { item = item->next; continue; }
            if (item->id == item_id && item->type == CHAT_ITEM_AI_TEXT &&
                item->u.ai.thinking_text && item->u.ai.thinking_text[0]) {
                int content_top = y + ns_scale(BASE_ICON_SIZE, CLV_DPI(lv))
                                   + ns_scale(4, CLV_DPI(lv));
                ThinkingLayout tl;
                HDC hdc = GetDC(lv->hwnd);
                build_thinking_layout(lv, hdc, item, box_left, box_right,
                                      content_top, &tl, NULL);
                if (hdc) ReleaseDC(lv->hwnd, hdc);
                SetRect(out, tl.row.x, tl.row.y,
                       tl.row.x + tl.row.w, tl.row.y + tl.row.h);
                return 1;
            }
            y += h + lv->msg_gap;
            item = item->next;
        }
        return 0;
    }

    /* Whatever's left (id < CLV_CMD_ID_CEILING, i.e. below CLV_HOVER_RETRY)
     * is a command-container id: decode its container index and local
     * row/hit -- see the CLV_CMD_* comment near the top of the file. */
    int cidx = id / CLV_CMD_CONTAINER_STRIDE;
    int local = id % CLV_CMD_CONTAINER_STRIDE;
    int row = local / CLV_CMD_ROW_SLOTS;
    int hit = local % CLV_CMD_ROW_SLOTS;
    if (row == APPROVAL_MAX_CMDS) row = -1;   /* card action, not a row */

    int cy, ch;
    ChatMsgItem *citem = cmd_container_by_index(lv, cidx, &cy, &ch);
    if (!citem) return 0;

    RECT client_rc;
    GetClientRect(lv->hwnd, &client_rc);
    int cw = client_rc.right - client_rc.left;
    HDC mdc = GetDC(lv->hwnd);
    CmdCardGeometry g;
    build_cmd_card_geometry(lv, mdc, citem, cy, ch, cw, &g);
    if (mdc) ReleaseDC(lv->hwnd, mdc);

    return cmd_card_rect_for_hit(&g.layout, hit, row, out);
}

/* Is `id` a link/button the user can click -- i.e. should the cursor be
 * IDC_HAND rather than IDC_ARROW? A command row's text and tag open the
 * details popup, its copy glyph and a code block's glyph copy. */
static int chatlv_hit_is_actionable(int id)
{
    if (id < 0) return 0;
    /* Code-block copy glyphs and every element of a settled row (copy, chip,
     * text) are hit-tested only where they are clickable. */
    if (id >= CLV_SETTLED_HIT_BASE) return 1;
    if (id >= CLV_STATE_CHIP_BASE) return 1;   /* empty-state chip/button */
    if (id == CLV_HOVER_RETRY) return 1;
    if (id >= CLV_THINK_HOVER_BASE) return 1;
    /* Command-container id: the low CLV_CMD_ROW_SLOTS bits are always the
     * HIT_* type, regardless of which container/row produced it (row and
     * card-action hit types never overlap numerically -- see the CLV_CMD_*
     * comment near the top of the file), so no container/row decode is
     * needed just to classify the hit type. */
    int hit = id % CLV_CMD_ROW_SLOTS;
    if (hit == HIT_DENY_ALL || hit == HIT_RUN_SELECTED) return 1;
    /* The command text and risk tag open the details popup, the glyph
     * copies. */
    return hit == HIT_CHECKBOX || hit == HIT_TEXT || hit == HIT_TAG ||
           hit == HIT_COPY;
}


/* Is `id` the per-row / code-block copy glyph? Those are keys only while hot,
 * and the key's lip and shadow hang below the glyph's own rect. */
static int chatlv_id_is_copy(int id)
{
    if (id < 0) return 0;
    if (id >= CLV_READ_BTN_BASE) return 0;                 /* Undo, Read aloud */
    if (id >= CLV_CODE_COPY_BASE) return 1;                /* code-block glyph */
    if (id >= CLV_SETTLED_HIT_BASE)
        return (id - CLV_SETTLED_HIT_BASE) % 16 == HIT_COPY;
    if (id >= CLV_STATE_CHIP_BASE) return 0;               /* empty state */
    if (id >= CLV_HOVER_RETRY) return 0;                   /* retry, thinking */
    return id % CLV_CMD_ROW_SLOTS == HIT_COPY;
}

/* Is `id` a painted key that shows pressed while the button is held: Deny
 * all, Run N selected, Undo, the empty-state action and the copy glyph? */
static int chatlv_id_is_key(int id)
{
    if (id < 0) return 0;
    if (id >= CLV_UNDO_BTN_BASE) return 1;
    if (id >= CLV_READ_BTN_BASE) return 0;
    if (chatlv_id_is_copy(id)) return 1;
    if (id == CLV_STATE_BUTTON_HIT) return 1;
    if (id >= CLV_STATE_CHIP_BASE || id >= CLV_HOVER_RETRY) return 0;
    {
        int hit = id % CLV_CMD_ROW_SLOTS;
        return hit == HIT_DENY_ALL || hit == HIT_RUN_SELECTED;
    }
}

/* Repaint the element `id` (its rect `rc`, plus the key depth under a copy
 * glyph); a NULL `rc` or an element that no longer exists repaints the list. */
static void chatlv_invalidate_id(ChatListView *lv, int id, const RECT *rc)
{
    RECT r;
    if (rc) r = *rc;
    else if (!chatlv_hover_rect_for_id(lv, id, &r)) {
        InvalidateRect(lv->hwnd, NULL, FALSE);
        return;
    }
    if (chatlv_id_is_copy(id)) r.bottom += ns_key_depth(CLV_DPI(lv));
    InvalidateRect(lv->hwnd, &r, FALSE);
}
/* ══════════════════════════════════════════════════════════════════════
 *  Hit testing: convert mouse click to button action
 * ══════════════════════════════════════════════════════════════════════ */

/* The content-coordinate top of `target` (the layout's own walk: items of
 * height 0 take no gap), or 0 when it is not in the list. */
static int clv_item_top(const ChatListView *lv, const ChatMsgItem *target)
{
    int y = lv->msg_gap;
    for (const ChatMsgItem *it = lv->msg_list ? lv->msg_list->head : NULL; it;
         it = it->next) {
        if (it->measured_height <= 0) continue;
        if (it == target) return y;
        y += it->measured_height + lv->msg_gap;
    }
    return 0;
}

/* The held-tick tip stays up this long unless something dismisses it first. */
#define CLV_TIMER_HELD_TIP 1
#define CLV_HELD_TIP_MS    4000

/* Hide the tip; with `notify` the panel is told (IDC_CHAT_HELD_CLEAR) so it
 * clears the key's halo. */
static void clv_held_tip_hide_ex(ChatListView *lv, int notify)
{
    if (!lv->held_tip) return;
    KillTimer(lv->hwnd, CLV_TIMER_HELD_TIP);
    ns_tip_unpop(lv->held_tip, lv->hwnd);
    if (IsWindow(lv->held_tip)) DestroyWindow(lv->held_tip);
    lv->held_tip = NULL;
    if (notify) {
        HWND parent = GetParent(lv->hwnd);
        if (parent)
            PostMessage(parent, WM_COMMAND, MAKEWPARAM(IDC_CHAT_HELD_CLEAR, 0), 0);
    }
}

static void clv_held_tip_hide(ChatListView *lv)
{
    clv_held_tip_hide_ex(lv, 1);
}

void chat_listview_hide_held_tip(HWND hwnd)
{
    ChatListView *lv = lv_from_hwnd(hwnd);
    if (lv) clv_held_tip_hide(lv);
}

/* A click on a held row's tickbox ("held": a proposed command that is not
 * quoted and whose level is above the allowed level, so it is blocked and
 * will not run; a quoted marker is also blocked but never runs at any level,
 * so it stays silent). The row stays unticked, a tip above the box says in
 * one sentence how to allow its level (worded for how the panel's strip looks
 * right now: the panel is asked synchronously), and the panel is told
 * (IDC_CHAT_HELD_TICK, lParam = the level) so it pulses that level's key. A
 * second click pops the tip again; nothing stacks. `chk` is the checkbox in
 * client coordinates. */
static void clv_held_tick(ChatListView *lv, int level, const RECT *chk)
{
    clv_held_tip_hide(lv);
    ClvHeldQuery q;
    memset(&q, 0, sizeof(q));
    q.level = level;
    HWND parent = GetParent(lv->hwnd);
    if (parent)
        SendMessage(parent, WM_COMMAND, MAKEWPARAM(IDC_CHAT_HELD_VIEW, 0),
                    (LPARAM)&q);
    if (!cmd_policy_held_tick_text(level, &q.view, lv->held_tip_text,
                                   sizeof(lv->held_tip_text)))
        return;
    ThemeTokens tok = *ns_tokens();
    lv->held_tip = ns_tip_create(lv->hwnd, CLV_DPI(lv),
                                 ns_font(FONT_CAPTION, CLV_DPI(lv)), &tok);
    if (!lv->held_tip) return;   /* no tip, no pulse */
    POINT tl = { chk->left, chk->top }, br = { chk->right, chk->bottom };
    ClientToScreen(lv->hwnd, &tl);
    ClientToScreen(lv->hwnd, &br);
    RECT scr = { tl.x, tl.y, br.x, br.y };
    /* The strip is always below the list: the tip goes above the box. */
    if (!ns_tip_pop_ex(lv->held_tip, lv->hwnd, lv->held_tip_text, &scr, 1)) {
        /* Never shown: tear it down without a CLEAR (there is no halo to
         * clear) and post nothing -- a pulse with no tip to explain it. */
        clv_held_tip_hide_ex(lv, 0);
        return;
    }
    lv->held_tip_scroll_y = lv->scroll_y;
    SetTimer(lv->hwnd, CLV_TIMER_HELD_TIP, CLV_HELD_TIP_MS, NULL);
    if (parent)
        PostMessage(parent, WM_COMMAND, MAKEWPARAM(IDC_CHAT_HELD_TICK, 0),
                    (LPARAM)level);
}

static int on_lbuttondown(ChatListView *lv, int mx, int my)
{
    clv_held_tip_hide(lv);
    SetFocus(lv->hwnd);   /* Acquire keyboard focus so WM_KEYDOWN fires */

    /* Empty/no-key/no-session state: a suggestion chip sends its text as
     * a prompt (IDC_CHAT_SUGGESTION_BASE + i); the action button opens
     * Settings on Provider or the Session Manager (IDC_CHAT_STATE_ACTION)
     * -- both handled by ai_chat.c's WM_COMMAND (private 4xxx id block;
     * AI Assist Panel task 4). */
    if (chatlv_list_empty(lv) && lv->state_id >= 0) {
        RECT hit_rc;
        int hit = chatlv_empty_state_hit(lv, mx, my, &hit_rc);
        if (hit < 0) return 0;
        HWND state_parent = GetParent(lv->hwnd);
        if (!state_parent) return 1;
        if (hit == CLV_STATE_BUTTON_HIT) {
            PostMessage(state_parent, WM_COMMAND,
                       MAKEWPARAM(4023 /* IDC_CHAT_STATE_ACTION */, 0), 0);
        } else {
            int i = hit - CLV_STATE_CHIP_BASE;
            PostMessage(state_parent, WM_COMMAND,
                       MAKEWPARAM(4020 + i /* IDC_CHAT_SUGGESTION_BASE */, 0), 0);
        }
        return 1;
    }

    /* Copy glyph on a fenced code block: copy its body (no trailing
     * newline) and consume the click, so no band selection starts. */
    {
        const ClvCodeHit *code_hit = chatlv_code_hit_at(lv, mx, my);
        if (code_hit) {
            if (code_hit->text && code_hit->len > 0)
                clip_copy_utf8(lv->hwnd, code_hit->text, code_hit->len);
            return 1;
        }
    }

    /* Undo on a "Settings changed" row: tell the panel and consume the click. */
    {
        int undo_item = chatlv_undo_hit_at(lv, mx, my, NULL);
        if (undo_item >= 0) {
            chatlv_undo_post(lv, undo_item);
            return 1;
        }
    }

    /* Read aloud button: tell the panel (the list view starts no speech)
     * and consume the click, so no band selection starts. */
    {
        /* A disabled glyph swallows its click without posting. */
        int read_item = chatlv_read_rect_at(lv, mx, my, 1, NULL);
        if (read_item >= 0) {
            if (!lv->read_disabled) chatlv_read_post(lv, read_item);
            return 1;
        }
    }

    /* Settled command row: copy glyph copies the command, text and chip
     * open the details popup. */
    {
        ChatMsgItem *sitem = NULL;
        int shit = HIT_NONE;
        if (chatlv_settled_row_hit(lv, mx, my, &sitem, &shit, NULL)) {
            if (shit == HIT_HEADER) {
                /* The fold row: expand or fold the finished card. The row
                 * the reader clicked stays where it is on screen, pinned to
                 * the bottom or not (a pinned list would otherwise follow
                 * the bottom and move it from under the pointer), and so do
                 * the folds other cards pick up in the same refresh: the
                 * refresh runs here, so recalc_layout finds nothing changed
                 * and does not anchor on its own. */
                const int screen_y = clv_item_top(lv, sitem) - lv->scroll_y;
                chat_msg_fold_toggle(sitem);
                chat_msg_fold_refresh(lv->msg_list);
                sitem->dirty = 1;
                lv->stick_to_bottom = 0;     /* do not follow the bottom */
                recalc_layout(lv);
                int max_scroll = lv->total_height - lv->viewport_height;
                lv->scroll_y = stick_scroll_hold_row(
                    screen_y, clv_item_top(lv, sitem), max_scroll);
                /* A click is the reader's own scroll: stuck again only when
                 * the row's new place is the bottom. */
                lv->stick_to_bottom =
                    stick_scroll_after_user(lv->scroll_y, max_scroll);
                update_scrollbar(lv);
                InvalidateRect(lv->hwnd, NULL, FALSE);
                return 1;
            }
            chatlv_command_click(lv, sitem, shit);
            return 1;
        }
    }

    int side_pad = ns_scale(BASE_SIDE_PAD, CLV_DPI(lv));

    /* Walk items to find which one was clicked */
    int y = lv->msg_gap - lv->scroll_y;
    ChatMsgItem *item = lv->msg_list ? lv->msg_list->head : NULL;
    HWND parent = GetParent(lv->hwnd);

    while (item) {
        int h = item->measured_height;

        /* Skip hidden items */
        if (h == 0) {
            item = item->next;
            continue;
        }

        /* Check click on the Thinking disclosure row for AI items */
        if (item->type == CHAT_ITEM_AI_TEXT && my >= y && my < y + h
            && item->u.ai.thinking_text && item->u.ai.thinking_text[0]) {
            int box_left = side_pad + lv->ai_indent;
            RECT client_rc2;
            GetClientRect(lv->hwnd, &client_rc2);
            int box_right = (client_rc2.right - client_rc2.left) - 2 * side_pad;
            int content_top = y + ns_scale(BASE_ICON_SIZE, CLV_DPI(lv))
                               + ns_scale(4, CLV_DPI(lv));

            ThinkingLayout tl;
            HDC mdc0 = GetDC(lv->hwnd);
            build_thinking_layout(lv, mdc0, item, box_left, box_right,
                                  content_top, &tl, NULL);
            if (mdc0) ReleaseDC(lv->hwnd, mdc0);

            if (my >= tl.row.y && my < tl.row.y + tl.row.h &&
                mx >= tl.row.x && mx < tl.row.x + tl.row.w) {
                /* The click cycles the one global pref: from the row's
                 * current mode to the next, pinned as a sticky choice for
                 * every Thinking row (the panel saves it to the config). */
                const ThinkMode next =
                    think_mode_next((ThinkMode)item->u.ai.thinking_mode);
                const ThinkPref npref = think_pref_from_mode(next);
                clv_apply_thinking_pref(lv, (int)npref, item);
                if (parent)
                    PostMessage(parent, WM_COMMAND,
                                MAKEWPARAM(IDC_CHAT_THINKING_MODE, 0),
                                (LPARAM)npref);
                InvalidateRect(lv->hwnd, NULL, FALSE);
                return 1;
            }
        }

        /* ── Command container hit testing ─────────────────────────── */
        if (item->type == CHAT_ITEM_COMMAND && !item->u.cmd.settled && my >= y && my < y + h) {
            RECT client_rc;
            GetClientRect(lv->hwnd, &client_rc);
            int cw2 = client_rc.right - client_rc.left;

            HDC mdc = GetDC(lv->hwnd);
            CmdCardGeometry g;
            build_cmd_card_geometry(lv, mdc, item, y, h, cw2, &g);
            if (mdc) ReleaseDC(lv->hwnd, mdc);

            /* ── Scrollbar click ──────────────────────────────────── */
            if (g.needs_scroll) {
                int sb_w = ns_scale(BASE_SCROLLBAR_W, CLV_DPI(lv));
                int sb_right = g.box_right - ns_scale(2, CLV_DPI(lv));
                int sb_left  = sb_right - sb_w;
                if (mx >= sb_left && mx <= sb_right &&
                    my >= g.clip_top && my < g.clip_bot) {
                    int track_h = g.visible_h;
                    int max_cs = g.total_h - g.visible_h;
                    int rel = my - g.clip_top;
                    int cs = (track_h > 0) ? (rel * max_cs) / track_h : 0;
                    if (cs < 0) cs = 0;
                    if (cs > max_cs) cs = max_cs;
                    item->u.cmd.container_scroll = cs;
                    InvalidateRect(lv->hwnd, NULL, FALSE);
                    return 1;
                }
            }

            int row_out = -1;
            int hit = chatlv_card_hit(lv, &g.layout, mx, my, &row_out);

            if (hit == HIT_DENY_ALL) {
                if (parent)
                    PostMessage(parent, WM_COMMAND,
                                MAKEWPARAM(IDC_CMD_CANCEL_ALL, 0),
                                (LPARAM)item->u.cmd.batch);
                return 1;
            }
            if (hit == HIT_RUN_SELECTED) {
                /* Approve every checked, non-held, pending entry through
                 * the existing approve path (IDC_CMD_APPROVE_SEL also
                 * denies unselected pending rows -- exactly what "the
                 * rows you unchecked don't run" means) and start
                 * execution, same as Allow All did in v1. Disabled
                 * (nothing checked) still consumes the click, no-op. */
                if (g.run_enabled && parent)
                    PostMessage(parent, WM_COMMAND,
                                MAKEWPARAM(IDC_CMD_APPROVE_SEL, 0),
                                (LPARAM)item->u.cmd.batch);
                return 1;
            }
            if (row_out >= 0 && hit == HIT_CHECKBOX) {
                int real_idx = g.first_row + row_out;
                if (real_idx >= 0 && real_idx < g.n) {
                    ChatMsgItem *citem = g.cmd_items[real_idx];
                    if (citem && !citem->u.cmd.settings && !citem->u.cmd.blocked &&
                        citem->u.cmd.approved == -1) {
                        citem->u.cmd.selected = !citem->u.cmd.selected;
                        InvalidateRect(lv->hwnd, NULL, FALSE);
                    } else if (citem && !citem->u.cmd.settings &&
                               citem->u.cmd.blocked && !citem->u.cmd.quoted) {
                        /* Held (blocked by the ceiling, not a quoted marker):
                         * it does not tick; say how to allow it. A quoted
                         * row stays silent. */
                        RECT chk;
                        if (cmd_card_rect_for_hit(&g.layout, HIT_CHECKBOX,
                                                  row_out, &chk))
                            clv_held_tick(lv, (int)citem->u.cmd.safety, &chk);
                    }
                }
                return 1;
            }
            if (row_out >= 0 &&
                (hit == HIT_TEXT || hit == HIT_TAG || hit == HIT_COPY)) {
                /* Text and risk tag open the details popup, the glyph
                 * copies the command. The click is consumed, so it does not
                 * start a band selection. */
                int real_idx = g.first_row + row_out;
                if (real_idx >= 0 && real_idx < g.n)
                    chatlv_command_click(lv, g.cmd_items[real_idx], hit);
                return 1;
            }
            return 0;
        }

        y += h + lv->msg_gap;
        item = item->next;
    }

    /* Check click on [Retry] link in the activity indicator. Uses the
     * cached y from the last on_paint() (chatlv_items_bottom_y()), not
     * this function's own measured-height walk above, so a click can
     * never disagree with where the indicator was actually drawn (see
     * the Activity indicator overlap fix). */
    if (lv->activity && lv->activity->phase != ACTIVITY_IDLE &&
        lv->activity->health == HEALTH_RED) {
        int act_h = ns_scale(BASE_ACTIVITY_H, CLV_DPI(lv));
        int retry_y = chatlv_items_bottom_y(lv);
        if (my >= retry_y && my < retry_y + act_h) {
            HWND par = GetParent(lv->hwnd);
            if (par)
                PostMessage(par, WM_COMMAND,
                            MAKEWPARAM(IDC_ACTIVITY_RETRY, 0), 0);
            return 1;
        }
    }
    return 0;  /* No interactive element was clicked */
}

/* CLV_MSG_QUERY_WORD (see chat_listview.h). */
static LRESULT clv_query_word(ChatListView *lv, WPARAM wParam, LPARAM lParam)
{
    /* Answer from what is painted now, not a stale paint. */
    UpdateWindow(lv->hwnd);
    char word[128];
    UINT n = GlobalGetAtomNameA((ATOM)lParam, word, (int)sizeof(word));
    if (n == 0 || !lv->msg_list) return 0;
    int ordinal = (int)LOWORD(wParam);
    int part = HIWORD(wParam) ? TR_PART_THINKING : TR_PART_MAIN;
    ChatMsgItem *it = lv->msg_list->head;
    for (int i = 0; it && i < ordinal; i++) it = it->next;
    if (!it) return 0;
    int tlen = 0;
    const char *text = clv_part_text(it, part, &tlen);
    for (int i = 0; i < it->runs.n; i++) {
        const TextRun *r = &it->runs.v[i];
        if (r->part != part || r->synthetic[0] || r->end > tlen ||
            r->end - r->start < (int)n)
            continue;
        if (memcmp(text + r->start, word, (size_t)n) != 0) continue;
        int w = r->w;
        for (int k = 0; k < r->n_cum; k++)
            if (it->runs.cum_byte[r->first_cum + k] == (int)n)
                w = it->runs.cum[r->first_cum + k];
        if (r->x < 0 || r->y < 0 || r->x > 0xFFFF || r->y > 0xFFFF) return 0;
        ULONG_PTR packed = (ULONG_PTR)(unsigned)(r->x & 0xFFFF)
                         | ((ULONG_PTR)(unsigned)(r->y & 0xFFFF) << 16)
                         | ((ULONG_PTR)(unsigned)(w & 0xFFFF) << 32)
                         | ((ULONG_PTR)(unsigned)(r->h & 0xFFFF) << 48);
        return (LRESULT)packed;
    }
    return 0;
}

/* ══════════════════════════════════════════════════════════════════════
 *  WndProc
 * ══════════════════════════════════════════════════════════════════════ */

static LRESULT CALLBACK ChatListWndProc(HWND hwnd, UINT msg,
                                        WPARAM wParam, LPARAM lParam)
{
    ChatListView *lv;

    if (msg == WM_CREATE) {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lParam;
        lv = (ChatListView *)cs->lpCreateParams;
        lv->hwnd = hwnd;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)lv);

        /* Detect DPI using shared helper (tries GetDpiForWindow, falls back to GetDeviceCaps) */
        {
            UINT dpi = (UINT)get_window_dpi(hwnd);
            lv->dpi_scale = (float)dpi / 96.0f;
        }

        recalc_dpi_constants(lv);

        RECT rc;
        GetClientRect(hwnd, &rc);
        lv->viewport_height = rc.bottom - rc.top;
        return 0;
    }

    lv = lv_from_hwnd(hwnd);
    if (!lv) return DefWindowProcA(hwnd, msg, wParam, lParam);

    switch (msg) {

    case WM_PAINT:
        on_paint(lv);
        return 0;

    case CLV_MSG_QUERY_WORD:
        return lv->query_enabled ? clv_query_word(lv, wParam, lParam) : 0;

    case WM_PRINTCLIENT:
        /* Paint into the caller's DC: the make wintest harness renders a
         * hidden list view this way (no WM_PAINT reaches a hidden window). */
        paint_frame(lv, (HDC)wParam);
        return 0;

    case WM_ERASEBKGND:
        return 1;  /* We handle background in WM_PAINT (double-buffered) */

    case WM_SIZE: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        lv->viewport_height = rc.bottom - rc.top;
        recalc_layout(lv);
        lv->sel_col_on = 0;      /* the lines may break elsewhere now */
        clv_held_tip_hide(lv);   /* the box it points at has moved */
        return 0;
    }

    case WM_KILLFOCUS:
    case WM_SHOWWINDOW:
        if (msg == WM_KILLFOCUS || !wParam) clv_held_tip_hide(lv);
        break;

    case WM_LBUTTONDOWN: {
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        UpdateWindow(hwnd);  /* hit-test against current runs */

        if (clv_think_bar_press(lv, mx, my)) {
            lv->dbl_armed = 0;
            lv->sel_keep_on_up = 0;
            return 0;
        }

        /* Triple-click: a down soon after a handled double-click, at the
         * same point, selects the source line -- taken before the normal
         * path so nothing clears it, and no capture is taken. */
        if (lv->dbl_armed) {
            lv->dbl_armed = 0;
            int dx = mx - lv->dbl_x, dy = my - lv->dbl_y;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            if (GetTickCount() - lv->dbl_time <= GetDoubleClickTime() &&
                dx <= GetSystemMetrics(SM_CXDOUBLECLK) / 2 &&
                dy <= GetSystemMetrics(SM_CYDOUBLECLK) / 2) {
                SetFocus(hwnd);
                if (clv_select_line(lv, mx, my)) {
                    lv->sel_keep_on_up = 1;
                    return 0;
                }
            }
        }

        /* An ordinary down: a triple-click whose button-up went to another
         * window must not leave its keep-on-up flag to eat this one's up. */
        lv->sel_keep_on_up = 0;

        /* A painted key draws pressed for as long as the button is held:
         * ns_hover_press with capture, cleared by WM_CAPTURECHANGED. A
         * dialog the click opens does not take capture: its modal loop
         * still delivers the button-up to this window, and WM_LBUTTONUP
         * calls ReleaseCapture, which sends WM_CAPTURECHANGED. The action
         * itself still fires on this down, below. */
        {
            RECT key_rc = {0, 0, 0, 0};
            int key_id = chatlv_hover_hit(lv, mx, my, &key_rc);
            if (chatlv_id_is_key(key_id)) {
                ns_hover_press(&lv->hover, key_id);
                SetCapture(hwnd);
                chatlv_invalidate_id(lv, key_id, &key_rc);
            }
        }

        if (on_lbuttondown(lv, mx, my)) {
            sel_clear(lv);
            return 0;  /* A button/link was clicked */
        }
        /* Start a character selection: anchor = focus at the hit. */
        ChatSelPos p;
        if (!clv_hit(lv, mx, my, &p)) {
            sel_clear(lv);
            return 0;
        }
        lv->sel_anchor = p;
        lv->sel_focus = p;
        lv->sel_valid = 0;
        lv->sel_keys = 0;
        lv->sel_col_on = 0;
        lv->sel_active = 1;
        lv->sel_moved = 0;
        lv->sel_down_x = lv->sel_last_x = mx;
        lv->sel_down_y = lv->sel_last_y = my;
        SetCapture(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_LBUTTONDBLCLK: {
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        UpdateWindow(hwnd);  /* hit-test against current runs */
        if (clv_think_bar_press(lv, mx, my))
            return 0;   /* a quick second press on the scroll bar */
        /* The Read aloud button: a quick second press (speaker, then Stop)
         * arrives as a double-click and acts as a press; a disabled one
         * does nothing at all (no word selection). */
        {
            int read_item = chatlv_read_rect_at(lv, mx, my, 1, NULL);
            if (read_item >= 0) {
                if (!lv->read_disabled) chatlv_read_post(lv, read_item);
                return 0;
            }
        }
        /* Over a glyph, tickbox, button, link or the Thinking header it
         * does nothing, as the unhandled message did: the first click of
         * the pair already acted, and it is not forwarded, so nothing
         * toggles twice. */
        if ((chatlv_list_empty(lv) && lv->state_id >= 0) ||
            chatlv_code_hit_at(lv, mx, my) ||
            chatlv_hit_is_actionable(chatlv_hover_hit(lv, mx, my, NULL)))
            return 0;
        if (clv_select_word(lv, mx, my)) {
            lv->dbl_armed = 1;
            lv->dbl_time = GetTickCount();
            lv->dbl_x = mx;
            lv->dbl_y = my;
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (lv->think_drag_id) {
            /* (without the button: see the selection drag below) */
            if (wParam & MK_LBUTTON)
                clv_think_thumb_drag(lv, GET_Y_LPARAM(lParam));
            return 0;
        }
        if (!lv->sel_active) {
            int mx = GET_X_LPARAM(lParam);
            int my_hov = GET_Y_LPARAM(lParam);
            RECT new_rc = {0, 0, 0, 0};
            int hit_id = chatlv_hover_hit(lv, mx, my_hov, &new_rc);
            NsHoverChange ch = ns_hover_move(&lv->hover, hit_id);
            if (ch.changed) {
                if (ch.old_id >= 0)   /* a vanished element repaints the list */
                    chatlv_invalidate_id(lv, ch.old_id, NULL);
                if (ch.new_id >= 0)
                    chatlv_invalidate_id(lv, ch.new_id, &new_rc);
            }
            if (hit_id >= 0 && !lv->hover_tracking) {
                TRACKMOUSEEVENT tme;
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                if (TrackMouseEvent(&tme)) lv->hover_tracking = 1;
            }
        }
        if (!lv->sel_active) break;
        /* A drag point carries the button. Windows also synthesises a
         * WM_MOUSEMOVE from the real cursor, with the real (here: up) button
         * state, when capture changes or the window moves under a parked
         * cursor; taken as a drag point it would auto-scroll by the cursor's
         * distance past the edge and move the focus to wherever the cursor
         * is. Ignore it: WM_CAPTURECHANGED already ends an abandoned drag. */
        if (!(wParam & MK_LBUTTON))
            return 0;
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        lv->sel_last_x = mx;
        lv->sel_last_y = my;
        if (!lv->sel_moved) {
            int dx = mx - lv->sel_down_x, dy = my - lv->sel_down_y;
            if (dx >= -4 && dx <= 4 && dy >= -4 && dy <= 4)
                return 0;  /* under the 4 px threshold: still a click */
            lv->sel_moved = 1;
        }
        /* Auto-scroll when dragging past an edge; clv_drag_to() repaints
         * before it hit-tests, so the runs follow the scroll. */
        if (my < 0) {
            lv->scroll_y += my;  /* my is negative, scrolls up */
            clamp_scroll(lv);
            after_user_scroll(lv);
        } else if (my > lv->viewport_height) {
            lv->scroll_y += my - lv->viewport_height;
            clamp_scroll(lv);
            after_user_scroll(lv);
        }
        clv_drag_think_scroll(lv, my);
        clv_drag_to(lv, mx, my);
        return 0;
    }

    case WM_MOUSELEAVE: {
        lv->hover_tracking = 0;
        NsHoverChange ch = ns_hover_leave(&lv->hover);
        if (ch.changed)
            chatlv_invalidate_id(lv, ch.old_id, NULL);
        return 0;
    }

    case WM_SETCURSOR: {
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            int hit_id = chatlv_hover_hit(lv, pt.x, pt.y, NULL);
            const TextRuns *cur_runs = NULL;
            const TextRun *cur_run = NULL;
            ChatHitKind kind = chatlv_hit_is_actionable(hit_id) ? CHAT_HIT_ACTION
                : clv_run_at(lv, pt.x, pt.y, &cur_runs, &cur_run) ? CHAT_HIT_TEXT
                : CHAT_HIT_NONE;
            ChatCursorKind ck = chat_cursor_for_hit(kind, lv->sel_active);
            RECT bar_body;
            int bar_full = 0, bar_line = 0;
            if (lv->think_drag_id || (!lv->sel_active &&
                    clv_think_bar_at(lv, pt.x, pt.y, &bar_body, &bar_full, &bar_line)))
                ck = CHAT_CURSOR_ARROW;
            SetCursor(LoadCursor(NULL, ck == CHAT_CURSOR_HAND  ? IDC_HAND
                                     : ck == CHAT_CURSOR_IBEAM ? IDC_IBEAM
                                                               : IDC_ARROW));
            return TRUE;
        }
        break;
    }

    case WM_LBUTTONUP: {
        if (lv->think_drag_id) {
            lv->think_drag_id = 0;
            ReleaseCapture();
            return 0;
        }
        /* A triple-click took no capture and keeps what it selected. */
        if (lv->sel_keep_on_up && !lv->sel_active) {
            lv->sel_keep_on_up = 0;
            return 0;
        }
        if (!lv->sel_active) {
            if (GetCapture() == hwnd) ReleaseCapture();
            break;
        }
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        if (lv->sel_moved) {
            clv_drag_to(lv, mx, my);      /* re-hit at the release point */
        } else {
            lv->sel_valid = 0;            /* a click: clears the selection */
            InvalidateRect(hwnd, NULL, FALSE);
        }
        lv->sel_active = 0;               /* before WM_CAPTURECHANGED */
        ReleaseCapture();
        /* Nothing is copied on release: Ctrl+C, Edit > Copy or the menu. */
        return 0;
    }

    case WM_CAPTURECHANGED: {
        /* Capture taken away mid-drag (a menu, another window): end the
         * drag where it is. The same message ends a held key, whether the
         * button came up (WM_LBUTTONUP releases capture) or a dialog the
         * click opened took capture: it never stays pressed. */
        lv->sel_active = 0;
        lv->think_drag_id = 0;
        NsHoverChange rel = ns_hover_release(&lv->hover);
        if (rel.changed) chatlv_invalidate_id(lv, rel.old_id, NULL);
        return 0;
    }

    case WM_RBUTTONDOWN: {
        /* Right-click: a native context menu (system theme, like the
         * menu bar) instead of the old silent paste. Copy acts as Ctrl+C
         * does and is greyed when nothing is selected; Select all acts as
         * Ctrl+A; Paste into message is the previous right-click action,
         * now named. */
        enum { CM_COPY = 1, CM_SELECT_ALL, CM_PASTE };
        HMENU menu = CreatePopupMenu();
        if (!menu) return 0;
        UINT copy_flags = MF_STRING | (UINT)(lv->sel_valid ? MF_ENABLED
                                                           : MF_GRAYED);
        AppendMenuA(menu, copy_flags, CM_COPY, "Copy");
        AppendMenuA(menu, MF_STRING, CM_SELECT_ALL, "Select all");
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(menu, MF_STRING, CM_PASTE, "Paste into message");
        POINT mpt;
        GetCursorPos(&mpt);
        int pick = (int)TrackPopupMenu(menu,
                       TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                       mpt.x, mpt.y, 0, hwnd, NULL);
        DestroyMenu(menu);
        if (pick == CM_COPY) {
            sel_copy_to_clipboard(lv);
        } else if (pick == CM_SELECT_ALL) {
            sel_select_all(lv);
        } else if (pick == CM_PASTE) {
            HWND par = GetParent(hwnd);
            if (par)
                PostMessage(par, WM_COMMAND,
                            MAKEWPARAM(IDC_CHATLIST_PASTE, 0), 0);
        }
        return 0;
    }

    case WM_VSCROLL: {
        int old_pos = lv->scroll_y;
        int line_h  = lv->msg_gap > 0 ? lv->msg_gap * 3 : 36;

        switch (LOWORD(wParam)) {
        case SB_LINEUP:        lv->scroll_y -= line_h;               break;
        case SB_LINEDOWN:      lv->scroll_y += line_h;               break;
        case SB_PAGEUP:        lv->scroll_y -= lv->viewport_height;  break;
        case SB_PAGEDOWN:      lv->scroll_y += lv->viewport_height;  break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            if (lv->ext_scrollbar) {
                lv->scroll_y = csb_get_trackpos(lv->ext_scrollbar);
            } else {
                SCROLLINFO si;
                memset(&si, 0, sizeof(si));
                si.cbSize = sizeof(si);
                si.fMask  = SIF_TRACKPOS;
                GetScrollInfo(hwnd, SB_VERT, &si);
                lv->scroll_y = si.nTrackPos;
            }
            /* A thumb dragged to the end of the track can land a few
             * pixels short of the true maximum (the track is coarser than
             * the content). Snap within a line so "drag it to the very
             * bottom" re-engages stick-to-bottom. */
            {
                int max_s = lv->total_height - lv->viewport_height;
                if (max_s > 0 && lv->scroll_y < max_s && max_s - lv->scroll_y < line_h)
                    lv->scroll_y = max_s;
            }
            break;
        }
        case SB_TOP:           lv->scroll_y = 0;                     break;
        case SB_BOTTOM: {
            int max_s = lv->total_height - lv->viewport_height;
            lv->scroll_y = max_s > 0 ? max_s : 0;
            break;
        }
        }

        clamp_scroll(lv);
        if (lv->scroll_y != old_pos) {
            after_user_scroll(lv);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == CLV_TIMER_HELD_TIP) {
            clv_held_tip_hide(lv);
            return 0;
        }
        break;

    case WM_MOUSEWHEEL: {
        clv_held_tip_hide(lv);   /* the box it points at is moving */
        /* Ctrl+Wheel: forward to AI chat parent for zoom. */
        if (GetKeyState(VK_CONTROL) & 0x8000) {
            HWND parent = GetParent(hwnd);
            if (parent) SendMessage(parent, msg, wParam, lParam);
            return 0;
        }
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        int scroll_amount = ns_scale(40, CLV_DPI(lv));  /* ~3 lines per notch */

        /* Check if cursor is over a thinking box that scrolls (compact,
         * extended, open): a wheel up holds the reader's place, back at the
         * bottom it follows the stream again */
        {
            POINT pt;
            pt.x = GET_X_LPARAM(lParam);
            pt.y = GET_Y_LPARAM(lParam);
            ScreenToClient(hwnd, &pt);

            int wy = lv->msg_gap - lv->scroll_y;
            ChatMsgItem *wi = lv->msg_list ? lv->msg_list->head : NULL;
            while (wi) {
                int wh = wi->measured_height;
                /* Hidden rows take neither height nor gap (a folded card's
                 * rows): the same skip as every other walk. */
                if (wh == 0) { wi = wi->next; continue; }
                if (wi->type == CHAT_ITEM_AI_TEXT && wi->u.ai.thinking_text
                    && wi->u.ai.thinking_text[0]
                    && think_mode_wheel_scrolls(
                           (ThinkMode)wi->u.ai.thinking_mode)
                    && pt.y >= wy && pt.y < wy + wh) {
                    ThinkingLayout tl;
                    int full_h = 0;
                    HDC tdc = GetDC(hwnd);
                    clv_think_geometry(lv, tdc, wi, wy, &tl, &full_h);
                    if (tdc) ReleaseDC(hwnd, tdc);

                    /* thinking_wheel_over_box()/thinking_wheel_should_chain()
                     * (src/core/ai_panel_layout.c) own the routing decision.
                     * over_box only asks whether the cursor is on the box's
                     * currently *visible* part -- the box is capped at
                     * THINKING_MAX_LINES (50 lines, ~800-1000px) regardless
                     * of viewport size, so on a typical ~700-800px thread it
                     * routinely can't fit on screen at all; requiring the
                     * *whole* box to be visible (the original rule) meant
                     * it could never take the wheel past ~40 lines of
                     * reasoning. should_chain then decides, per notch,
                     * whether the box is already at the limit the wheel is
                     * pushing toward (ordinary nested-scroll chaining) --
                     * this is also what now covers the streaming case a
                     * fully-visible box cut off at the bottom used to
                     * guard: while auto-following, the box's scroll sits at
                     * its own max almost continuously, so wheel-down chains
                     * to the outer list immediately and it can still reach
                     * bottom to re-engage its own stick-to-bottom. */
                    /* think_wheel_takes() (src/core/thinking_mode.c): a
                     * compact or extended box takes the wheel only while
                     * it streams, overflows and the thread has not just
                     * been wheel-scrolled; else the thread keeps it. */
                    if (!think_wheel_takes(
                            (ThinkMode)wi->u.ai.thinking_mode,
                            !wi->u.ai.thinking_complete,
                            full_h > tl.body.h,
                            (unsigned)GetTickCount(),
                            lv->think_thread_wheel_seen,
                            lv->think_thread_wheel_tick))
                        break;
                    if (thinking_wheel_over_box(tl.body, lv->viewport_height,
                                                 full_h, pt.x, pt.y)) {
                        int max_scroll = full_h - tl.body.h;
                        if (max_scroll < 0) max_scroll = 0;
                        int old_sy = wi->u.ai.thinking_scroll_y;

                        if (thinking_wheel_should_chain(old_sy, max_scroll,
                                                         delta)) {
                            /* At its own top/bottom limit -- bubble to the
                             * outer list scroll below. */
                            break;
                        }

                        int new_sy = thinking_wheel_scroll(old_sy, delta,
                                                            scroll_amount,
                                                            max_scroll);
                        wi->u.ai.thinking_scroll_y = new_sy;
                        /* Same "stuck vs released" rule as the outer chat
                         * list's own stick-to-bottom (stick_scroll.c,
                         * reused here): disengage the moment the user
                         * scrolls off the bottom, re-engage the moment they
                         * scroll back to it. */
                        wi->u.ai.thinking_autoscroll =
                            stick_scroll_after_user(new_sy, max_scroll);
                        if (new_sy != old_sy)
                            InvalidateRect(hwnd, NULL, FALSE);
                        /* This notch belongs to the box even when it moved
                         * nothing (e.g. a touchpad's sub-pixel delta) --
                         * should_chain() already ruled out the boundary
                         * case above, so consume it rather than leaking it
                         * to the outer list. */
                        return 0;
                    }
                    break;
                }
                wy += wh + lv->msg_gap;
                wi = wi->next;
            }
        }

        /* Check if cursor is over a command container -- any unsettled
         * command item that survived the wh2==0 skip below is a
         * container's first item by construction (see recalc_layout's
         * Pass 2), so no separate "is this the first" check is needed. */
        {
            POINT cpt;
            cpt.x = GET_X_LPARAM(lParam);
            cpt.y = GET_Y_LPARAM(lParam);
            ScreenToClient(hwnd, &cpt);

            int wy2 = lv->msg_gap - lv->scroll_y;
            ChatMsgItem *wi2 = lv->msg_list ? lv->msg_list->head : NULL;
            while (wi2) {
                int wh2 = wi2->measured_height;
                if (wh2 == 0) { wi2 = wi2->next; continue; }
                if (wi2->type == CHAT_ITEM_COMMAND && !wi2->u.cmd.settled &&
                    cpt.y >= wy2 && cpt.y < wy2 + wh2 &&
                    wy2 >= 0 && wy2 + wh2 <= lv->viewport_height) {
                    /* Same rule as the Thinking box above: a card that is
                     * partly off-screen lets the list scroll instead. */
                    HDC mdc = GetDC(hwnd);
                    CmdContainerInfo cinfo;
                    cmd_container_measure(lv, mdc, wi2, &cinfo);
                    if (mdc) ReleaseDC(hwnd, mdc);

                    if (cinfo.total_h > cinfo.visible_h) {
                        int max_cs = cinfo.total_h - cinfo.visible_h;
                        int old_cs = wi2->u.cmd.container_scroll;
                        /* Same clamped-notch arithmetic as the Thinking
                         * box's own scroll (ai_panel_layout.c) -- reused
                         * rather than duplicated. */
                        int new_cs = thinking_wheel_scroll(old_cs, delta,
                                                            scroll_amount,
                                                            max_cs);
                        wi2->u.cmd.container_scroll = new_cs;
                        if (new_cs != old_cs) {
                            InvalidateRect(hwnd, NULL, FALSE);
                            return 0;
                        }
                    }
                    break;
                }
                wy2 += wh2 + lv->msg_gap;
                wi2 = wi2->next;
            }
        }

        lv->think_thread_wheel_tick = (unsigned)GetTickCount();
        lv->think_thread_wheel_seen = 1;
        int old_pos = lv->scroll_y;
        lv->scroll_y -= (delta * scroll_amount) / WHEEL_DELTA;
        clamp_scroll(lv);

        if (lv->scroll_y != old_pos) {
            after_user_scroll(lv);
            /* Wheel while dragging: the text moved under a still pointer,
             * so the focus follows to what is now under it. */
            if (lv->sel_active) {
                lv->sel_moved = 1;
                clv_drag_to(lv, lv->sel_last_x, lv->sel_last_y);
            }
        }
        return 0;
    }

    case WM_DPICHANGED: {
        UINT new_dpi = HIWORD(wParam);   /* new DPI value */
        chat_listview_set_dpi(hwnd, new_dpi);
        /* Use the suggested window rect provided by the system */
        RECT *suggested = (RECT *)lParam;
        SetWindowPos(hwnd, NULL,
                     suggested->left, suggested->top,
                     suggested->right  - suggested->left,
                     suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        recalc_layout(lv);
        InvalidateRect(hwnd, NULL, TRUE);
        return 0;
    }

    case WM_KEYDOWN: {
        /* Ctrl+= / Ctrl+- : forward to AI chat parent for zoom */
        if ((GetKeyState(VK_CONTROL) & 0x8000) &&
            (wParam == VK_OEM_PLUS  || wParam == (WPARAM)'='
          || wParam == VK_OEM_MINUS || wParam == (WPARAM)'-')) {
            HWND parent = GetParent(hwnd);
            if (parent) SendMessage(parent, msg, wParam, lParam);
            return 0;
        }
        /* A main-window chord (Ctrl+0 resets the chat zoom; the rest reach the
         * main window): the panel decides. */
        if (main_chord_now(wParam) != MCHORD_NONE) {
            HWND parent = GetParent(hwnd);
            if (parent) SendMessage(parent, msg, wParam, lParam);
            return 0;
        }
        /* Ctrl+C: copy the visible text of the selection */
        if (wParam == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            sel_copy_to_clipboard(lv);
            return 0;
        }
        /* Ctrl+A: select all */
        if (wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            sel_select_all(lv);
            return 0;
        }
        /* Escape: clear selection */
        if (wParam == VK_ESCAPE && (lv->sel_valid || lv->sel_keys)) {
            sel_clear(lv);
            return 0;
        }

        /* Shift+arrow: extend the selection (only while one exists). */
        if ((GetKeyState(VK_SHIFT) & 0x8000) &&
            (wParam == VK_LEFT || wParam == VK_RIGHT ||
             wParam == VK_UP   || wParam == VK_DOWN) &&
            clv_shift_arrow(lv, wParam))
            return 0;
        /* Any other key ends the keyboard's hold on an empty selection. */
        if (wParam != VK_SHIFT && wParam != VK_CONTROL && wParam != VK_MENU)
            lv->sel_keys = 0;

        int old_pos = lv->scroll_y;
        int line_h  = lv->msg_gap > 0 ? lv->msg_gap * 3 : 36;

        switch (wParam) {
        case VK_PRIOR:   /* Page Up */
            lv->scroll_y -= lv->viewport_height;
            break;
        case VK_NEXT:    /* Page Down */
            lv->scroll_y += lv->viewport_height;
            break;
        case VK_HOME:
            lv->scroll_y = 0;
            break;
        case VK_END: {
            int max_s = lv->total_height - lv->viewport_height;
            lv->scroll_y = max_s > 0 ? max_s : 0;
            break;
        }
        case VK_UP:
            lv->scroll_y -= line_h;
            break;
        case VK_DOWN:
            lv->scroll_y += line_h;
            break;
        default:
            break;
        }

        clamp_scroll(lv);
        if (lv->scroll_y != old_pos) {
            after_user_scroll(lv);
        }
        return 0;
    }

    case WM_DESTROY:
        clv_held_tip_hide_ex(lv, 0);
        clv_code_hits_clear(lv);
        free(lv);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
        return 0;

    default:
        break;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

#endif /* _WIN32 */
