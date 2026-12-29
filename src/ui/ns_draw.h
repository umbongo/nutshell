/* src/ui/ns_draw.h — the one drawing module for Nutshell UI chrome.
 *
 * The only chrome code that calls GDI+ directly (rounded-rect fill/stroke
 * need anti-aliasing that plain GDI's RoundRect() cannot give us); plain
 * GDI is used where no anti-aliasing is needed (chips, pulses, separators).
 * All colours come from ThemeTokens/ThemeSurface, all sizes from the
 * spacing grid in ns_type.h — see
 * docs/superpowers/specs/2026-09-07-design-system-foundation-design.md
 * section 3.
 *
 * Grown from ui_draw.{c,h} (Design-System Foundation, Task 4).
 */
#ifndef NUTSHELL_NS_DRAW_H
#define NUTSHELL_NS_DRAW_H

#ifdef _WIN32
#include <windows.h>
#include "ui_theme.h"
#include "icons.h"
#include "ns_key.h"

/* Blend `fg` toward `bg` by `alpha` (0.0 = bg, 1.0 = fg).
 * Clamps to [0, 1].  Used to tint chip backgrounds against the
 * containing surface, and to wash out disabled button labels. */
COLORREF rgb_alpha(COLORREF fg, COLORREF bg, float alpha);

/* Draw a rounded-rect chip with centred text.
 *  rc   — outer bounds.
 *  bg   — fill colour (use rgb_alpha against the surface bg).
 *  fg   — text colour.
 *  font — font to select for text (may be NULL to keep current).
 *  text — UTF-8 label.
 */
void ns_draw_chip(HDC hdc, const RECT *rc, COLORREF bg, COLORREF fg,
                   HFONT font, const char *text);

/* Draw a pulsing outer ring around a status dot.
 *  rc     — bounding rect of the inner dot (ring is drawn around it).
 *  colour — ring colour; alpha modulated by `phase` via sin(phase).
 *  phase  — [0, 2*PI); advance by ~0.1 per frame from a timer.
 */
void ns_draw_pulse(HDC hdc, const RECT *rc, COLORREF colour, float phase);

/* Anti-aliased rounded-rect fill/stroke — the primitives every other
 * ns_draw_* helper (and every remaining ad-hoc RoundRect() call site in
 * src/ui) builds on. `radius_px` is a true corner radius, already scaled
 * by the caller via ns_scale(R_CTRL|R_CARD, dpi). */
void ns_draw_round_fill(HDC hdc, const RECT *rc, int radius_px,
                         COLORREF fill, BYTE alpha);
void ns_draw_round_stroke(HDC hdc, const RECT *rc, int radius_px,
                           COLORREF stroke, int width_px);

/* Anti-aliased open polyline through `n` points (x,y pairs of floats, client
 * pixels) with round caps and joins: the check mark of ns_check.c. */
void ns_draw_polyline(HDC hdc, const float *xy, int n, COLORREF colour,
                       int width_px);

/* A raised card: raised.base fill, border stroke at STROKE_HAIRLINE,
 * corner radius ns_scale(R_CARD, dpi). */
void ns_draw_card(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                   int dpi);

typedef enum {
    NS_BTN_REST,
    NS_BTN_HOVER,
    NS_BTN_PRESSED,
    NS_BTN_DISABLED
} NsBtnState;

/* A themed button: a tactile key (ns_draw_key) on `surface`, sitting on
 * tokens->bg_primary.  Rest/hover/pressed/disabled map to the key states.  The
 * key's lip and shadow are inside `rc`, so a caller grows its rect by
 * ns_key_depth(dpi) to keep the face's height.  `label` is UTF-8, may be NULL. */
void ns_draw_button(HDC hdc, const RECT *rc, const ThemeSurface *surface,
                     NsBtnState state, int focused, const char *label,
                     HFONT font, int dpi);

typedef enum {
    NS_KEY_KIND_TEXT = 0,   /* colours from ns_key_colours (4.5:1 label) */
    NS_KEY_KIND_ICON,       /* colours from ns_key_icon_colours (3:1 glyph) */
    NS_KEY_KIND_DIM         /* colours from ns_key_dim_colours (3:1 label dimmed on purpose) */
} NsKeyKind;

