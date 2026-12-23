/* src/ui/ns_draw.c — the one drawing module: rounded rects, chips, pulses,
 * cards, buttons, icon+label, separators and focus rings. GDI+ where
 * anti-aliasing matters (rounded-rect fill/stroke), plain GDI otherwise.
 * See ns_draw.h and docs/superpowers/specs/2026-09-07-design-system-
 * foundation-design.md section 3.
 */

#ifdef _WIN32

#include "ns_draw.h"
#include "dll_record.h"
#include "ns_scale.h"
#include "ns_tokens.h"
#include "ns_type.h"
#include <gdiplus.h>
#include <math.h>
#include <string.h>

/* ── Colour helpers ─────────────────────────────────────────────────── */

/* Theme tokens are packed 0x00RRGGBB; GDI wants 0x00BBGGRR. */
#define NS_CR(rgb) RGB(((rgb) >> 16) & 0xFF, ((rgb) >> 8) & 0xFF, (rgb) & 0xFF)

static ARGB argb_of(COLORREF c, BYTE a)
{
    return ((ARGB)a << 24)
         | ((ARGB)GetRValue(c) << 16)
         | ((ARGB)GetGValue(c) <<  8)
         | ((ARGB)GetBValue(c));
}

/* Blend fg toward bg by alpha (1.0 = fg, 0.0 = bg). */
COLORREF rgb_alpha(COLORREF fg, COLORREF bg, float alpha)
{
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    BYTE fr = GetRValue(fg), fgn = GetGValue(fg), fb = GetBValue(fg);
    BYTE br = GetRValue(bg), bgn = GetGValue(bg), bb = GetBValue(bg);
    BYTE r = (BYTE)((float)fr * alpha + (float)br * (1.0f - alpha));
    BYTE g = (BYTE)((float)fgn * alpha + (float)bgn * (1.0f - alpha));
    BYTE b = (BYTE)((float)fb * alpha + (float)bb * (1.0f - alpha));
    return RGB(r, g, b);
}

/* ── UTF-8 text draw (shared by ns_draw_chip / ns_draw_button /
 *    ns_draw_icon_label) ──────────────────────────────────────────── */

static void draw_utf8_text(HDC hdc, const RECT *rc, const char *text,
                            UINT flags)
{
    if (!text || !*text) return;

    int wlen = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (wlen <= 0) return;

    wchar_t stack_buf[128];
    wchar_t *wbuf = (wlen <= (int)(sizeof stack_buf / sizeof stack_buf[0]))
                    ? stack_buf
                    : (wchar_t *)LocalAlloc(LMEM_FIXED,
                                            (SIZE_T)wlen * sizeof(wchar_t));
    if (!wbuf) return;

    MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf, wlen);
    RECT tr = *rc;
    DrawTextW(hdc, wbuf, -1, &tr, flags);
    if (wbuf != stack_buf) LocalFree(wbuf);
}

/* ── Rounded-rect path + fill/stroke (GDI+, anti-aliased) ──────────── */

static void build_round_rect_path(GpPath *path, float left, float top,
                                   float right, float bottom, float radius)
{
    float w = right - left;
    float h = bottom - top;
    float d = radius * 2.0f;
    if (d < 0.0f) d = 0.0f;
    if (d > w) d = w;
    if (d > h) d = h;

    GdipAddPathArc(path, left, top, d, d, 180.0f, 90.0f);
    GdipAddPathArc(path, right - d, top, d, d, 270.0f, 90.0f);
    GdipAddPathArc(path, right - d, bottom - d, d, d, 0.0f, 90.0f);
    GdipAddPathArc(path, left, bottom - d, d, d, 90.0f, 90.0f);
    GdipClosePathFigure(path);
}

void ns_draw_round_fill(HDC hdc, const RECT *rc, int radius_px,
                         COLORREF fill, BYTE alpha)
{
    if (!hdc || !rc) return;
    if (radius_px < 0) radius_px = 0;

    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) != 0) return;
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);

    GpPath *path = NULL;
    GdipCreatePath(FillModeAlternate, &path);
    build_round_rect_path(path, (float)rc->left, (float)rc->top,
                          (float)rc->right, (float)rc->bottom,
                          (float)radius_px);

    GpSolidFill *brush = NULL;
    GdipCreateSolidFill(argb_of(fill, alpha), &brush);
    GdipFillPath(g, (GpBrush *)brush, path);

    GdipDeleteBrush((GpBrush *)brush);
    GdipDeletePath(path);
    GdipDeleteGraphics(g);
}

