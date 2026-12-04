# Mouse Reporting Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Programs on the server get clicks, drags, motion and the wheel when they ask for xterm mouse tracking; Shift gives the mouse back to Nutshell; the wheel sends arrow keys on the alternate screen when no program has the mouse.

**Architecture:** A pure module `src/core/mouse_report.{c,h}` holds the mode state type, the routing rule (Nutshell's or the program's), the byte encoder and the per-session button tracker. The parser keeps a `MouseModes` in `Terminal` and sets it from every parameter of a private-mode request. `window.c` translates Win32 mouse messages into the module's calls and sends the bytes it returns.

**Tech Stack:** C11, Win32 (MinGW cross-compile), the repo's `test_framework.h` native tests, the PowerShell integration harness.

**Spec:** `docs/superpowers/specs/2026-12-04-mouse-reporting-design.md` (read it; this plan argues from it and does not repeat it).

## Global Constraints

- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Code in `src/core` and `src/term` must compile clean under both; explicit casts for `size_t`/`int`.
- `src/ui/*.c` is not in the native test build. Logic that needs a test goes in `src/core`.
- Every new test function is declared and called in `tests/runner.c`.
- Keep each file's line endings: `src/term/parser.c` and `src/ui/window.c` are CRLF. Check `git diff --stat --ignore-cr-at-eol` equals `git diff --stat` before committing.
- Stage new files by path; read every `??` line of `git status --short`.
- No version bump and no `make release` in any task: the version is bumped and the exe built once, after the final review.
- `make test` passes before every commit (baseline on `main` at v1.3.10: 4,950 run, 0 failed, 3 skipped).
- Commit messages carry a `Models:` line naming the implementing model, then the `Co-Authored-By` trailer for that model.

## Review Focus

1. **A touchpad or high-resolution wheel** (deltas below 120): reported wheel events and arrow keys come one per full notch, from the accumulator, never one per message. Owned by Task 3 (it reuses the tested `term_wheel_lines()`/`edit_scroll_wheel_accum()`; the reviewer checks the call).
2. **A window wider or taller than 223 cells in the default encoding**: the event is dropped, never sent as a wrapped or truncated byte. Test in Task 1 (`test_mouse_encode_default_limit`).
3. **A program that exits without resetting its modes** (crash, `kill -9`): `reset` (ESC c) at the prompt clears them. Test in Task 2 (`test_term_reset_clears_mouse_modes`).
4. **A drag released outside the window**: the release is reported at the clamped edge cell, and exactly one release per reported press. Test in Task 1 (`test_mouse_tracker_release_once`).
5. **A resize while a button is held**: the motion dedup must not compare against a cell from the old grid in a way that drops the first motion after the resize. Test in Task 1 (`test_mouse_tracker_motion_after_forget_cell`).

---

### Task 1: The mouse_report module

**Files:**
- Create: `src/core/mouse_report.h`, `src/core/mouse_report.c`
- Create: `tests/test_mouse_report.c`
- Modify: `tests/runner.c` (declare and call each test)

**Interfaces:**
- Consumes: nothing from other tasks.
- Produces (exact names, used by Tasks 2 and 3):

```c
typedef enum { MOUSE_TRACK_NONE, MOUSE_TRACK_X10, MOUSE_TRACK_NORMAL,
               MOUSE_TRACK_BUTTON, MOUSE_TRACK_ANY } MouseTracking;
typedef struct { MouseTracking tracking; bool sgr, utf8, urxvt, alt_scroll; } MouseModes;

typedef enum { MOUSE_EV_PRESS, MOUSE_EV_RELEASE, MOUSE_EV_MOTION, MOUSE_EV_WHEEL } MouseEvKind;
/* button: PRESS/RELEASE 0 left, 1 middle, 2 right; WHEEL 0 up, 1 down, 2 left, 3 right;
 * MOTION ignored (the tracker supplies the held button). row/col are 0-based, already clamped. */
typedef struct { MouseEvKind kind; int button; bool ctrl, alt; int row, col; } MouseEvent;

typedef struct { unsigned buttons_down; int last_row, last_col; bool have_last; } MouseTracker;
typedef enum { MOUSE_ROUTE_LOCAL, MOUSE_ROUTE_REPORT, MOUSE_ROUTE_ARROWS } MouseRoute;

#define MOUSE_REPORT_MAX 96   /* room for three releases */

void   mouse_modes_reset(MouseModes *m);                 /* NONE, no encodings, alt_scroll on */
bool   mouse_modes_set(MouseModes *m, int mode, bool set);  /* true if mode is one of
                                                        9,1000,1001,1002,1003,1005,1006,1007,1015 */
bool   mouse_reporting(const MouseModes *m, bool live_view);
MouseRoute mouse_route(const MouseModes *m, const MouseTracker *t, const MouseEvent *ev,
                       bool shift, bool alt_screen, bool live_view);
size_t mouse_report_event(MouseTracker *t, const MouseModes *m, const MouseEvent *ev,
                          char *out, size_t cap);
size_t mouse_report_release_all(MouseTracker *t, const MouseModes *m, char *out, size_t cap);
void   mouse_tracker_forget(MouseTracker *t);
```

