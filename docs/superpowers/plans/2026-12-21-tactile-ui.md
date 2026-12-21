# Tactile UI implementation plan

> **For agentic workers:** the main session runs this plan task by task (the `feature-workflow` skill, "Running a plan"). Each task has one Sonnet implementer and one Opus review. A Fable model gives the final review of the whole branch.

**Goal:**
- Every button is drawn as a tactile key.
- The AI panel's level strip is a recessed tray of keys, with an Auto-approve key that has a small light.
- Ticking a held command says, in one sentence, how to allow it.
- Settings is laid out as the tidy form, with indented navigation.

**Spec:** `docs/superpowers/specs/2026-12-21-tactile-ui-design.md`, approved on 2026-12-21. It is binding, and the sections below cite it by number. The mockups are in `docs/superpowers/specs/2026-12-21-tactile-ui/`.

**Host:** the Windows box (MSYS2), clone `E:\dev\nutshell-ux`, branch `feat/tactile-ui`, cut from `main` at 48d17cd9 (v1.3.31 plus PR #164). The baseline `make test` on this host is 5868 run, 0 failed, 4 skipped.

**Order:**
1. Task 1.
2. Tasks 2 and 3.
3. Task 4.
4. Task 5, which needs Task 4.
5. Task 6.
6. Task 7.
7. Task 8, which needs Tasks 6 and 7.

Tasks run one at a time, in the one checkout.

## Global constraints

### Building and checking

- **No version bump and no exe build in any task.** Compile a Win32 file you changed as an object only. From PowerShell:

  ```
  $env:NUTSHELL_DIR='E:\dev\nutshell-ux'; cmd /c "E:\dev\mmake.cmd src/ui/<file>.o > obj.log 2>&1"
  ```

  Expect no warnings or errors. Never run `release`, `all` or `clean`: `build/win/nutshell.exe` is tracked, and the bump and the single build happen after the final review.
- **The task check:**

  ```
  cmd /c "E:\dev\mmake.cmd -j16 test > test.log 2>&1"
  ```

  The last line must show 0 failed, and the count must go up by your new tests. Tasks that touch Win32 drawing or `tests/*_win.c` also run `cmd /c "E:\dev\mmake.cmd wintest > wintest.log 2>&1"` and expect 0 failed.
  - Run long commands in the foreground with the tool's timeout at 600000.
  - A command still running at 10 minutes is moved to the background, not killed.
  - Never wait with `sleep` loops.
  - Logs are `*.log` files in the clone; they are ignored.

### Code rules

- **Both builds use `-Werror`.** MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Cast explicitly between `int`, `size_t` and `float`, and name no local like a parameter.
- **`src/ui/*.c` is not in the native build.** Logic that needs a test goes in `src/core`.
- **Design-system rules** (CLAUDE.md):
  - No `RGB(` literal in `src/ui`. `ns_draw.c` is exempt, but derive colours there too.
  - Sizes go through `ns_scale(px, dpi)` and the `ns_type.h` names. Colours come from `ns_tokens()` and `rgb_alpha()`.
  - Fonts come from `ns_font(role, dpi)`, hover from `ns_hover`, animation from `ns_motion`, and tips from `ns_tip`.
  - Add no `MessageBox`.
- **Test registration:**
  - Every new native test is declared and called in `tests/runner.c`.
  - Every new wintest test is declared and called in `tests/win_runner.c`, and its file goes in the Makefile's `WIN_ONLY_TESTS`.
  - Every core source that a Win32-only test links goes in `WIN_TEST_SRCS`.
- **Line endings:** this clone has `core.autocrlf=true`. Keep each file's endings. Before every commit, `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.

### Committing

- Stage new files by path and read every `??` line of `git status --short`. Never use `git add -u` alone.
- Commit to `feat/tactile-ui`. Write the subject as the maintainer would, for example `feat(ui): tactile key colours and geometry`.
- End every commit with:

  ```
  Models: claude-sonnet-5-5 (implementation)
  Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
  ```

### Reporting back

- **Report**: the commits, `git diff --stat` of your commits, the test summary line, the wintest line if run, and any open question or deviation from the spec, with its reason.

## Task 1: key colours and geometry in core (spec §1)

**Files:**
- New: `src/core/ns_key.c` and `src/core/ns_key.h`, added to the Makefile's source lists, test build included.
- `src/core/ns_type.h`: add `SZ_KEY_LIP 2`, `SZ_KEY_SHADOW 1`, `SZ_KEY_GAP 2` and `SZ_LED 6`.
- New: `tests/test_ns_key.c`.

**Build:**
- `ns_key_depth(dpi)`.
- `ns_key_geom(NsRect r, int dpi, NsKeyState s, NsKeyGeom *out)`. The states are rest, hover, pressed, latched and disabled. It returns the face, lip and shadow rects. The face is `r` minus the depth; pressed and latched move it down by the lip and drop the lip and shadow.
- `ns_key_colours(const ThemeSurface *surf, uint32_t on_colour, int is_dark, NsKeyState s, NsKeyColours *out)`. It returns the face top and bottom, highlight, lip, shadow and label, using `theme_shift_lightness`, `theme_blend` and `UI_THEME_STEP`.
- Match the mockup's recipe in spec §1. Pressed is darker than rest on every theme.

**Tests:**
- Geometry at 96, 144 and 192 DPI, at rest and pressed. The face plus depth equals `r.h`, and pressed moves the face down by the lip exactly.
- The face top is lighter than the face bottom at rest, and the order flips when pressed.
- Pressed is darker than rest, on all four themes.
- A text label reaches at least 4.5:1 against the face top and bottom, at rest, hover and pressed, for every theme and every text surface listed in spec §1. The icon keys on `send_btn` / `stop_btn` reach 3:1 (spec §1, "Icon-only keys").

## Task 2: owner-drawn buttons become keys (spec §1, "Which buttons", "Geometry")

**Files:**
- `src/ui/ns_draw.c` and `src/ui/ns_draw.h`:
  - Add `ns_draw_key(hdc, rect, tokens, surface, kind, on_colour, state, focused, label, font, dpi)`. `kind` is text or icon: text takes its colours from `ns_key_colours`, icon from `ns_key_icon_colours`. The disabled state always takes `ns_key_disabled_colours(tokens)` and draws its border. It draws a GDI+ gradient face clipped to its rounded rect, the highlight, the lip and the shadow, and the focus ring on the face's edge in `tokens->focus`.
  - Turn `ns_draw_button` into a wrapper around it.
  - Remove `ns_draw_segmented`, which has no callers.
- `src/ui/themed_button.h`.
- The callers: `settings.c` (OK and Cancel, the page buttons), `session_manager.c`, `help_guide.c`, `cheatsheet_dlg.c`, `window.c` (About), `cmd_detail_dlg.c`, `notice_dlg.c` and `pw_prompt.c`.
  - Grow each button's window height by `ns_key_depth(dpi)` where the layout has room, so the face stays at today's height.
  - If any core layout test pins those sizes, update it.
- New wintest: `tests/test_ns_draw_key_win.c`, the pixel test from the spec's "Testing" section.

**Check:** object-compile every changed `src/ui` file, then `test` and `wintest`.

## Task 3: painted keys in the panel, the chat list and the tab bar (spec §1)

**Files:**
- `src/ui/chat_listview.c`:
  - "Run N selected" on `success`.
  - "Deny all" as a `raised` key; today it is only a stroke.
  - Undo and the empty-state action.
  - The per-row copy icon becomes a key only while hot.
- `src/ui/ai_chat_view.c`: the header icons through `ns_draw_key`.
- `src/ui/ai_chat.c`: Send and Stop through `ns_draw_key`, with surfaces made from `chat.send_btn` / `stop_btn`. Remove the hand-rolled bevel.
- `src/ui/ai_chat_voice.c`: the microphone.
- `src/ui/tabs.c`: `+`, `<`, `>` and the AI button, through `ns_draw_key` instead of GDI `RoundRect`.
- `src/ui/tabs.c`: each tab's "L" logging toggle becomes a small latching key (spec §1, `toolbar.png`): standing when off, latched on `success` when on. Its hit rect and tooltip are unchanged.
- The core layouts that size these keys (`src/core/ns_layout.c` approval card actions, `tabs_btn_geometry`) add the depth. Their tests are updated.

**Pressed state:** wire `ns_hover_press` on mouse-down, with capture, and clear it on mouse-up or `WM_CAPTURECHANGED` for every painted key. Actions still fire when they do today.

**Check:** object-compile every changed `src/ui` file, then `test` and `wintest`.

## Task 4: the level strip and the Auto-approve key (spec §2)

**Files:**
- `src/core/ai_panel_layout.c` (`ai_status_layout`): the status row becomes `SZ_CTRL_H + 2*SP_XS`, the tray is inset `SP_SM`, and the auto key's width includes the LED.
- `src/core/ns_layout.c` (`ns_policy_layout` / `ns_policy_width`): separate cells with `SZ_KEY_GAP` between them, and the cell height includes the depth.
- `src/ui/ns_draw.c` (`ns_draw_policy`, `ns_draw_auto_button`): the tray, latched and lit cells, standing cells, and the LED, as in spec §2.
- `src/ui/ai_chat.c` and `src/ui/ai_chat_status.c`: the pressed state on mouse-down for the cells and the auto key.
- Tests: `tests/test_ai_panel.c`, `tests/test_ns_layout.c` and `tests/test_theme_contrast.c` (the tint18/tint30 cell fills become the 0.30 latched face). Update their numbers to the new geometry and keep every invariant test, such as cells summing to the total and the hit rect being taller than the cell.

## Task 5: ticking a held command (spec §3)

**Files:**
- `src/core/cmd_policy.c` and `src/core/cmd_policy.h`: `cmd_policy_held_tick_text(level, buf, n)` with the spec's wording, tested for each level, for Read and out-of-range levels returning 0, and for truncation.
- `src/ui/chat_listview.c` (`on_lbuttondown`, about line 4823, and any keyboard toggle):
  - On a held row, `ns_tip_pop` the sentence anchored at the checkbox.
  - Post a new `WM_COMMAND` id (in `resource.h`'s chat range) carrying the level to the panel.
- `src/ui/ai_chat.c` and its motion tick in `ai_chat_voice.c`, or wherever `TIMER_MOTION` is handled: pulse that level's key in the strip twice through `d->anim`, and widen the tick's invalidation to the status cell. A repeat click restarts the pulse. Skip the pulse if the cell is clipped.

## Task 6: Settings navigation (spec §4, "Navigation")

**Files:**
- `src/core/settings_layout.c`, `NAV_TABLE`: add the "Help" header, with Debugging and About as its children.
- `src/ui/settings.c` (`draw_nav_item`, the nav listbox's item height): headers, indented items, the selected fill with its accent bar, and hover.
- `tests/test_settings_layout.c`: the `test_sl_nav_*` count of 15 and the new sequence, and the minimum height still fitting the list.

## Task 7: settings row kinds and short help (spec §4, "Page body")

**Files:**
- `src/core/settings_layout.c` and `src/core/settings_layout.h`: the row kinds title, section, field, hint, check and wide, each with its height from the grid. `settings_row_rects` and `settings_page_height` become kind-aware. Checkboxes go in the control column.
- `src/core/settings_help.c` and `src/core/settings_help.h`: a short one-sentence help string per entry, at most about 90 characters, written only where it adds something the label does not say. Otherwise leave it empty.
- Tests in `tests/test_settings_layout.c` and the settings help tests:
  - The heights and alignment of each kind.
  - Page heights.
  - Every non-empty short help is one sentence of at most 90 characters.

## Task 8: Settings pages on the new form (spec §4, "Page body", "Footer")

**Files:** `src/ui/settings.c` and `src/ui/settings_internal.h`.

- Every page in `WM_CREATE` declares its rows with kinds. Group each page into 1 to 4 named sections; the Behaviour page uses Context, Display, Permissions and Limits, as in the mockup.
- A hint row follows a field that has short help.
- Raise `MAX_SETTINGS_CTRLS` as needed.
- The page title and subtitle replace the breadcrumb.
- Paint the section rules.
- The footer shows OK and Cancel as keys, and the unsaved-change count if it fits the spec's 150-line rule.
- `settings_initial_placement` is recomputed for the new heights.
- `tests/test_settings_label_win.c` must still pass: labels fit the column at 96, 120, 144 and 192 DPI.

## After the last task

1. Final review of the whole branch: Fable, because every task review was Opus.
2. The maintainer sees the findings.
3. The fix wave, then a re-review of the fix diff.
4. Once, a Sonnet agent:
   - bumps `APP_VERSION` / `APP_VERSION_BINARY` and README to one above both `main`'s and the branch's last build;
   - runs `mingw32-make clean && mingw32-make release`, `test` and `wintest`;
   - writes `docs/test-log/vX.Y.Z-tactile-ui.md`;
   - commits the exe.
5. The main session captures `--ui-demo=all` and Settings on all four themes for the maintainer before the pull request is marked ready.

## Review focus

1. **Contrast**: the label against both ends of every gradient, on all four themes (Task 1's tests).
2. **Nothing paints outside a key's rect**, and hover and press invalidation still covers the key, with no stale lip pixels after a hover leaves.
3. **Pressed state**: a key never sticks pressed when the mouse is released outside it, or when capture is lost to a dialog the click opened (the notice dialog, the Critical confirmation).
4. **The held-tick path**: the tip shows only for held rows; an allowed row still ticks; the pulse stops cleanly; nothing runs on a closed panel.
5. **Settings**: every page's controls are still reachable, in tab order and with F1 help, and no control is lost from the table (`MAX_SETTINGS_CTRLS`).
