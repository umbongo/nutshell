# AI command marker: telling AI-sent command lines from typed ones

*The command level called Unknown here is called Sensitive since v1.3.57.*

**Date**: 2026-12-05
**Status**: Approved by the maintainer on 2026-12-05 (merge of PR #142). The design decisions
were made unattended by the designer (claude-opus-5-5) at the maintainer's request of
2026-12-05 and are labelled **Call**; the maintainer's four answers are in the section
"Maintainer's decisions, 2026-12-05" at the end, and where one differs from a Call the text
follows the maintainer. Line numbers are as of v1.3.13; the plan
(`docs/superpowers/plans/2026-12-12-ai-command-marker.md`) carries a code map for v1.3.23.
**Replaces**: `2026-09-25-ai-command-origin-marker-design.md` (kept for its history). This
spec answers its seven open questions, re-grounds it against `main` at v1.3.13 (`289f5ca`),
and adds what the 2026-09-25 draft lacked: a lifecycle that keeps a mark from ever claiming a
line the AI did not send.
**Asks for**: an external reviewer's "clear UI signifiers for AI-suggested commands vs
user-typed commands" (notes, Open list).
**Builds on**: `2026-12-05-conpty-anchor-design.md` (top anchoring, v1.3.13),
`2026-10-19-conpty-resize-probe-report.md` (the Windows ConPTY repaint bytes),
`2026-12-05-wide-characters-design.md` (merged, v1.3.19),
`2026-09-07-design-system-foundation-design.md`.
**Branch**: `feat/ai-command-marker`, cut from `main` at v1.3.23 (`d54d99f`), after
`feat/wide-chars` (v1.3.19) and `feat/terminal-ssh-batch` (PR #138) merged. It takes the next
free patch version.

---

## 1. Problem

`execute_command()` (`src/ui/ai_chat_dispatch.c:640-690`) writes an optional Ctrl+E Ctrl+U,
the command and `\r` through `io->write`. It is still the only place AI text reaches a
session: the other write in the file (`:858`) is the Ctrl+C a cancel sends. Both paths that run
commands, `[EXEC]` cards and the `run_command` tool, go through it. Once the bytes leave,
nothing records who typed them. The echo comes back from the shell like any other output, so
in the terminal and its scrollback an AI-sent command looks exactly like a typed one. With
Auto-approve on, a command runs with no card to approve, and finding out later what the
assistant did means cross-reading the chat panel.

## 2. Goals, non-goals, anti-goals

- **Goal**: a bar in the terminal's left margin beside every row of a command line the AI
  sent, in the live screen and in scrollback. It survives scrolling, resize, the alternate
  screen and a reconnect. It works in SSH, telnet and local (ConPTY) sessions alike.
- **Goal**: the bar explains itself. Hovering it shows a tooltip, and the README has a legend
  line.
- **Non-goals (v1)**: marking the command's output; a link from the bar back to the chat
  card; telling the model which rows are its own; a different look for approved and unattended
  runs; a marker in session logs or in copied text; a setting to turn it off.
- **Anti-goal, the one that shapes the design**: **never put a bar beside a line the AI did
  not send.** A false bar on a line the user typed is worse than no bar: it would teach the
  user to distrust the signal. Where the design has to choose, it loses a bar (it
  under-marks) rather than mis-attribute one.
- **Anti-goal**: no cost to the terminal when the assistant is not used. No column of the
  grid is taken, so `cols` and the PTY size are unchanged, `sizeof(TermRow)` does not grow, and
  nothing runs per byte beyond one compare on auto-wrap.

## 3. Constraints found on `main` (v1.3.13)

- **The cursor row is the echo row.** The dispatcher sends only when `term_at_prompt()` holds,
  the terminal has been quiet for `PROMPT_QUIET_MS` (400 ms, `ai_chat_internal.h:160`) and no
  echo is awaited (`ai_chat_dispatch.c:1102-1104`). A shell with no clear-line prefix (cmd,
  PowerShell) must also pass `term_at_unambiguous_prompt()`. The dispatcher and
  `term_process()` both run on the UI thread, so a stamp made in `execute_command()` lands
  before any echo byte, with no locking. The stamp goes right beside the existing
  `runcmd_capture_start()` call (`:672`), the same "this command starts here" instant.
- **`TermRow`** (`src/term/term.h`, v1.3.23) is `cells, width, len, dirty, wrapped, wide_pad,
  gen, marks`: 40 bytes on x64 (Linux and MinGW alike), with 5 bytes of padding between
  `wide_pad` (offset 18) and `gen` (offset 24). A `uint16_t` at offset 20 fits for free.
- **Name clash**: in the wide-characters design, "marks" means combining marks
  (`TermMarks`, "the mark store"). This feature's field and functions are therefore called
  **origin** (`TermRow.origin`, `term_origin_*`). Only the user-facing text says "marker".
- **Reflow** (`term_reflow_buffer`, `src/term/buffer.c:192-466`) is one two-pass walk with
  two anchor modes. **Top mode** (local shells, and Windows SSH servers when the profile's
  Resize setting allows it) treats the old screen's top row as unwrapped. This splits a logical
  line that straddles it (conpty-anchor spec 3.3). An origin rule keyed on "the logical line's
  head row" would drop the second half's bar, so the rule here is per source row (section 6).
- **ED 3** (`feat/terminal-ssh-batch`, `term_clear_scrollback()`) frees the history rows and
  moves the screen rows in place. Anything stored *in* the row goes with it for free. A side
  table keyed by line number would need pruning.
- **The margin** is `g_left_margin = ns_scale(TERM_LEFT_MARGIN = 6, dpi)` (`window.c:105`,
  `:4998`). `WM_PAINT` fills it with `defaultBg` after `renderer_draw()` on every paint
  (`:6428-6432`), outside the display-buffer shadow. Every terminal invalidate covers the full
  width (`invalidate_terminal_why`, `:708`). So the margin is redrawn whenever a dirty row
  triggers a repaint, and it needs no dirty tracking of its own. The paint is not
  double-buffered, so painting the bar over the fill would flicker. Section 8 avoids that.
- **Optional-features rule**: the marker adds no DLL, no network destination and no device,
  so it is not an optional feature and has no switch. Nothing new is stamped while the
  assistant is off, because only the dispatcher stamps. Bars already in the screen and the
  scrollback stay visible after the assistant is switched off (maintainer's decision 3).

## 4. Approaches

**A. A per-row origin id stamped at write time, with stale bars accepted** (the 2026-09-25
draft). This is cheap and simple. Its known flaw breaks the anti-goal. A program that rewrites
primary-screen rows in place (a ConPTY repaint the model lays out differently, a prompt
redraw, cursor-addressed output) leaves the id on a row whose text has changed. The bar then
sits beside text the AI never sent. The draft's open question 2 is this flaw.

**B. The same per-row id, plus a lifecycle and a fingerprint (chosen).** An id is *open* while
its command is being echoed and run. During that time it follows auto-wrap and is spared by
the erases a line editor uses to redraw. When the dispatcher sees the next prompt, it *seals*
the id. The seal checks that the marked rows really show the command, then records a 32-bit
fingerprint of their non-blank text. At paint time a sealed run is drawn only if its rows still
have that fingerprint. Rows that were overwritten with other text lose the bar. Rows rewritten
with the same text (ConPTY's resize repaint, a reflow, PSReadLine re-colouring) keep it. This
costs about one small module in `src/core`, 512 bytes per terminal and a hash of each visible
marked run per paint.

**C. A side table keyed by absolute line number**, like `RunCmdCapture.start_line`
(`src/core/run_command.h:112`). The rows carry nothing. Rejected: every committed reflow
renumbers lines (`epoch`, `reflow_seq`), so either every resize drops every bar or the table
has to be rewritten inside the reflow walk, which is approach B's work done out of place.
Matching the echoed text as it streams (a per-byte state machine) and shell integration
(OSC 133) were rejected too. The first is the fragility the draft already rejected. OSC 133
says where commands are, not who typed them, and few shells send it.

**Pick: B.** It is the only approach that meets the anti-goal, and it keeps A's cost profile.
The fingerprint also answers both ConPTY questions (section 7) without a re-derivation step.

## 5. The lifecycle (core: `src/core/term_origin.{c,h}`, native-built)

```c
/* term.h: in TermRow (padding, sizeof unchanged)        */ uint16_t origin;   /* 0 = none */
/* term.h: in Terminal                                    */
uint16_t origin_next;                 /* next id, never 0, wraps 65535 -> 1 */
uint16_t origin_open;                 /* the id being echoed/run, or 0 */
uint16_t origin_pre;                  /* the stamp position: counted cells left of the cursor */
int      origin_ncp, origin_len;      /* first kept codepoints; all counted codepoints */
uint32_t origin_cp[16];               /* the command's first 16 counted codepoints */
uint64_t origin_hash;                 /* SipHash-2-4 of all of them (final review of 2026-12-12) */
uint8_t  origin_key[16];              /* the print key, random per terminal (term_init) */
struct { uint16_t id; uint32_t count; uint64_t print; } origin_seals[1024];   /* slot = id % 1024 */

uint16_t term_origin_stamp(Terminal *t, const char *cmd); /* see 1 below */
void     term_origin_seal(Terminal *t); /* see 3: no text, the stamp's shape */
int      term_origin_view_runs(const Terminal *t, TermOriginRun *out, int max); /* 4 */
```

1. **Stamp** (`execute_command()`, beside `runcmd_capture_start()`): close any open id first
   (without approval, rule 3 below), then give the cursor row a fresh id and make it
   `origin_open`. The open-stamp state keeps the stamp column (the counted cells left of the
   cursor), the command's counted length, a 64-bit keyed hash of all its counted codepoints
   and its first 16 (final review of 2026-12-12).
   Mark the row dirty. Return 0 and stamp nothing on a NULL terminal, on the alternate
   screen, or with the cursor off the screen.
2. **While open**: an auto-wrap (`term_put_char()`, `parser.c:108-130`) gives the new row the
   open id **only when the row it wrapped from carries the open id**. Any other wrap leaves
   the target's id alone. The draft's rule copied the id on every wrap. That spread or erased
   bars whenever a repaint wrapped one row into another. Erases are described in section 6.
3. **Seal** (the dispatcher, wherever it marks an entry completed, `ai_chat_dispatch.c:1128`
   and `:1288`, and in `ai_chat_dispatch_cancel()` (`:798`) for the in-flight entry): find
   the run by scanning up from the cursor through the live part. The **check** (exact equality,
   final review of 2026-12-12; see rule 4 below): the run's counted cells must be the stamp's
   prompt cells and then exactly the command. If not, the line on screen is not the command
   that was sent. If so, store the **print** of the run (SipHash-2-4 under the terminal's key
   over every codepoint other than 0 and U+0020, row by row) and the count of those cells.
   Then `origin_open = 0`. **Rules of the review of 2026-12-12**, under the governing rule that a
   bar never appears beside text the AI did not send (a lost bar is accepted, a wrong one is
   not):
   - **Run (1)**: its top row plus only the contiguous rows below it that carry the id and are
     wrap continuations (`TermRow.wrapped`), in the seal and in the paint query. ED 0/1 clear
     the id on the rows below/above the cursor even when open, and a continuation row erased
     whole loses an open id; a redraw that wraps again carries it back.
   - **Nothing unverified stays (2, 3)**: when the run is not found (the cursor moved above
     it), when the check fails, or when the seal has no command (`cmd == NULL`, including the
     close by a later stamp), the id is removed from every primary-ring row (one pass per
     command); when the check passes, from the rows outside the accepted run.
   - **Where the echo is, and exactly what (4)** (final review of 2026-12-12): the check is
     equality, never "contains". The run's counted cells (blanks, U+0020 and wide-cell
     continuations skipped, as the print counts them) must number `origin_pre` on the top row
     (the prompt, still there and unshifted: its cells are compared as well, by a keyed hash the
     stamp stored, `origin_pre_hash`), then be exactly the command: the same count
     (`origin_len`) and the same hash of every counted codepoint (also compared one by one
     with the kept first 16). Nothing may follow the command and nothing may be skipped. There
     is no fallback: a line the editor redraws shifted (a transient prompt) loses its bar. The
     prompt text alone never passes. This applies to an open run at paint time and at the seal
     alike. The seal reads the stamp's stored shape (`origin_len`, `origin_hash`, the kept
     codepoints), never text handed in again, so a command of any length keeps its bar and a
     host that echoes only a head of it gets none (Fable review of f047c8b, F1, F2). The
     run's print and the command's shape both hash each cell's combining marks (a sentinel,
     then each mark in order, after its cell), so an honest echo of a command with marks
     matches and a mark the AI did not send does not. The prompt hash does not cover marks:
     a mark on a prompt cell, or on a blank before the command's first cell, refuses.
   - **Sealed ids and erases (5)** (final review of 2026-12-12): on a row with a sealed (not
     open) id, any erase that removes at least one counted cell clears the id (EL, ED, ECH,
     and the cells ICH and DCH push or pull, a wide pair cut counting whole); so does a
     character write that changes a cell's codepoint (and any insert-mode write, which also
     clears it, and a combining mark attached). A write of the same codepoint to the same cell (a ConPTY repaint
     of identical text), and an erase that removes only blanks, keep it. A row erased whole
     loses a sealed id as before (EL 2, EL 0 from column 0, EL 1 over the whole written row,
     the cursor row of ED 0/1 when erased whole). The parser's cost is one compare of
     `row->origin` against zero per stored character.
   - **No run without a live seal (3)** (final review of 2026-12-12): the table holds 1024
     slots of 16 bytes each, 16 KiB per terminal. A seal that overwrites a slot clears the
     evicted id from every row of the ring (one pass, once per eviction), and a stamp clears
     its fresh id from any old row that still carries it (ids wrap at 65535). The paint query
     draws no run whose slot does not hold its id (a hook or erase that clears one row of a
     sealed run also zeroes that id's slot, so a reflow cannot bring it back, F3): history rows change on reflow, so a run is
     never drawn unchecked, in history or on screen. A reflowed run that no longer matches its
     print shows no bar.
   - **A keyed print (1 of the key rule)** (final review of 2026-12-12): the print and the
     command's hash are SipHash-2-4 (`src/core/siphash.c`, tested against the reference
     vectors) under a 16-byte key drawn per terminal in `term_init()` from `ns_random_bytes()`
     (`src/core/ns_random.c`: RtlGenRandom on Windows, `/dev/urandom` elsewhere). The seal
     also stores the counted-cell count. An unkeyed 32-bit FNV-1a had a collision found in
     0.6 s, enough for hostile output to keep a bar beside other text.

