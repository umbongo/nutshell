# Light-Theme Terminal Palette Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Onyx Light and Moss & Mist paint the 16 ANSI colours from one designed table (GitHub Light style, entry 8 `6E7781`) instead of the 4.5:1-floored dark palette, so normal and bright colours differ again.

**Architecture:** `ThemeColors` gains `const uint32_t *terminal_ansi` (the shared `LIGHT_THEME_ANSI[16]` on the two light themes, `NULL` on the dark ones). `term_palette_build()` gains a `const uint32_t *ansi16` argument and, when it is non-NULL, copies it unfloored into `fg_on_default[0..15]`; 16-255 keep today's floor. `term_colors_resolve()` does not change: explicit-background cells stay raw on both sides.

**Tech Stack:** C11, the repo's `test_framework.h` native tests, the PowerShell integration harness (Windows only).

**Spec:** `docs/superpowers/specs/2026-12-05-light-theme-palette-design.md` (approved 2026-12-05; the table in its section 3 is the source of every hex value below). The survey `.superpowers/sdd/surveys/light-palette-survey.md` is stale on one point: the parser does store the 16-colour index.

**Decomposition:** two tasks, in order. Task 1 is the whole native change and its tests. Task 2 updates the two integration cases that pin the old light-theme pixels; the spec does not name them, but they would fail on the first Windows run (see Task 2).

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only; run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once, after the final review.
- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`.
- Keep each file's line endings. CRLF: `src/core/ui_theme.c`, `src/core/ui_theme.h`. LF: `src/core/term_colors.c`, `src/core/term_colors.h`, `tests/test_term_colors.c`, `tests/test_term_conpty.c`, `tests/runner.c`, `tests/integration/cases/30-ui-demo.ps1`, `tests/integration/README.md`. Before every commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone.
- Every new native test is declared and called in `tests/runner.c`, beside the other `test_term_colors_*` entries (declarations near line 1417, calls near line 6674).
- `automaton` has 4 cores and 7 GB: never a plain `make -j`; use `make -j3` or none.
- No setting, no config field, no notice: nothing for the selftest or harness configs (spec section 3, call 5). The dark themes paint byte for byte as today.
- The table, verbatim (index 0-15): `24292F CF222E 116329 7D4E00 0969DA 8250DF 177880 57606A 6E7781 A40E26 1A7F37 9A6700 218BFF 9A68F2 3192AA 7F8892`.
- **The task check**, run at Task 1's Step 4: `make test 2>&1 | tail -1` (0 failed; record the baseline count on the branch before Task 1), `make test SAN=1 2>&1 | tail -1` (0 failed, no leak), `make lint-gate` (exit 0), then `make -j3 release 2>&1 | grep -E "error|warning"` (no output) followed at once by `git restore build/win/nutshell.exe`. Step 2 runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **The 256-colour form of a basic colour** (`38;5;8` for zsh-autosuggestions `fg=8`, PSReadLine's error record `38;5;9`) must paint exactly what the SGR form paints (`90`, `91`), the designed colour. Test in Task 1 (`test_term_colors_light_sgr_forms_agree`) and the updated ConPTY expectation for `38;5;9`.
2. **Explicit-background pairs through the shipped theme**, not a hand-built palette: `ls`'s `30;42` and an app's `97;41` stay raw on both sides on the light themes (spec call 4). The existing explicit-pair test builds its tables directly and would not see a change in `ui_theme_resolve()`. Test in Task 1 (`test_term_colors_light_explicit_bg_stays_raw`).
3. **Reverse video, the cursor and selection over designed text** swap the designed foreground with the theme background, not with the old palette entry. Test in Task 1 (`test_term_colors_light_swaps_use_designed`).
4. **A designed bright under dim** (PSReadLine 2.2's `97;2;3` prediction) must stay lighter than the typed token by at least 10 L* and differ from it. Test in Task 1 (the updated `test_term_conpty_pwsh7_prediction_synthetic`).
5. **The floor applied to 0-15 after all**, for instance by flooring the copied values or by a later pass: entry 8 (4.18:1 on Onyx Light) would walk to 4.5 and land on entry 7's shade, the convergence this change removes. Test in Task 1 (`test_term_colors_designed_palette_by_theme` pins `fg_on_default[8] == 0x6E7781`).

---

### Task 1: The designed table, the build argument and the native tests

**Files:**
- Modify: `src/core/term_colors.h` (`term_palette_build()` declaration and its comment, the header comment's floor sentence)
- Modify: `src/core/term_colors.c` (`term_palette_build()`)
- Modify: `src/core/ui_theme.h` (`ThemeColors`, after `terminal_min_contrast`; the `ThemeTokens.term` comment)
- Modify: `src/core/ui_theme.c` (`LIGHT_THEME_ANSI`, the four `k_themes` entries, `ui_theme_resolve()` near line 362)
- Test: `tests/test_term_colors.c`, `tests/test_term_conpty.c`, `tests/runner.c`

**Interfaces:**
- Produces: `void term_palette_build(TermPalette *p, uint32_t default_fg, uint32_t default_bg, double min_contrast, const uint32_t *ansi16);` and `ThemeColors.terminal_ansi` (`const uint32_t *`, 16 entries or `NULL`).

- [ ] **Step 1: Write the failing tests**

In `tests/test_term_colors.c`, every direct `term_palette_build(...)` call gains a trailing `NULL` and keeps its expected values. Add a file-scope `static const uint32_t WANT_LIGHT[16]` holding the table from Global Constraints. Then:

```c
/* term_palette_build() with a designed 0-15: copied unfloored; 16-255 as before. */
int test_term_palette_build_copies_designed_16(void)
/* build(&p, OL_FG, OL_BG, 4.5, WANT_LIGHT):
 *   p.fg_on_default[i] == WANT_LIGHT[i] for i 0-15;
 *   p.fg_on_default[i] == theme_min_contrast_color(color256_to_rgb(i), OL_BG, 4.5) for 16-255;
 *   p.min_contrast == 4.5.
 * build(&p, OS_FG, OS_BG, 0.0, WANT_LIGHT): 0-15 == WANT_LIGHT, 16-255 == color256_to_rgb(i). */