/* A tactile key (spec 2026-12-21-tactile-ui-design.md s1): a gradient face
 * clipped to its rounded rect, a 1 px highlight, the lip and the shadow, all
 * inside `rc` (geometry from ns_key_geom).  `on_colour` is the 0x00RRGGBB the
 * key sits on.  PRESSED and LATCHED sink the face one lip lower; DISABLED is
 * always ns_key_disabled_colours(tokens), border included.  `focused` draws a
 * STROKE_RULE ring in tokens->focus on the face's edge.  `label` (UTF-8, may
 * be NULL) is centred on the face; an icon key passes NULL and draws its glyph
 * on the face from ns_key_geom(). */
void ns_draw_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                 const ThemeSurface *surface, NsKeyKind kind,
                 unsigned int on_colour, NsKeyState state, int focused,
                 const char *label, HFONT font, int dpi);

/* ns_draw_key with the face's corner radius given in device px (0: R_CTRL
 * scaled), for a pill-shaped key. */
void ns_draw_key_r(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                   const ThemeSurface *surface, NsKeyKind kind,
                   unsigned int on_colour, NsKeyState state, int focused,
                   const char *label, HFONT font, int dpi, int radius_px);

/* An icon-only key: ns_draw_key with no label, then `icon` centred on the
 * face (not the rect: a pressed key's face sits one lip lower) in the key's
 * label colour -- the glyph colour of ns_key_icon_colours for NS_KEY_KIND_ICON,
 * ns_key_colours for TEXT, text_disabled when DISABLED.  `glyph_px` is the
 * glyph's side in device px (0: SZ_ICON scaled), clamped to the face. */
void ns_draw_icon_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                      const ThemeSurface *surface, NsKeyKind kind,
                      unsigned int on_colour, NsKeyState state, int focused,
                      NsIconId icon, int glyph_px, int dpi);

/* As ns_draw_icon_key, for a full-colour picture: `icon` is drawn centred on
 * the face at image_px square (device px; load it at that size) in its own
 * colours. NULL draws the bare key. */
void ns_draw_image_key(HDC hdc, const RECT *rc, const ThemeTokens *tokens,
                       const ThemeSurface *surface, unsigned int on_colour,
                       NsKeyState state, int focused, HICON icon, int image_px,
                       int dpi);

/* Off-screen painting, so that no half-painted state reaches the screen: draw
 * into the DC ns_buf_begin returns, all of `rc` (what it holds at first is
 * undefined), then ns_buf_end copies `rc` to `target` in one step. The buffer
 * has `target`'s coordinates and font. Short of memory, or for a rect that is
 * empty or starts left of or above 0,0, ns_buf_begin returns `target` itself
 * and ns_buf_end does nothing. */
typedef struct {
    HDC     target, dc;
    HBITMAP bmp;
    HGDIOBJ old;
    RECT    rc;
} NsPaintBuf;

HDC ns_buf_begin(NsPaintBuf *b, HDC target, const RECT *rc);
void ns_buf_end(NsPaintBuf *b);

/* An icon followed by a label: icon at SZ_ICON on the left, SP_SM gap,
 * label vertically centred in the rest of `rc`. `label` may be NULL to
 * draw the icon alone. */
void ns_draw_icon_label(HDC hdc, const RECT *rc, NsIconId icon,
                         const char *label, COLORREF colour, HFONT font,
                         int dpi);

/* A STROKE_HAIRLINE horizontal rule from x1 to x2 at y. */
void ns_draw_separator(HDC hdc, int x1, int x2, int y, COLORREF colour);

/* NsRect is core geometry (src/core/ns_layout.h); forward-declared here via
 * the header instead of re-typedef'd so callers that already include
 * ns_layout.h (or ai_panel_layout.h, which pulls it in) don't collide. */
#include "ns_layout.h"

/* The AI status line's level strip (docs/superpowers/specs/2026-12-21-tactile-
 * ui-design.md section 2): four separate keys straight on the row's
 * bg_secondary, shaded as every other key, laid out by ns_policy_layout() --
 * Read / Sensitive / Write / Critical, or R / S / W / C when `compact`.
 *
 * The intent surface follows `policy.allowed` (Read -> success, Sensitive ->
 * info, Write -> warning, Critical -> danger). A key at or below the level
 * is latched on: the 0.30 tint face with a text_main label, or with
 * Auto-approve on the intent's solid face and label (ns_key_level_cell). A
 * key above the level stands up as a `raised` key with a text_disabled label.
 * `hover_stop` / `press_stop` (-1 for none) are the hot and the held key: a
 * standing key brightens / sinks, a latched one brightens. Everything paints
 * inside IntersectClipRect(..., l->clip_right, ...), so a key the
 * Auto-approve key covers in part never paints under it. */