void ns_draw_round_stroke(HDC hdc, const RECT *rc, int radius_px,
                           COLORREF stroke, int width_px)
{
    if (!hdc || !rc) return;
    if (radius_px < 0) radius_px = 0;
    if (width_px < 1) width_px = 1;

    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) != 0) return;
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);

    GpPath *path = NULL;
    GdipCreatePath(FillModeAlternate, &path);
    build_round_rect_path(path, (float)rc->left, (float)rc->top,
                          (float)rc->right, (float)rc->bottom,
                          (float)radius_px);

    GpPen *pen = NULL;
    GdipCreatePen1(argb_of(stroke, 255), (REAL)width_px, UnitPixel, &pen);
    GdipDrawPath(g, pen, path);

    GdipDeletePen(pen);
    GdipDeletePath(path);
    GdipDeleteGraphics(g);
}

/* ── Card ───────────────────────────────────────────────────────────── */

void ns_draw_card(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                   int dpi)
{
    if (!hdc || !rc || !tokens) return;

    int radius = ns_scale(R_CARD, dpi);
    ns_draw_round_fill(hdc, rc, radius, NS_CR(tokens->raised.base), 255);
    ns_draw_round_stroke(hdc, rc, radius, NS_CR(tokens->border),
                         STROKE_HAIRLINE);
}

void ns_draw_polyline(HDC hdc, const float *xy, int n, COLORREF colour,
                       int width_px)
{
    if (!hdc || !xy || n < 2) return;
    if (width_px < 1) width_px = 1;

    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) != 0) return;
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);

    GpPen *pen = NULL;
    GdipCreatePen1(argb_of(colour, 255), (REAL)width_px, UnitPixel, &pen);
    GdipSetPenLineCap197819(pen, LineCapRound, LineCapRound, DashCapRound);
    GdipSetPenLineJoin(pen, LineJoinRound);
    for (int i = 0; i + 1 < n; i++)
        GdipDrawLine(g, pen, xy[2 * i], xy[2 * i + 1],
                     xy[2 * i + 2], xy[2 * i + 3]);

    GdipDeletePen(pen);
    GdipDeleteGraphics(g);
}

/* ── Key ────────────────────────────────────────────────────────────── */

static RECT rect_of_ns(NsRect r)
{
    RECT rc = { r.x, r.y, r.x + r.w, r.y + r.h };
    return rc;
}

/* One key part: a rounded rect, solid or a vertical gradient (top -> bottom),
 * or a stroke of `stroke_w` px laid inside the rect's edge, on `g`, which is
 * set up pixel-exact (PixelOffsetModeHalf) and clipped to the key's rect, so
 * nothing -- not even the anti-aliased fringe -- lands outside it. */
static void key_part(GpGraphics *g, const RECT *rc, int radius_px,
                     COLORREF top, COLORREF bottom, int stroke_w)
{
    float in = stroke_w > 0 ? (float)stroke_w / 2.0f : 0.0f;
    float r = (float)radius_px - in;
    GpPath *path = NULL;
    GdipCreatePath(FillModeAlternate, &path);
    build_round_rect_path(path, (float)rc->left + in, (float)rc->top + in,
                          (float)rc->right - in, (float)rc->bottom - in,
                          r > 0.0f ? r : 0.0f);

    if (stroke_w > 0) {
        GpPen *pen = NULL;
        GdipCreatePen1(argb_of(top, 255), (REAL)stroke_w, UnitPixel, &pen);
        GdipDrawPath(g, pen, path);
        GdipDeletePen(pen);
    } else if (top == bottom || rc->bottom - rc->top < 2) {
        GpSolidFill *sb = NULL;
        GdipCreateSolidFill(argb_of(top, 255), &sb);
        GdipFillPath(g, (GpBrush *)sb, path);
        GdipDeleteBrush((GpBrush *)sb);
    } else {
        GpRect gr = { rc->left, rc->top, rc->right - rc->left,
                      rc->bottom - rc->top };
        GpLineGradient *lb = NULL;
        if (GdipCreateLineBrushFromRectI(&gr, argb_of(top, 255),
                                         argb_of(bottom, 255),
                                         LinearGradientModeVertical,
                                         WrapModeTileFlipXY, &lb) == 0) {
            GdipFillPath(g, (GpBrush *)lb, path);
            GdipDeleteBrush((GpBrush *)lb);
        }
    }
    GdipDeletePath(path);
}

/* The key proper, painted at the origin of `hdc` (a memory DC the size of
 * the key's rect, which already holds the background). */