/* The shipped themes (spec section 4, "New"). */
int test_term_colors_designed_palette_by_theme(void)
/* Onyx Light and Moss & Mist: terminal_ansi != NULL, both the same pointer, and
 *   terminal_ansi[i] == WANT_LIGHT[i] for 0-15.
 * Onyx Synapse and Sage & Sand: terminal_ansi == NULL, and after ui_theme_resolve()
 *   fg_on_default[i] == color256_to_rgb(i) for all 256.
 * For every theme with terminal_ansi, after ui_theme_resolve():
 *   fg_on_default[i] == terminal_ansi[i] (0-15);
 *   theme_contrast(fg_on_default[i], terminal_bg) >= 4.5 for 16-255;
 *   theme_contrast(terminal_ansi[i], terminal_bg) >= 3.0 for 0-15, >= 4.5 for 0-7;
 *   terminal_ansi[i] != terminal_ansi[i + 8] for 0-7;
 *   fg_on_default[8] == 0x6E7781 (Review Focus 5). */

int test_term_colors_light_sgr_forms_agree(void)
/* On each light theme's resolved tokens, painted fg (paint() helper, flags 0):
 *   "\x1b[90mX" and "\x1b[38;5;8mX" both 0x6E7781; "\x1b[91mX" and "\x1b[38;5;9mX" both 0xA40E26;
 *   "\x1b[38;5;250mX" == fg_on_default[250] and >= 4.5:1 against terminal_bg. */

int test_term_colors_light_explicit_bg_stays_raw(void)
/* On Onyx Light and Moss & Mist resolved tokens:
 *   "\x1b[97;41mX" -> fg 0xFFFFFF, bg 0xCC3333;
 *   "\x1b[30;42mX" -> fg 0x000000, bg 0x4CB84C;
 *   "\x1b[42mX"    -> fg terminal_fg, bg 0x4CB84C. */