4. **Paint query**: the runs on the view as scrolled (`term_view_to_logical()`), each with its
   first and last view row and whether it starts and ends there or continues off view. A run
   is returned when its seal slot holds its id and its count and print match; an open run when
   its rows pass the exact check against the stamp, so the bar is absent until the echo
   arrives (final review of 2026-12-12). Otherwise it is not returned. A run that fails is
   hidden, not cleared, so a repaint split across two polls cannot lose a bar for good.

Blanks are skipped because ConPTY writes a prompt's trailing space as `ESC[1C` (cursor
forward) rather than a space. That is visible in `tests/fixtures/conpty_ps51_commands.bin`,
`PS C:\Users\thoma>\x1b[1C`. ConPTY also erases ends of lines with `ESC[K` rather than
spaces. Attributes are not hashed, so syntax re-colouring does not count as a change.

**Wide cells and combining marks** (checked against v1.3.23, `src/term/term_wide.c`,
`parser.c`, `buffer.c`). They change three things here, and nothing else in this design:

- The print and the check read cells through one rule: skip codepoint 0, U+0020 and the
  continuation sentinel `TERM_CELL_CONT`. The sentinel has to be skipped by the check, or a
  command holding a wide character could never match its own row (`日` is one codepoint in
  the command and two cells on screen). The print skips it too, so both read the same
  sequence. A pad cell (`wide_pad`) is codepoint 0 and is skipped already.
