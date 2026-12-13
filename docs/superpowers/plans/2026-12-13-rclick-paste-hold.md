# Right-click paste: hold to paste — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Right-click paste waits until the button has been held for a chosen time (default 250 ms), and a Settings drop-down chooses Off, Immediately or a hold.

**Architecture:** A pure decision module in `src/core/rclick_paste.{c,h}` (natively tested) says what a press, a timer fire and a cancel do; a new `Settings.rclick_paste` enum is loaded and saved like `alt_screen_wheel`; `window.c` arms a one-shot timer on a local right press and pastes when it fires with the button still down.

**Tech Stack:** C (C11), Win32, MinGW cross-compile; native gcc test runner (`tests/test_framework.h`).

**Spec:** `docs/superpowers/specs/2026-12-13-rclick-paste-hold-design.md`

## Global Constraints

- Values: `RCLICK_PASTE_OFF` 0 `"off"`, `RCLICK_PASTE_NOW` 1 `"immediate"`, `RCLICK_PASTE_HOLD_250` 2 `"hold_250ms"`, `RCLICK_PASTE_HOLD_500` 3 `"hold_500ms"`, `RCLICK_PASTE_HOLD_1000` 4 `"hold_1s"`. Default `RCLICK_PASTE_HOLD_250`.
- Labels (combo, AI tool, notice): "Off", "Immediately", "Hold 250 ms", "Hold 500 ms", "Hold 1 second". Setting label: "Right-click paste".
- The paste happens when the hold time is reached, button still down. Release before then, focus loss, deactivation, a tab switch or window destruction cancels. Mouse movement does not cancel.
- A right press routed to a program (`mouse_route_of` returns `MOUSE_ROUTE_REPORT`) is never delayed or pasted; unchanged.
- Keep each file's existing line endings (93 files are CRLF in the index); check `git diff --stat --ignore-cr-at-eol` matches `git diff --stat` in size before committing.
- Both builds are `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`.
- Do not bump the version or build the exe; that happens once after the final review.
- Stage new files by path; commit messages end with the `Models:` line and the `Co-Authored-By` trailer (CLAUDE.md, "Git commits").

## Review Focus

1. A double-click (`WM_RBUTTONDBLCLK`) arrives as press, release, double-click press: the second press must arm a fresh hold, not paste at once. → Task 1 test `test_rclick_paste_second_press_rearms`.
2. A timer that fires after a cancel (a queued `WM_TIMER` already posted) must not paste. → Task 1 test `test_rclick_paste_fire_after_cancel_does_nothing`.
3. The hold started on one tab and a tab switch before it fires must not paste into the new tab. → Task 2 wiring (cancel on tab switch) plus the session check at fire.
4. A config with `"rclick_paste": "garbage"` or a number loads as the default, and is saved back as `"hold_250ms"`. → Task 1 test `test_config_rclick_paste_unknown_is_default`.
5. An existing config without the field reports it missing (upgrade notice names it) and the selftest configs carry it, so `make selftest-wine` gets no modal. → Task 1 test `test_config_rclick_paste_missing_is_reported` and the five selftest configs.

---

### Task 1: Decision module, config field, help and AI-tool entries

**Files:**
- Create: `src/core/rclick_paste.h`, `src/core/rclick_paste.c`, `tests/test_rclick_paste.c`
- Modify: `src/config/config.h` (enum near `ALT_WHEEL_*` at line 14; field after `alt_screen_wheel` at line 85)
- Modify: `src/config/loader.c` (`CK` row after `alt_screen_wheel` at 573, in save order; clamp near 656; default near 727; parse near 944; save near 1462)
- Modify: `src/core/settings_help.h` / `settings_help.c` (new `SH_RCLICK_PASTE`, `E(...)` after `SH_ALT_WHEEL` at 116, page `SETTINGS_PAGE_TERMINAL`), `tests/test_settings_help.c` (the three id-to-setting maps at about lines 86, 310, 411)
- Modify: `src/core/ai_settings.c` (token/label arrays near line 24; `E_ENUM("rclick_paste", SH_RCLICK_PASTE, NULL, "terminal", k_tok_rclick, k_lab_rclick, B, B, NULL, "How a right-click in the terminal pastes: off, immediately, or after the button is held.", NULL, rclick_paste, sizeof(int))` after `alt_screen_wheel`; label map near 345), `tests/test_ai_settings.c` if it lists settings explicitly
- Modify: `tests/test_config.c` (next to `test_config_alt_screen_wheel_*` at 4016-4090), `tests/runner.c` (declarations near 498, calls near 6740)
- Modify: `tests/selftest/nutshell-ai-on.config`, `nutshell-ai-off.config`, `nutshell-voice-on.config`, `nutshell-voice-conv.config`, `nutshell-voice-ai.config` (add `"rclick_paste": "hold_250ms",` where `config_save` would put it, after `alt_screen_wheel`), `tests/integration/NutshellIT.psm1` (the harness config near line 740)
- Makefile: add `src/core/rclick_paste.c` only if core sources are listed explicitly rather than globbed.