void ns_draw_policy(HDC hdc, const NsPolicyLayout *l,
                    CmdPolicy policy, int compact, int hover_stop,
                    int press_stop, const ThemeTokens *tokens, HFONT font,
                    int dpi);

/* A soft halo around the level strip's key `level` (cell `l->cell[level]`,
 * client rect, as laid out by ns_policy_layout) in that level's own intent
 * colour: a ring SP_XS wide outside the key, scaled by `glow` (0.0 none ..
 * 1.0 full). No key is ever painted over -- the halo is clipped to the
 * outside of EVERY cell of `l`, so a neighbour SZ_KEY_GAP away keeps its face
 * and label, and only the gap and the row around the pulsing key glow.
 * `limit` (client rect, may be NULL) bounds the ring: the caller passes the
 * status row, cut at the strip's clip. Paint it after ns_draw_policy. */
void ns_draw_policy_glow(HDC hdc, const NsPolicyLayout *l, int level, double glow,
                         const RECT *limit, const ThemeTokens *tokens, int dpi);

/* The Auto-approve key: a pill-shaped key `r` (the key's rect, depth inside)
 * with an LED dot SP_SM in from the face's left edge and the label SP_XS
 * after it ("Auto-approve", or "Auto" when `compact`). Off: it stands up
 * (a `raised` key, label text_dim, an unlit dot). On: it is latched down in
 * the level's intent face and label with the dot lit (ns_key_auto_cell,
 * ns_key_led_colour). `hover` brightens it, `pressed` sinks a standing key. */
void ns_draw_auto_button(HDC hdc, const NsRect *r, CmdPolicy policy,
                         int compact, int hover, int pressed,
                         const ThemeTokens *tokens, HFONT font, int dpi);

/* A context-usage meter: a `raised.base` pill-shaped track filling `bar`
 * and an `accent.base` pill-shaped fill over the left `fraction` of it
 * (clamped to [0, 1]). Pill radius via ns_type_pill(bar->h). */
void ns_draw_meter(HDC hdc, const NsRect *bar, double fraction,
                   const ThemeTokens *tokens);

/* The microphone level meter: a `raised.base` pill track filling `bar`, zone
 * bands over it tinted (rgb_alpha) from `warning` below the good zone,
 * `success` for good, `warning` for hot and `danger` for loud, then the
 * level as a solid fill (to `level_frac`, 0..1) in the intent of the zone it
 * sits in, inset a quarter of the bar's height top and bottom so the bands
 * stay visible, and a peak-hold tick STROKE_RULE wide in `text_main` at
 * `hold_frac` (not drawn at 0). zone_frac[0..3] are the 0..1 positions of the
 * silent/good-low/good-high/loud boundaries (voice_meter_frac of the dBFS
 * constants); [0] is not painted, the band below good starts at the left. */
void ns_draw_level_meter(HDC hdc, const RECT *bar, double level_frac,
                         double hold_frac, const double zone_frac[4],
                         const ThemeTokens *tokens);

/* A keyboard-focus ring: STROKE_RULE wide, radius ns_scale(R_CTRL, dpi),
 * inset 1 px inside `rc`. */
void ns_draw_focus_ring(HDC hdc, const RECT *rc, COLORREF colour, int dpi);

/* Opts a button-class control (checkbox, radio, group box) out of the visual
 * styles, so it renders classic and honours the text colour a parent sets in
 * WM_CTLCOLORSTATIC / WM_CTLCOLORBTN. Under Common-Controls 6 (the app
 * manifest) a themed checkbox ignores that colour and draws its label in the
 * system text colour, black on the dark themes. Calls SetWindowTheme(h, L"",
 * L"") through uxtheme.dll, loaded at run time from the system directory and
 * cached; if the DLL or the entry point is missing it does nothing. Call it
 * right after creating the control. */
void ns_control_classic(HWND h);

/* Themes the native scrollbar of a control that keeps WS_VSCROLL (the Settings
 * nav list): the dark scrollbar (SetWindowTheme "DarkMode_Explorer") on a dark
 * theme, the ordinary Explorer one on a light theme. Same run-time uxtheme
 * lookup as ns_control_classic; does nothing if it is missing. Call it after
 * the control exists and again if the theme's darkness changes. */
void ns_control_native_scrollbar_theme(HWND h, int is_dark);

#endif /* _WIN32 */
#endif /* NUTSHELL_NS_DRAW_H */