- Combining marks live in the row's mark store (`TermRow.marks`), never in a cell. Both
  the print and the command's shape hash them: after each cell, a sentinel, then each of its
  marks in order; on the command side every zero-width codepoint (`uc_width() == 0`) is
  hashed that way against the cell before it. A zero-width codepoint that had no base
  is written as a cell of its own (`put_mark()` fails at column 0 of an unwrapped row); that
  rare row fails the check and loses its bar, which is the accepted direction.
- A wide character that does not fit in the last column pads the row and wraps through the
  same `wrap_line()`, so the open-id wrap rule covers it. Reflow copies a pair as one unit
  and may pad an output row; the per-source-row rule in section 6 is unchanged by either.

`sizeof(TermRow)` stays 40 with the new field (section 3).

**Call (claude-opus-5-5, unattended 2026-12-05):** seal at "command completed" in the
dispatcher, not at the echo's line feed. Transient prompts (zsh, Starship and Oh My Posh in
PowerShell) and PSReadLine rewrite the command row *after* Enter and before the output, so a
seal at the line feed would fingerprint the wrong text. If this is wrong, a long-running AI
command keeps its id open, and so unverified, for as long as it runs.

## 6. What keeps an origin and what clears it

| Event | Effect | Where |
|---|---|---|
| Auto-wrap from a row carrying the open id | the new row takes it | `term_put_char()` |
| Any other auto-wrap | the target keeps whatever it had | |
| LF, a full-screen scroll into scrollback, a region scroll's moved rows | kept: the field goes with the row pointer | none |
| A row recycled or refilled (eviction, region scroll, RIS, alt-screen rows) | cleared | `term_row_fill()`, `term_row_alloc()` |
| ED 2, and ED 0 straight after a CUP home (the two that bump `erase_seq`) | every screen row cleared, the open id included | `parser.c` `'J'` |
| Other ED 0/1: rows erased whole, other than the cursor row | cleared, the open id included (review of 2026-12-12) | `parser.c` `'J'` |
| ED 0/1 on the cursor row, EL 0/1/2, when the row is erased whole | a sealed id is cleared; an open id stays unless the row is a continuation (review of 2026-12-12) | `term_origin_on_erase()` |
| Partial ED 0/1 or EL, ECH, ICH, DCH on a sealed row | cleared when a counted cell is removed or moved; kept when only blanks go (final review of 2026-12-12) | `term_origin_on_cells_erased()`, `_shifted()` |
| A character stored on a sealed row | cleared when it changes the cell's codepoint; the same codepoint keeps it (final review of 2026-12-12) | `term_origin_on_write()` |
| ED 3 (`term_clear_scrollback()`) | history rows go, with their ids; screen rows keep theirs | nothing to add |
| Reflow, both anchor modes | each output row takes the first non-zero id among the source rows that put cells on it, or that started it if it is empty; the print check then always applies, so a reflowed run that no longer matches shows no bar (final review of 2026-12-12) | the shared copy loop |
| Alt screen enter and exit | primary rows are kept by pointer; stamping is refused while alt is up; a reflow of the saved primary carries ids as above | `buffer.c` |
| Reconnect (`term_push_screen_to_scrollback()`) | kept: it is `term_scroll()` | none |
| Selection, copy, `term_extract_*`, logs, the run_command capture | unaffected: the origin is row metadata, never a cell | none |