**Interfaces:**
- Produces (in `src/core/rclick_paste.h`):
  - `enum { RCLICK_PASTE_OFF = 0, RCLICK_PASTE_NOW = 1, RCLICK_PASTE_HOLD_250 = 2, RCLICK_PASTE_HOLD_500 = 3, RCLICK_PASTE_HOLD_1000 = 4, RCLICK_PASTE_COUNT = 5 };` (defined here; `config.h` includes this header or carries the same enum, one definition only)
  - `int rclick_paste_hold_ms(int mode);` → 0 for OFF and NOW, 250/500/1000 for the holds, 250 for an out-of-range mode.
  - `typedef struct { int pending; } RclickPaste;`
  - `typedef enum { RCLICK_ACT_NONE = 0, RCLICK_ACT_PASTE, RCLICK_ACT_ARM } RclickAction;`
  - `RclickAction rclick_paste_press(RclickPaste *rp, int mode);` OFF → NONE (clears pending); NOW → PASTE (clears pending); a hold → ARM, sets `pending = 1`.
  - `void rclick_paste_cancel(RclickPaste *rp);` clears pending.
  - `int rclick_paste_fire(RclickPaste *rp);` returns 1 and clears pending if pending, else 0.
  - `Settings.rclick_paste` (int), JSON key `"rclick_paste"`.
  - `SH_RCLICK_PASTE` help id.

- [ ] **Step 1: Write the failing tests** in `tests/test_rclick_paste.c`, registered in `tests/runner.c`:
  - `test_rclick_paste_hold_ms`: `hold_ms(OFF)==0`, `(NOW)==0`, `(HOLD_250)==250`, `(HOLD_500)==500`, `(HOLD_1000)==1000`, `(-1)==250`, `(99)==250`.
  - `test_rclick_paste_off_does_nothing`: press with OFF → `RCLICK_ACT_NONE`; `fire` → 0.
  - `test_rclick_paste_now_pastes_at_once`: press with NOW → `RCLICK_ACT_PASTE`; `fire` → 0.
  - `test_rclick_paste_hold_arms_then_fires_once`: press with HOLD_250 → `ARM`; `fire` → 1; `fire` again → 0.
  - `test_rclick_paste_release_before_hold_cancels`: press HOLD_500 → ARM; `cancel`; `fire` → 0.
  - `test_rclick_paste_fire_after_cancel_does_nothing`: cancel twice then fire → 0 (no crash on double cancel).
  - `test_rclick_paste_second_press_rearms`: press HOLD_250, cancel (release), press HOLD_250 → ARM, `fire` → 1 exactly once.
  - `test_rclick_paste_press_off_clears_pending`: press HOLD_250 → ARM; press OFF → NONE; `fire` → 0.
  - In `tests/test_config.c`: `test_config_rclick_paste_default_hold_250` (a config without the key loads `RCLICK_PASTE_HOLD_250`), `test_config_rclick_paste_roundtrip` (each of the five values saves its word and loads back equal), `test_config_rclick_paste_unknown_is_default` (`"garbage"` and the number `3` both load as `HOLD_250`; save writes `"hold_250ms"`), `test_config_rclick_paste_missing_is_reported` (pattern of `test_config_alt_screen_wheel_missing_is_reported`).

- [ ] **Step 2: Run** `make test 2>&1 | tail -5` in the worktree. Expected: build fails (undefined `rclick_paste_*`, missing field).

