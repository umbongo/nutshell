# Tactile buttons, the AI panel's level strip, and the Settings form

*The command level called Unknown here is called Sensitive since v1.3.57.*

**Status**: approved by the maintainer on 2026-12-21, after the UX review and mockups.
**Branch**: `feat/tactile-ui`.
**Mockups**: `2026-12-21-tactile-ui/` beside this file:
- `buttons.png`: option B, "Tactile", is the one chosen.
- `ai-panel.png`: the AI panel with tactile buttons.
- `settings.png`: Settings option 2 with the indented navigation.

## What was decided

The maintainer's words, 2026-12-21:

1. Settings option 2, the "tidy form" (`settings.png`), with one change: "ensure that the menu panel is indented so it looks like, for example, appearance, terminal and logging all sit under general. they dont need to be collapsable, just visually grouped."
2. "lets go with tactile for the buttons throughout."
3. The AI panel as mocked up in `ai-panel.png`, approved: "yeah, that looks good."
4. "if a user tries to tick a command that is a part of a category that isnt permitted, notify the user that they must change the level of permitted commands, but make it eloquent and briefly (ie, in 1 short sentence) tell them how to do so."

### Changed on 2026-12-22 (v1.3.37)

After using v1.3.35 the maintainer asked for lighter shading: "reduce the shading for all buttons by 66%", "the restriction buttons should have the same shading as the other buttons", and "the ai panel buttons ... dont sit right in the panel". The sections below describe the result:
- The gradient, highlight, lip and shadow are 34% of the mockup's strength (`KEY_SHADE` in `ns_key.c`), for every key. The geometry is unchanged.
- The level strip has no tray. Its keys sit straight on the row and are shaded as every other key.
- A latched key does not sink: it lines up with the standing keys beside it.
- In the status row and the panel's header each key's face, not its rect, is centred, as in the tab bar. The header's keys have the tab bar's 24 px square face, and Send ends at the same `SP_SM` inset as the keys above it.
- v1.3.38, asked for the same day: a hairline in the `border` colour, as wide as the divider between the terminal and the panel, parts the panel's header from the conversation. The header is `SP_XS` taller (36 px, as the status row) so the keys stand clear of the line.
- v1.3.40: "replace the blue arrow with a nutshell icon, keep the button square, and have the input text box resize with additional lines up to 5 lines, after which it scrolls. then it reset for each new prompt". From three mocked-up buttons the maintainer chose the full-colour nutshell on a grey (`raised`) key. Send, Stop and the microphone are 40 px squares (`SZ_SEND`) at the bottom of the box, which starts one line tall and level with them. Stop keeps `chat.stop_btn`; nothing is drawn on `chat.send_btn` any more.

## 1. The tactile key

Every button in `src/ui` is drawn as a key. A key has four parts:
- **Face**: a vertical gradient, lighter at the top and darker at the bottom.
- **Highlight**: a 1 px line along the top edge, inside the face.
- **Lip**: a darker band showing 2 px below the face, with the face's radius.
- **Shadow**: a soft 1 px drop shadow below the lip.

| State | Drawing |
|---|---|
| Rest | Face, highlight, lip and shadow. |
| Hover | The face moves by the surface's own hover step (`hover` minus `base`), which always moves away from the label. For neutral surfaces that is lighter on dark themes and darker on light themes; a filled surface with a light label gets darker. |
| Pressed or latched | The gradient turns over (darker at the top), and the lip and shadow are gone. Pressed also moves the face down by the lip's height; latched stays level. **Pressed is darker on every theme**, unlike today's dark themes, where it steps lighter. |
| Disabled | Flat `bg_secondary` with a hairline `border`, no lip, label `text_disabled`. |
| Keyboard focus | A `STROKE_RULE` ring in `tokens->focus` (the accent on every theme), or the key's label colour where `tokens->focus` falls under 3:1 against either end of the face (`ns_key_focus_colour`; the accent key), drawn on the face's edge, inside the key's rect. No offset ring: an owner-drawn button is a child window, and it has no room outside its rect. |

### Geometry: the depth is inside the rect