The reflow rule is per source row, so the top-mode split at the old screen top keeps the bar on
both halves. When a narrow reflow is widened again, rejoined rows keep it. Reflow moves cells
but does not change them, so the print still matches where the runs rejoin as they were.
History rows do change on reflow, so a history run is checked like any other.

## 7. ConPTY: what its repaints do to rows, and how origins survive

**What is known, from Windows** (2026-10-21 probe on build 26300, the probe report lines 61-87
and 164-211; the conpty-anchor spec section 1): after a resize, conhost repaints its whole
viewport. It sends `ESC[H`, then each logical line as **one run of text with no `\r\n` at a
soft wrap**, each ending `ESC[K\r\n`. It sends **no ED 2**. The only `ESC[2J` seen is the
opening frame, which comes before any command. Since v1.3.13 the model's top-anchored reflow
is built to lay rows out as conhost does. So the repaint overwrites each marked row with the
same text: EL 0 keeps the origin, the in-line wraps follow the open-id rule, and the print
still matches. In the live echo, the recorded PowerShell 5.1 stream shows conhost breaking a
long echo with a `\r\n` at the right edge, then re-rendering the whole line with
`ESC[28;20H` + text + `ESC[K`, and letting it auto-wrap. Replaying that fixture natively at
29x71 with a stamp at the prompt (a throwaway probe, 2026-12-05) puts the command on the
stamped row and the continuation on a row reached by auto-wrap. Approach B therefore marks
both rows and nothing else. The copy of the line that the user recalled and ran below it stays
unmarked.