static void key_paint(HDC hdc, int w, int h, const ThemeTokens *tokens,
                      NsKeyColours *c, const NsKeyGeom *geo, NsKeyState state,
                      int focused, const char *label, HFONT font, int radius)
{
    RECT whole = { 0, 0, w, h };
    RECT face = rect_of_ns(geo->face);

    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) == 0) {
        GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
        GdipSetPixelOffsetMode(g, PixelOffsetModeHalf);
        GdipSetClipRectI(g, 0, 0, w, h, CombineModeReplace);

        /* Shadow, then lip: each the face's own rounded rect, offset down
         * (the lip by its height, the shadow by lip + shadow), so they share
         * the face's corner radius -- the ends of a pill show a clean
         * crescent -- and sit under the face, never above its top corners. */
        if (geo->shadow.h > 0) {
            RECT sh = face;
            OffsetRect(&sh, 0, geo->lip.h + geo->shadow.h);
            key_part(g, &sh, radius, NS_CR(c->shadow), NS_CR(c->shadow), 0);
        }
        if (geo->lip.h > 0) {
            RECT lp = face;
            OffsetRect(&lp, 0, geo->lip.h);
            key_part(g, &lp, radius, NS_CR(c->lip), NS_CR(c->lip), 0);
        }

        key_part(g, &face, radius, NS_CR(c->face_top), NS_CR(c->face_bottom), 0);

        if (state == NS_KEY_DISABLED && c->has_border)
            key_part(g, &face, radius, NS_CR(c->border), NS_CR(c->border),
                     STROKE_HAIRLINE);

        GdipDeleteGraphics(g);   /* flushes to hdc before the GDI calls below */
    }

    /* The highlight is the lit top edge: only a key at rest or hovered has it. */
    if (state == NS_KEY_REST || state == NS_KEY_HOVER) {
        if (face.right - face.left > 2 * radius) {
            RECT hl = { face.left + radius, face.top,
                        face.right - radius, face.top + STROKE_HAIRLINE };
            HBRUSH hb = CreateSolidBrush(NS_CR(c->highlight));
            FillRect(hdc, &hl, hb);
            DeleteObject(hb);
        }
    }

    if (label && *label) {
        HFONT old_font = font ? (HFONT)SelectObject(hdc, font) : NULL;
        int old_bk = SetBkMode(hdc, TRANSPARENT);
        COLORREF old_tc = SetTextColor(hdc, NS_CR(c->label));

        draw_utf8_text(hdc, &face, label,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SetBkMode(hdc, old_bk);
        SetTextColor(hdc, old_tc);
        if (old_font) SelectObject(hdc, old_font);
    }

    if (focused && GdipCreateFromHDC(hdc, &g) == 0) {
        /* a STROKE_RULE ring on the face edge, inside the rect */
        GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
        GdipSetPixelOffsetMode(g, PixelOffsetModeHalf);
        GdipSetClipRectI(g, whole.left, whole.top, w, h, CombineModeReplace);
        COLORREF ring = NS_CR(ns_key_focus_colour(tokens, c));
        key_part(g, &face, radius, ring, ring, STROKE_RULE);
        GdipDeleteGraphics(g);
    }
}

HDC ns_buf_begin(NsPaintBuf *b, HDC target, const RECT *rc)
{
    memset(b, 0, sizeof(*b));
    if (rc->right <= rc->left || rc->bottom <= rc->top) return target;
    HDC dc = CreateCompatibleDC(target);
    /* From 0,0, so that the buffer needs no origin of its own. */
    HBITMAP bmp = dc ? CreateCompatibleBitmap(target, rc->right, rc->bottom) : NULL;
    if (!bmp) {
        if (dc) DeleteDC(dc);
        return target;
    }
    b->target = target;
    b->dc = dc;
    b->bmp = bmp;
    b->rc = *rc;
    b->old = SelectObject(dc, bmp);
    SelectObject(dc, GetCurrentObject(target, OBJ_FONT));
    BitBlt(dc, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
           target, rc->left, rc->top, SRCCOPY);
    return dc;
}

void ns_buf_end(NsPaintBuf *b)
{
    if (!b->dc) return;
    BitBlt(b->target, b->rc.left, b->rc.top, b->rc.right - b->rc.left,
           b->rc.bottom - b->rc.top, b->dc, b->rc.left, b->rc.top, SRCCOPY);
    SelectObject(b->dc, b->old);
    DeleteObject(b->bmp);
    DeleteDC(b->dc);
    b->dc = NULL;
}