Rules the code must follow (from the spec, sections 6.1-6.4):
- `mouse_modes_set`: setting 9/1000/1002/1003 sets `tracking`; resetting **any** of those four sets `MOUSE_TRACK_NONE`. 1001 is accepted and ignored. 1005/1006/1015/1007 set or clear their flag.
- `mouse_route`, in this order: Ctrl+wheel is never passed in (window handles zoom), so not handled here. A RELEASE is REPORT exactly when its button's bit is in `t->buttons_down`, else LOCAL. A MOTION is REPORT when `t->buttons_down != 0`; otherwise REPORT only if `mouse_reporting()` and `!shift` and tracking is ANY; otherwise LOCAL. A PRESS or WHEEL with `mouse_reporting()` and `!shift` is REPORT. A WHEEL that is not REPORT is ARROWS when `alt_screen && m->alt_scroll && m->tracking == MOUSE_TRACK_NONE && !shift`, else LOCAL. Everything else LOCAL.
- `mouse_report_event` applies the mode's filter (X10: presses and wheel only, no modifier bits; NORMAL: no motion; BUTTON: motion only with a button down; ANY: all motion), the per-cell motion dedup (`have_last` and `last_row/last_col`), and the bookkeeping (a reported PRESS sets its bit, a reported RELEASE clears it; WHEEL touches no bit). It updates `last_row/last_col/have_last` on every event it sends. Returns 0 when nothing is to be sent.
- Encoding: button codes left 0, middle 1, right 2, wheel up 64, down 65, left 66, right 67; motion +32; Meta (alt) 8; Ctrl 16; Shift is never encoded. A BUTTON/ANY motion with buttons down carries the lowest-numbered held button. SGR: `ESC [ < b ; x ; y M` (press, motion, wheel) or `... m` (release, with the released button's code); x, y 1-based. Default: `ESC [ M` then bytes `32+b`, `32+x`, `32+y` with x, y 1-based; release uses b = 3 (plus modifiers); if x or y > 223, send nothing.
- `mouse_report_release_all`: one release per bit in `buttons_down`, lowest first, at `last_row/last_col`, in the current encoding (nothing for X10, which has no releases; still clears); then clears the bits. With tracking NONE it clears and returns 0.
- `mouse_tracker_forget`: clears bits and `have_last`.

- [ ] **Step 1: Write the failing tests** in `tests/test_mouse_report.c` (feed `MouseEvent` literals, compare bytes with `memcmp` and the returned length). At least these, with these exact values:
  - `test_mouse_modes_defaults`: after reset, tracking NONE, sgr false, alt_scroll true.
  - `test_mouse_modes_last_set_wins`: set 1000 then 1003 → ANY; then reset 1000 → NONE (non-current reset turns off).
  - `test_mouse_modes_unknown`: `mouse_modes_set(&m, 1004, true)` returns false and changes nothing; 1001 returns true, changes nothing.
  - `test_mouse_route_table`: one assert per row of spec 6.2 (reporting/Shift up, Shift down, not reporting; scrolled back with tracking on → LOCAL; release follows the press: press reported then release with shift → REPORT; press not reported then release → LOCAL).
  - `test_mouse_route_wheel_arrows`: alt screen, tracking NONE, alt_scroll on → ARROWS; alt_scroll off → LOCAL; main screen → LOCAL; Shift → LOCAL.
  - `test_mouse_encode_sgr`: left press at row 4, col 9 with SGR → `"\x1b[<0;10;5M"`; its release → `"\x1b[<0;10;5m"`; right press with ctrl → `"\x1b[<18;10;5M"`; wheel down with alt → `"\x1b[<73;10;5M"`.
  - `test_mouse_encode_default`: left press row 0, col 0, no SGR → `"\x1b[M" "\x20\x21\x21"`; release → `"\x1b[M" "\x23\x21\x21"`.
  - `test_mouse_encode_default_limit`: col 223 (x = 224) → returns 0; col 222 (x = 223) → `"\x1b[M\x20\xff\x21"` (6 bytes).
  - `test_mouse_x10_filter`: X10 press → no modifier bits even with ctrl; its release → 0 bytes; motion → 0.
  - `test_mouse_motion_modes`: NORMAL motion with button down → 0; BUTTON motion with left down, new cell → `"\x1b[<32;3;2M"` (row 1, col 2); same cell again → 0; BUTTON motion with no button → 0; ANY motion with no button → `"\x1b[<35;3;2M"`.
  - `test_mouse_tracker_release_once`: press left and middle, `mouse_report_release_all` → two SGR releases (codes 0 then 1) at the last cell, then a second call → 0.
  - `test_mouse_tracker_motion_after_forget_cell`: BUTTON mode, SGR. Left press at (5,5) sent; motion to (5,6) sent; `mouse_tracker_forget`; motion to (5,7) → 0 (no button held any more); left press at (5,7) sent; motion at (5,7) → 0 (same cell); motion to (5,8) → sent.
  - `test_mouse_release_all_tracking_off`: press reported, then tracking reset to NONE, release_all → 0 and bits cleared.

- [ ] **Step 2: Run** `make test 2>&1 | grep -E "FAIL|error|Tests Run"`. Expected: the build fails (no `mouse_report.h`) or the new tests FAIL.

- [ ] **Step 3: Implement** `src/core/mouse_report.h` and `.c` with the interface and rules above. `snprintf` for SGR; bounds-check `cap` before each write (return 0 if it does not fit).

- [ ] **Step 4: Run** `make test 2>&1 | tail -1`. Expected: `Tests Run: N, Failed: 0, Skipped: 3` with N above 4,950. Also `make test SAN=1 2>&1 | tail -1` (0 failed) and `make lint-gate` (exit 0).

- [ ] **Step 5: Commit** the three new files and `tests/runner.c`: `feat(mouse): encoder and routing rules for xterm mouse reporting`.

---

### Task 2: Mouse modes in the terminal

**Files:**
- Modify: `src/term/term.h` (field `MouseModes mouse;` beside `bracketed_paste_mode`, `#include "mouse_report.h"`; declare `void term_reset_mouse(Terminal *term);`)
- Modify: `src/term/buffer.c` (`term_init` about line 117 and `term_reset` about line 542 call `mouse_modes_reset`; define `term_reset_mouse`)
- Modify: `src/term/parser.c` (`handle_private_mode`, about lines 430-442)
- Modify: `tests/test_term_escapes.c`, `tests/runner.c`
- Modify: `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md` (the Open item "Parser gaps found in the review of PR #133": drop its `handle_private_mode` clause, which this task fixes)

**Interfaces:**
- Consumes: Task 1's `MouseModes`, `mouse_modes_reset`, `mouse_modes_set`.
- Produces: `Terminal.mouse` (a `MouseModes`), `void term_reset_mouse(Terminal *term)` (calls `mouse_modes_reset(&term->mouse)` and logs it), used by Task 3.

- [ ] **Step 1: Write the failing tests** in `tests/test_term_escapes.c`:
  - `test_term_private_mode_multi_param`: `"\x1b[?25l"` then `"\x1b[?12;25h"` → `cursor.visible` true; `"\x1b[?1049;25l"` after `?1049h` and `?25h` → alt screen off and cursor hidden.
  - `test_term_mouse_modes_from_parser`: `"\x1b[?1000;1006h"` → tracking NORMAL, sgr true; `"\x1b[?1003h"` → ANY; `"\x1b[?1000l"` → NONE; `"\x1b[?1007l"` → alt_scroll false.
  - `test_term_reset_clears_mouse_modes`: after `"\x1b[?1003;1006h\x1b[?1007l"`, feeding `"\x1bc"` → tracking NONE, sgr false, alt_scroll true.
  - `test_term_reset_mouse_helper`: after `?1002;1006h`, `term_reset_mouse(t)` → defaults; `cursor.visible` and `bracketed_paste_mode` untouched.
  - `test_term_alt_exit_keeps_mouse_modes`: `?1049h`, `?1000h`, `?1049l` → tracking still NORMAL.

- [ ] **Step 2: Run** `make test 2>&1 | grep -E "FAIL|error|Tests Run"`. Expected: the new tests FAIL (or the build fails on `term_reset_mouse`).

- [ ] **Step 3: Implement.** `handle_private_mode` loops `i` over `0 .. csi_param_count-1` (one pass with param 0 when the count is 0) and applies the existing cases per value; values the switch does not know go to `mouse_modes_set(&term->mouse, v, set)`. When the tracking, sgr or alt_scroll value changes, log once per request with `DLOG(DLOG_TERM, DLOG_DEBUG, term->log_id, "term.mouse_mode", ...)` in the style of the existing `term.clear` event, naming old and new tracking, sgr and alt_scroll.

- [ ] **Step 4: Run** `make test 2>&1 | tail -1` (0 failed), `make test SAN=1 2>&1 | tail -1` (0 failed), `make fuzz-run` (exit 0; the parser is fuzzed).

- [ ] **Step 5: Commit** the changed files: `feat(term): track mouse modes and apply every private-mode parameter`.

---

### Task 3: Route the window's mouse messages

**Files:**
- Modify: `src/ui/window.c`: the `Session` struct (about line 200, beside `wheel_accum`): add `MouseTracker mouse;`. Handlers: `WM_MOUSEWHEEL` (about 6435), `WM_RBUTTONDOWN` (6472), `WM_LBUTTONDOWN/DBLCLK` (about 6498), `WM_MBUTTONDOWN/DBLCLK` (6543), `WM_MOUSEMOVE` (6567), `WM_LBUTTONUP` (6593), `WM_MBUTTONUP` (6603), `WM_CAPTURECHANGED` (6608), `WM_KILLFOCUS` (6427), `WM_ACTIVATEAPP` (6360); add `WM_RBUTTONUP` and `WM_MOUSEHWHEEL`. Tab switch `on_tab_select` (about 1190). Reconnect (about 2946-2975). `session_send_bytes` (about 3986).
- Modify: `src/core/shortcuts.c` rows at about lines 94-100, and README.md's generated block (regenerate with the recipe in `tests/test_shortcuts.c` around line 318).
- Modify: README.md's prose (the maintainer asked on 2026-12-04 for the README to be updated): the **Features** list (about line 32) gains a line for mouse reporting; **Terminal** (about line 106) gains a bullet for xterm mouse tracking (modes 9, 1000, 1002, 1003, SGR 1006); a new `#### Mouse in programs` subsection after **Scrolling** says which programs get the mouse (htop, vim with `set mouse=a`, tmux with `set -g mouse on`, mc, Claude Code), that Shift gives it back for select, paste and scroll, that the wheel sends arrow keys in less and man, and that `reset` clears a mode a crashed program left on; the **Scrolling** "Mouse wheel" bullet and the **Text Selection** bullets say they apply when no program has the mouse, or with Shift. Plain prose in the README's existing style.
- Modify: `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md` lines about 1040 and 1104, which list mouse reporting as still to do: say it is built in this change.

**Interfaces:**
- Consumes: Task 1's whole interface; Task 2's `Terminal.mouse` and `term_reset_mouse`. Existing: `selection_pixel_to_cell` (`src/core/selection.h:39`), `term_wheel_lines` and `edit_scroll_wheel_accum` (`src/core/edit_scroll.h`), `session_send_key(hwnd, NSK_UP/NSK_DOWN, 0, 0)`, `alt_tap_mouse_press(&g_alt_tap)`.
- Produces: nothing later tasks call.

Behaviour (spec 6.2-6.4, plus one call made while planning):
- Build each `MouseEvent` from the message: cell via `selection_pixel_to_cell(x - g_left_margin, y, char_w, char_h, g_tab_height, rows, cols, ...)` exactly as the selection handlers compute it; `shift` and `ctrl` from `wParam` (`MK_SHIFT`, `MK_CONTROL`); `alt` from `GetKeyState(VK_MENU) & 0x8000`. `alt_screen` is `term->alt_screen_active`; `live_view` is `term->scrollback_offset == 0`.
- **REPORT**: send `mouse_report_event`'s bytes with a new `static void session_send_bytes_to(HWND, Session *, const char *, size_t)` (the body of today's `session_send_bytes`, for a given session; `session_send_bytes` becomes a call to it with `g_active_session`). A reported press takes `SetCapture(hwnd)` and calls `alt_tap_mouse_press(&g_alt_tap)` when Alt is down. Release capture when `buttons_down` returns to 0. Trace-log each sent event (`DLOG(DLOG_TERM, DLOG_TRACE, ..., "term.mouse_tx", ...)` with kind, button, row, col, len).
- A REPORT route whose `mouse_report_event` returns 0 bytes (a filtered motion, an event past the default encoding's 223 limit) is swallowed: it does not fall through to the local handling.
- **LOCAL**: today's code path, unchanged, with one exception (my call while planning, the spec's 6.2 says "Nutshell, as today"): while `mouse_reporting()` is true, a Shift+left press behaves as a plain left press does when not reporting (starts a selection, counts clicks), because today's Shift+left "extend" would otherwise make a fresh selection impossible while a program has the mouse; Shift+middle still extends.
- **ARROWS**: `term_wheel_lines()` with the same notch size and lines per notch the history scroll uses, sign giving Up or Down, that many `session_send_key(hwnd, NSK_UP or NSK_DOWN, 0, 0)` calls.
- **Wheel REPORT**: one `MOUSE_EV_WHEEL` per full notch from the same accumulator (`s->wheel_accum`); Ctrl+wheel keeps zoom and never reaches the module. `WM_MOUSEHWHEEL` (buttons 2 left / 3 right) is reported when the route is REPORT, ignored otherwise.
- **Releases on loss**: `WM_CAPTURECHANGED` while `buttons_down != 0`, `WM_KILLFOCUS`, `WM_ACTIVATEAPP` with `wParam == FALSE`, closing a session, and `on_tab_select` before `g_active_session` changes: call `mouse_report_release_all` and send its bytes to that session with `session_send_bytes_to`.
- **Reconnect**: call `term_reset_mouse(s->term)` and `mouse_tracker_forget(&s->mouse)` beside `session_close_io(s)`.
- Shortcuts rows (wording in the sheet's style, the content fixed): Drag/Right-click/Wheel rows say "when no program has the mouse, or with Shift"; add "Shift+drag, Shift+click, Shift+wheel" — "Select, paste and scroll when a program has the mouse"; add "Wheel in less, man" — "Arrow keys, on the alternate screen".

- [ ] **Step 1: Update** `tests/test_shortcuts.c`'s expectations only if it pins row counts or text (read it first); regenerate README's block after Step 3. No new native test: this task is `src/ui` (the logic it calls is Task 1's).
- [ ] **Step 2: Implement** the behaviour above in `window.c` and the rows in `shortcuts.c`.
- [ ] **Step 3: Verify the build.** On `automaton`: `make -j3 release 2>&1 | grep -E "error|warning" ; echo $?` shows no error or warning (do not commit the exe); then `git restore build/win/nutshell.exe`. `make test 2>&1 | tail -1` (0 failed, the README block matches). `xvfb-run -a make wintest 2>&1 | grep -E "^Tests Run"` (0 failed). `make selftest-wine` (PASS).
- [ ] **Step 4: Commit** `window.c`, `shortcuts.c`, `README.md` (generated block and prose) and the notes: `feat(ui): send the mouse to programs that ask for it; Shift keeps it`.

---

### Task 4: ConPTY probe and the harness case

**Files:**
- Modify: `tests/test_local_pty.c` (beside `record_fullscreen`, about lines 486-546)
- Create: `tests/integration/cases/91-mouse.ps1`
- Modify: `tests/integration/README.md` (case table, beside the `90-keys` rows)

**Interfaces:**
- Consumes: Task 3's behaviour (through the real exe); harness helpers `Send-NutshellDrag`, `Start-NutshellCatV`, `Stop-NutshellCatV`, `Get-NutshellKeysRegion` (`tests/integration/NutshellIT.psm1`).
- Produces: nothing.

- [ ] **Step 1: ConPTY probe.** Add `record_mouse_modes` to `tests/test_local_pty.c`: spawn a child under ConPTY that enables console mouse input (`SetConsoleMode` with `ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS`, without quick-edit), read what ConPTY writes, and print whether `?1000h`, `?1002h`, `?1003h` and `?1006h` appear. It records, it does not assert (Wine and Windows differ; the spec's 6.5). Run `xvfb-run -a make wintest 2>&1 | grep -iE "mouse|Tests Run"` and put the recorded line in the commit message.
- [ ] **Step 2: Harness case** `91-mouse.ps1`, in `90-keys.ps1`'s style, each starting `cat -v` after a `printf` that sets the modes: (a) `?1000;1006h`, a posted left click → exactly one `^[[<0;` press and one `...m` release; (b) `?1000h` only → `^[[M` followed by three bytes; (c) `?1000;1006h`, a click posted with `MK_SHIFT` → no `^[[<`; (d) in `less` on a 200-line file with no mouse mode, a posted wheel notch down → the view moved (read the first visible line). It cannot run on `automaton` (no `pwsh`); say so in the commit message.
- [ ] **Step 3: Run** `make test 2>&1 | tail -1` (0 failed) and `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed).
- [ ] **Step 4: Commit**: `test(mouse): ConPTY mouse-mode probe and harness cases`.

---

After Task 4: the final whole-branch review (Fable 5.2, the tasks having been reviewed by Opus 5.5), its fix wave, then once: version bump, `make clean && make release`, the exe, `docs/test-log/vX.Y.Z-mouse-reporting.md` (spec section 7's list), and the gate.
