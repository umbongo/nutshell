#ifndef NUTSHELL_UI_THEME_H
#define NUTSHELL_UI_THEME_H

/* Onyx Synapse UI theme system — 4 curated colour schemes for all UI chrome.
 *
 * Colours are packed 0x00RRGGBB (same as theme.h and terminal emulator).
 * Pure C, no Win32 dependency — fully testable on Linux.
 */

#include "term_colors.h"

#define NUM_UI_THEMES 4

typedef struct {
    unsigned int user_bubble;        /* User bubble background */
    unsigned int user_text;          /* User bubble text */
    unsigned int ai_accent;          /* AI avatar and name color */
    unsigned int cmd_bg;             /* Command block background */
    unsigned int cmd_border;         /* Command block border */
    unsigned int cmd_text;           /* Command text (monospace) */
    unsigned int thinking_border;    /* Thinking region left border */
    unsigned int thinking_text;      /* Thinking content text */
    unsigned int status_text;        /* Status message text */
    unsigned int indicator_green;    /* Healthy activity dot */
    unsigned int indicator_yellow;   /* Slow activity dot */
    unsigned int indicator_red;      /* Stalled activity dot */
    unsigned int send_btn;           /* Send button background (pastel blue) */
    unsigned int stop_btn;           /* Stop button background (pastel red) */
    unsigned int thinking_compact;   /* Thinking label, compact mode (dark themes: pastel text on bg_primary; light: text_main on the pill) */
    unsigned int thinking_collapsed; /* Thinking label, collapsed mode (dark: pastel sand text; light: text_main) */
    unsigned int thinking_open;      /* Thinking label, open mode (dark: pastel periwinkle text; light: text_main) */
    unsigned int thinking_extended;  /* Thinking label, extended mode (dark: pastel teal or sage text; light: text_main) */
    /* Light themes only: a pastel pill painted behind the Thinking label, per
     * mode, with the label drawn in text_main.  0 = no pill (the dark themes,
     * whose label is pastel text).  Appended at the end of the struct. */
    unsigned int thinking_collapsed_pill;
    unsigned int thinking_compact_pill;
    unsigned int thinking_extended_pill;
    unsigned int thinking_open_pill;
} ThemeChatColors;

/* Explicit per-theme overrides for a handful of derived tokens.  0 means
 * "derive it" (see ui_theme_resolve()).  Kept deliberately small; more
 * fields can be added here as later tasks need to override other derived
 * values. */
typedef struct {
    unsigned int raised; /* override for bg_secondary shifted one step */
    unsigned int focus;  /* override for accent-as-focus-ring colour */
} ThemeOverrides;

typedef struct {
    const char  *name;          /* "Onyx Synapse", "Onyx Light", etc. */
    unsigned int bg_primary;    /* Main window / dialog background */
    unsigned int bg_secondary;  /* Panels, inactive tabs, input fields */
    unsigned int accent;        /* Buttons, active indicators, links */
    unsigned int text_main;     /* Primary text */
    unsigned int text_dim;      /* Secondary / muted text */
    unsigned int border;        /* Subtle borders and separators */
    unsigned int terminal_fg;   /* Terminal default foreground */
    unsigned int terminal_bg;   /* Terminal default background */
    double terminal_min_contrast; /* Floor for indexed terminal text on terminal_bg
                                   * (WCAG ratio; 0 = off: raw palette, SGR 2 ignored) */
    const uint32_t *terminal_ansi; /* designed 0-15, or NULL: the global PALETTE floored by terminal_min_contrast */
    unsigned int success;       /* Intent: success / allow */
    unsigned int warning;       /* Intent: warning / write commands */
    unsigned int danger;        /* Intent: danger / deny / critical */
    unsigned int info;          /* Intent: informational (was [EXEC] purple) */
    unsigned int link;          /* Intent: hyperlink-style text */
    unsigned int title_bar;     /* The windows' title bar; 0: Windows' own light or dark one */
    ThemeOverrides overrides;   /* 0 fields = derive (see ui_theme_resolve) */
    ThemeChatColors chat;       /* Chat panel colors */
} ThemeColors;

/* Get the built-in theme by index (0..NUM_UI_THEMES-1).
 * Out-of-range indices return theme 0.  Never returns NULL. */
const ThemeColors *ui_theme_get(int index);

/* Find a theme by name (case-sensitive).
 * Returns the index, or 0 if not found. */
int ui_theme_find(const char *name);

/* Get the display name for theme at index.
 * Out-of-range indices return theme 0's name. */
const char *ui_theme_name(int index);

/* ---- Resolved design tokens (Design-System Foundation, section 1) ------- */

/* Perceptual-lightness (CIE L*) delta of "one step" used by every derived
 * interaction state (hover, pressed, raised).  Pressed uses two steps.
 * A fixed relative-luminance delta would be a huge jump on a near-black
 * surface and invisible on a light one; 6 L* units read as the same change
 * on every theme. */
#define UI_THEME_STEP 6.0 /* L* units */