**Call (claude-opus-5-5, unattended 2026-12-05) on open question 1:** origins stay tied to
rows across ConPTY repaints. They are not re-derived from scrollback, and nothing special is
done for ConPTY. Wherever conhost's layout and the model disagree (an unprobed case, a width
change with a line straddling the top), the overwritten rows fail their print and lose the
bar. They never move it onto other text. If this is wrong, bars vanish after some resizes in
local tabs. Measured cost: none found in the four probed scenarios.

**Residual, accepted**: a resize while an AI command is still running (id open, unverified)
whose repaint the model lays out differently could wrap other text onto a row that is not the
command. The seal's command check catches it when the head row changed. It cannot catch an
over-marked continuation. Windows check W2 exercises it.

**What Wine can measure on `automaton`: almost nothing about ConPTY.** A throwaway probe was
run on 2026-12-05, outside the tree, one Wine run at a time. It was a MinGW exe that opens a
40x10 pseudo-console on `cmd.exe /q /k`, types a 75-character `echo`, then `cls`, then
resizes. `CreatePseudoConsole` succeeded, and Wine's opening frame has the same shape as
Windows': `ESC[2J ESC[m ESC[H` and an OSC 0 title. But no echo, prompt or `cls` output reached
the pipe within 1.5 s of each step, and `ResizePseudoConsole` returned `E_NOTIMPL`
(0x80004001). So under Wine nothing can be learned about echo wrapping, `cls` or repaints.
What Wine can run is the paint test (section 10). The ConPTY facts come from the recorded
Windows bytes above and from checks W1-W4. Native replays of recorded Windows bytes are the
automated stand-in.

