# Mouse reporting: design

**Date**: 2026-12-04
**Status**: approved by the maintainer on 2026-12-04 ("sounds great, please proceed")
**Follows**: `2026-09-23-special-keys-design.md` §5, which left mouse reporting to its own spec

## 1. Why

Programs on a server get the mouse in Windows Terminal (with Windows' `ssh.exe`) and do
not in Nutshell. You can click in htop, scroll inside vim, tmux and Claude Code, and pick
menu items in Midnight Commander there; in Nutshell the mouse only selects text, and the
wheel only scrolls Nutshell's own history, so in vim or less it does nothing at all. The
maintainer asked for parity on 2026-12-04, after comparing Nutshell with Windows'
`ssh.exe`. A log from that week shows Claude Code asking for modes 1000, 1002, 1003 and
1006 in one request, all ignored.

## 2. Goals

- A program that asks for the mouse (xterm modes 9, 1000, 1002, 1003) gets clicks,
  releases, drags, motion and the wheel, in SGR encoding (1006) when it asks for it and in
  xterm's default encoding otherwise.
- Holding **Shift** gives the mouse back to Nutshell: select, copy, Shift-extend, and
  right-click paste work exactly as today, and the wheel scrolls Nutshell's history.
- On the alternate screen, a program that has not asked for the mouse (less, man,
  `git log`) gets Up/Down arrow keys from the wheel, as Windows Terminal does.
- One mechanism for SSH, telnet and the local shell.
- A private-mode request with several modes (`ESC[?1000;1006h`) sets every one of them.

## 3. Non-goals

- Focus events (mode 1004), SGR pixel coordinates (1016), highlight tracking (1001),
  and the extra buttons (back/forward, xterm buttons 8-11). They stay ignored.
- The UTF-8 (1005) and urxvt (1015) encodings. They are tracked as ignored: a program that
  sets only one of them gets the default encoding, which is what a terminal without them
  does.
- A setting to turn mouse reporting off. Shift covers "let me select", as in Windows
  Terminal and xterm. (Maintainer-approved design point 5.)
- A different pointer shape while a program has the mouse. The terminal shows the arrow
  pointer today and keeps it. (My call: no state to show it in, nothing asked for.)
- Clickable links. Nutshell has none.

## 4. Anti-goals

- Selection must never become harder when no program has asked for the mouse. With every
  mouse mode off, every mouse action behaves byte for byte as in v1.3.10, with one
  intended exception: the wheel on the alternate screen sends arrow keys (goal 3), where
  v1.3.10 did nothing.
- A stuck button: a program must never be left believing a button is down after the
  user has released it, whatever happened to the capture in between.
- Mouse modes must not outlive the program that set them across a reconnect or a terminal
  reset, or the shell prompt that follows would receive mouse bytes as typed text.

## 5. Approaches

1. **Pure decision and encoding module in `src/core`, window routes messages to it**
   (chosen). Mode state lives in the `Terminal`; a new `src/core/mouse_report.{c,h}`
   decides, for each mouse message, whether it is Nutshell's or the program's, and
   produces the bytes. `window.c` only translates Win32 messages into its calls and sends
   the bytes through the existing `session_send_bytes`. All the rules are covered by the
   native suite, which is the only place mouse logic can be tested on `automaton` (no
   wintest drives the terminal's mouse today).
2. **Everything in `window.c`'s mouse handlers.** Fewer files, but `src/ui` is not in the
   native test build (CLAUDE.md, `NON_TEST_SRCS`), so the encoding, the Shift rule and the
   stuck-button rule would only be testable through the Windows harness. Rejected.
3. **Implement only 1000/1002 with SGR.** Smaller, but htop and mc use 1003 or the default
   encoding in some builds, and Claude Code asks for 1003. Rejected as not reaching parity.

## 6. Design

### 6.1 Terminal state (`src/term`)

- `handle_private_mode` (`src/term/parser.c`) acts on **every** parameter of a `?...h/l`
  request, not only the first. This also fixes `ESC[?12;25h` and `ESC[?1049;25l`
  (the Open item from the PR #133 review; remove that half of it from the notes).
- New state in `Terminal`, beside `bracketed_paste_mode`, as a struct owned by the core
  module (`MouseModes`):
  - **tracking**: none, X10 (9), normal (1000), button-event (1002), any-event (1003).
    One value, last set wins; resetting **any** of 9, 1000, 1002 and 1003 turns tracking
    off, whichever is current (xterm's `set_mousemode`, as recalled by the builder check,
    not checked against xterm's source). My call after the builder check: a program that
    sets `?1003h` and resets only `?1000l` on exit must not leave motion reports typing
    into the shell prompt (anti-goal 3). VTE and Windows Terminal keep a flag per mode
    instead; that is not followed.
  - **sgr** (1006), **utf8** (1005) and **urxvt** (1015) as separate flags. Only `sgr`
    changes the bytes in this change.
  - **alt_scroll** (1007), **on by default**; `ESC[?1007l` turns it off.
- Cleared to the defaults (tracking none, encodings off, alt_scroll on) by `term_init`,
  `term_reset` (ESC c) and on every reconnect of the same `Terminal`
  (`window.c` reconnect path, about lines 2946-2975). Leaving the alternate screen does
  not clear them (xterm does not).

### 6.2 Who gets each mouse action

Evaluated on every mouse message over the terminal area (the tab strip, scrollbar, AI
panel and splitter keep their own handling, unchanged). "Reporting" means tracking is not
none **and** the view is live (`scrollback_offset == 0`); while the user has scrolled
back into history the mouse is Nutshell's, so the history can be selected and scrolled.

| Action | Reporting, Shift up | Reporting, Shift down | Not reporting |
|---|---|---|---|
| Left/middle/right press, release | to the program | Nutshell, as today | Nutshell, as today |
| Double/triple click | each press to the program | Nutshell's word/line select | Nutshell |
| Motion | to the program per mode (6.3) | Nutshell's drag | Nutshell's drag |
| Wheel | to the program, one event per notch | Nutshell's history | see below |
| Ctrl+wheel | zoom, as today (never sent) | zoom | zoom |
| Horizontal wheel | to the program (buttons 66/67) | ignored | ignored |

Wheel when not reporting: on the alternate screen with `alt_scroll` on, Up or Down arrow
keys, `term_wheel_lines()` many per notch (the same count the history scroll uses), in
the cursor-key form DECCKM selects (`CSI A`/`SS3 A`), through `key_encode()`. Otherwise
Nutshell's history, as today.

Ctrl and Alt with a reported press or motion are sent as the protocol's modifier bits
(Ctrl 16, Meta 8). Shift is never sent: Shift means Nutshell. Alt+drag block selection
needs Shift+Alt while a program has the mouse. (Approved design point 2.)

### 6.3 What is sent

Coordinates are 1-based cells, from `selection_pixel_to_cell()` (clamped to the grid, so a
press in the margin or a captured drag outside the window reports the nearest edge cell).
Button codes: left 0, middle 1, right 2; wheel up 64, down 65, left 66, right 67; motion
adds 32; modifier bits as above.

- **X10 (9)**: presses only (wheel notches count as presses), no modifier bits, no
  release, no motion.
- **Normal (1000)**: presses, releases, wheel.
- **Button-event (1002)**: as 1000, plus motion while any button is held, only when the
  cell changes. The motion event carries the lowest-numbered held button.
- **Any-event (1003)**: as 1002, plus motion with no button held (button code 3 + 32),
  only when the cell changes.
- **SGR (1006 set)**: `CSI < b ; x ; y M` for a press or motion, `CSI < b ; x ; y m` for a
  release, where a release carries the released button's own code. The wheel has no
  release.
- **Default encoding**: `CSI M` followed by three bytes `32+b`, `32+x`, `32+y`; a release
  is button 3. A press, motion or wheel event whose column or row is above 223 is not sent
  (it cannot be encoded); a release is sent at 223, so the program never keeps a button down.

### 6.4 Capture and stuck buttons

- A reported press takes the mouse capture (`SetCapture`), as the selection drag does, so
  its release arrives even outside the window.
- The module keeps which buttons it has reported down. When the capture is lost while a
  reported button is down (`WM_CAPTURECHANGED`, a tab switch, the window losing
  activation, the session closing), it sends a release for each such button at the last
  reported cell, then forgets them.
- A release whose press was not reported (the press was Nutshell's, for example because
  Shift was down) is not reported; a press reported without Shift whose release comes with
  Shift down is still reported. The decision follows the press. Any release clears its
  button, whether or not bytes go out.
- Tracking turned off while a button is reported down: forget the buttons, send nothing.
- `session_send_bytes` writes to the active session and snaps its view live, so on a tab
  switch the releases for the old tab go out before the active session changes, or
  through a variant that takes the session explicitly.
- Shift, Ctrl and the buttons are read from the message's `wParam` (`MK_SHIFT`,
  `MK_CONTROL`), as the existing handlers do, so the harness's posted clicks work; Alt from
  `GetKeyState(VK_MENU)`. A reported Alt+click still calls `alt_tap_mouse_press`, so the
  Alt release that follows does not open the menu bar.

### 6.5 Local shell (ConPTY)

Same code path: the bytes go to the pseudoconsole's input. The special-keys spec says
ConPTY turns SGR mouse input into console mouse records and asks the terminal for mouse
modes when a console program wants the mouse; that is not measured. The builder adds a
probe in `tests/test_local_pty.c` (it runs under Wine in `make wintest`) that records
whether ConPTY forwards `?1000h`/`?1003h`/`?1006h` for a program that enables mouse input,
and the Windows test log covers the real check (Midnight Commander or `edit` in WSL, and a
PowerShell console program). If ConPTY does not forward it, the local shell simply never
enters reporting; nothing special is coded for it.

Telnet needs nothing extra: `telnet_session.c` already doubles IAC (a 255 byte in the
default encoding is safe) and every encoded byte is 32 or above, so CR handling cannot
touch it.

### 6.6 Visible to the user

- The keyboard shortcuts sheet and README's generated block (`src/core/shortcuts.c`,
  compared byte for byte by `tests/test_shortcuts.c`) gain rows for Shift+drag/click/wheel
  "when a program has the mouse" and for the wheel's arrow keys in less and man; the
  existing "Right-click: Paste" and "Wheel" rows say they apply when no program has the
  mouse or with Shift.
- No setting, no dialog, no notice.

### 6.7 Debug log

Mode changes are logged as term events (tracking, encoding, alt_scroll, old and new
values) at debug; each reported event at trace with its kind, button, cell and the bytes
sent. Mouse positions are not secret; no content flag needed.

## 7. Tests

- Native (`tests/test_mouse_report.c`, new): mode set/reset rules including last-set-wins
  and resetting a non-current mode turning tracking off; every row of the 6.2 table; every encoding in 6.3,
  including the 223 limit and release codes; motion deduplication per cell; the 6.4
  stuck-button rules; the wheel's arrow keys in both DECCKM states.
- Native parser tests: multi-parameter private modes (`?1000;1006h`, `?12;25h`,
  `?1049;25l`); resets in `term_init`, `term_reset` and the reconnect helper.
- Wine (`make wintest`): the ConPTY probe in 6.5 (records, does not assert forwarding).
- Integration harness (Windows only, not runnable on `automaton`): a case that turns
  modes on with `printf` and reads posted mouse messages back through `cat -v`, for SGR
  and default encoding, a Shift+click that is not reported, and the wheel's arrows in
  `less`.
- `docs/test-log/vX.Y.Z-mouse-reporting.md`: htop, vim with `set mouse=a`, tmux with
  `set -g mouse on`, mc, Claude Code, less and man scrolling, Shift+select in each,
  the local shell checks of 6.5, a reconnect while vim had the mouse.

## 8. Left to the builder

- The module's exact API and struct layout, and how `window.c`'s handlers call it.
- How the reconnect path reaches the reset (a `term_` helper or the module's own).
- Where the motion-dedup state lives (module struct per session is expected).
- The debug log's event names, following `dlog` conventions.
- The wording of the new shortcuts rows, in the sheet's existing style.

**Note, 2026-12-05 (maintainer's decision):** the default of `alt_scroll` is changed from on to **off** ("Do nothing"). `do-release-upgrade` re-ran inside GNU screen, which enters the alternate screen (`ESC[?1049h`) without turning mouse tracking on; the wheel's arrow keys landed in screen's `Continue [yN]` prompt and there was no way out. The setting **Settings > Terminal > Mouse wheel in full-screen programs** (`alt_screen_wheel`: "Do nothing" by default, or "Send arrow keys") now sets the starting value of `alt_scroll` at `term_init`, RIS and every reconnect (`mouse_modes_reset(m, default)`); a host's `ESC[?1007h`/`l` still overrides it for the session. Shift+wheel never sends arrows (it was already routed local; on the alternate screen it scrolls nothing, as the alternate screen has no history). Edit > Reset Terminal Modes (`term_reset_modes`) is the way out of any stuck state, and every wheel message that sends arrows is logged as one `ui.wheel.arrows` line with `lines=N` (enough to rebuild what was sent), not one line per key.