- **Two new tokens in `ns_type.h`**: `SZ_KEY_LIP = 2` and `SZ_KEY_SHADOW = 1`.
- **`ns_key_depth(dpi)`** returns the sum of the two, each scaled by `ns_scale`.
- **The face is the rect minus the depth.** A key's layout rect, or its child window, *includes* the depth, so the face is `h - depth` tall. Nothing paints outside the rect, which keeps hover invalidation exact.
- **Every caller grows its button's rect by the depth.** This keeps the face at today's height, wherever the layout has room. The face must stay at least 24 px tall at 96 DPI for a text button and 20 px for a level cell.

### Colours: derived, not new theme entries

- **Pure functions in a new `src/core/ns_key.c` / `ns_key.h`** produce the key colours, so they are unit-tested:
  - The inputs are a `ThemeSurface`, the colour the key sits on, `is_dark` and the state.
  - The outputs are the face top, face bottom, highlight, lip, shadow and label.
- **Use the existing helpers**: `theme_shift_lightness`, `theme_blend` and `UI_THEME_STEP`.
- **The recipe is 34% of the mockup's**: the top is about 1.7 L* lighter than the base, the bottom about 1.4 L* darker, and the lip about 7 L* darker still. Light themes need a softer lip, as in the mockup.
- **Contrast test**: a text label must reach 4.5:1 against both the face top and the face bottom, at rest, hover and pressed. This covers every theme and every surface a key uses: `raised`, `accent`, `success`, `danger`, `warning` and `info`. If a gradient breaks this, narrow it first: pull the end nearer the label back toward the base. Move the whole face only when the flat base itself fails, and never change the label.
- **Icon-only keys** (Send, Stop and the microphone, on `chat.send_btn` / `chat.stop_btn`) need 3:1 for their glyph (WCAG 1.4.11, non-text contrast). They keep their chat colours and today's white glyph wherever white reaches 3:1 against both gradient ends. This was the main session's ruling of 2026-12-21, after the Task 1 review; the maintainer may overrule it.
- **No new literal `RGB(`.** Drawing stays in `ns_draw.c`. The face gradient is a GDI+ linear gradient brush, with the face clipped to its rounded rect.

### Which buttons

- **Owner-drawn**, through `draw_themed_button` / `ns_draw_button`:
  - Settings: OK, Cancel, and the page buttons.
  - Session Manager.
  - Help guide.
  - Shortcuts sheet.
  - About.
  - Command details.
  - Notice dialog.
  - Password prompt.
- **Painted in the chat list**:
  - "Run N selected": the `success` surface.
  - "Deny all": today it is only a stroke, and it becomes a `raised` key.
  - Undo.
  - The empty-state action.
- **The AI panel's header icons**: new chat, save and undock.
- **Send, Stop and the microphone**: the surfaces are made from `chat.send_btn` / `chat.stop_btn`. Their hand-rolled bevel goes.
- **The tab bar's buttons**: `+`, `<`, `>` and the AI button (`toolbar.png`).
- **The "L" session-logging toggle on each tab** becomes a small latching key. Off, it stands up with a `text_dim` "L". On, it is latched on the `success` surface with its label. It keeps its tooltip. The tabs themselves, the status light on each tab and the menu bar stay as they are. The maintainer approved this on 2026-12-21 ("Yes, as shown").
- **Not keys**:
  - The level badges on command rows (READ, WRITE, CRITICAL). They stay flat, because they are labels that cannot be pressed.
  - The per-row copy icon. It stays a quiet glyph and becomes a key only while the mouse is over it.
  - Checkboxes, edits and combos keep their current look.

### The pressed state for painted keys

- **Today painted keys never draw pressed**: nothing calls `ns_hover_press`. Each painted key now calls `ns_hover_press` on `WM_LBUTTONDOWN`, with mouse capture, and clears it on `WM_LBUTTONUP` / `WM_CAPTURECHANGED`.
- **The action still fires when it fires today**:
  - For the tab bar and the level strip, that is on mouse-down.
  - The key draws pressed for as long as the button is held.

### The dead segmented control

`ns_draw_segmented` has no callers. Remove it rather than restyle it.

## 2. The AI panel's level strip

The mockup is `ai-panel.png`.

### Layout

- **The status row is `SZ_CTRL_H + 2*SP_XS` tall**, 36 px at 96 DPI; today it is 28.
- **The level cells sit straight on the row's `bg_secondary`**, inset `SP_SM` from the panel's left edge, with each key's face centred in the row's height. There is no tray.
- **The four cells are separate keys**, `SZ_KEY_GAP = 2` apart (a new token). Each cell is `seg_h + depth` tall.
- **Hit rects still span the full row height.**
- **The tests that pin today's sizes are updated to the new numbers:**
  - `tests/test_ai_panel.c`: the tile sums and the tier geometry.
  - `tests/test_ns_layout.c`: `test_ns_policy_*`.

