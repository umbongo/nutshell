# Right-click paste: hold to paste — design

**Status**: approved by the maintainer on 2026-12-13 ("approved."). Decided by
the maintainer the same day: default Hold 250 ms; the paste happens when the
hold time is reached.

## Why

Right-click in the terminal pastes the moment the button goes down
(`src/ui/window.c`, the `WM_RBUTTONDOWN` case, `do_paste`). A bump of the
mouse then pastes by accident. The maintainer wants a short hold before the
paste, and a Settings choice to keep today's behaviour or turn right-click
paste off.

## Goals

- A bump (press and release within the hold time) never pastes.
- A deliberate hold pastes once the hold time is reached, while the button is
  still down, so the user feels it go through.
- A Settings drop-down chooses: Off, Immediately, Hold 250 ms, Hold 500 ms,
  Hold 1 second.

## Non-goals

- No change to Ctrl+V, Ctrl+Shift+V, Shift+Insert or Edit > Paste.
- No change to mouse reporting: a right-click a program has asked for still
  goes to the program (`mouse_route_of`, PR #135) and is never delayed.
- No context menu, no visual countdown.

## Approaches

1. **Paste when the hold time is reached, button still down** (chosen). The
   user sees the paste happen without letting go; a release before then
   cancels it.
2. Paste on release, if the button was held long enough. Rejected: the user
   cannot tell when the threshold has passed, so a deliberate paste may be
   released a little early and silently do nothing.
3. Wait the delay after the press and paste regardless of release. Rejected:
   a bump still pastes, which is the problem being fixed.

## Design

- **Setting** `rclick_paste` (an `int` enum in `Settings`,
  `src/config/config.h`, saved as a JSON word, the way `alt_screen_wheel`
  is; the main session's call, so it fits the enum pattern of the loader and
  the AI settings tool): `RCLICK_PASTE_OFF` 0 `"off"`,
  `RCLICK_PASTE_NOW` 1 `"immediate"`, `RCLICK_PASTE_HOLD_250` 2
  `"hold_250ms"`, `RCLICK_PASTE_HOLD_500` 3 `"hold_500ms"`,
  `RCLICK_PASTE_HOLD_1000` 4 `"hold_1s"`. **Default Hold 250 ms**
  (maintainer, 2026-12-13), for new installs and for configs that lack the
  field; the launch notice for new settings names it and its value, so
  existing users are told their right-click now needs a hold. An unknown word
  or out-of-range number loads as the default.
- **Settings dialog**: "Right-click paste" combo on the Terminal page, after
  "Mouse wheel in full-screen programs" (the `alt_screen_wheel` combo is the
  pattern), with a help entry (`SH_` id).
- **Behaviour**, for a local right press (`WM_RBUTTONDOWN` or
  `WM_RBUTTONDBLCLK` not routed to a program; Shift+right-click while a
  program has the mouse included):
  - Off: nothing happens.
  - Immediately: `do_paste` at once, as today; the second click of a
    double-click (`WM_RBUTTONDBLCLK`) does not paste again.
  - Hold N ms: a one-shot timer is armed; when it fires with the button
    still down, `do_paste` runs once. The paste uses the session that was
    active at the press; if it is no longer the active one, nothing is
    pasted.
  - Cancelled by: right-button release before the timer, the window losing
    focus or being deactivated, a tab switch, the window being destroyed.
    Mouse movement while held does not cancel.
  - In a hold mode a `WM_RBUTTONDBLCLK` arms a fresh hold like a press.
  - A press while a hold is pending re-arms it (one pending paste at most).
- **Pure logic in `src/core/`**: the decision (mode from the setting; what a
  press does; whether a fire or a release pastes) lives in a small module
  with native unit tests, so `window.c` only arms, kills and dispatches the
  timer.
- **Everywhere the setting must appear**: `loader.c` (known-key table in
  save order, default, clamp, parse, save), `settings_help.c` and its test
  mapping, the AI settings tool table (`src/core/ai_settings.c`, an enum
  entry; not a guarded setting) and its test, the five
  `tests/selftest/*.config` files and the integration harness config
  (`NutshellIT.psm1`), the shortcuts row in `src/core/shortcuts.c` and the
  README table generated from it, README's Shift+right-click sentence and
  `src/ui/help_guide.c`'s paste line.
- **Version**: one above `main`'s and the branch's last build, at build time.

## Left to the builder

- The module and function names, the timer id (a free id in `window.c`).
- The exact wording of labels and help text, in the house style.

## Testing

- Native: the decision module (each mode; release before and after the hold;
  a fire after cancel does nothing; a second press re-arms), the config
  default, round trip, snapping and missing-field report, the help and AI
  table mappings, the shortcuts/README block.
- Windows test log (what automation cannot reach): the feel of the 250 ms
  hold on a real mouse; a quick right-click does not paste; Off; the upgrade
  notice wording on an existing config.