/* A colour plus its computed interaction states.  `base` is always the
 * source colour a ThemeSurface was derived from.  `label` is the text
 * colour to draw on `base`: whichever of white, bg_primary or text_main
 * has the highest contrast against it.  `hover` and `pressed` are one and
 * two UI_THEME_STEPs from `base`: with the theme polarity for bg_primary,
 * bg_secondary, raised and link, and away from `label` for accent, success,
 * warning, danger and info, so the label does not lose contrast on them.
 * That holds for the shipped themes; theme_shift_lightness() clamps channels
 * to [0x08, 0xF7], which can break it for a near-black or near-white fill
 * (test_ui_tokens_filled_label_contrast_on_states pins the shipped four). */
typedef struct {
    unsigned int base, hover, pressed, disabled, label;
} ThemeSurface;

/* Fully resolved, ready-to-paint token set.  UI code should read only this
 * struct and never compute a colour itself. */
typedef struct {
    ThemeSurface bg_primary, bg_secondary, raised, accent;
    ThemeSurface success, warning, danger, info, link;
    unsigned int text_main, text_dim, text_disabled, border, focus;
    /* Whichever of white/bg_primary/text_main reads best against text_dim
     * -- the same rule ThemeSurface.label uses for its base, needed because
     * text_dim itself is occasionally painted as a chip/badge background
     * (e.g. the "READ" safety tag) rather than only used as text (Task 10). */
    unsigned int text_dim_label;
    /* The two markdown role colours (headings/list markers/table header text,
     * and inline code), already walked until they read >= UI_TEXT_MIN_RATIO
     * on every surface md_render.c paints them on: ui_theme_md_role(). */
    unsigned int md_structure, md_code;
    unsigned int terminal_fg, terminal_bg;
    /* The terminal's colour tables for this theme (src/core/term_colors.h):
     * built from terminal_fg/terminal_bg/terminal_min_contrast (and
     * terminal_ansi, the source of indices 0-15 when set) by every
     * ui_theme_resolve(), for every theme. renderer.c paints every cell
     * through term_colors_resolve(&ns_tokens()->term, ...). */
    TermPalette term;
    ThemeChatColors chat;   /* copied through unchanged for the migration window */
    unsigned int title_bar; /* ThemeColors.title_bar */
    int is_dark;
} ThemeTokens;

/* The chat selection tint's alpha: the selection hue blended over the surface
 * it sits on (md_render.c, the chat list view). */
#define UI_SEL_ALPHA 0.30f

/* How far the selection hue moves from the focus colour toward the
 * background, in L* units (darker on a dark theme, lighter on a light one).
 * Same hue, so text on the tint keeps its contrast while the tint stays
 * visible against the surface. */
#define UI_SEL_SHIFT 20.0

/* text_dim tinted over a surface: the markdown table header fill and the dim
 * chips of the chat list view. */
#define UI_DIM_TINT_ALPHA 0.12f

/* text_dim over bg_secondary: an unticked box on a command card. */
#define UI_CHECK_REST_ALPHA 0.30f

/* What the markdown role colours must reach as text on every surface they
 * are painted on: the 4.5 WCAG floor plus a 0.2 margin. */
#define UI_TEXT_MIN_RATIO 4.7

/* The two markdown role hues: structure is the link hue (headings, list and
 * blockquote markers, table header text), code is the info hue (inline code
 * text, the fenced-code bar). */
typedef enum { UI_MD_STRUCTURE, UI_MD_CODE } UiMdRole;

/* The colour md_render.c paints `role` with.  It starts at the role hue
 * (c->link / c->info) and returns the first colour that reads at least
 * UI_TEXT_MIN_RATIO on every surface of that role, walking the hue 2 L* at a
 * time away from the background (lighter on a dark bg_primary, darker on a
 * light one), at most 50 steps, else c->text_main.  Surfaces:
 *   structure: bg_primary; the table header fill (text_dim at
 *     UI_DIM_TINT_ALPHA over bg_primary); the selection hue at UI_SEL_ALPHA
 *     over bg_primary.
 *   code: bg_primary (the [EXEC] command text); chat.cmd_bg (inline code);
 *     the selection hue at UI_SEL_ALPHA over chat.cmd_bg and over
 *     bg_primary (selected text on either).
 * The blends are rgb_alpha()'s truncating float blend (src/ui/ns_draw.c). */
unsigned int ui_theme_md_role(const ThemeColors *c, UiMdRole role);

/* Resolve `base` into a complete token set.  Call once, when the theme is
 * chosen or changed; `out` may then be read from freely by UI code. */
void ui_theme_resolve(const ThemeColors *base, ThemeTokens *out);

/* The hue the chat selection highlight blends, at 30%, over the surface it
 * sits on (spec docs/superpowers/specs/2026-10-18-ai-panel-text-selection-
 * design.md section 6, amended 2026-11-05).  Anywhere but the user bubble it
 * is the focus token moved UI_SEL_SHIFT L* toward the background: the same
 * hue, so selected text keeps its contrast, and still visible on the surface.
 * On the user bubble, which is filled with the accent the focus token is
 * drawn from, it is black or white, whichever contrasts more with
 * chat.user_text (black on a tie): the tint pushes the bubble away from its
 * own text instead of toward it.  Packed 0x00RRGGBB like every token. */
unsigned int ui_theme_sel_hue(const ThemeTokens *t, int on_user_bubble);

#endif /* NUTSHELL_UI_THEME_H */