int test_term_colors_light_swaps_use_designed(void)
/* On Onyx Light resolved tokens:
 *   "\x1b[7;31mX", flags 0               -> fg 0xF5F5F7, bg 0xCF222E;
 *   "\x1b[31mX", TERM_DRAW_CURSOR        -> fg 0xF5F5F7, bg 0xCF222E;
 *   "\x1b[31mX", TERM_DRAW_SELECTED      -> fg 0xF5F5F7, bg 0xCF222E;
 *   "\x1b[7;31mX", TERM_DRAW_SELECTED    -> fg 0xCF222E, bg 0xF5F5F7. */
```

Change `test_term_colors_every_theme_has_its_table`: on a theme with `terminal_ansi`, the floor loop runs over 16-255 only; the named values become Onyx Light 11 `0x9A6700`, Onyx Light 3 `0x7D4E00`, Moss & Mist 3 `0x7D4E00`, Moss & Mist 11 `0x9A6700` (the dark rows unchanged). In `test_term_colors_theme_switch_recolours_stored_cell` the Onyx Light value becomes `0x9A6700`. Update both comments.

In `tests/test_term_conpty.c`:
- `check_indexed()`: the ratio check uses 3.0 instead of `terminal_min_contrast` when `base->terminal_ansi != NULL && index < 16`; its comment says designed on the light themes, raw on the dark.
- `test_term_conpty_ps51_tab_completion_token_is_floored`: index 11 expects `0x9A6700u, 0x9A6700u`.
- `test_term_conpty_ps51_commands_are_floored`: 11 `0x9A6700u, 0x9A6700u`; 7 `0x57606Au, 0x57606Au`; 8 `0x6E7781u, 0x6E7781u`; `COLOR_256` 9 `0xA40E26u, 0xA40E26u`.
- `test_term_conpty_pwsh7_prediction_synthetic`: `97;2;3` expects `0xAEB4BAu` (Onyx Light), `0xADB3B8u` (Moss & Mist); `38;5;238` stays `0x444444u`. The `pf != tf` and `L* > tf + 10` assertions stay unchanged (computed: 73.0 and 72.6 against 47.7).
- Keep the test names; update the comments that say "floored to 727223" and the like.

Declare and call the five new tests in `tests/runner.c`.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | grep -E "FAIL|error|Tests Run"`
Expected: a build error (`term_palette_build` called with too many arguments; no member `terminal_ansi`).

- [ ] **Step 3: Implement**

- `ui_theme.h`: `const uint32_t *terminal_ansi; /* designed 0-15, or NULL: the global PALETTE floored by terminal_min_contrast */` after `terminal_min_contrast`.
- `ui_theme.c`: `static const uint32_t LIGHT_THEME_ANSI[16]` above `k_themes`, with a comment naming the spec, then `.terminal_ansi = LIGHT_THEME_ANSI` on Onyx Light and Moss & Mist (the dark entries leave it out, so `NULL`); `ui_theme_resolve()` passes `base->terminal_ansi` as the fifth argument.
- `term_colors.c`: for `i < 16` with `ansi16` non-NULL store `ansi16[i]` unfloored; otherwise today's code. `term_colors.h`: the declaration and the comment say a non-NULL `ansi16` replaces 0-15, copied unfloored, and that 16-255 are floored as before.

- [ ] **Step 4: Run the task check** (Global Constraints). Expected: 0 failed in both suites, the baseline count plus 5, lint exit 0, no warning, exe restored.

- [ ] **Step 5: Commit**

```bash
git add src/core/term_colors.h src/core/term_colors.c src/core/ui_theme.h src/core/ui_theme.c \
        tests/test_term_colors.c tests/test_term_conpty.c tests/runner.c
git commit -m "feat(term): designed 16-colour palette for the light themes"
```

### Task 2: The integration cases that pin the old light-theme pixels

`tests/integration/cases/30-ui-demo.ps1` samples `--ui-demo=ansi`. On Onyx Light it asserts every swatch at >= 4.4:1, line 11 at `727223`, and, in `Get-AnsiDemoSamples`, lines 0 and 1 at `000000`/`CC3333` within 12 per channel; `helpers_theme_switch_repaints` expects `727223`/`6C6C6C` after switching to Onyx Light. All fail with the new table (line 0 is `24292F`, line 1 `CF222E`, line 15 `7F8892` at 3.30:1). `automaton` has no `pwsh`: this task cannot be run here; the Windows box runs it after the build.