void ns_draw_key_r(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                   const ThemeSurface *surface, NsKeyKind kind,
                   unsigned int on_colour, NsKeyState state, int focused,
                   const char *label, HFONT font, int dpi, int radius_px)
{
    if (!hdc || !rc || !tokens || !surface) return;

    NsKeyColours c;
    if (state == NS_KEY_DISABLED)
        ns_key_disabled_colours(tokens, &c);
    else if (kind == NS_KEY_KIND_ICON)
        ns_key_icon_colours(surface, on_colour, tokens->is_dark, state, &c);
    else if (kind == NS_KEY_KIND_DIM)
        ns_key_dim_colours(surface, on_colour, tokens->is_dark, state, &c);
    else
        ns_key_colours(surface, on_colour, tokens->is_dark, state, &c);

    int w = rc->right - rc->left, h = rc->bottom - rc->top;
    if (w <= 0 || h <= 0) return;

    /* Geometry in the key's own coordinates (the rect's top-left is 0,0). */
    NsRect local = { 0, 0, w, h };
    NsKeyGeom geo;
    ns_key_geom(local, dpi, state, &geo);
    if (geo.face.h <= 0 || geo.face.w <= 0) return;

    int radius = radius_px > 0 ? radius_px : ns_scale(R_CTRL, dpi);
    if (radius > geo.face.h / 2) radius = geo.face.h / 2;

    /* Paint into a memory DC seeded with what is behind the key, then blit
     * the whole rect once: no flicker, and nothing lands outside the rect. */
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = mem ? CreateCompatibleBitmap(hdc, w, h) : NULL;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, hdc, rc->left, rc->top, SRCCOPY);

    key_paint(mem, w, h, tokens, &c, &geo, state, focused, label, font, radius);

    BitBlt(hdc, rc->left, rc->top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void ns_draw_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                 const ThemeSurface *surface, NsKeyKind kind,
                 unsigned int on_colour, NsKeyState state, int focused,
                 const char *label, HFONT font, int dpi)
{
    ns_draw_key_r(hdc, rc, tokens, surface, kind, on_colour, state, focused,
                  label, font, dpi, 0);
}

/* ── Icon key ───────────────────────────────────────────────────────── */

void ns_draw_icon_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                      const ThemeSurface *surface, NsKeyKind kind,
                      unsigned int on_colour, NsKeyState state, int focused,
                      NsIconId icon, int glyph_px, int dpi)
{
    if (!hdc || !rc || !tokens || !surface) return;

    ns_draw_key(hdc, rc, tokens, surface, kind, on_colour, state, focused,
                NULL, NULL, dpi);

    NsKeyColours c;
    if (state == NS_KEY_DISABLED)
        ns_key_disabled_colours(tokens, &c);
    else if (kind == NS_KEY_KIND_ICON)
        ns_key_icon_colours(surface, on_colour, tokens->is_dark, state, &c);
    else
        ns_key_colours(surface, on_colour, tokens->is_dark, state, &c);

    NsRect local = { 0, 0, rc->right - rc->left, rc->bottom - rc->top };
    NsKeyGeom geo;
    ns_key_geom(local, dpi, state, &geo);
    if (geo.face.w <= 0 || geo.face.h <= 0) return;

    int side = glyph_px > 0 ? glyph_px : ns_scale(SZ_ICON, dpi);
    if (side > geo.face.h) side = geo.face.h;
    if (side > geo.face.w) side = geo.face.w;
    RECT g;
    g.left   = rc->left + geo.face.x + (geo.face.w - side) / 2;
    g.top    = rc->top + geo.face.y + (geo.face.h - side) / 2;
    g.right  = g.left + side;
    g.bottom = g.top + side;
    ns_icon_draw(hdc, icon, &g, NS_CR(c.label), (UINT)dpi);
}

void ns_draw_image_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                       const ThemeSurface *surface, unsigned int on_colour,
                       NsKeyState state, int focused, HICON icon, int image_px,
                       int dpi)
{
    if (!hdc || !rc || !tokens || !surface) return;

    ns_draw_key(hdc, rc, tokens, surface, NS_KEY_KIND_TEXT, on_colour, state,
                focused, NULL, NULL, dpi);
    if (!icon || image_px <= 0) return;

    NsRect local = { 0, 0, rc->right - rc->left, rc->bottom - rc->top };
    NsKeyGeom geo;
    ns_key_geom(local, dpi, state, &geo);
    DrawIconEx(hdc, rc->left + geo.face.x + (geo.face.w - image_px) / 2,
               rc->top + geo.face.y + (geo.face.h - image_px) / 2,
               icon, image_px, image_px, 0, NULL, DI_NORMAL);
}

/* ── Button ─────────────────────────────────────────────────────────── */