### The cells

| Cell | Auto-approve off | Auto-approve on |
|---|---|---|
| Allowed: its level is at or below the ceiling | Latched. The face is `rgb_alpha(intent, raised, 0.30)` and the label `text_main`. | Latched. The face is the intent's `base` and the label the intent's `label`. |
| Above the ceiling | Standing up as a `raised` key, with the label `text_disabled`. | The same. |

- **The intent per ceiling is unchanged** (`policy_intent`): `success` for Read, `info` for Unknown, `warning` for Write, `danger` for Critical.
- **Hover** brightens the hot key.
- **Mouse-down** sinks it.
- **Compact mode** keeps the one-letter labels.

### The Auto-approve key

- **A key with an LED dot** on the left. The dot is `SZ_LED = 6`, a new token, and sits `SP_XS` from the label.
- **Off**: the key stands up, the label is `text_dim`, and the dot is `rgb_alpha(text_dim, bg_secondary, 0.4)`.
- **On**: the key is latched, the face is the ceiling's intent `base`, the label is the intent's `label`, and the dot is lit in the intent's `label`.
- **The radius is `ns_type_pill`** of its face height.
- **Its width grows by the dot plus `SP_XS`.**

## 3. Ticking a held command

- **Today the click is swallowed in silence.** A held row is a proposed command whose level is above the ceiling: `u.cmd.blocked` and not `u.cmd.quoted`. (A quoted marker is also `blocked`, but it never runs at any level, so its click stays silent as today.) Its checkbox click is swallowed at `chat_listview.c` `on_lbuttondown`.
- **The row still does not tick.** Instead, Nutshell says, in one short sentence, how to allow the command, and points at the place to click.
- **The text comes from a new core function**, so it is tested: `cmd_policy_held_tick_text(level, view, buf, n)`, where `view` (`CmdPolicyHeldView`: `compact`, `clipped`, `auto_on`) says how the strip looks now. One sentence, ending in a full stop, naming the key the user will see:

  > Write commands aren't allowed yet: click Write below to allow them.
  > Commands of unknown risk aren't allowed yet: click Unknown below to allow them.
  > Critical commands aren't allowed yet: click Critical below to allow them.

  - **Compact** strip (short labels): the key is its letter, "click C below to allow them" (U / W / C).
  - **Clipped** (the key is hidden under Auto-approve): "widen this panel and click Critical (C) below", with the full name the widened strip shows and its letter in brackets: "Critical commands aren't allowed yet: widen this panel and click Critical (C) below." It has no "to allow them".
  - **Auto-approve on**: the full stop becomes "; they'll then run unasked while Auto-approve is on." alone or with the other two, for example "Write commands aren't allowed yet: click Write below to allow them; they'll then run unasked while Auto-approve is on."

  Read can never be held. The function returns 0 for it, and for an out-of-range level. The list asks the panel for `view` with a synchronous `WM_COMMAND` (`IDC_CHAT_HELD_VIEW`) just before it words the tip, so it is never stale.
- **Shown as an anchored one-shot tip** (`ns_tip_pop_ex`, preferring above) over the row's checkbox: the strip is always below the list. It flips below only when above would leave the monitor's work area. It hides after 4 s, when the list scrolls (by the reader or not: new content following the bottom, a re-layout), resizes, loses focus or is hidden, and when the policy changes. It is **not** a notice dialog and **not** a `MessageBox`: it is transient status (CLAUDE.md, "Notices"), and `test_ui_tokens_msgbox_gate` would fail a new `MessageBox`.
- **The matching key pulses**: two soft glow pulses, about 1.2 s in all, through the panel's `NsAnimList` / `TIMER_MOTION`. The glow is a halo outside every key (never over a key's face or a neighbour's, only the gap and row around the pulsing one), kept inside the status row and clear of the Auto-approve key. The pulse is posted (`IDC_CHAT_HELD_TICK`) only if the tip actually showed. The held-tip ids `IDC_CHAT_HELD_VIEW` / `IDC_CHAT_HELD_CLEAR` are 4050 / 4051, in the chat panel's block, not the Settings 31xx run. The motion tick's invalidation grows to cover the status cell. Under reduced motion the key keeps a still halo for as long as the tip shows (the list tells the panel when it hides, `IDC_CHAT_HELD_CLEAR`). The chat list tells the panel with a new `WM_COMMAND` id that carries the level.
- **A second click on a held row** pops the tip again and restarts the pulse. Nothing stacks.
- **There is no keyboard toggle of a row's tick** in the list (`chat_listview.c` `WM_KEYDOWN`: the arrows and Page keys only scroll, and Space does nothing), so a held row's tip has no keyboard path to cover.
- **If the key is clipped** on a very narrow panel, the tip still shows (worded "widen this panel and click Critical (C) below") and the pulse is skipped.