**Files:**
- Modify: `tests/integration/cases/30-ui-demo.ps1` (`Get-AnsiDemoSamples` near line 292, `helpers_ansi_contrast_floor` near line 317, `helpers_theme_switch_repaints` near line 368)
- Modify: `tests/integration/README.md` (the two case rows near lines 235-236)

**Interfaces:**
- Consumes: the table in Global Constraints (Task 1 paints it).

- [ ] **Step 1: Change `Get-AnsiDemoSamples`**: add `[switch] $Light`; the line 0 and line 1 alignment wants are `24292F`/`CF222E` with `-Light`, `000000`/`CC3333` without. Update its comment (the theme's own black and red: designed on the light themes, raw on the dark).

- [ ] **Step 2: Change `helpers_ansi_contrast_floor`** (keep the name, `-Only` users rely on it): pass `-Light` on Onyx Light; lines 0-7 at >= 4.4:1 against `terminal_bg`, lines 8-15 at >= 3.0:1 (the lowest designed entry is 3.11); line 11 near `9A6700` (`@(0x9A, 0x67, 0x00)`); `L*(line 7) < L*(line 8) < L*(line 15)` with a message naming the three hexes; the dim rule (line 16 at least 10 L* above line 15) unchanged. Onyx Synapse unchanged.

- [ ] **Step 3: Change `helpers_theme_switch_repaints`**: the after-switch sample passes `-Light`; line 11 near `9A6700`, line 15 near `7F8892` (`@(0x7F, 0x88, 0x92)`), in the asserts and their messages.

- [ ] **Step 4: Update the README rows** to the new expectations (spec `2026-12-05-light-theme-palette-design.md`), then verify nothing pins the old values:

Run: `grep -nE "727223|6C6C6C|0x72, 0x72|0x6C, 0x6C" tests/integration/cases/30-ui-demo.ps1 tests/integration/README.md`
Expected: no output.

- [ ] **Step 5: Commit**

```bash
git add tests/integration/cases/30-ui-demo.ps1 tests/integration/README.md
git commit -m "test(integration): light-theme ANSI cases expect the designed palette"
```

---

## After the last task

Once, in this order:

1. **Reviews.** Each task is reviewed by `claude-opus-5-5` against its diff; the maintainer sees the findings before any fixer runs. The final whole-branch review is by `claude-fable-5-2`, effort set explicitly; its findings too go to the maintainer first, then the fix wave.
2. **Version and build.** Bump to one above the higher of `main`'s `APP_VERSION` and the branch's last build, at build time (patch past 99 rolls to the next minor): `src/ui/resource.h` (`APP_VERSION`, `APP_VERSION_BINARY`) and README's `**Version**:` line. Then `make clean && make release`, run the task check's native parts once more, and commit `build/win/nutshell.exe` with the bump.
3. **Windows test log** `docs/test-log/vX.Y.Z-light-palette.md` (format in `docs/test-log/README.md`), with only the look on a real screen (spec section 5): on Onyx Light and on Moss & Mist, print SGR 30-37 and 90-97 on the default background with a PowerShell one-liner and type a PSReadLine command line; note whether every colour reads comfortably, normal and bright are visibly different, and 90 sits between 37 and 97.
4. **Harness on the Windows box** (no `pwsh` on `automaton`): ask the maintainer to run `.\tests\integration\Run-Integration.ps1 -Only helpers_ansi_contrast_floor,helpers_theme_switch_repaints,ui_gallery`; the `ui_gallery` contact sheet includes the `ansi` state on all four themes, so its screenshots show the new palette.
5. **Notes.** Tick the Open item "Designed light-theme ANSI palette" in `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md` (near line 1030) with the PR number, keeping its OSC 11 sentence as a new open item (out of scope, spec section 6).
6. **The gate.** Push, `gh pr create --draft`, then the merge-gate flow in CLAUDE.md: `gh pr ready N`, `gh pr checks N --watch` until every check is green, `gh pr merge N --merge --auto`. The PR body carries the `Models:` line of every model that touched the branch.