- [ ] **Step 3: Implement** the module, the enum and field, the loader (unknown word or non-string → default; clamp anything outside 0..4 to `HOLD_250`), the help entry (label "Right-click paste"; text in the house style of `SH_ALT_WHEEL`'s entry, saying a quick click does nothing and Off turns right-click paste off, Shift+right-click included), the AI table entry, and the six config files.

- [ ] **Step 4: Run** `make test 2>&1 | tail -5`. Expected: `0 failed`, 3 skipped, run count up by the new tests. Then check the upgrade notice text names the new setting with the label "Hold 250 ms" (find the test that renders the missing-settings notice for `alt_screen_wheel`, if any, and add the same for `rclick_paste`).

- [ ] **Step 5: Commit** `feat(paste): right-click paste setting and hold decision` with the `Models:` line and trailer.

### Task 2: Window wiring, Settings combo, shortcuts and help text

**Files:**
- Modify: `src/ui/window.c` (the right-button case at about 7379-7399; `WM_TIMER` chain near 6225-6262; `WM_KILLFOCUS` / `WM_ACTIVATE`; the tab-switch path; `WM_DESTROY`)
- Modify: `src/ui/settings.c` (combo after the `alt_screen_wheel` combo at 2618-2628; apply near 4192), `src/ui/resource.h` (a free `IDC_` id near `IDC_ALT_WHEEL 3133`)
- Modify: `src/core/shortcuts.c:99-100` and the README block it generates (regeneration recipe in `tests/test_shortcuts.c`), `README.md:133` (the Shift+right-click sentence), `src/ui/help_guide.c:113`

**Interfaces:**
- Consumes: everything Task 1 produces.

- [ ] **Step 1: Shortcuts test first.** Change the right-click row in `src/core/shortcuts.c` to: action "Paste, as Ctrl+V, once held for the time set in Settings (Terminal, Right-click paste)"; keep the condition "when no program has the mouse, or with Shift". Run `make test 2>&1 | tail -5`: expect `test_shortcuts` to fail on the README block. Regenerate the README block per the recipe; rerun: pass.

- [ ] **Step 2: Wire the press.** In `window.c`, a file-static `RclickPaste g_rclick` and `void *g_rclick_session` (the session active at the press), and a one-shot timer id `IDT_RCLICK_PASTE` (first free id; check every `#define IDT_`/`_TIMER_ID` in `window.c`, ids 1-5 are taken). On a local `WM_RBUTTONDOWN` or `WM_RBUTTONDBLCLK`: `rclick_paste_press(&g_rclick, g_config->settings.rclick_paste)`; NONE → return 0; PASTE → `do_paste(hwnd)` as today; ARM → record the active session, `SetTimer(hwnd, IDT_RCLICK_PASTE, (UINT)rclick_paste_hold_ms(mode), NULL)`, return 0. On a local `WM_RBUTTONUP`: `rclick_paste_cancel` + `KillTimer`. On the timer: `KillTimer`; if `rclick_paste_fire(&g_rclick)` and the active session is still the recorded one, `do_paste(hwnd)`.

- [ ] **Step 3: Cancel paths.** `rclick_paste_cancel` + `KillTimer` on `WM_KILLFOCUS`, `WM_ACTIVATE` with `WA_INACTIVE`, the active-tab change, and `WM_DESTROY`. One helper `static void rclick_paste_abort(HWND hwnd)` does both calls.

- [ ] **Step 4: Settings combo.** Label `make_label2(nd, SH_RCLICK_PASTE)`, `make_combo2(nd, IDC_RCLICK_PASTE, CBS_DROPDOWNLIST, SH_RCLICK_PASTE)`, the five labels in enum order, `CB_SETCURSEL` to the current value, `add_ctrl(..., SETTINGS_PAGE_TERMINAL, ...)`; apply reads `CB_GETCURSEL` and stores 0..4 (anything else → `RCLICK_PASTE_HOLD_250`).

- [ ] **Step 5: Help text.** `README.md:133`: say right-click (or Shift+right-click while a program has the mouse) pastes once the button has been held for the time set in Settings, 250 ms by default. `help_guide.c:113`: "right-click (hold)" in place of "right-click".

- [ ] **Step 6: Verify.** `make test 2>&1 | tail -5` (0 failed); the MinGW compile without linking the release exe is not available separately, so run `make clean && make -j3 release` with Bash `timeout` 600000 in the foreground to prove it compiles clean under `-Wconversion -Wshadow`; `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest` and `make selftest-wine`, each with `timeout` 600000 (expect 0 failed, and no upgrade-notice timeout in the selftest); then `git restore build/win/nutshell.exe` (the exe is built for real once, after the final review). Write logs as `*.log` inside the worktree.

- [ ] **Step 7: Commit** `feat(paste): right-click pastes once held` with the `Models:` line and trailer.