void ns_draw_button(HDC hdc, const RECT *rc, const ThemeSurface *surface,
                     NsBtnState state, int focused, const char *label,
                     HFONT font, int dpi)
{
    if (!hdc || !rc || !surface) return;

    NsKeyState ks;
    switch (state) {
    case NS_BTN_HOVER:    ks = NS_KEY_HOVER;    break;
    case NS_BTN_PRESSED:  ks = NS_KEY_PRESSED;  break;
    case NS_BTN_DISABLED: ks = NS_KEY_DISABLED; break;
    case NS_BTN_REST:
    default:              ks = NS_KEY_REST;     break;
    }
    const ThemeTokens *tok = ns_tokens();
    ns_draw_key(hdc, rc, tok, surface, NS_KEY_KIND_TEXT, tok->bg_primary.base,
                ks, focused, label, font, dpi);
}

/* ── Icon + label ───────────────────────────────────────────────────── */

void ns_draw_icon_label(HDC hdc, const RECT *rc, NsIconId icon,
                         const char *label, COLORREF colour, HFONT font,
                         int dpi)
{
    if (!hdc || !rc) return;

    int icon_sz = ns_scale(SZ_ICON, dpi);
    int gap = ns_scale(SP_SM, dpi);

    RECT icon_rc;
    icon_rc.left = rc->left;
    icon_rc.top = rc->top + ((rc->bottom - rc->top) - icon_sz) / 2;
    icon_rc.right = icon_rc.left + icon_sz;
    icon_rc.bottom = icon_rc.top + icon_sz;
    ns_icon_draw(hdc, icon, &icon_rc, colour, (UINT)dpi);

    if (label && *label) {
        RECT label_rc = *rc;
        label_rc.left = icon_rc.right + gap;

        HFONT old_font = font ? (HFONT)SelectObject(hdc, font) : NULL;
        int old_bk = SetBkMode(hdc, TRANSPARENT);
        COLORREF old_tc = SetTextColor(hdc, colour);

        draw_utf8_text(hdc, &label_rc, label,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        SetBkMode(hdc, old_bk);
        SetTextColor(hdc, old_tc);
        if (old_font) SelectObject(hdc, old_font);
    }
}

/* ── Separator ──────────────────────────────────────────────────────── */

void ns_draw_separator(HDC hdc, int x1, int x2, int y, COLORREF colour)
{
    if (!hdc) return;

    RECT rc = { x1, y, x2, y + STROKE_HAIRLINE };
    HBRUSH br = CreateSolidBrush(colour);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

/* ── Focus ring ─────────────────────────────────────────────────────── */

void ns_draw_focus_ring(HDC hdc, const RECT *rc, COLORREF colour, int dpi)
{
    if (!hdc || !rc) return;

    RECT inset = { rc->left + 1, rc->top + 1, rc->right - 1, rc->bottom - 1 };
    ns_draw_round_stroke(hdc, &inset, ns_scale(R_CTRL, dpi), colour,
                         STROKE_RULE);
}

/* ── Chip ───────────────────────────────────────────────────────────── */

void ns_draw_chip(HDC hdc, const RECT *rc, COLORREF bg, COLORREF fg,
                   HFONT font, const char *text)
{
    if (!hdc || !rc) return;

    int radius = (rc->bottom - rc->top) / 2;
    ns_draw_round_fill(hdc, rc, radius, bg, 255);

    if (!text || !*text) return;

    HFONT oldfont = font ? (HFONT)SelectObject(hdc, font) : NULL;
    int old_bk = SetBkMode(hdc, TRANSPARENT);
    COLORREF old_tc = SetTextColor(hdc, fg);

    draw_utf8_text(hdc, rc, text,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SetBkMode(hdc, old_bk);
    SetTextColor(hdc, old_tc);
    if (oldfont) SelectObject(hdc, oldfont);
}

/* ── Command policy control ─────────────────────────────────────────── */

/* The intent surface for a ceiling position: the higher the ceiling, the
 * louder the whole control reads. */
static const ThemeSurface *policy_intent(const ThemeTokens *tokens, int allowed)
{
    switch (allowed) {
    case CMD_UNKNOWN:  return &tokens->info;
    case CMD_WRITE:    return &tokens->warning;
    case CMD_CRITICAL: return &tokens->danger;
    default:           return &tokens->success;
    }
}

void ns_draw_policy(HDC hdc, const NsPolicyLayout *l,
                    CmdPolicy policy, int compact, int hover_stop,
                    int press_stop, const ThemeTokens *tokens, HFONT font,
                    int dpi)
{
    if (!hdc || !l || !tokens) return;
    if (l->total_w <= 0 || l->cell[0].h <= 0) return;
    cmd_policy_clamp(&policy);
    int auto_on = cmd_policy_auto_on(policy);

    const ThemeSurface *intent = policy_intent(tokens, policy.allowed);
    int left = l->cell[0].x, top = l->cell[0].y;
    int right = left + l->total_w, bottom = top + l->cell[0].h;
    int clip_r = (l->clip_right < right) ? l->clip_right : right;
    if (clip_r <= left) return;               /* wholly under the button */

    /* The keys paint inside the clip, so a key the Auto-approve button covers
     * in part never paints under it. */
    int saved = SaveDC(hdc);
    IntersectClipRect(hdc, left, top, clip_r, bottom);

    for (int k = 0; k < NS_POLICY_STOPS; k++) {
        if (l->cell[k].w <= 0) continue;
        int pressed = (press_stop == k);
        int hot = (hover_stop == k) && !pressed;
        NsKeyCell c;
        ns_key_level_cell(tokens, intent, k <= policy.allowed, auto_on, hot, &c);
        NsKeyState st = c.latched ? NS_KEY_LATCHED
                      : pressed   ? NS_KEY_PRESSED
                      : hot       ? NS_KEY_HOVER : NS_KEY_REST;
        RECT rc = { l->cell[k].x, l->cell[k].y,
                    l->cell[k].x + l->cell[k].w,
                    l->cell[k].y + l->cell[k].h };
        ns_draw_key(hdc, &rc, tokens, &c.surface,
                    c.dim ? NS_KEY_KIND_DIM : NS_KEY_KIND_TEXT,
                    tokens->bg_secondary.base, st, 0,
                    compact ? cmd_policy_stop_short(k) : cmd_policy_stop_label(k),
                    font, dpi);
    }
    RestoreDC(hdc, saved);
}

void ns_draw_policy_glow(HDC hdc, const NsPolicyLayout *l, int level, double glow,
                         const RECT *limit, const ThemeTokens *tokens, int dpi)
{
    if (!hdc || !l || !tokens || level < 0 || level >= NS_POLICY_STOPS) return;
    const NsRect *cell = &l->cell[level];
    if (cell->w <= 0 || cell->h <= 0) return;
    if (glow <= 0.0) return;
    if (glow > 1.0) glow = 1.0;
    COLORREF c = NS_CR(policy_intent(tokens, level)->base);
    int halo = ns_scale(SP_XS, dpi);
    int radius = ns_scale(R_CTRL, dpi);
    RECT rc = { cell->x, cell->y, cell->x + cell->w, cell->y + cell->h };
    int saved = SaveDC(hdc);
    if (limit) IntersectClipRect(hdc, limit->left, limit->top,
                                 limit->right, limit->bottom);
    /* Leave every key alone: the ring is clipped to everything outside all
     * the cells (the pulsing one too), so no label loses contrast and the
     * halo does not reach over a neighbour SZ_KEY_GAP away. */
    for (int k = 0; k < NS_POLICY_STOPS; k++) {
        const NsRect *c2 = &l->cell[k];
        if (c2->w <= 0 || c2->h <= 0) continue;
        HRGN face = CreateRoundRectRgn(c2->x, c2->y, c2->x + c2->w + 1,
                                       c2->y + c2->h + 1, 2 * radius, 2 * radius);
        if (face) {
            ExtSelectClipRgn(hdc, face, RGN_DIFF);
            DeleteObject(face);
        }
    }
    RECT outer = rc, inner = rc;
    InflateRect(&outer, halo, halo);
    InflateRect(&inner, halo / 2, halo / 2);
    ns_draw_round_fill(hdc, &outer, radius + halo, c, (BYTE)(90.0 * glow));
    ns_draw_round_fill(hdc, &inner, radius + halo / 2, c, (BYTE)(110.0 * glow));
    if (saved) RestoreDC(hdc, saved);
}

void ns_draw_auto_button(HDC hdc, const NsRect *r, CmdPolicy policy,
                         int compact, int hover, int pressed,
                         const ThemeTokens *tokens, HFONT font, int dpi)
{
    if (!hdc || !r || !tokens || r->w <= 0 || r->h <= 0) return;
    cmd_policy_clamp(&policy);
    int on = cmd_policy_auto_on(policy);
    const ThemeSurface *intent = policy_intent(tokens, policy.allowed);

    NsKeyCell c;
    ns_key_auto_cell(tokens, intent, on, hover && !pressed, &c);
    NsKeyState st = c.latched ? NS_KEY_LATCHED
                  : pressed   ? NS_KEY_PRESSED
                  : hover     ? NS_KEY_HOVER : NS_KEY_REST;

    RECT rc = { r->x, r->y, r->x + r->w, r->y + r->h };
    NsRect local = { 0, 0, r->w, r->h };
    NsKeyGeom geo;
    ns_key_geom(local, dpi, st, &geo);
    if (geo.face.w <= 0 || geo.face.h <= 0) return;

    /* A pill: the radius is half the face. */
    ns_draw_key_r(hdc, &rc, tokens, &c.surface, NS_KEY_KIND_TEXT,
                  tokens->bg_secondary.base, st, 0, NULL, font, dpi,
                  ns_type_pill(geo.face.h));

    /* The LED, SP_SM from the face's left edge, then the label SP_XS after
     * it; both on the face (a pressed key's face sits a lip lower). */
    int led = ns_scale(SZ_LED, dpi);
    int pad_sm = ns_scale(SP_SM, dpi);
    int pad_xs = ns_scale(SP_XS, dpi);
    RECT dot;
    dot.left   = rc.left + geo.face.x + pad_sm;
    dot.top    = rc.top + geo.face.y + (geo.face.h - led) / 2;
    dot.right  = dot.left + led;
    dot.bottom = dot.top + led;
    ns_draw_round_fill(hdc, &dot, led / 2,
                       NS_CR(ns_key_led_colour(tokens, intent, on)), 255);

    RECT text = { dot.right + pad_xs, rc.top + geo.face.y,
                  rc.left + geo.face.x + geo.face.w - pad_sm,
                  rc.top + geo.face.y + geo.face.h };
    HFONT old_font = font ? (HFONT)SelectObject(hdc, font) : NULL;
    int old_bk = SetBkMode(hdc, TRANSPARENT);
    COLORREF old_tc = SetTextColor(hdc, NS_CR(c.surface.label));
    draw_utf8_text(hdc, &text, cmd_policy_auto_label(compact),
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SetTextColor(hdc, old_tc);
    SetBkMode(hdc, old_bk);
    if (old_font) SelectObject(hdc, old_font);
}

/* ── Context meter ──────────────────────────────────────────────────── */

void ns_draw_meter(HDC hdc, const NsRect *bar, double fraction,
                   const ThemeTokens *tokens)
{
    if (!hdc || !bar || !tokens) return;
    if (bar->w <= 0 || bar->h <= 0) return;

    if (fraction < 0.0) fraction = 0.0;
    if (fraction > 1.0) fraction = 1.0;

    RECT track = { bar->x, bar->y, bar->x + bar->w, bar->y + bar->h };
    int radius = ns_type_pill(bar->h);
    ns_draw_round_fill(hdc, &track, radius, NS_CR(tokens->raised.base), 255);

    int fill_w = (int)((double)bar->w * fraction + 0.5);
    if (fill_w > 0) {
        RECT fill = { bar->x, bar->y, bar->x + fill_w, bar->y + bar->h };
        ns_draw_round_fill(hdc, &fill, radius, NS_CR(tokens->accent.base), 255);
    }
}

/* ── Level meter ────────────────────────────────────────────────────── */

static double clamp01(double v)
{
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

void ns_draw_level_meter(HDC hdc, const RECT *bar, double level_frac,
                         double hold_frac, const double zone_frac[4],
                         const ThemeTokens *tokens)
{
    if (!hdc || !bar || !zone_frac || !tokens) return;
    int w = bar->right - bar->left;
    int h = bar->bottom - bar->top;
    if (w <= 0 || h <= 0) return;

    level_frac = clamp01(level_frac);
    hold_frac = clamp01(hold_frac);

    COLORREF track_cr = NS_CR(tokens->raised.base);
    int radius = ns_type_pill(h);
    ns_draw_round_fill(hdc, bar, radius, track_cr, 255);

    /* Everything below is square GDI, clipped to the pill. */
    int saved = SaveDC(hdc);
    HRGN clip = CreateRoundRectRgn(bar->left, bar->top, bar->right + 1,
                                   bar->bottom + 1, 2 * radius, 2 * radius);
    SelectClipRgn(hdc, clip);

    int x1 = bar->left + (int)(w * clamp01(zone_frac[1]) + 0.5);
    int x2 = bar->left + (int)(w * clamp01(zone_frac[2]) + 0.5);
    int x3 = bar->left + (int)(w * clamp01(zone_frac[3]) + 0.5);
    const unsigned int band_rgb[4] = { tokens->warning.base, tokens->success.base,
                                       tokens->warning.base, tokens->danger.base };
    const int edge[5] = { bar->left, x1, x2, x3, bar->right };
    for (int i = 0; i < 4; i++) {
        if (edge[i + 1] <= edge[i]) continue;
        RECT br = { edge[i], bar->top, edge[i + 1], bar->bottom };
        HBRUSH b = CreateSolidBrush(rgb_alpha(NS_CR(band_rgb[i]), track_cr, 0.35f));
        FillRect(hdc, &br, b);
        DeleteObject(b);
    }

    int fill_w = (int)(w * level_frac + 0.5);
    if (fill_w > 0) {
        int zone = level_frac < clamp01(zone_frac[1]) ? 0
                 : level_frac < clamp01(zone_frac[2]) ? 1
                 : level_frac < clamp01(zone_frac[3]) ? 2 : 3;
        int inset = h / 4;
        RECT fr = { bar->left, bar->top + inset, bar->left + fill_w, bar->bottom - inset };
        HBRUSH b = CreateSolidBrush(NS_CR(band_rgb[zone]));
        FillRect(hdc, &fr, b);
        DeleteObject(b);
    }

    if (hold_frac > 0.0) {
        int tw = STROKE_RULE;   /* strokes are not DPI-scaled (ns_type.h) */
        int tx = bar->left + (int)(w * hold_frac + 0.5) - tw / 2;
        if (tx < bar->left) tx = bar->left;
        if (tx + tw > bar->right) tx = bar->right - tw;
        RECT tr = { tx, bar->top, tx + tw, bar->bottom };
        HBRUSH b = CreateSolidBrush(NS_CR(tokens->text_main));
        FillRect(hdc, &tr, b);
        DeleteObject(b);
    }

    RestoreDC(hdc, saved);
    DeleteObject(clip);
}

/* ── Status pulse ───────────────────────────────────────────────────── */

void ns_draw_pulse(HDC hdc, const RECT *rc, COLORREF colour, float phase)
{
    if (!hdc || !rc) return;

    float mod = (sinf(phase) + 1.0f) * 0.5f;   /* [0, 1] */
    int pad = 3 + (int)(mod * 4.0f);           /* 3..7 px outer offset */

    RECT r = { rc->left - pad, rc->top - pad,
               rc->right + pad, rc->bottom + pad };
    int w = r.right - r.left;
    int h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;

    /* 2 px ring — draw two circles, outer colour and inner cut-out.
     * Use a pen for the ring so we don't need alpha blending. */
    HPEN pen = CreatePen(PS_SOLID, 1, colour);
    HPEN oldpen = (HPEN)SelectObject(hdc, pen);
    HBRUSH oldbr = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));

    Ellipse(hdc, r.left, r.top, r.right, r.bottom);

    SelectObject(hdc, oldpen);
    SelectObject(hdc, oldbr);
    DeleteObject(pen);
}

/* SetWindowTheme, resolved once from uxtheme.dll at run time (no -luxtheme
 * import; the DLL is loaded from the system directory only). GetProcAddress
 * returns a FARPROC, and casting that straight to another function type
 * trips -Wcast-function-type, so the address goes through a union (the same
 * pattern as src/crypto/crypto_dpapi.c). */
typedef HRESULT (WINAPI *PFN_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);

typedef union {
    FARPROC            raw;
    PFN_SetWindowTheme fn;
} NsThemeProcAddr;

static PFN_SetWindowTheme ns_set_window_theme(void)
{
    static PFN_SetWindowTheme set_theme = NULL;
    static int resolved = 0;

    if (!resolved) {
        resolved = 1;
        dll_record_note("uxtheme.dll");
        HMODULE mod = LoadLibraryExW(L"uxtheme.dll", NULL,
                                     LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (mod) {
            NsThemeProcAddr a;
            a.raw = GetProcAddress(mod, "SetWindowTheme");
            set_theme = a.fn;
            if (!set_theme) FreeLibrary(mod);
        }
    }
    return set_theme;
}

void ns_control_classic(HWND h)
{
    PFN_SetWindowTheme set_theme = h ? ns_set_window_theme() : NULL;
    if (set_theme) (void)set_theme(h, L"", L"");
}

void ns_control_native_scrollbar_theme(HWND h, int is_dark)
{
    PFN_SetWindowTheme set_theme = h ? ns_set_window_theme() : NULL;
    if (set_theme) (void)set_theme(h, is_dark ? L"DarkMode_Explorer" : L"Explorer", NULL);
}

#endif /* _WIN32 */
