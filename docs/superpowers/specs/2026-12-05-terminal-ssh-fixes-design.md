# Terminal and SSH fixes: design

**Date**: 2026-12-05
**Status**: Approved by the maintainer on 2026-12-05 ("proced with all 3"), with the clear_erases_scrollback setting and the caption "Nutshell - <title>".
2026-12-05; every point marked *(designer's call)* is mine and open to change before the
plan is written.
**Branch**: `feat/terminal-ssh-batch`
**Follows**: the notes' Open items "`ssh_channel_write` blocks the UI thread", "Parser gaps
found in the review of PR #133", "Terminal escapes" (ED 3), "Terminal attributes" (title,
blink), the OSC 11 half of "Designed light-theme ANSI palette", "Scrolled-back repaint
storm" and "Paint-path follow-ups" (b)

## 1. Why

Seven old faults, each small, each seen by the maintainer or found in a review:

- A write to an SSH session can freeze the whole window. `ssh_channel_write`
  (`src/term/ssh_channel.c`) switches libssh2 to blocking mode for every keystroke and
  paste chunk; when the server stops accepting data (its channel window is full) the UI
  thread waits in libssh2's `poll` with no limit. The 5 s `SO_SNDTIMEO` it sets limits
  nothing, because libssh2 made the socket non-blocking at the handshake (reasoned in the
  review of PR #126, not reproduced).
- The parser drops a C0 control, ESC, CAN or SUB that arrives inside a CSI, so a sequence
  cut short followed by `ESC[1mX` prints `1mX`; it has no string state, so an XTGETTCAP or
  kitty-graphics query prints its payload on the screen.
- `ESC[3J` (erase saved lines) does nothing.
- Nothing answers the host: a program asking for the background colour (`OSC 11 ; ?`) to
  choose a light or dark scheme waits and times out.
- The window title a program sets (OSC 0/2) is parsed and never shown.
- Blinking text is parsed and drawn steady, though the in-app guide lists it; README says
  underline and blink are not drawn, wrong for underline since v1.3.3.
- Scrolled back by N lines, the window repaints every 16 ms for as long as it stays
  there (`issue3.log` of 2026-10-18: 186 paints in 4.4 s with no output).

## 2. Goals

- No write to an SSH session ever blocks the UI thread, whatever the server does.
- Every byte the user sends reaches the server in the order it was typed or pasted, or
  the user is told it was not sent.
- The parser follows xterm's rules for controls inside sequences and swallows the string
  sequences it does not implement.
- `ESC[3J` and `ESC[?3J` clear the scrollback, behind a Settings switch that is on by
  default.
- A reply path from the terminal to the host, first used by OSC 10 and OSC 11 queries.
- The active tab's program title is in the window caption.
- Blinking text blinks, unless Windows' animation effects are off.
- A scrolled-back view with no output costs no paints.

## 3. Non-goals

- SSH agent and Pageant logins: declined by the maintainer on 2026-12-05 (notes, marked
  done on this branch). Not to be proposed again.
- The local shell's blocking pipe write: `local_pty_write` (`src/ui/local_pty.c`) is a
  synchronous `WriteFile` on an anonymous pipe and can block if the console child stops
  reading its input. Same class of fault, different transport, rarely seen; left in the
  notes as an Open item, not changed here.
- Telnet's write queue: it is already non-blocking (`TN_OUTQ_MAX`, 256 KB). It gains no
  stall warning in this change *(designer's call: the SessionIo hook in 6.1 lets it join
  later)*.
- An out-of-band interrupt for SSH (the channel `signal` request). Not relied on, not
  measured against OpenSSH.
- Setting colours with OSC 10/11/4, other OSC queries, DA/DSR replies, XTGETTCAP answers,
  the 8-bit C1 forms (0x9B for CSI and so on) and VT52 mode. Only the two queries in 6.4
  are answered.
- A tab title from OSC 0/2. Tab names stay as they are (maintainer's decision).
- A setting to turn off blink or the caption title. (ED 3 has one, 6.3.1.)
- Wide characters and the ConPTY top-anchored reflow: other branches (section 7).

## 4. Anti-goals

- No byte typed or pasted is dropped silently. A refused write is reported exactly as a
  failed write is today (the paste notice, `term.write_fail`).
- Ctrl+C never overtakes bytes queued before it *(designer's call, 6.1.4)*.
- A host can never make the caption pretend to be another program's window without the
  word Nutshell in it, nor make the parser print part of a control string.
- No new timer. Blink uses the existing 500 ms timer; the SSH queue drains in the
  existing 10 ms poll.
- Typed secrets never stay in freed memory: queue blocks are wiped with `secure_zero`.

## 5. Approaches

1. **Pure modules in `src/core` and `src/term`, thin wiring in `src/ui` and the SSH
   transport** (chosen). The queue, the caption text, the blink phase, the OSC reply text,
   the view-dirty test and every parser rule are covered by the native suite, the only
   place `automaton` can test them; `window.c` and `renderer.c` only call them.
2. **A writer thread per SSH session**, as the notes' first suggestion ("move SSH writes
   off the UI thread"). libssh2 sessions are not safe for concurrent use from two threads
   without a lock around every call, reads included, so it means a lock on the 10 ms poll
   and on every write, and a blocked writer holding the lock blocks the poll in the UI
   thread again. Rejected.
3. **Keep blocking writes and bound them** (a `libssh2_session_set_timeout` per write).
   Still freezes the UI for the timeout on every write to a stalled server, and a timeout
   mid-packet leaves the transport in a state where the next write fails. Rejected.
4. **One change per item, each its own pull request.** Seven version bumps and builds for
   small changes; the maintainer asked for one batch. Rejected.

## 6. Design

### 6.1 SSH writes never block the UI thread

#### 6.1.1 The queue (`src/core/out_queue.{c,h}`, new, pure)

A first-in, first-out byte queue whose head stays put while a write of it is retried.

- **Storage: a list of fixed blocks** (16 KiB each, *designer's call*). A push copies into
  the tail block and allocates new blocks as needed; no block ever moves or is
  reallocated. This is what makes the next point possible: libssh2 requires a write that
  returned `LIBSSH2_ERROR_EAGAIN` to be repeated with the same pointer and length.
- **The in-flight span.** `outq_head(q, &len)` returns the unsent part of the head block
  (pointer and length) and records it as in flight. While a span is in flight every call
  to `outq_head` returns exactly that span, even if pushes have since appended to the
  same block. `outq_consume_at(q, n, now_tick)` (n from 1 to the span's length) accepts the first n
  bytes, wipes them with `secure_zero`, frees a block once it is emptied (wiped first)
  and clears the in-flight span; the rest of the block becomes the next span.
- **Push** `outq_push(q, data, len, now_tick)` copies the whole write or nothing, and
  returns `len` or -1. It refuses when the queued total plus `len` would pass the cap
  (6.1.3). A zero-length push returns 0.
- **Progress clock.** The queue keeps the tick of its last progress: the last
  `outq_consume_at`, or the push that made an empty queue non-empty. `outq_stalled_ms(q,
  now_tick)` is 0 for an empty queue, else the milliseconds since that tick (wrap-safe,
  as `write_ms_since`).
- `outq_len(q)` is the queued total; `outq_free(q)` wipes and frees every block.
- Ticks are passed in as `unsigned long`, as `write_stats.h` does; no platform types.

#### 6.1.2 The SSH transport

- `SSHChannel` (`src/term/ssh_channel.h`) owns one `OutQueue`.
- `ssh_channel_write(ch, data, len)` pushes, then makes one non-blocking drain attempt
  (below) so a keystroke on an idle connection goes out at once rather than at the next
  10 ms tick *(designer's call)*. It returns the push's result: `len` when queued, -1 when
  refused or when the channel is gone. It never calls `libssh2_session_set_blocking` and
  never sets `SO_SNDTIMEO`; both are removed, with the comment that justified them.
- **Drain** (`ssh_channel_drain`, called from `ssh_io_poll` after the reads, and from the
  write above):
  1. A pty-size request left pending by EAGAIN is retried first. If it is still pending,
     retry whatever is in flight; new data waits behind a pending size request. A half-sent
     data packet blocks the size request (libssh2 refuses a different packet until the stored
     one flushes), so the in-flight span is sent once more, same pointer and length; with no
     span in flight, no data is sent this round.
  2. Then, while the queue is not empty: `libssh2_channel_write` of the in-flight span.
     A positive return consumes that many bytes. `LIBSSH2_ERROR_EAGAIN` stops the drain and
     leaves the span in flight, unchanged, for the next attempt. Any other negative return
     is a dead channel: the drain reports it and `ssh_io_poll` returns -1. `ssh_io_poll`
     checks `dead` only after its reads (pending output and a clean EOF, -2, win and are
     delivered first; the rule is `ssh_poll_verdict`, `src/core/ssh_timeout.c`), and the
     poll tick treats an SSH -1 as a lost connection: the banner "[Connection lost]", the
     tab marked disconnected, the I/O closed.
  3. At most 64 writes per drain *(designer's call)*, so a fast link and a huge queue
     cannot hold the UI thread for long; the next tick carries on.
- `ssh_io_poll` keeps its order: size check, reads, then drain. Reading first is what lets
  libssh2 process the server's window adjustments, which is the deadlock the blocking
  mode was added for (the comment in `ssh_channel_write`); a non-blocking write that gets
  EAGAIN now simply waits for the next tick's reads.
- `session_send_bytes_to` (`window.c`) keeps its poll before each key write. It is no
  longer needed for correctness; removing it is not part of this change *(designer's
  call: no behaviour change outside the transport)*.
- `ssh_channel_free` calls `outq_free` before freeing the channel: queued bytes may hold a
  typed password. A disconnect drops whatever was still queued, as a closed connection
  drops it today; a reconnect starts with an empty queue on the new channel.

#### 6.1.3 The cap *(designer's call)*

- **16 MiB** of queued data. A paste larger than that, or one pasted while a stalled queue
  already holds most of it, stops at the first chunk that does not fit: the paste path
  already ends the paste and shows the "paste stopped" notice with the bytes sent and the
  total when a write returns -1 (`paste_notice_stopped`, `window.c`). "Sent" in that
  notice now means accepted into the queue; its wording is unchanged.
- **Room for small writes.** A push of at most 64 bytes is refused only past the cap plus
  64 KiB. So a full queue still takes keys, Ctrl+C, the bracketed-paste close sequence
  that follows a stopped paste (`paste_finish` sends it), mouse reports and terminal
  replies, and the remote program is not left in bracketed-paste mode.
- 16 MiB is under 3 s of a 50 Mbit/s link and far more than any channel window (OpenSSH
  offers 2 MiB), so a healthy connection never comes near it; the cap only bounds memory
  when the server stops reading.

#### 6.1.4 Ctrl+C stays in order *(designer's call)*

Ctrl+C is queued behind whatever is already queued. Bytes are one stream: a Ctrl+C that
jumped the queue would land inside a paste, between the bytes of a UTF-8 character or in
the middle of an escape sequence, and would be ahead of keys the user typed before it.
The cost: a paste into a program that never reads its input waits until the program reads
or the tab is closed; the stall warning (6.1.5) says so. Over SSH a Ctrl+C that jumped the
local queue would still wait behind the 2 MiB already in the server's window, so jumping
would rarely help.

#### 6.1.5 The stall warning *(designer's call)*

- New optional `SessionIo` member `size_t (*queued)(void *ctx, unsigned long now_tick,
  unsigned long *stalled_ms)`: bytes waiting and how long the queue has not moved. NULL
  for the local shell and telnet in this change; SSH implements it from the queue.
- The 10 ms poll tick asks every connected session. When a queue has not moved for
  **5 s** while not empty, the tab's status dot is drawn in the `warning` intent and its
  tooltip gains a line: "Waiting for the server to accept input: N KB not sent yet. Close
  the tab to give up." The first byte the server accepts, or an empty queue, clears it.
  This is a new flag beside the tab's status (`tabs_set_stalled`), not a new `TabStatus`
  value, because `on_status_click` decides reconnects from the status.
- Logged once per episode: `ssh.write_stalled queued=N` when the warning appears,
  `ssh.write_resumed queued=N stalled_ms=M` when it clears, both at Info.
- Mark Issue's `issue.term` line gains `out_queued` and `out_stalled_ms`.
- The network-failure rail (no socket data for its threshold) still disconnects a dead
  connection; the warning covers the live server that has stopped reading.

#### 6.1.6 What `session_note_write` records *(designer's call)*

Unchanged in form: `rc` is now "accepted into the queue" (the length) or -1 (refused or
channel gone), and a -1 still raises `term.write_fail` with the same `src`. A write that is
queued and later fails because the channel died is not a write failure: the disconnect
reports it. `write_stats.h`'s comment says that an SSH write's success means queued.

#### 6.1.7 Other writers

Every `io.write` caller (keys, mouse reports, paste and its timer, the AI dispatcher,
`session_write_noted`) goes through the queue unchanged. The AI dispatcher's command is
"written" once queued; with a stalled server it waits in the queue where it used to
freeze the window.

### 6.2 Parser gaps (`src/term/parser.c`)

- **One C0 helper.** `execute_c0(term, c)` runs the controls the NORMAL state runs today
  (CR, LF, BS, HT; BEL and the rest are ignored, as now), shared by every state. A C0
  executed inside a sequence ends "straight after a CUP home" (`after_cup_home`), as any C0
  does in NORMAL.
- **CSI.** ESC abandons the sequence and starts a new one (ESC state, CSI fields reset);
  CAN (0x18) and SUB (0x1A) abandon it and return to NORMAL; any other C0 is executed and
  the sequence carries on; DEL is ignored. So `ESC[1` + `ESC[1mX` gives bold `X`, and
  `ESC[2` LF `J` moves down a line and then erases.
- **ESC state.** ESC restarts the escape (stays in ESC: `ESC ESC [2J` clears); CAN and SUB
  return to NORMAL; other C0 are executed and the state stays. `P`, `_`, `^` and `X` enter
  the new string state (DCS, APC, PM, SOS).
- **ESC intermediates.** Any byte 0x20-0x2F after ESC enters an intermediate state that
  collects further 0x20-0x2F bytes and ends at a final byte 0x30-0x7E. Nothing with an
  intermediate is implemented today (SCS `ESC ( B`, DECALN `ESC # 8`, S7C1T `ESC SP F` are
  eaten), so the final byte is consumed and ignored. This replaces `TERM_STATE_SCS`, which
  ate exactly one byte after `( ) * + #` only. C0, ESC, CAN and SUB follow the ESC-state
  rules inside it.
- **OSC.** BEL ends it, ESC ends it (processed, then ESC state, so the `\` of ST is
  consumed, as today); CAN and SUB abandon it unprocessed; other C0 are ignored and not
  stored. The 255-byte buffer is unchanged.
- **String state** (DCS, APC, PM, SOS). Every byte is swallowed, with no buffer; ESC leaves
  for the ESC state (so `ESC \` ends it silently, and any other ESC sequence ends the
  string and runs); CAN and SUB return to NORMAL; BEL does not end it *(designer's call:
  xterm ends only OSC on BEL)*.
- All state survives between `term_process` calls, so every rule holds for a sequence
  split across reads.

### 6.3 ED 3: erase saved lines

- `ESC[3J` and `ESC[?3J` (both reach `case 'J'` in `handle_csi`) call a new
  `term_clear_scrollback(Terminal *)` in `src/term/buffer.c`.
- **On the primary screen only.** While the alternate screen is active it does nothing
  *(designer's call: xterm would clear the primary's history from there too; nothing
  sends it from the alternate screen in practice, and the saved primary ring is the
  reflow branch's ground)*.
- It frees every history row (the logical rows above the screen) and compacts the ring:
  the screen's rows move to slots 0 to rows-1, `lines_start` 0, `lines_count` rows (the
  sparse state, `lines_count` < rows, has no history and is left alone), every other slot
  NULL, which the lazy allocation of PR #93 expects. `lines_recycled` grows by the number
  of rows dropped, so every surviving row keeps its absolute line number; `epoch` is not
  bumped. `scrollback_offset` becomes 0; every screen row is marked dirty and
  `full_redraw_needed` set.
- The screen itself is untouched, and so are the cursor and `erase_seq` (the screen is
  not erased). A selection whose lines were dropped is cleared by the existing check that
  compares the selection with `lines_recycled` (`window.c`, the selection staleness check);
  the builder confirms it covers a selection that only partly reaches into the dropped
  lines. The AI command capture must already treat a start line below `lines_recycled` as
  lost (the ring drops its oldest rows the same way); the builder confirms it.
- **Visible consequence, said in the pull request:** `clear` on Linux with
  `TERM=xterm-256color` sends `ESC[H ESC[2J ESC[3J`, so with the setting below on,
  `clear` now drops the history, as it does in xterm and Windows Terminal.
- `term.h`'s `erase_seq` comment ("ED 3 is not handled by the parser") is corrected.

#### 6.3.1 The setting *(maintainer's decision, 2026-12-05)*

A switch, on by default, decides whether ED 3 clears the scrollback. Off keeps today's
behaviour: the request is ignored and nothing changes.

- **Field**: `int clear_erases_scrollback` in `Settings` (`src/config/config.h`), 1 = on,
  0 = off. Default 1 in the defaults (`loader.c`, beside `paste_confirm = 1`), loaded
  with `json_obj_bool(jset, "clear_erases_scrollback", ...)` and normalised to 0 or 1 like
  `paste_confirm`, saved as `"clear_erases_scrollback": true|false` beside it. It goes in
  `k_setting_keys` (`loader.c`, the table `tests/test_config.c` compares with a saved
  file and the upgrade notice reads), after `paste_confirm`, with its help id.
- **The terminal**: `Terminal` gains `bool ed3_clears` (`term_init` sets it true, the
  default). `window.c` sets it from the setting on every session's terminal when the
  terminal is created and when Settings is saved, so a change applies at once to every
  open tab. The parser's `case 'J'` calls `term_clear_scrollback` only when it is set;
  otherwise ED 3 is ignored, exactly as before this change.
- **In Settings**: a checkbox on the Terminal page, under "Confirm before pasting"
  (`make_check2` with a new `IDC_CLEAR_SCROLLBACK` in `resource.h` and a new
  `SH_CLEAR_SCROLLBACK` help entry in `src/core/settings_help.{h,c}`, page
  `SETTINGS_PAGE_TERMINAL`). Label: "Let clear erase the scrollback". Hover text:
  "Let clear erase the scrollback\n\nWhen a program asks the terminal to erase its
  saved lines (`clear` does on most Linux systems), the scrollback above the screen is
  removed, as in other terminals. Turn this off to keep the history: `clear` then blanks
  only the screen, and earlier output stays reachable with the wheel and Page Up."
- **Upgrade notice** (CLAUDE.md, "New settings are written at launch, and the user is
  told"): a config that lacks the field gets it with value 1, the file is saved at once,
  and the shared upgrade notice lists it as "Let clear erase the scrollback: on", through
  the existing `k_setting_keys` / `notice_upgrade` path; nothing new is coded for it. It
  is not an optional feature in CLAUDE.md's sense (no DLL, network destination or
  device), so on by default is allowed. A first run with no config writes it as on.
- **Selftest and harness configs**: the field is added, as `true`, to the five configs in
  `tests/selftest/` (`nutshell-ai-off`, `-ai-on`, `-voice-ai`, `-voice-conv`,
  `-voice-on`) and to the harness's default settings in
  `tests/integration/NutshellIT.psm1` (the hashtable beside `paste_confirm`), or `make
  selftest-wine` times out on the upgrade notice (PR #110's lesson). The demo config of
  `--ui-demo`, if it builds one, gets it too.
- The debug log records the value at launch with the other settings, if they are logged.

### 6.4 Replies to the host, and OSC 10/11

- **Reply buffer in `Terminal`**: `char reply[256]` and `reply_len`. The parser appends a
  whole reply or nothing: a reply that does not fit is dropped and logged at debug
  (`term.reply_dropped`), never cut. `term_take_reply(term, buf, cap)` hands the bytes over
  and empties it.
- **Draining.** After every `io.poll` call (the 10 ms tick and `session_send_bytes_to`'s
  poll), `window.c` takes the reply and writes it to the same session. Through a new
  optional `SessionIo` member `write_reply` that falls back to `write` when NULL
  *(designer's call)*: telnet's `write` marks user input, which ends its automatic login
  (`tn_login_on_user_input`), so telnet implements `write_reply` as a queue write that does
  not. A reply is not a keystroke: it does not touch `last_term_input_tick`,
  `last_user_input_tick`, `write_stats` or the scrolled-back view. Logged at debug as
  `term.reply code=11 bytes=N` (no content flag: the bytes are colours).
- **The default colours.** `Terminal` gains `default_fg`, `default_bg` (0xRRGGBB) and a
  `default_colors_set` flag, set for every session's terminal wherever the theme is applied
  (`apply_config_colors`, `window.c`) and for each new terminal. Until they are set
  nothing is answered.
- **The queries.** `process_osc` receives which terminator ended the sequence. `OSC 10 ; ?`
  is answered with the default foreground, `OSC 11 ; ?` with the default background:
  `ESC ] 1 0 ; rgb:RRRR/GGGG/BBBB` (or `1 1`) followed by the query's own terminator, BEL
  or `ESC \`; each 8-bit channel is written as four hex digits by doubling (`0x1E` is
  `1e1e`), lower case, as xterm does. Anything else after `10;` or `11;` (a colour to set,
  several `?`) is ignored. The colours are the theme's raw `terminal_fg`/`terminal_bg`, not
  the contrast-floored palette.
- Telnet's IAC doubling and the SSH queue need nothing more; every reply byte is printable
  apart from ESC and BEL.
- Local shell: ConPTY may answer or swallow OSC queries itself; whether a query reaches
  Nutshell is not measured, and nothing special is coded (the same stance as the mouse
  spec's 6.5).

### 6.5 The program title in the window caption

- **Text** *(maintainer's decision)*: "Nutshell - <title>" while the active tab's terminal
  has a non-empty title; the plain app title (`APP_TITLE`, "Nutshell - v1.3.x") when it has
  none, or when no tab is active. Tab names are unchanged.
- **Formatting in `src/core/caption_text.{c,h}`** (new, pure):
  `caption_format(title_utf8, app_title, out, cap)` builds UTF-8 text. It drops C0, DEL
  and C1 controls, the Unicode bidirectional controls (U+061C, U+200E, U+200F,
  U+202A-U+202E, U+2066-U+2069) and the line and paragraph separators (U+2028, U+2029) so a title cannot reorder the "Nutshell - " prefix, and invalid UTF-8
  (each bad sequence becomes U+FFFD); it trims leading and trailing spaces; an empty result
  gives the app title. The result is cut only at a whole code point. `window.c` converts it
  with `MultiByteToWideChar` and sends it with `DefWindowProcW(WM_SETTEXT)`.
- **The parser's copy** into `term->title` (128 bytes) is cut at a whole UTF-8 sequence,
  not mid-character, and bumps a new `title_seq` counter. OSC 0 and 2 set it; an empty
  OSC 2 clears it.
- **When the caption is refreshed** (`window_caption_refresh(hwnd)`): on tab select, on the
  active session closing, on connect, disconnect and reconnect, and on the poll tick when
  the active terminal's `title_seq` differs from the one last shown.
- **Title lifetime.** RIS keeps it (xterm does, `term_reset`'s comment). A reconnect clears
  it, beside `term_reset_mouse` in the reconnect path, since the new connection's program
  has set nothing yet *(designer's call)*. A disconnected tab keeps its last title until
  then, as it keeps its screen.
- **Mark Issue flash.** While `IDT_ISSUE_TITLE` runs, a refresh records the new text
  without showing it; when the timer fires the caption is refreshed, not reset to
  `APP_TITLE`.
- **Spoofing.** A host chooses most of the caption text and the taskbar shows it. The
  fixed "Nutshell - " prefix and the stripped bidi controls keep it recognisable; that is
  the protection, as in every terminal that shows titles. Said in the code comment.
- The title stays a content-flagged debug event (`term.title`), as today.

### 6.6 Blink

- **Phase** *(maintainer's decision: blink drawn blinking)*: `src/core/blink.{c,h}` (new,
  pure), `blink_text_visible(tick_count, reduced_motion)`: it alternates with the parity of
  the tick count (visible on an even tick, hidden on an odd one), so timer jitter cannot
  repeat a phase; always visible when reduced motion is on. About 1 Hz, from the existing
  permanent 500 ms timer (the counter is incremented on every tick) (`WM_TIMER` id 2,
  the connect-dots timer). No new timer.
- **Timer 2.** Computes the phase; when it differs from the renderer's current phase it
  stores it in the renderer (`blink_hidden`) and calls a new
  `term_mark_blink_rows_dirty(term)` (`buffer.c`) on the active terminal, which marks
  every visible row (the view as scrolled) holding a `TERM_ATTR_BLINK` cell dirty and
  returns how many; if any, the terminal is invalidated (`why=blink`). A screen without
  blinking text costs one scan of the visible cells every 500 ms and no paint.
- **Drawing.** In the hidden phase a blinking cell is drawn as a blank cell with its
  resolved background: no glyph and no underline. The renderer passes codepoint 0 to the
  display-buffer key for such cells, so the shadow sees the change and the cell repaints
  without anything else. Cursor and selection colours resolve as for any blank cell.
- **Reduced motion** (`ns_reduced_motion()`, refreshed on `WM_SETTINGCHANGE`): blink is
  drawn steady and visible; a change of the setting while text is hidden marks the blink
  rows dirty at once.
- **README**: the line "Bold, dim, reverse video text attributes (underline and blink are
  parsed but not drawn)" becomes "Bold, dim, underline, blink and reverse video text
  attributes (blinking text is steady when Windows' animation effects are off)".

### 6.7 The scrolled-back repaint storm and paint-path follow-up (b)

**Root cause** (survey of 2026-12-05, checked against the code): the poll asks
`term_has_dirty_rows()`, which looks at the **live** screen rows. Scrolled back by N, the
bottom N live rows are out of view; the paint clears only the rows it shows
(`renderer.c`, `row->dirty = false` for covered visible rows), so those N stay dirty and
the poll invalidates every 16 ms cooldown for as long as the view stays scrolled back. The
paint-side detector (`render.stuck_dirty`) counts visible rows only, so it never fires.

- **The poll's question.** New `term_has_dirty_rows_in_view(const Terminal *)` in
  `buffer.c`: the rows the view shows (`term_view_to_logical`), equal to
  `term_has_dirty_rows` at offset 0. The poll tick passes it to `paint_poll_decide` instead
  of `term_has_dirty_rows`. New output still repaints a scrolled-back view: `poll_rc > 0`
  invalidates as today, and the smart scroll in `term_scroll` marks the visible rows dirty.
  The hidden live rows stay dirty until the view returns, which is when they are needed.
- **The detector.** The active session's poll path counts poll invalidations made with no
  output (`poll_rc == 0`) in a row; 30 of them (about half a second of 16 ms paints) log
  `render.poll_storm rows=N offset=M` once per episode, at Info, the same shape as the
  background-tab case of `render.stuck_dirty` *(designer's call)*.
- **Returning to the live view repaints in full** — a gap found while checking the survey,
  reasoned from the code, not reproduced. At offset 0 the renderer skips clean rows before
  the shadow check, but the live rows shown while scrolled back were marked clean at other
  screen positions; a return by wheel, Page Down or the scrollbar only invalidates, so
  those rows could keep the history's pixels (output that scrolls usually hides this by
  marking every row dirty). The renderer remembers the offset of its last paint; a paint at
  a different offset takes the `force_all_rows` path without invalidating the shadow, so
  the cell-level check keeps the cost to the cells that differ. This also covers
  `session_send_bytes_to`'s "scroll_to_live", the paste paths and the selection autoscroll,
  without touching each.
- **Follow-up (b)**: a full shadow invalidation that does not also force every row cannot
  rescue a row already marked clean. The bare `dispbuf_invalidate` calls in the poll tick's
  network-failure, idle-timeout and EOF branches set `term->full_redraw_needed` instead,
  which the renderer turns into a shadow invalidation plus `force_all_rows`. The output
  path's `dispbuf_invalidate` (`poll_rc > 0`) stays: it only ever reaches dirty rows, which
  are painted anyway, and its comment says so. `force_full_terminal_repaint` already marks
  every row dirty and is unchanged.

## 7. Where this meets the parallel branches

- **Wide characters** (renderer and parser): this design adds to `renderer.c` one
  substitution in the cell loop (blink's hidden phase, where a cell's codepoint is read)
  and the remembered paint offset beside `force_all_rows`; to `parser.c` it changes
  `term_process`'s state machine and `process_osc`, not `term_put_char`. Whichever lands
  second rebases those few lines.
- **ConPTY anchor** (`buffer.c` reflow, the reconnect path in `window.c`): this design
  only adds functions to `buffer.c` (`term_clear_scrollback`,
  `term_has_dirty_rows_in_view`, `term_mark_blink_rows_dirty`) and does not touch
  `term_reflow_buffer` or `term_resize`. In `window.c`'s reconnect path it adds the title
  clear next to the existing `term_reset_mouse` call, where the anchor work adds its own
  lines.
- **Version**: one above both `main`'s and this branch's last build, at build time.

## 8. Tests

Native first; everything new in `src/core` and `src/term` is covered there.

- **`tests/test_out_queue.c`** (new): push and consume order across block boundaries; the
  in-flight span returned unchanged (same pointer and length) across pushes that append to
  its block; partial consume; a push refused whole at the cap and the small-write room
  above it, and refused past cap plus 64 KiB; zero-length push; the progress clock (empty
  is 0, push to an empty queue starts it, consume restarts it, wrap-safe ticks); consumed
  and freed bytes wiped (through a test allocator or by reading a block before release).
- **SSH drain** (against the existing libssh2 test stub, extended to script
  `libssh2_channel_write` results; `tests/test_channel_write.c`, whose model of the
  blocking switch is replaced): EAGAIN leaves the span and the next call repeats the same
  pointer and length; a partial write consumes that much; a pending pty-size request is
  sent before data, new data waits while it is still pending, and a span already in flight
  is retried (same pointer and length) so neither side deadlocks; a hard error is reported;
  no call to `libssh2_session_set_blocking` or `setsockopt` from the write path; the
  64-write bound. Where the stub cannot reach (the real libssh2 build in `Native tests`),
  the module tests carry the rules.
- **Paste**: a paste larger than the cap stops with `stopped` set and the accepted count
  equal to what fitted, and the bracket close that follows is still accepted
  (`tests/test_paste_write.c`, a fake write function with the queue behind it).
- **Parser** (`tests/test_term_escapes.c`, with split-read variants of each): C0 inside
  CSI executes and the sequence completes; ESC inside CSI restarts (`ESC[1` + `ESC[1mX`);
  CAN and SUB cancel in CSI, ESC, intermediate and OSC states; `ESC ESC [2J` clears; ESC
  intermediates (`ESC ( B`, `ESC # 8`, `ESC SP F`, `ESC ( ( B`) print nothing; DCS
  (XTGETTCAP `ESC P + q 544e ESC \`), APC (kitty graphics), PM and SOS print nothing, with
  BEL inside, and are ended by `ESC \` and by a following CSI; `after_cup_home` cleared by a
  C0 inside a sequence. Fuzz seeds for each in `tests/fuzz/corpus` (the `fuzz_term`
  target).
- **ED 3** (`tests/test_term_scrollback.c`): history freed, screen rows and cursor kept,
  `lines_recycled` grown by the rows dropped, the absolute line of every screen row
  unchanged, `epoch` and `erase_seq` unchanged, offset 0, `full_redraw_needed` set; `?3J`
  the same; ignored on the alternate screen; a sparse ring after a resize; scrolling and a
  reflow after the clear behave. Both values of the switch: with `ed3_clears` false, `3J`
  and `?3J` leave the ring, `lines_recycled`, the offset and the dirty flags exactly as they
  were; with it true, the above; `term_init` starts it true.
- **The setting** (`tests/test_config.c`): default 1 with no config; `true` and `false`
  load as 1 and 0 and save back unchanged; a non-boolean value normalises; the saved file
  matches `k_setting_keys` in order; a config without the field is reported missing, gets
  1, is re-saved at once and the upgrade notice (`notice_upgrade`, `tests/test_notice.c`
  or where its tests live) lists "Let clear erase the scrollback" with the value on; a
  config that has it gets no notice. `tests/test_settings_help.c` (or the existing help
  table test) finds the new entry on the Terminal page. The five selftest configs carry
  the field (a native test may read them, as the existing "every known key is present"
  check does if there is one; otherwise `make selftest-wine` proves it).
- **Replies** (`tests/test_term_osc.c` or the escapes file): OSC 10 and 11 queries with BEL
  and with `ESC \` give the exact bytes, in the query's terminator; nothing before the
  default colours are set; a set request or `11;?;?` gives nothing; two queries in one read
  give two replies in order; a full buffer drops the whole reply; `term_take_reply` empties
  it. Telnet: `write_reply` does not end an armed automatic login
  (`tests/test_telnet_session.c`).
- **Caption** (`tests/test_caption_text.c`, new): plain ASCII; empty and all-space titles
  give the app title; C0, DEL, C1 and the bidi controls removed; invalid UTF-8 becomes
  U+FFFD; cutting at `cap` never splits a code point; a 4-byte emoji. Parser: a 200-byte
  UTF-8 title is cut at a character boundary and `title_seq` bumps; an empty OSC 2 clears.
- **Blink** (`tests/test_blink.c`, new): the phase by tick parity, including across the
  32-bit boundary; always visible with reduced motion. `term_mark_blink_rows_dirty`: marks
  only visible rows with blink cells, counts them, follows the scrolled view.
- **Repaint storm** (`tests/test_paint_poll.c` or `tests/test_dirty.c`): the reproduction
  is a terminal with every row dirty, scrolled back by 6, the view rows cleared as the
  paint clears them: `term_has_dirty_rows` is still true (the bug) and
  `term_has_dirty_rows_in_view` is false, so `paint_poll_decide` with no output gives
  NONE; offset 0 behaves as before; new output while scrolled back still invalidates. The
  storm detector's count, if it is a pure helper beside `render_stuck_poll`.
- **Wine (`make wintest`)**: nothing here is drawn by code the Win32 harness links (it
  does not link `window.c` or `renderer.c`), so no new wintest case *(designer's call)*.
  `make selftest-wine` must pass with the new field in its configs (6.3.1), with no
  upgrade notice raised.
- **README**: `tests/test_shortcuts.c` still compares its block; the attribute line is
  outside it.

## 9. Windows checks for the test log

`docs/test-log/vX.Y.Z-terminal-ssh-fixes.md`, only what no automated suite reaches:

1. **SSH stall, real server.** Run `sleep 600` over SSH and paste about 8 MB of text. The
   window stays responsive (other tabs, menus, the AI panel); after about 5 s the tab dot
   turns to the warning colour and its tooltip names the bytes waiting. Press Ctrl+C, then
   close the tab: it closes at once. Note any freeze and how long.
2. **Paste past the cap.** Paste more than 16 MB into `sleep 600`: the "paste stopped"
   notice names the bytes sent and the total; the remote program is not left in
   bracketed-paste mode afterwards (in bash, the next typed line runs normally).
3. **Caption.** In vim, tmux and a `printf '\033]2;Grüße ✓\a'`: the caption reads
   "Nutshell - <title>", accented letters and the tick intact; switching tabs changes it;
   a tab without a title shows the plain app title; Mark Issue (Ctrl+Shift+M) flashes its
   message and then returns to the program title, not the plain one.
4. **Blink.** `printf '\033[5mblink\033[0m steady\n'` blinks at about once a second at
   100 % and 150 % scaling; with Settings > Accessibility > Animation effects off it is
   steady. Note flicker on the rest of the screen.
5. **Returning from the scrollback.** In a quiet session scroll back a few wheel notches,
   then wheel back to the bottom without any output: the screen shows the live rows, no
   history left behind. Note any stale row.
6. **OSC 11 on a light theme.** On Onyx Light, start vim on a real server and run
   `:set background?`: it says `light` (dark theme: `dark`).

7. **The scrollback switch in Settings.** Settings > Terminal shows "Let clear erase the
   scrollback", ticked, under "Confirm before pasting", with its hover text. Untick, OK,
   run `clear` over SSH in an open tab: the history is still there above the screen.
   Tick it again, OK, `clear`: the history is gone. Note a tab that did not follow the
   change without a reconnect. On the first launch of the new build with an older config,
   the upgrade notice lists the setting as on.

The ED 3 rules for both values of the switch, the parser rules and the scrolled-back
paint count are proven by the native tests and the debug log; they need no hand check.

## 10. Left to the builder

- The queue's exact API names and block size within the rules of 6.1.1; whether the
  drain lives in `ssh_channel.c` or `ssh_io.c`.
- How the libssh2 stub scripts write results, and whether the drain tests sit in
  `test_channel_write.c` or a new file.
- The tab dot's drawing for the stall flag, using the `warning` intent from `ns_tokens()`,
  and the tooltip line's final wording in the tooltip's existing style.
- The debug event names beyond those given, following `dlog` conventions.
- The `Terminal` field layout (reply buffer, default colours, `title_seq`) and how the
  theme code reaches every session's terminal.
- Where the renderer stores the last painted offset and the blink phase.
- The exact wording of the README line, kept to the facts in 6.6.
- Removing the notes' Open items this change closes (the two `ssh_channel_write` entries,
  "Parser gaps", ED 3 from "Terminal escapes", blink and title from "Terminal attributes",
  the OSC 11 sentence, "Scrolled-back repaint storm", (b) of "Paint-path follow-ups") and
  adding the local shell's blocking pipe write as its own Open item.