## 4. Settings: the tidy form

The mockup is `settings.png`, Settings option 2.

### Navigation

- **A new "Help" group header** in `NAV_TABLE`. Debugging and About become its children, so every page sits under a group: General, Connection, AI assistant and Help.
- **Headers**: `FONT_CAPTION` in bold (`ns_font` has no semibold), `text_dim`, `SP_SM` from the left. There is an extra `SP_SM` above every header except the first.
- **Items**: `FONT_BODY`, indented `SP_LG` more than the headers, so each group's pages visibly sit under it. Nothing collapses.
- **The selected item** gets a `raised` fill (radius `R_CTRL`) that starts `SP_SM` left of the page text, so the bar sits clear of it, with a `STROKE_BAR` accent bar at the fill's left edge. It replaces today's full-row accent fill.
- **Hover** is `bg_secondary.hover`.
- **The item height** may grow to `SZ_CTRL_H - SP_XS`.
- **The nav list starts `pad` below the top** of the window (the gap above "General" in `settings.png`); the main window paints that gap in the nav's colour. The nav paints from the tokens resolved from the dialog's own theme, not the main window's.
- **Keyboard**: Up/Down and Left/Right step to the next page, skipping headers; Home and End go to the first and last page; the ends do not wrap. Type-ahead that matches a header goes to that header's first page. Choosing the page already shown does nothing (no scroll reset, no relayout).
- **The window's minimum height** is the larger of the base 420 and `pad` + the nav list + the button bar, so the whole list shows with no scrolling. It is **capped at the monitor's work area** (minimum track size and initial size alike, `settings_min_window_size_capped`): on a short screen, for example 768 px high at 150% or 1080 px at 200%, the window fits the screen with its button bar on it, and the nav list (which has a vertical scrollbar) scrolls.
- **Tests**: `test_sl_nav_*` move to the new count of 15 and the new sequence.

### Page body

- **The page title** is `FONT_HEADING`. Below it, its group's name in `text_dim`, for example "Behaviour" over "AI assistant". This replaces today's breadcrumb.
- **Sections**: a `FONT_TITLE` heading with a hairline `border` rule running from the end of the text to the page's right edge. Every page is grouped into 1 to 4 sections, named for what the user is deciding, for example Context, Display, Permissions and Limits on Behaviour. A section never repeats its page title: the Voice page opens with Input, the Debugging page with Debug log, and the Provider page has Assistant, Service and Commands.
  - **Spacing** (measured from `settings.png`, about 38 px at 1x): `SP_MD` above the heading line (`SP_XL` tall) and `SP_XS` below it. The first section straight after the page title keeps `SP_XL` above it, which is the gap the mockup leaves under the page heading.
