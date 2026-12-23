# ConPTY top anchoring, throttled resizes and Windows SSH hosts

**Date**: 2026-12-05
**Status**: Approved by the maintainer on 2026-12-05 ("proced with all 3").
**Branch**: `feat/conpty-anchor` (cut from `main` at `2de38cd`, v1.3.11)
**Supersedes**: slices 3 to 6 of `2026-10-18-conpty-resize-anchor-design.md` (its
sections 1, 3, 4 and 5, its integration and manual tests, and its section 6 "SSH, including
SSH to Windows" exclusion). Its section 0 (probe) and section 2 (the two reflow fixes) shipped
in PR #70 (v1.2.42) and stand; its probe outcome, recorded in
`2026-10-19-conpty-resize-probe-report.md`, is the evidence this spec builds on.
**Version**: one above `main`'s and this branch's last build, chosen at build time (the
version is bumped and the exe built once, after the final review's fix wave).

Line numbers below are as of `2de38cd` and are given only to find the code; the function
names are what the implementation goes by. The 2026-10 specs' line numbers are stale
(`window.c` has grown by about 1,600 lines, the ring buffer became lazily allocated and the
reflow became two-pass since).

---

## 1. Problem, briefly

Nutshell's reflow is bottom-anchored: after a resize the screen is the last `rows` rows of the
reflowed buffer, so a grow pulls history down onto the screen and a shrink pushes rows into
scrollback until the cursor's row is the last one. ConPTY's buffer is exactly its viewport and
is top-anchored: on a grow it keeps its top line and has nothing to pull down; on a shrink it
drops rows from the top only as far as its content needs; then it repaints its whole viewport
from `ESC[H`. Every history row Nutshell pulled onto the screen is overwritten by that repaint
and lost from both. The 2026-10-21 probe on Windows 11 build 26300.9711 confirmed this rule in
all four scenarios (grow, shrink with the cursor at the bottom, shrink with content below the
cursor, a width change), found that `PSEUDOCONSOLE_RESIZE_QUIRK` changes nothing, and found
today's model wrong on the grow only, between the resize and conhost's repaint
(21 differences). Until this ships, a grow in a local PowerShell tab strands the prompt
mid-screen and erases the history pulled down.

Three aggravating faults, all still present in today's code:

- Every intermediate size of a drag reaches ConPTY, and its frames arrive late; a frame drawn
  at a wider intermediate width wraps at the final width and scrolls screen rows into
  scrollback a second time (2026-10-18 spec, Problem, the 15:55:59 drag).
- `WM_DPICHANGED` (`window.c:6224`) calls `SetWindowPos` (`:6238`) before it rebuilds
  the renderer's fonts (`:6245-6258`), so the synchronous `WM_SIZE` fits the grid with the old
  DPI's character size first: a transient resize that ConPTY, with no scrollback, cannot undo.
- A reconnect of a local tab erases the dead shell's screen: the new ConPTY opens with
  `ESC[2J`, which clears the screen rows in place.

**SSH to a Windows host** has the same problem. Win32-OpenSSH runs the remote shell under a
server-side ConPTY, which answers every window-change request with the same top-anchored
full-viewport repaint. Today nothing distinguishes such a session: `CmdPlatform`
(`src/core/cmd_classify.h`) has no Windows value, platform detection reads screen text and only
ever tightens, and the server's identification string is never read.

---

## 2. Decisions taken here

The maintainer's decision (2026-12-05) for Windows SSH servers is a profile setting with three
values, **Auto / Off / On**: Off is today's bottom anchoring, On is top anchoring, Auto turns it
on when the server's SSH identification string says OpenSSH for Windows
(`libssh2_session_banner_get`). Local shell sessions are always top-anchored. The rest are this
spec's calls, each argued where it is specified:

1. **A logical line that straddles the old screen top is split there** (section 3.3), reversing
   the 2026-10-18 spec's round-2 rule that kept it whole on the screen side.
2. **The throttle follows the anchor, not the transport** (section 5): every top-anchored
   session is throttled, local or SSH; bottom-anchored SSH and telnet sessions keep the
   immediate resize.
3. **The starved-timer question is answered by construction, not by a measurement first**
   (section 5.4): `WM_EXITSIZEMOVE` flushes the pending size, which is harmless if the poll
   timer was never starved.
4. **The new profile field raises no upgrade notice and forces no save** (section 4.3).
5. **Telnet stays bottom-anchored and the profile control is shown for SSH only** (section 4.4).
6. **The SSH transport's per-tick size sync keeps the remote at the size last released**,
   not at the terminal's size (section 5.3), or it would undo the throttle on every tick.

---

## 3. Top-anchored reflow

### 3.1 The mode

`src/term/term.h` gains

```c
typedef enum { TERM_ANCHOR_BOTTOM = 0, TERM_ANCHOR_TOP = 1 } TermAnchor;
```

and `Terminal` gains `TermAnchor anchor`, set to `TERM_ANCHOR_BOTTOM` in `term_init()`
(`buffer.c:71`; `xmalloc` does not zero, so it is set beside `log_id`). The mode is read at
each resize; setting it never moves content. Who sets it is section 4.

`term_reflow_buffer()` (`buffer.c:170`) gains three parameters: `TermAnchor anchor`,
`int view_src` (the source logical index of the top row of a scrolled-back view, or -1) and
`int *out_view_row` (that row's first output row in the new buffer's logical numbering, or -1
when it was dropped or `view_src` was -1). `term_resize()` (`buffer.c:404`) passes:

- for the active buffer: `TERM_ANCHOR_BOTTOM` when the alternate screen is up (it has no
  scrollback and full-screen programs repaint it), otherwise `term->anchor`;
- for the saved primary while the alternate screen is up (`buffer.c:433-444`): `term->anchor`,
  because it is the main screen and `term_alt_screen_exit()` restores it.

### 3.2 The bottom branch is today's code

With `TERM_ANCHOR_BOTTOM` the function behaves exactly as now, byte for byte: `len`-based cell
limits, the strip of trailing empty rows, the top padding on a grow, the scrollback offset
clamp only. Every SSH-to-Linux and telnet session stays on it. `parser.c` is not changed.

### 3.3 The top branch

The top branch is the same two-pass loop (`buffer.c:198-304`) with five mode-dependent
decisions around it. **The per-cell copy (`buffer.c:257-277`) stays one loop shared by both
modes**: the top branch adds no second copy loop, so `feat/wide-chars` changes one place when
it makes reflow keep two-cell pairs whole (section 9).

Terms: `T = old_screen_top` (`buffer.c:192`, the source index of the old screen's row 0). A
row's **extent** is one past its last cell whose codepoint is not 0, scanned within
`min(len, old_cols)`; a row is **blank** when its extent is 0. ConPTY repaints with
`text ESC[K \r\n`. `len` cannot be trusted as the extent: after a reflow it may cover trailing
erased cells (the continuation rule copies full rows and sets `len` past them), and the reflow
counts content by codepoint (2026-10-18 spec, Problem); written spaces count as content. The scan is a new static helper
`term_row_extent(const TermRow *row, int old_cols)`; any non-zero codepoint counts, so a future
wide-character continuation sentinel counts as content with no change.

1. **The end of the segment.** Before pass 0, `E_src` is the later of the cursor's source row
   and the last non-blank source row in `[T, old_count)`. Source rows after `E_src` are blank
   and are not carried: the loop stops after `E_src`.
2. **The split at the old screen top.** Row `T` is treated as unwrapped everywhere in the loop
   (the new-row test at `:229`, the cursor-continuation case at `:249`), so when `T > 0` it
   always starts a new output row, and that row's `wrapped` flag is false. `S` is the output
   row it starts on (0 when `T` is 0).
3. **Cell limits by extent.** `cell_limit` is the row's extent, not `len`. The continuation rule
   (`:241-244`, a row followed by a wrapped row reflows all `old_cols` cells) applies only when
   that next row is at or before `E_src`, so a stale `wrapped` flag on a blank row past the
   segment cannot widen row `E_src`.
4. **The row count.** After pass 0, `end = max(last_content_row, new_cursor_row)` and
   `total = max(end + 1, S + new_rows)`. `dropped` and `needed` follow from `total` exactly as
   today (`:298-302`), so the two-pass drop-oldest rule is unchanged.
5. **No strip, no padding.** After pass 1, `new_count = needed`; the strip (`:317-323`) and the
   top padding (`:332-350`) are skipped. The screen is the last `new_rows` rows as everywhere
   else, so its top is `screen_top = new_count - new_rows`; the cursor's row and column are
   converted and clamped by the shared code (`:377-392`).

What this gives, in the old spec's words:

- **Fit** (`end + 1 - S <= new_rows`): `total = S + new_rows`, the screen top is row `S`, the
  rows below the segment are fresh blanks, nothing is pulled down, nothing is padded on top.
- **Overflow**: `total = end + 1`, the screen top is `end + 1 - new_rows`; the first
  `excess = end + 1 - S - new_rows` segment rows become scrollback; nothing below the cursor is
  dropped. The probe's shrink_below case is exactly this (rows `<01>`-`<03>` to scrollback,
  `<B> below` kept on row 7, cursor 3,3).
- **No scrollback row returns to the screen**: `screen_top >= S` always. After a grow, history
  stays above the screen, reachable by scrolling.
- **Capacity**: `dropped = total - new_capacity` rows, oldest first. Because
  `new_capacity = new_rows + max_scrollback` and `screen_top = total - new_rows`, the dropped
  rows are always scrollback rows (possibly some of an overflow's `excess`), never a screen row
  and never the cursor's. `lines_count >= rows` holds by construction (`total >= S + new_rows`),
  so `buffer.c:359` is a no-op here.
- **The cursor follows its row.** When content below the cursor pushes the cursor's own row
  above the new screen top, the shared clamp puts it on row 0. The probe never produced this
  case (shrink_below kept the cursor's row on screen), so it remains unprobed; ConPTY's repaint
  re-places the cursor absolutely, so the clamp lasts until the repaint. A test pins it.

**Why split the straddling line (designer's call 1).** The 2026-10-18 spec (1.3 step 2, round-2
finding 8) kept a logical line that began in scrollback and continued onto screen row 0 whole
on the screen side, so the segment started at the line's first row. That puts the line's head,
which ConPTY no longer has, on screen rows that ConPTY's next repaint overwrites from `ESC[H`:
the head is then lost from both, the exact failure this spec fixes, and it contradicts that
spec's own rule 1.4 ("no scrollback row returns to the screen"). conhost's view agrees with the
split: `tests/conpty_expect.h` refuses to predict a scenario with "a line straddling the
viewport's top, whose head conhost no longer has", and on a width change conhost rewraps the
continuation as a line of its own. The cost is that history shows that line broken in two at
the old screen top, both halves present once. On a height-only change the split changes no row
(a wrapped row's predecessor filled the width, so `T` started a new output row anyway); only
the `wrapped` flag goes.

### 3.4 Counters and the scroll offset

- `lines_recycled += dropped`, `epoch++` and `reflow_seq++` on commit, exactly as today
  (`buffer.c:463`, `:481-482`), in both modes; the saved primary's drop goes to
  `primary_lines_recycled`. `region_scroll_seq` and `erase_seq` are not touched by a resize.
- **Scroll offset, top mode only.** When `scrollback_offset > 0` on the main screen,
  `term_resize()` passes `view_src = old_count - old_rows - scrollback_offset` and, after the
  commit, sets `scrollback_offset = (new_count - rows) - out_view_row`, or the maximum offset
  when `out_view_row` is -1 (the row was dropped); then today's clamp
  (`buffer.c:497-501`, `term_max_scroll_offset()`) runs as now. The source row at the top of
  the view stays at the top of the view: on a height-only shrink with `excess` 10 and offset 12
  the offset becomes 22. A view that began mid-line keeps that row's text at the top, which is
  finer than the old spec's "the logical line's first row". An offset of 0 stays 0 (a live view
  keeps following). Bottom mode keeps the clamp only, so SSH-to-Linux behaviour does not change.

### 3.5 Reconnect keeps the old screen

New `void term_push_screen_to_scrollback(Terminal *term)` (`buffer.c`): if the alternate screen
is up it leaves it first (`term_alt_screen_exit()`; the program that would have restored the
primary is dead), then calls `term_scroll()` once per row from 0 to the later of the cursor's
row and the last non-blank screen row (by extent), then puts the cursor at (0,0).
`term_scroll()` already keeps `lines_recycled`, smart scrolling and the dirty marks right, and
it does not bump `epoch` (absolute line numbers stay valid).

In `on_status_click`'s reconnect branch (`window.c:2969` on), right after the
`session.reconnect` log line and before the local/SSH/telnet split: if
`s->term->anchor == TERM_ANCHOR_TOP`, call `term_push_screen_to_scrollback(s->term)`. The new
ConPTY's opening `ESC[2J` then clears blank rows. For a local tab the existing
`term_process("\r\n")` before `start_local_shell()` stays; for an SSH tab whose previous
connection was top-anchored (a Windows server) the same push runs before its status line. The
anchor in force at that moment is the previous connection's, which is the right one: it is the
screen that previous server drew.

---

## 4. Who is top-anchored

### 4.1 The decision, as a pure module

New `src/core/conpty_anchor.{c,h}`, built into `make test`:

```c
typedef enum { TOP_ANCHOR_AUTO = 0, TOP_ANCHOR_OFF = 1, TOP_ANCHOR_ON = 2 } TopAnchorMode;

TopAnchorMode top_anchor_mode_from_name(const char *tok); /* "auto"/"off"/"on"; NULL, "", any
                                                             other token -> TOP_ANCHOR_AUTO */
const char   *top_anchor_mode_name(TopAnchorMode m);      /* "auto", "off", "on" */
int           ssh_banner_is_windows(const char *banner);  /* 1 when it contains
                                                             "OpenSSH_for_Windows", ASCII
                                                             case-insensitive; NULL -> 0 */
TermAnchor    session_anchor_for(ProfileKind kind, TopAnchorMode mode, const char *banner);
```

`session_anchor_for()`: `PROFILE_KIND_LOCAL` gives `TERM_ANCHOR_TOP` whatever the mode;
`PROFILE_KIND_TELNET` gives `TERM_ANCHOR_BOTTOM`; SSH gives bottom for Off, top for On, and for
Auto top exactly when `ssh_banner_is_windows(banner)`. The matcher is a substring test so it
does not depend on whether libssh2 returns the line with or without its `SSH-2.0-` prefix
(Win32-OpenSSH sends `SSH-2.0-OpenSSH_for_Windows_9.5`, for example).

**Why the banner and not platform detection.** What decides the repaint behaviour is the PTY
host, the server's ConPTY, not the shell: a Windows server running `wsl.exe` or an onward `ssh`
to Linux still repaints through ConPTY, and Win32-OpenSSH identifies itself before any shell
output exists. Platform detection reads shell text, may only tighten the AI ruleset, and has no
Windows value; it is not consulted.

### 4.2 The profile field

`Profile` (`src/config/profile.h`) gains, after `platform`:

```c
char top_anchor[8]; /* "auto" (default), "off" or "on": SSH only, see conpty_anchor.h */
```

- **Default**: `config_profile_new()` (`loader.c:706`) sets `"auto"`.
- **Load** (`loader.c:1185-1190`, beside `platform`): `"top_anchor"` copied with `field_copy`
  when present; a missing key keeps the default. An unknown token is kept verbatim, as
  `platform` does, so the stored string survives this exe's save; it is read as Auto
  (`top_anchor_mode_from_name`).
- **Save** (`loader.c:1510-1512`): `"top_anchor"` written after `"platform"`, which therefore
  gains its trailing comma; `top_anchor` becomes the profile object's last key.
- No other code copies profile fields by name: `conn_profile = *info` carries it into the
  session.

### 4.3 Upgrade behaviour (designer's call 4)

No upgrade notice and no launch-time save. The CLAUDE.md rule ("New settings are written at
launch, and the user is told") exists for the optional-feature switches, whose decided value
the user must hear about, and its machinery (`config_setting_keys()`,
`ConfigLoadReport.missing`) covers the settings object only; no profile field has ever raised
it. This field is not an optional feature: it adds no DLL, no network destination and no
device. A profile without it reads as Auto, which behaves exactly as today for every server
that is not OpenSSH for Windows; for those it is the bug fix. The key appears in the file at the
next ordinary save; an older exe drops it again and the next load reads Auto, which is
harmless. A native test pins that a profile without the key loads as `"auto"` and leaves
`missing_count` unchanged, so this decision cannot later turn into a notice at every launch.

### 4.4 Where the mode is applied

- **Local**: `on_session_connect()` (`window.c:2299-2310`), right after `create_session()`:
  `s->term->anchor = session_anchor_for(kind, mode, NULL)` for local and telnet profiles,
  bottom for SSH while it is connecting. A local session is top from creation, so a failed
  spawn's error text and every reconnect are top too; nothing in `start_local_shell()` changes.
- **SSH**: in `WM_CONN_DONE` (`window.c:5944`), on success right after `s->ssh = job->ssh`
  (`:5970`) and before the transport is published and `sync_session_grid()` runs:
  `s->term->anchor = session_anchor_for(PROFILE_KIND_SSH, mode, ssh_session_banner(s->ssh))`.
  New `const char *ssh_session_banner(const SshSession *s)` in `src/term/ssh_session.c` returns
  `libssh2_session_banner_get(s->session)` or NULL; the connection thread has finished with
  the session when it posts `WM_CONN_DONE`, so the UI thread may read it. It is decided again
  at every successful connection, since a reconnect may reach a different server behind the
  same name. `tests/stubs/libssh2.h` gains the declaration (the stub build excludes
  `ssh_session.c`, so this only keeps the stub complete).
- **Telnet**: always bottom (designer's call 5): no banner exists, Windows' telnet server is
  long gone, and the control is hidden for telnet profiles.
- **Log**: `ssh.anchor` (`DLOG_SSH`, Info) with `mode=auto|off|on banner=<text> anchor=top|bottom`;
  the banner is printed with every byte outside printable ASCII replaced by `?` and cut at
  64 bytes, since it is text from the server.

### 4.5 The profile editor

`src/ui/resource.rc`, Session Manager dialog, right column: a new row at y 150 between Key
(132) and AI Notes, which moves down to y 168 with height 99 (it still ends at 267):

```
RTEXT     "Resize:",  IDC_STATIC_ANCHOR, 181, 152,  52,   8
COMBOBOX  IDC_COMBO_ANCHOR,              237, 150, 281,  60, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP
```

and the "AI Notes:" label moves with its edit. New ids in `src/ui/resource.h`:
`IDC_STATIC_ANCHOR 1030`, `IDC_COMBO_ANCHOR 1031` (both free today).

`src/ui/session_manager.c`:

- `WM_INITDIALOG` fills the combo with three rows, in `TopAnchorMode` order:
  `Auto-detect: top line on Windows servers`, `Off: keep the bottom line`,
  `On: keep the top line`. ("Auto-detect" matches the Platform combo's first row.)
- `form_clear()` selects row 0; `form_load()` selects
  `top_anchor_mode_from_name(pr->top_anchor)`; `form_read()` writes
  `top_anchor_mode_name(row)` for SSH, and leaves the profile's stored token unchanged for
  local and telnet (the field is not theirs to change, and a profile switched back to SSH gets
  its value again).
- `toggle_kind_fields()`: both new controls are shown for SSH only; they join the local list
  (`ssh_ids`) and the telnet list (`telnet_hide_ids`) of controls to hide.
- `k_help_map` gains `{ IDC_COMBO_ANCHOR, PH_RESIZE }`; `test_profile_help_every_editable_field_is_mapped`
  then holds the dialog to it.

The hover and F1 text, `PH_RESIZE` in `src/core/profile_help.{c,h}` (label "Resize", 343
bytes, within `PROFILE_HELP_TEXT_MAX`):

> What stays in place when the window is resized. A Windows server (OpenSSH for Windows)
> redraws its screen from the top after a resize, so the top line must stay put or the redraw
> overwrites lines. Auto-detect does that when the server says it is OpenSSH for Windows. Off
> keeps the bottom line in place, as before; On always keeps the top line.

`src/ui/help_guide.c`'s connection-details list (after the Platform entry, `:51-55`) gains a
`Resize:` entry in the same form.

### 4.6 Selftest and harness configs

The rule in `.claude/memory/MEMORY.md` (a new config field goes into the selftest and harness
configs) exists because a missing *settings* key raises the upgrade notice and its modal times
`make selftest-wine` out. A profile field raises nothing (4.3), and:

- the five `tests/selftest/*.config` files hold `"profiles": []`: nothing to add;
  `test_selftest_configs.c` checks settings keys and needs no change;
- `New-NutshellTestEnv`'s generated SSH profile (`tests/integration/NutshellIT.psm1:757-760`)
  already leaves `kind` and `platform` to `config_profile_new()`; it stays as it is, so every
  existing case runs with Auto, which against the harness's Linux host is bottom, today's
  behaviour. The `-ExtraProfiles` help text (`:674-689`) adds `top_anchor` to its field list.
  The cases in section 7.2 set it explicitly where they depend on it.

---

## 5. Throttled resizes

### 5.1 The throttle

Unchanged from the 2026-10-18 spec 3.1 in its timing, decided there and accepted by the
maintainer on 2026-10-19: the model resizes at once; the transport's resize is sent at most
once every `PTY_RESIZE_INTERVAL_MS` = 100 ms, leading and trailing edge, and the final size is
always sent. Pure, in new `src/core/pty_resize_throttle.{c,h}`:

```c
#define PTY_RESIZE_INTERVAL_MS 100
typedef struct { int sent_once; unsigned last_send_ms; int pending;
                 int sent_cols, sent_rows, cols, rows; } PtyResizeThrottle;
void prt_init(PtyResizeThrottle *t);
int  prt_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms); /* 1 = send now */
int  prt_take(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows);  /* 1 = send pending, once due */
int  prt_flush(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows); /* 1 = send pending now */
```

Two additions to the old design: `prt_flush()` (5.4), and a request equal to the size last
sent clears any pending size and sends nothing, so a shrink-and-back within one interval
reaches the transport as nothing (the old spec's 3.2 residual, now explicit). Interval
arithmetic is unsigned, so it is correct across the `GetTickCount()` wrap.

### 5.2 Who is throttled (designer's call 2)

`Session` (`window.c:154`) gains `PtyResizeThrottle resize_thr`, set with `prt_init()` in
`create_session()` (`window.c:1055`). A new `static void session_send_resize(Session *s,
int cols, int rows)` is the one sender: when `s->term->anchor == TERM_ANCHOR_TOP` it goes
through `prt_request(..., GetTickCount())`, otherwise it calls `s->io.resize` at once as
today. It replaces the three direct calls: `sync_session_grid()` (`:767`), `WM_CONN_DONE`
(`:6067-6068`) and `WM_SIZE` (`:6211-6212`). The 10 ms poll tick (`WM_TIMER` id 1, `:5288`)
calls `prt_take()` for each connected session before `io.poll`, and sends what it returns.

The anchor rather than the transport decides, because the hazard belongs to the far end: a
server-side ConPTY repaints the whole viewport for every window-change just as the local one
does, and over a network its late frames are later still. A session to Linux or a network
device keeps the immediate resize, so its behaviour does not change.

### 5.3 The SSH per-tick sync (designer's call 6)

`ssh_io_poll()` (`src/config/ssh_io.c:26`) calls `ssh_pty_resize(channel, term->cols,
term->rows)` on every tick to finish a size request that got `EAGAIN`. For a throttled session
that would send the model's size on the next tick and defeat the throttle. `SSHChannel` gains
`want_cols, want_rows`, set by `ssh_pty_request()` and by every `ssh_pty_resize()`; the poll
keeps the remote at the wanted size instead of the terminal's. For an unthrottled session the
two are equal on every tick (every `term_resize()` that commits is followed by `io.resize` in
the same handler, and `WM_CONN_DONE` sends the size explicitly), so SSH-to-Linux behaviour is
unchanged. The local transport already works this way (`local_pty_resize()` records
`want_cols`/`want_rows` and skips the size ConPTY has, `local_pty.c:647-653`).

### 5.4 The starved timer (designer's call 3)

The 2026-10 log showed no read between 15:55:59.091 and .603 during a drag, which suggests the
poll's `WM_TIMER` does not run inside the modal size loop. `prt_request()` already acts as the
trailing edge on any `WM_SIZE` that arrives 100 ms after the last send, so during a drag the
sends continue whether or not the timer runs. What a starved timer would hold back is the
**last** pending size after the final `WM_SIZE`. `WM_EXITSIZEMOVE` (not handled today) therefore
calls `prt_flush()` for every session and sends what is pending at once: the drag is over, so
there is nothing left to wait for. If the timer was not starved the flush finds nothing pending
and does nothing, so this is built rather than measured first. The `resize.send` log line (6.2)
names each send's edge, so the Windows drag check (8, check 2) shows which path ran.

### 5.5 What remains, accepted

As the old spec's 3.2, accepted by the maintainer on 2026-10-19: during a drag the far end's
size lags the model's by at most 100 ms plus a tick; output written meanwhile is drawn for the
far end's size and applied at the model's, so a stale frame can still scroll rows into
scrollback twice. Every ConPTY resize ends in a full repaint from `ESC[H`, so the screen
converges.

**Amended 2026-12-23, local shells only.** The stale frame was common, not rare: five quick
height steps turned 120 lines into 131, and a 5 s drag 300 into about 305. A local shell's
terminal now takes a size only when the throttle sends it, so it goes through the same sizes as
ConPTY; during a drag its reflow runs at most 100 ms behind the window. This replaces "the model
resizes at once" (5.1) and the `WM_EXITSIZEMOVE` flush (5.4) for them: the held size waits for
the poll tick, as ConPTY may still be repainting. SSH sessions are unchanged.

---

## 6. DPI order and logging

### 6.1 `WM_DPICHANGED`: fonts before `SetWindowPos`

`WM_DPICHANGED` (`window.c:6224-6266`) becomes:

1. `g_dpi`, `g_tab_height`, `g_left_margin` and the AI panel width rescale: unchanged.
2. **Moved up** from after the `SetWindowPos`: `renderer_free`/`renderer_init` at `newDpi`,
   `apply_config_colors`, `renderer_apply_theme`, `ns_font_flush`, `g_hMenuFont`,
   `tabs_set_font`, `ai_chat_refresh_fonts`.
3. `SetWindowPos` with the suggested rectangle, under `why=dpi` (6.2); its synchronous
   `WM_SIZE` now fits the final grid with the new character size.
4. The explicit `SendMessage(WM_SIZE)` stays, also under `why=dpi`: it is the only resize when
   the suggested rectangle equals the current size and the font alone changes the grid;
   otherwise the grid is already right and it only re-lays out the children.

No message is pumped between steps 2 and 3, and `renderer_init()` measures on the screen DC
from its `dpi` argument, so nothing reads a half-rebuilt renderer. A 200 % to 100 % move becomes
one resize instead of a transient shrink and a grow. This is churn reduction: under top mode the
transient no longer loses rows by itself, but it costs a reflow, a wrong-grid paint and a
ConPTY repaint.

### 6.2 Logging

- **`term.resize`** (Debug, `buffer.c:503-506`) appends, after its current fields so the order
  is kept: `cursor_before=r,c cursor=r,c anchor=top|bottom dropped=N why=<why>`. Rows are
  0-based like `issue.term`'s `cursor=`. `why` values: `size` (a system `WM_SIZE`), `dpi`,
  `zoom` (`apply_zoom_size`, `:3464`), `ai_dock` (`relayout_main`, `:2524`, whose five callers
  are all AI-dock changes), `settings` (the settings apply, `:2494`), `sync`
  (`sync_session_grid`), `other` (default). `term_resize(t, r, c)` becomes a wrapper for new
  `term_resize_why(t, r, c, "other")`, so the tests' existing calls are unchanged.
  `window.c` keeps a file-static `const char *g_size_why`, saved and restored around each
  synthetic `SendMessage(WM_SIZE)` and the `WM_DPICHANGED` `SetWindowPos`; `WM_SIZE` passes
  `g_size_why ? g_size_why : "size"`; `sync_session_grid()` passes `"sync"`.
- **`resize.send`** (Debug; `DLOG_SHELL` for a local session, `DLOG_SSH` for SSH and telnet),
  from `session_send_resize()` and the tick and flush paths: `cols=%d rows=%d
  edge=direct|lead|trail|flush`. Its count against `term.resize` shows the throttle at work for
  both transports alike; `shell.resize` (`local_pty.c:664`) is unchanged.
- **`ssh.anchor`**: section 4.4.
- **Snapshot**: `DlogSnapTerm` (`src/core/dlog_snapshot.h`) gains `const char *anchor`, printed
  through the NULL-safe `val()` as `anchor=…` at the end of `issue.term`, filled where
  `window.c` builds the snapshot (`:4241`).
- `2026-10-17-debug-logging-design.md` section 2 gains a short `term` table with `term.resize`
  and its fields, and the two new events.

---

## 7. Tests

Native first, every function declared and called in `tests/runner.c`. "Screen text" is the rows
read through `term_screen_to_phys()`; "history" is `term_extract_last_n()` over every logical
line. Native tests call `term_resize()` directly: no throttle is involved unless a test says so.

### 7.1 Native (`make test`)

**`tests/test_term_anchor.c`** (new), top mode unless a test says bottom:

- **Default**: `term_init()` gives `TERM_ANCHOR_BOTTOM`.
- **Grow, cursor at the bottom**: 10×20 holding 30 numbered lines, cursor row 9; to 20×20: row 0
  unchanged, cursor row 9, rows 10-19 blank, `lines_count - rows` unchanged.
- **Grow, cursor mid-screen**: 24 rows, 5 lines, cursor row 5; to 40 rows: cursor row 5, no
  history pulled down, no top padding.
- **Shrink, cursor at the bottom**: 24 full rows, cursor 23; to 14: scrollback grows by 10,
  row 0 is old row 10, cursor row 13.
- **Shrink, blank below the cursor**: cursor row 5 of 24; to 14: nothing moves.
- **Shrink, content below the cursor, fits**: the probe's shrink_below shape (12 rows, cursor
  row 6, text on row 10; to 8): old rows 0-2 go to scrollback, the text row stays on row 7,
  cursor row 3.
- **Shrink, content below the cursor pushes the cursor's row out**: cursor row 5, text on row
  20; to 14: `excess` 7, row 0 is old row 7, cursor clamped to row 0 (pinned; unprobed).
- **Stale `len`**: a row written 60 wide, then `\r` + `ab` + `ESC[K` (`len` forced to 60, as a reflow can leave it), has
  extent 2: a narrowing to 30 columns gives it one row, not two; a prompt `PS C:\>` with stale
  `len` 60 and the cursor at column 8 keeps column 8; a row of zero cells is blank.
- **Straddle, height-only**: a 30-character line on 20 columns whose second row is screen row
  0; grow by 5 rows: screen row 0 is still the continuation with `wrapped` false, scrollback
  ends with the head, history holds every character once.
- **Straddle, width**: the same line, narrowed to 10 columns: the head is rewrapped in
  scrollback, the continuation rewrapped from screen row 0; no character lost or doubled.
- **Width**: a 30-character line on 20 columns at the top rewraps to 3 rows at 10 and back to
  one row at 40.
- **Capacity**: a narrowing that overflows `max_scrollback` drops the oldest scrollback rows,
  keeps every screen row and the cursor, raises `lines_recycled` by exactly the rows dropped,
  and bumps `epoch` and `reflow_seq` by one each; with `max_scrollback` 2 and an overflow of
  5, the 3 oldest `excess` rows are the ones dropped.
- **Scroll offset**: scrolled back 12, a height-only shrink with `excess` 10 leaves offset 22
  and the same top visible text; a width change keeps the view's top source row's text at the
  top; offset 0 stays 0; a view whose top row was dropped ends at the maximum offset; bottom
  mode keeps today's clamp-only result (witness).
- **Round trip**: 24 rows, cursor on row 5, grow to 40 and back to 24: screen, cursor,
  `lines_count` and flags equal the original.
- **Alternate screen**: a resize with `?1049h` active gives the same alternate buffer as a
  bottom-mode terminal; after `?1049l` the primary is top-anchored at the new size.
- **Reconnect push**: text on rows 0-4, cursor row 5; `term_push_screen_to_scrollback()` then
  the recorded ConPTY opening (`ESC[2J ESC[m ESC[2;1H`) leave the old text in history once and
  a blank screen; with the alternate screen up it leaves it first; with `lines_count` at
  capacity `lines_recycled` grows by the rows pushed; `epoch` is unchanged.
- **Bottom-mode witness**: the 2026-10-18 log's sequence by direct calls (48×124 with 120
  numbered lines and a prompt; 38×103; 87×292) leaves the cursor on row 86 in bottom mode and
  on row 37 in top mode, before any repaint.
- **Fixture replays**: each of the four `tests/fixtures/conpty_resize_*.bin` is fed into a
  top-mode terminal at the scenario's old size; at the `ESC]9999;resize=COLSxROWS BEL` marker
  the test calls `term_resize()` and compares the model with `cpx_expected_after()` before
  feeding the post-resize bytes (0 differences), then again after them (0 differences). The
  grow fixture in bottom mode keeps its 21 differences before the repaint (witness). The
  model-to-`CpxView` helper `model_view()` moves from `tests/test_local_pty.c:1148` to
  `tests/conpty_expect.c` as `cpx_model_view()`, so both builds share it.
- **Logging** (fake dlog, `term` at Debug): `term.resize` carries `cursor_before=`, `cursor=`,
  `anchor=top`, `dropped=`, `why=other` from `term_resize()` and `why=dpi` from
  `term_resize_why()`; `issue.term` ends `anchor=top`, and `anchor=-` for NULL
  (`tests/test_dlog_snapshot.c` updated for the field).

**`tests/test_pty_resize_throttle.c`** (new): the twelve request times of the 15:55:59 drag
(.091, .135, .171, .202, .234, .284, .323, .354, .378, .416, .457, .489 with 157 to 121
columns) and `prt_take()` every 10 ms from .090 give exactly five sends: 157 at .091 (leading),
144 at .200, 132 at .300, 126 at .400, 121 at .500 (trailing); the same requests with **no**
takes and `prt_flush()` at .520 give the leading sends from `prt_request()` alone and 121 from
the flush; the last send is always the last request; a lone request sends at once; a request
equal to the last sent size clears the pending one and sends nothing; no take or flush without
a pending size; `prt_init()` state sends the first request at once; `now_ms` across the 2^32
wrap.

**`tests/test_conpty_anchor.c`** (new): the three tokens and their names round-trip; NULL,
`""`, `"ON"` and `"top"` read as Auto; the banner matcher accepts
`SSH-2.0-OpenSSH_for_Windows_9.5`, `OpenSSH_for_Windows_8.1` and a lower-case variant, and
rejects `SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13`, `SSH-2.0-Cisco-1.25`, `""` and NULL; the
decision table: local is top for every mode and banner, telnet bottom for every mode and banner,
SSH Off bottom and On top whatever the banner, Auto top only with a Windows banner.

**`tests/test_config.c`**: a new profile has `top_anchor` `"auto"`; `"on"` and `"off"`
round-trip through save and load; a profile without the key loads as `"auto"` and the load
report's `missing_count` equals that of the same file with the key (no notice); an unknown
token is kept verbatim through a save.

**`tests/test_profile_help.c`**: `PH_RESIZE` exists, names "Auto-detect" and "OpenSSH for
Windows", fits `PROFILE_HELP_TEXT_MAX`; the existing mapping test covers `IDC_COMBO_ANCHOR`.

### 7.2 Integration harness (gate tier, PowerShell; the maintainer runs it on Windows)

`automaton` has no `pwsh`, so these cases are written here and first run on the Windows box.

- **`local_resize_keeps_history`** (`tests/integration/cases/80-local-shell.ps1`), with
  `debug_enabled`, `debug_level_term = "debug"` and `debug_level_shell = "debug"`: a local `cmd`
  tab prints 120 numbered lines and then `KEEP_MARKER`. Five `Set-NutshellWindowSize` calls
  about 20 ms apart shrink the window step by step; the log must then show five `term.resize`
  lines with `anchor=top why=size` and at most two `resize.send` lines for them, the last with
  the final grid. The window then grows back the same way. Edit > Select All now covers the
  whole buffer, scrollback included (`selection_select_all()` over `term_logical_rows()`), so
  no wheel scrolling is needed: Select All, Copy (`Send-NutshellCommand` 2012 and 2010) and
  `Get-Clipboard` must hold every numbered line once, with `KEEP_MARKER` and the prompt last.
  The log checks of the old spec stay: the grow's `lines - rows` is not below its
  `lines_before - rows_before`, and the shrink's is above it by the rows that left the screen.
- **`local_shell`** (existing, which already exits and reconnects): before `exit` it prints
  `RECONNECT_MARKER`; after the reconnect, Select All and Copy must hold it exactly once.
- **`ssh_anchor_follows_profile`** (a new case in the SSH cases' file, against the harness's
  Linux host), with `debug_level_ssh = "debug"`: the generated profile (Auto) logs
  `ssh.anchor mode=auto` with `anchor=bottom`; an `-ExtraProfiles` copy of it with
  `top_anchor = "on"` logs `anchor=top`, and a resize on it logs `term.resize ... anchor=top`.
  This proves the field reaches the session without a Windows server.

`make wintest` adds nothing: Wine's `ResizePseudoConsole` fails, so no ConPTY resize can be
proven under it. The existing `test_local_pty_resize_parity` case switches its model to top
mode, so its next Windows run should report `model=AGREES` for grow (section 8, check 1).
`make selftest-wine` needs no change (4.6).

---

## 8. The Windows test log

The pull request adds `docs/test-log/vX.Y.Z-conpty-anchor.md` with only what no automated suite
reaches:

**Windows box runs** (Needs: the Windows box with the harness set up)

1. `mingw32-make wintest`, then the harness's three cases from 7.2. Expect: every case passes,
   and `test_local_pty_resize_parity` prints `VERDICT rule=AGREES model=AGREES` for every
   scenario, grow included. Note the failing case's output.

**Local shell** (Needs: two monitors at 200 % and 100 %, Terminal logging at Debug)

2. A local PowerShell tab with a few hundred lines; drag the window's corner continuously for a
   few seconds, grow and shrink. Expect: the prompt stays where PowerShell redraws it, the first
   lines are still reachable in scrollback, and the log shows `resize.send` lines with
   `edge=lead`/`trail` during the drag and the last one with the final size (an `edge=flush`
   at the end means the timer was starved). Note the drag's `term.resize` and `resize.send`
   counts.
3. Move that window between the 200 % and the 100 % monitor, both ways. Expect: one
   `term.resize why=dpi` per move with `anchor=top`, no transient size in between, the prompt on
   the row ConPTY places it, history intact. Repeat with an SSH tab to Linux: one `why=dpi`
   resize with `anchor=bottom`.

**Windows SSH server** (Needs: a Windows machine running OpenSSH Server)

4. An SSH profile to it with Resize on Auto-detect; connect, run `dir` a few times, then grow,
   shrink and narrow the window. Expect: `ssh.anchor mode=auto banner=...OpenSSH_for_Windows...
   anchor=top`; after each resize the prompt is where the server redraws it and the earlier
   output is in scrollback once. Note the banner as logged and anything left mid-screen. (This
   is also the first measurement of a server-side ConPTY through sshd.)
5. The Session Manager at 100 % and 200 %: the Resize row appears for an SSH profile only, its
   three choices read sensibly, and hovering it (or F1) shows its help. Expect: no overlap with
   Key or AI Notes. Note anything clipped.

---

## 9. Where this meets the other open branches

- **`feat/terminal-ssh-batch`** (repaint-storm fix in the renderer and the poll path; SSH write
  queue in `ssh_io.c`). Both edit the `WM_TIMER` poll loop (`window.c:5288` on): this branch
  adds a `prt_take()` call per session before `io.poll`, outside the paint decision that branch
  rewrites, so the conflict is positional. Both edit `ssh_io_poll()`'s size step: that branch
  sends a pending pty size ahead of queued writes; whichever lands second keeps this branch's
  rule that the size sent is the channel's wanted size (5.3), never `term->cols/rows`. The
  storm fix's in-view dirty test reads `scrollback_offset`, which top mode now keeps on the same
  row across a resize (3.4); every resize still marks all rows dirty, so nothing there changes.
- **`feat/wide-chars`** (built after this one; reflow will keep two-cell pairs whole). The top
  branch shares the single per-cell copy loop (3.3), so pair handling goes in one place;
  `term_row_extent()` counts any non-zero codepoint, so a continuation sentinel is content; the
  extent scan and `E_src` work on cells, not columns of text, and need nothing more.

---

## 10. Files

| Area | File | Change |
|---|---|---|
| term | `src/term/term.h` | `TermAnchor`, `anchor`, `term_resize_why()`, `term_push_screen_to_scrollback()` |
| term | `src/term/buffer.c` | `anchor` in `term_init`; top branch, `term_row_extent()`, view-row output; offset keeping; `term.resize` fields; push to scrollback |
| term | `src/term/ssh_session.{c,h}` | `ssh_session_banner()` |
| term | `src/term/ssh_pty.{c,h}`, `src/term/ssh_channel.h` | `want_cols`/`want_rows` |
| config | `src/config/ssh_io.c` | per-tick sync to the wanted size |
| config | `src/config/profile.h`, `src/config/loader.c` | `top_anchor`: default, load, save |
| core | `src/core/conpty_anchor.{c,h}` | new: mode tokens, banner matcher, decision |
| core | `src/core/pty_resize_throttle.{c,h}` | new: the throttle |
| core | `src/core/profile_help.{c,h}` | `PH_RESIZE` |
| core | `src/core/dlog_snapshot.{c,h}` | `anchor` in `issue.term` |
| ui | `src/ui/window.c` | `Session.resize_thr`; `session_send_resize()`; anchor at connect and `WM_CONN_DONE`; reconnect push; tick take; `WM_EXITSIZEMOVE` flush; DPI order; `g_size_why`; `ssh.anchor`, `resize.send`; snapshot |
| ui | `src/ui/session_manager.c`, `src/ui/resource.rc`, `src/ui/resource.h` | Resize row, ids 1030/1031 |
| ui | `src/ui/help_guide.c` | one sentence |
| ui | `src/ui/resource.h`, `README.md`, `build/win/nutshell.exe` | version bump and rebuilt exe, last |
| tests | `tests/test_term_anchor.c`, `tests/test_pty_resize_throttle.c`, `tests/test_conpty_anchor.c` | new |
| tests | `tests/test_config.c`, `tests/test_profile_help.c`, `tests/test_dlog_snapshot.c`, `tests/conpty_expect.{c,h}`, `tests/test_local_pty.c`, `tests/runner.c`, `tests/stubs/libssh2.h` | updated |
| tests | `tests/integration/cases/80-local-shell.ps1`, the SSH cases' file, `tests/integration/NutshellIT.psm1` (help text), `tests/integration/README.md` | cases |
| docs | `docs/superpowers/specs/2026-10-17-debug-logging-design.md`, `docs/test-log/vX.Y.Z-conpty-anchor.md` | `term` table; the test log |

`src/term/parser.c` is not changed.

---

## 11. Implementation order

Each is one task of the plan, test first:

1. **Top mode and the reconnect push** (section 3): `term.h`, `buffer.c`, `test_term_anchor.c`
   with the fixture replays.
2. **The decision and the profile field** (section 4): `conpty_anchor`, `profile.h`,
   `loader.c`, `profile_help`, the editor, the banner, the two apply points, `ssh.anchor`.
3. **The throttle** (section 5): `pty_resize_throttle`, `session_send_resize()`, the tick take,
   the `WM_EXITSIZEMOVE` flush, the SSH wanted size.
4. **DPI order and logging** (section 6), including the snapshot and the logging spec's table.
5. **Integration cases and the test log** (sections 7.2 and 8); the version bump and the exe
   once, after the final review's fix wave.

---

## 12. What the 2026-10 specs got wrong, and what changed under them

- **The straddling-line rule** (2026-10-18, 1.3 step 2): it returned a scrollback line's head
  to the screen, where ConPTY's repaint overwrites it; replaced by the split (3.3).
- **"Never segment rows" in the capacity rule** (1.3 step 6): with a small `max_scrollback`
  an overflow's `excess` rows are scrollback and may be dropped; what is guaranteed is every
  screen row and the cursor (3.3). The counting itself is now the existing two-pass reflow.
- **The integration case's wheel-then-Select-All workaround**: Select All now covers the
  whole buffer, scrollback included (`selection_select_all()`); the case copies directly (7.2).
- **The throttle only in `window.c`**: correct for local sessions, but the SSH transport's
  per-tick sync would undo it for a top-anchored SSH session (5.3).
- **Section 6's "SSH never sets the mode"**: replaced by the profile setting (section 4).
- **The cursor-clamp case "answered by the probe"**: the probe's shrink_below kept the cursor's
  row on screen, so the case where content below pushes it out remains unprobed (3.3).
- **Stale references**: the notes cited a non-existent
  `2026-10-19-conpty-resize-probe-and-reflow.md` (fixed in the notes with this spec); the
  survey's "settings path `:6067`" is `WM_CONN_DONE`'s explicit resize, and the settings apply
  is the synthetic `WM_SIZE` at `:2494`.

Since 2026-10-18 the code gained, and this spec keeps: lazy ring allocation (only the live part
holds rows), the two-pass drop-oldest narrowing reflow with `out_dropped`, `lines_recycled`,
`epoch` and `reflow_seq`, and the `scrollback_offset` clamp in `term_resize()`.

---

## 13. Open for the maintainer

1. **No upgrade notice for `top_anchor`** (4.3): the alternative is to add profile fields to the
   notice machinery, one line per profile, for a value that changes behaviour only for Windows
   servers.
2. **Splitting the straddling line** (3.3) instead of the 2026-10-18 rule.
3. **Throttling top-anchored SSH sessions** (5.2), not only local ones.
4. **Win32-OpenSSH without ConPTY** (old Windows Server builds use `ssh-shellhost`'s own console
   emulation): Auto picks top for them too, unmeasured; Off is the escape hatch.
5. **Telnet always bottom** (4.4), with no control.