**What must be measured on Windows** (numbered checks for the maintainer, run on the build
that implements this; they go into that build's `docs/test-log/` file):

- **W1** (PowerShell 7 with PSReadLine inline prediction, local tab): have the AI run a
  command long enough to wrap twice. Expect the bar beside exactly its rows: not the grey
  prediction text, not the output, not the next prompt. Note the rows marked if it fails, and
  save the debug log's `term.rx` lines, which become a native fixture.
- **W2** (same tab): with marked rows on screen, grow, shrink and narrow the window. Then do
  it again while an AI command is running (`ping -n 8 127.0.0.1`). Expect every bar to stay
  beside its command after the repaint. Note any bar that moves onto other text (a breach of
  the anti-goal) separately from one that disappears (accepted).
- **W3** (PowerShell and cmd): run `cls`, then `Clear-Host`. Expect the bars on the cleared
  screen to go. If Settings' ED 3 switch (from `feat/terminal-ssh-batch`) is off, bars in
  scrollback stay. Save `term.rx` for `cls` too: whether conhost sends `ESC[2J`, `ESC[3J` or a
  repaint is unknown, and the fixture pins it.
- **W4** (an SSH tab to a Win32-OpenSSH server, Resize on Auto): W1 and W2 again. The
  server-side ConPTY is a separate conhost.
- **W5** (look): the bar on all four themes at 100% and 200%, the tooltip on hover, and no
  flicker in the margin while output scrolls.

## 8. The visual

- **Where and shape**: in the existing left margin. A bar `ns_scale(SP_XS, dpi)` wide, flush
  left, the full row height, leaving `ns_scale(2, dpi)` before the text. One run is one
  continuous bar. A run that starts on the view is inset `STROKE_HAIRLINE` at its top, so two
  adjacent commands read as two bars.
- **No flicker**: the margin's single `FillRect` (`window.c:6428-6432`) becomes a per-run
  fill. `renderer_draw_origin_margin(hdc, x0, w, bar_w, segs, n, bg, bar)` (`segs` from
  `origin_bar_layout()`) paints the bar segments in `bar` over `bar_w` and the gaps in `bg`,
  each pixel once. `renderer.c` stays token-free, and
  `window.c` passes `ns_tokens()->info.base`. No `RGB(` literal.
- **Colour**: `info.base`, the intent the cards already use for "running" and the UNKNOWN
  chip. Measured against `terminal_bg` with `theme_contrast()` on 2026-12-05: Onyx Synapse
  4.15, Onyx Light 5.53, Sage & Sand 3.10, Moss & Mist 4.93. WCAG 1.4.11 asks 3:1 for a
  non-text graphic. The signal is position and shape, not hue alone. No tint goes behind the
  text: it would fight the program's colours and the selection.
- **Tooltip**: "Sent by the AI assistant". One `ns_tip_add_rect()` tool on the main window
  (`src/ui/ns_tip.h`), whose rectangle `WM_MOUSEMOVE` moves to the run under the pointer, or
  to empty off a run. `ns_hover` keys on the run's id. The view can move under a still
  pointer, so a tab switch and the wheel and scroll-bar handlers destroy the tip, and a paint
  of the gutter with a tip up re-reads the bar under the pointer (final review of 2026-12-12).

**Call (claude-opus-5-5, unattended 2026-12-05) on open question 6 (Sage & Sand at 3.10:1):**
accept it as it is. A native test pins `>= 3.0` on all four themes, so a palette edit cannot
quietly drop it. If this is wrong, the bar is faint on that one theme, and the fix is a
`ThemeOverrides` nudge, not a literal.

**Call (claude-opus-5-5, unattended 2026-12-05) on open question 7 (hit target):** keep the
tooltip on the margin strip only, and add a one-line legend to the README's AI Assist
section. The first cell is not used as a hover target, because it belongs to the text
selection. If this is wrong, the bar is hard to discover by hovering at 100% DPI. The legend
is the primary explanation, at the cost of one README line.

## 9. The other five questions

- **Q2, stale marks on primary-screen repaints. Call (claude-opus-5-5, unattended
  2026-12-05):** neither accept them nor clear on column 0. Use the seal and the fingerprint
  (section 5). A column-0 rule would wipe every bar at every ConPTY repaint, which writes
  column 0 of every row. If this is wrong, the cost is the fingerprint module (about 150 lines
  and its tests), and a bar can still be hidden in error. It is never misplaced.
- **Q3, mark the output too. Call:** no, not in v1. The reviewer asked who *typed* the line.
  A bracket beside hundreds of output rows dilutes that signal, and the card's captured output
  (`run_command`) already answers "what did it print". If this is wrong, adding it later is
  cheap: the seal already runs at the next prompt and could record the end row.
- **Q4, unattended vs approved. Call:** one shape. A second shape is one more thing to learn,
  with no evidence it is needed, and the card says which it was. If this is wrong, a flag in
  the seal entry carries it later, and the buffer does not change.
- **Q5, tell the model. Call:** no. It costs tokens on every turn and changes the prompt,
  while the model already has its own conversation, which lists what it ran. If this is
  wrong, the assistant may misread a user's command as its own in the terminal context, which
  is what happens today.
- **Q1, ConPTY repaints**: answered in section 7.

**Known losses, accepted (final review of 2026-12-12).** A lost bar is accepted; a wrong one
is not. These lose their bar: a transient prompt and any line the editor redraws shifted; a
multi-line command whose editor shows `> ` continuation rows (it never gets a bar); a line
that shows more than the command (a prediction or the next typed command after it); a view
taller than 64 marked runs, which draws the first 64; commands older than 1,024 AI commands,
whose seal slots were reused; a combining mark the host adds to the echo (the check fails
unless the command held one).

## 10. Testing

**Native (`make test`)**, new `tests/test_term_origin.c` declared in `runner.c`. Written
first, as TDD:

- Stamp: cursor row, dirty, non-zero; successive ids differ; 65535 wraps to 1; NULL, alt
  screen and an off-screen cursor return 0. A stamp seals the previous open id.
- Wrap: 20 columns, `"$ "`, stamp, 45 echoed characters: three rows. Then `"\r\n"` and a
  50-character output line, unmarked. A prompt ending exactly at column 20: both rows. With
  nothing open, a CUP-addressed write that wraps from an unmarked row into a sealed row leaves
  that row's id alone, and its print then fails.
- Erases, per the table: ED 2 and `ESC[H ESC[J` clear, open included. `\r ESC[1A ESC[J`
  (transient prompt) keeps the open row. EL 0/1/2 and ECH keep.
- Seal: run found after 100 output lines; command check passes with the line-clear prefix
  absent and with blanks written as CUF; fails (ids removed) when the row was rewritten
  before the seal. Print matches after re-colouring (SGR only), after a same-text rewrite
  (`ESC[H` + text + `ESC[K`), and after reflows narrow, wide and back, in both anchor modes. It
  fails after different text.
- Top mode: a marked line straddling the old screen top keeps the bar on both halves. ED 3:
  history ids go, screen ids stay. RIS clears. A
  reconnect push keeps the ids. An alt-screen round trip and a reflow while alt is up keep the
  primary ids.
- Runs: two adjacent stamps give two runs; a scrolled view finds the right rows; a run
  continuing above the view reports it; 65 seals evict the oldest, which is then returned
  unverified.
- Wide: a command holding a wide character and a combining mark passes the check; a wide
  character that pads the last column and wraps carries the open id onto the next row.
- `term_extract_last_n()` and the run_command capture are byte-identical with and without
  origins. `sizeof(TermRow)` is unchanged (a static assert).
- Fixture: `conpty_ps51_commands.bin` at 29x71 with a stamp at the prompt. Exactly the first
  echo's two rows are marked. Then a resize fixture (`conpty_resize_width.bin`) shows marked
  rows keeping their print.
- `tests/test_ui_theme.c`: `theme_contrast(info.base, terminal_bg) >= 3.0` on all four themes.

**`wintest`**: `renderer_draw_origin_margin()` into a 32-bpp DIB section. Bar pixels are in
the bar colour, gaps and the 2 px inset are background, adjacent runs are split by the
hairline, and the result is the same at 96 and 192 DPI. **Visual**: `--ui-demo=origin`, not
in `all` (like `ansi` and `local`, it swaps the terminal transcript): typed commands, two
adjacent AI commands and one wrapped one. `ui_demo.c` returns the byte offsets where the
demo stamps and seals, and `tests/test_ui_demo.c` checks they fall on those prompts. The
harness's `ui_gallery` adds the state. No new integration case: the gallery covers the paint.

## 11. Left to the builder

The exact names; whether the seal table is inline or allocated; caching prints by
`(id, max row gen)` if a profile shows paint cost; the tooltip wording, within "Sent by the
AI assistant"; the demo transcript; making sure the cancel path seals on the terminal it
stamped (a tab switch cancels the dispatcher before `active_term` changes; confirm the
order); the Windows test log file for W1-W5.

---

## Maintainer's decisions, 2026-12-05

Given on 2026-12-05 and approved with the merge of PR #142. Each one agrees with the Call it
answers; the text above follows them.

1. **Order:** "After wide chars". The marker is built after the wide-characters work. That
   merged as v1.3.19; section 5 ("Wide cells and combining marks") records what it changes
   in this design, checked against the terminal buffer at v1.3.23.
2. **The trade:** "Accept". Lost bars are accepted: a bar is hidden whenever its rows are
   later shown with different text (section 5), so after some resizes a real AI command can
   lose its bar. A line the user typed is never marked.
3. **After the assistant is switched off:** "Keep them". Bars already in the screen and the
   scrollback stay visible while the assistant is off, and nothing new is stamped.
4. **Colour:** "Keep 'info'". The bar uses the `info` intent token (`info.base`), shared with
   the UNKNOWN risk chip.

5. **Review of 2026-12-12 (governing rule):** a bar must never appear beside text the AI did
   not send; losing a bar is acceptable, a wrong bar is not. Section 5's rules (1) to (7) and
   section 6's erase rows follow it.