- **One right-aligned label column**, as today, with controls in the column to its right. The column is 205 px at 1x (the mockup's) and every label fits it on one line (`test_settings_label_win.c` checks each one, at the default width, at 96, 120, 144 and 192 DPI); where one did not fit it was shortened ("Wheel in full-screen apps", "Thinking in saved chats", "Approval timeout (seconds)", "Keep detail for issue marks, at", and the checkbox "Let the AI type at a prompt in full-screen programs", which lost "inside" and "(tmux)" when the page padding grew to 24). Built labels keep their trailing colon: a field's label is "Terminal Font:", where the mockup shows "Terminal font".
  - **Combos** are as tall as an edit: `CB_SETITEMHEIGHT(-1)` sets the selection field so the closed box is `SZ_CTRL_H`, at creation and after a DPI change, and the label beside it centres on it.
  - Checkboxes move into the control column, their label to the right of the box. Today they are full-width rows. A checkbox label ellipsises only on a window narrower than the default width; at the default every label fits.
  - Multi-line edits sit in the control column, and their label aligns with the edit's first line.
- **Help text under a field**: `FONT_CAPTION`, `text_dim`, in the control column, up to two lines. A field gets a line only when it says something the label does not: a unit, a range, a consequence.
  - Under a checkbox the line starts at the box's text (`SP_XS` + `SZ_CHECK` + `SP_SM` in), not at the column's edge.
  - The caption's height follows its text: `caption_set_text` sets it and lays the page out again when the line count changes (status lines, verdicts, the privacy host line).
  - The text is a new short-help string, one sentence of at most about 72 characters (two caption lines at the window's minimum width), added to the existing `settings_help` table beside its long tooltip text.
  - F1 and the tooltips keep the long text.
  - A setting whose consequence is a warning keeps a NOTE row in the warning colour instead of a hint: Auto-connect (three lines, shown while ticked) and **Include terminal content** ("Also logs AI commands, chat, host names and anything on screen.", two caption lines at the minimum width, shown with its tickbox; the long help adds that typed passwords and keys are never logged).
- **Rows are no longer one height.** `src/core/settings_layout.c` places a page's rows by kind (`settings_page_row_geom`): title, section, field, hint, note, check and wide. Each kind has its own height from the `SP_*` / `SZ_*` grid. The page builder in `settings.c` declares the kind of each row. The old one-pitch row path (`settings_row_rects`, `settings_row_layout`, the uncapped `settings_min_window_size`, and `SettingsMetrics.row_h` / `ctrl_h`) is gone. Core tests cover the heights, the column alignment and the page height for every page.
- **The mockup's proportions**: a 210 px nav and 24 px of page padding at 1x (`SettingsMetrics.nav_w` / `pad`), with the 205 px label column.
- **The window's initial size** is the mockup's, 880 x 590 client at 1x (`SettingsMetrics.def_w` / `def_h`), whatever the page, capped by the work area (`settings_initial_placement`). A page taller than the viewport scrolls; Behaviour, at 996 px of rows at 96 DPI, does. The minimum size must still fit the whole navigation list; its width is 736 at 1x (`SettingsMetrics.min_w`). That leaves the control column 246 px wide beside the page scrollbar, which holds two caption lines of every short help and of the warning under "Include terminal content" (`test_settings_label_win.c` measures them with the real font at 96, 120, 144 and 192 DPI).

### Footer

- **The footer keys are tactile keys**, faced `SZ_CTRL_H` (28 px at 1x) like the other dialogs' keys, their window `ns_key_depth` taller for the lip and shadow; the primary key is on the `accent` surface. The Help guide's Close key is faced the same. They paint from the dialog's own tokens (`draw_themed_button_tok`).
- **The primary key reads Save**, as it did before this work and as the mockup does (the spec's earlier name for it, "OK", was loose). The tactile-key work did not rename it.
- **An unsaved-change count** on the left, for example "1 unsaved change", with an accent dot, shown while any field differs from its value when the window opened, was **not built**: a field-by-field comparison of every page's controls against the window's opening values costs well over the 150-line limit set for it (there is no per-field table to compare from: the Save handler reads each page's controls in one long block). The footer's left side still shows "Nutshell v" and the version.

## Testing

- **Native**, in `make test`:
  - The `ns_key` colours and geometry, with the contrast cases above.
  - The new layout numbers for the status row and the settings row kinds.
  - The held-tick text.
  - The navigation table.
- **`wintest`**: one pixel test in the style of `test_ns_draw_level_meter_win.c`. It draws a key at rest and pressed on a memory DC, then checks:
  - At rest, the lip row under the face differs from the background.
  - When pressed, the top row of the rect is background and the face starts one lip lower.
- **A Windows test log** (`docs/test-log/vX.Y.Z-tactile-ui.md`) for what only a person can see: the look on all four themes and at 100 %, 150 % and 200 % scaling; the pressed feel; the tip and the pulse; and Settings on every page.

## Not in scope

- Restyling edits, combos or checkboxes.
- A search box in Settings (option 3).
- The other findings in the UX review. They are separate fixes: the © on About, the Voice page labels drawn twice, and the paste dialog's position.
