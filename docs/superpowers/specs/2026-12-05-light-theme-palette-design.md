# Light-theme terminal palette: a designed 16-colour table for Onyx Light and Moss & Mist

**Date**: 2026-12-05
**Status**: Approved by the maintainer on 2026-12-05 ("proced with all 3").
**Branch**: `feat/light-palette` (cut from `main` at `2de38cd`, v1.3.11)
**Version**: one above main's and the branch's last build, at build time.
**Follows**: `2026-10-19-light-theme-ansi-contrast-design.md` (the 4.5:1 floor; its maintainer
decision 3 put this palette on the notes document's open list, item "Designed light-theme ANSI
palette").

## 1. Problem

On the two light themes the floor walks every dark-terminal palette entry to the same 4.5:1
shade, so normal and bright colours converge: 90 and 97 both paint `6C6C6C`, 32 and 92 differ by
a few units, and nothing tells `error:` in 91 from 31. The maintainer chose candidate **B, "GitHub
Light style"** (cool hues, deep normals, lighter brights at 3-4:1) from the three mockups, for
both light themes.

## 2. Code today (verified)

- Global `PALETTE[16]` and `color256_to_rgb()` in `src/term/parser.c`. Since the floor change the
  parser *does* store the 16-colour index (`fg_index = p - 30`, `p - 90 + 8`; the survey's "no
  ANSI index" is out of date).
- Theme data in `src/core/ui_theme.c` (`terminal_fg`, `terminal_bg`, `terminal_min_contrast`: 4.5
  on the light themes, 0 on the dark ones). `ui_theme_resolve()` calls `term_palette_build()`
  (`src/core/term_colors.c`), which fills `TermPalette.fg_on_default[256]`, floored by
  `theme_min_contrast_color()` (`src/core/theme.c`) when the floor is non-zero.
- `term_colors_resolve()` uses `fg_on_default` only for indexed text on the default background;
  explicit backgrounds take `color256_to_rgb()` raw on both sides; truecolour is never touched;
  dim blends 40 % toward the background after the floor, where the floor is non-zero.

## 3. Design

**The palette.** Both light themes share one table, `LIGHT_THEME_ANSI[16]` in `ui_theme.c`. It is
candidate B exactly as generated (`gen.py`), with one change: entry 8.

| idx | SGR | name | hex | Onyx Light (`F5F5F7`) | Moss & Mist (`F1F3F0`) | painted today |
|---|---|---|---|---|---|---|
| 0 | 30 | black | `24292F` | 13.46 | 13.13 | `000000` |
| 1 | 31 | red | `CF222E` | 4.92 | 4.80 | `CC3333` |
| 2 | 32 | green | `116329` | 6.79 | 6.62 | `307C30` |
| 3 | 33 | yellow | `7D4E00` | 6.51 | 6.35 | `846E1B` / `7E6919` |
| 4 | 34 | blue | `0969DA` | 4.77 | 4.65 | `4C6BB6` |
| 5 | 35 | magenta | `8250DF` | 4.63 | 4.52 | `9656AE` / `9052A7` |
| 6 | 36 | cyan | `177880` | 4.78 | 4.66 | `2E7B7B` / `2C7676` |
| 7 | 37 | white | `57606A` | 5.87 | 5.73 | `707070` / `6B6B6B` |
| 8 | 90 | bright black | **`6E7781`** | 4.18 | 4.07 | `6C6C6C` |
| 9 | 91 | bright red | `A40E26` | 7.23 | 7.05 | `C24040` |
| 10 | 92 | bright green | `1A7F37` | 4.66 | 4.55 | `2B7F2B` |
| 11 | 93 | bright yellow | `9A6700` | 4.47 | 4.36 | `727223` |
| 12 | 94 | bright blue | `218BFF` | 3.11 | 3.03 | `3A6CB7` |
| 13 | 95 | bright magenta | `9A68F2` | 3.42 | 3.34 | `AF37AF` |
| 14 | 96 | bright cyan | `3192AA` | 3.31 | 3.23 | `297B7B` / `277676` |
| 15 | 97 | bright white | `7F8892` | 3.30 | 3.22 | `6C6C6C` |

WCAG 2.x ratios against the theme's `terminal_bg`, computed with `theme_contrast()`'s formula.
Every entry clears 3:1 on both themes; every normal colour (0-7) clears 4.5:1 on both, the
lowest being magenta on Moss & Mist at 4.52. Normal and bright differ in every pair (lowest
pair ratio 1.35, magenta).

**Designer's calls**, each stated with its reason:

1. **Entry 8 is `6E7781`, not `57606A`.** Candidate B had 8 equal to 7. Bright black is the
   "quiet" grey (PSReadLine parameters, zsh autosuggestions, comments), so it belongs between 7
   and 15 in prominence on a light ground: `57606A` (7) > `6E7781` (8) > `7F8892` (15). It is
   GitHub Light's own grey at that step, so the family stays intact; 4.18 / 4.07:1 keeps it
   comfortably above 3:1; it differs from 7 by 1.41 and from 15 by 1.26.
2. **Light themes only.** `ThemeColors` gains `const uint32_t *terminal_ansi`: the shared table
   on Onyx Light and Moss & Mist, `NULL` (the global `PALETTE`) on Onyx Synapse and Sage & Sand,
   which keep painting byte for byte as today.
3. **The floor skips a designed 0-15, keeps 16-255.** `term_palette_build()` gains a
   `const uint32_t *ansi16` argument; when non-NULL, `fg_on_default[0..15]` are copied from it
   unfloored, because a 4.5 floor would darken the 3-4:1 brights back onto the normals and undo
   the design. The 4.5 floor (`terminal_min_contrast` unchanged) still applies to the 6x6x6 cube
   and the grey ramp, which have no designed light equivalents. Truecolour stays unfloored. Dim
   still blends 40 % toward the background, so a dim bright (PSReadLine's `97;2;3` prediction)
   is fainter than before, which is the intent of dim.
4. **Explicit-background cells stay raw, on both sides.** The brief proposed sending them
   through the same table; measured, that regresses the pairs applications pick for dark and
   light terminals alike, because the designed colours are tuned as text on a near-white ground,
   not as backgrounds:

   | pair | raw (today) | designed table on both sides |
   |---|---|---|
   | `97;41` white on red | 5.14 | 1.49 |
   | `30;42` (`ls` other-writable dir) | 8.27 | 1.98 |
   | `30;43` (`ls` setgid) | 9.37 | 2.07 |
   | `30;47` | 11.54 | 2.29 |
   | default fg `1D1D1F` on `42` | 6.63 | 2.28 |

   So the 2026-10-19 rule stands (`test_term_colors_explicit_bg_keeps_raw_pairs` keeps passing
   unchanged) and `term_colors_resolve()` needs no change: the new table reaches the screen only
   through `fg_on_default`, which already covers 16-colour SGR and `38;5;0-15` on the default
   background. The cost: a cell can show GitHub green as text and the old `4CB84C` as a
   background on the same screen, exactly as it does today.
5. **No setting.** The palette is part of the theme, like `terminal_fg`; no config field, so no
   upgrade notice and nothing for the selftest or harness configs.

## 4. Tests (written first)

Pins that change, all in light-theme expectations:

- `tests/test_term_colors.c`: the tests that call `term_palette_build()` directly gain a `NULL`
  argument and keep today's floored values (`test_term_palette_build_floors_or_copies`,
  `test_term_colors_default_bg_uses_floored_table`), which keeps the floor itself covered. The
  tests that go through `ui_theme_resolve()` change: `test_term_colors_every_theme_has_its_table`
  (the floor loop starts at 16; the named entries 3 and 11 on the light themes become `7D4E00`
  and `9A6700`) and `test_term_colors_theme_switch_recolours_stored_cell` (93 on Onyx Light
  becomes `9A6700`).
- `tests/test_term_conpty.c`: the `on_onyx_light` / `on_moss_mist` expectations, PSReadLine's
  prediction included (its "fainter than typed" and L* assertions should still hold; checked, not
  assumed).
- Unchanged: `tests/test_color.c` (the global `PALETTE`), `test_ui_theme_terminal_min_contrast_by_name`
  (floors stay 4.5 and 0), the dark themes' raw-copy assertions, the explicit-pair test.

New, over every theme with a non-NULL `terminal_ansi`:

- `fg_on_default[i] == terminal_ansi[i]` for 0-15 (unfloored), and the floor still holds for
  16-255;
- every designed colour at least 3:1 against `terminal_bg`; 0-7 at least 4.5:1 (no exceptions
  in this palette);
- entry 8 != entry 7, and each normal != its bright (`ansi[i] != ansi[i + 8]`, i = 0-7);
- the dark themes have `terminal_ansi == NULL` and their table is still `color256_to_rgb()`
  byte for byte.

## 5. Windows test log

Only the look on a real screen: on Onyx Light and on Moss & Mist, print SGR 30-37 and 90-97 on
the default background (a PowerShell one-liner) and type a PSReadLine command line; note whether
every colour reads comfortably, normal and bright are visibly different, and 90 sits between 37
and 97. Everything else is proven by `make test`.

## 6. Out of scope

Answering OSC 11 so programs can detect a light background; a designed light 256-colour cube;
readability of explicit-background pairs (raw as today); the default foreground on an explicit
background (raw, per the 2026-10-19 decision 2).
