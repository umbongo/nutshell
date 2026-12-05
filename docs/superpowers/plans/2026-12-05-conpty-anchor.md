# ConPTY Top Anchoring Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A resize of a top-anchored session (every local shell, and SSH to OpenSSH for Windows through the profile's Auto / Off / On setting) keeps ConPTY's top line in place instead of pulling history onto rows ConPTY's repaint overwrites; resizes of those sessions reach the far end at most every 100 ms; a DPI move resizes once; a local reconnect keeps the dead shell's screen in history.

**Architecture:** `term_reflow_buffer()` gains a top branch beside today's bottom branch (same two-pass loop, one shared per-cell copy, five mode-dependent decisions), selected per `Terminal` by a new `anchor` field. Who is top-anchored is a pure decision in `src/core/conpty_anchor.c` from the profile kind, the new `Profile.top_anchor` token and the SSH server's banner; the throttle is a pure state machine in `src/core/pty_resize_throttle.c`. `window.c` only sets the anchor, routes every transport resize through one sender, and fixes the `WM_DPICHANGED` order.

**Tech Stack:** C11, Win32 (MinGW cross-compile), libssh2, the repo's `test_framework.h` native tests, `wintest` under Wine, `make selftest-wine`.

**Spec:** `docs/superpowers/specs/2026-12-05-conpty-anchor-design.md` (approved 2026-12-05; binding). This plan argues from it and does not repeat it: every "spec N.N" below means read that section, and its values are used verbatim. Line numbers are `main` at `2de38cd` and only help find the code.

**Decomposition:** the spec's section 11 order, tasks 1 to 4, one implementer at a time. Two placements the spec leaves open: the reconnect call into `term_push_screen_to_scrollback()` goes in Task 2 with the other `window.c` anchor wiring (Task 1 builds and tests the function); the `resize.send` log line goes in Task 3 with the sender that emits it. The spec's item 5 (integration cases and the test log) is in "After the last task".

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only; run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once, after the final review's fix wave.
- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Explicit casts between `size_t`/`unsigned`/`DWORD` and `int`; no local named like a parameter (`msg` in a WndProc).
- `src/ui/*.c` is not in the native build. Logic that needs a test goes in `src/core` or `src/term` (or `src/config`). `src/term/ssh_*.c` and `src/config/ssh_io.c` compile into `make test` only where real libssh2 is installed (the hosted `Native tests`, not `automaton`'s stub build); `tests/test_ssh.c` is excluded with them.
- Every new native test is declared and called in `tests/runner.c`; a new `wintest` test in `tests/win_runner.c`; a new `tests/*_win.c` goes into `WIN_ONLY_TESTS` (this plan adds none). New `src/core/*.c` and `tests/*.c` files are picked up by the Makefile's wildcards: the Makefile is not edited.
- Keep each file's line endings. CRLF files this plan touches: `src/term/buffer.c`, `src/config/loader.c`. Every other file it touches is LF; check a file not named here with `file`. Before every commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone.
- Design system: no `RGB(` literal in `src/ui`; no new `MessageBox`; no `CreateFont`. The Session Manager's new row is a dialog-template control and needs no drawing code.
- `src/term/parser.c` is not changed (spec 3.2, 10). With `TERM_ANCHOR_BOTTOM` the reflow is byte-for-byte today's: no existing reflow or resize test is edited, except where a task says so.
- `automaton` has 4 cores and 7 GB: never a plain `make -j`; use `make -j3` or none. One Wine run at a time (`wintest` and `selftest-wine` share the prefix; check `pgrep -a wine` first).
- Values from the spec, used verbatim: `TERM_ANCHOR_BOTTOM = 0`, `TERM_ANCHOR_TOP = 1`; `TOP_ANCHOR_AUTO = 0`, `TOP_ANCHOR_OFF = 1`, `TOP_ANCHOR_ON = 2`; tokens `"auto"`, `"off"`, `"on"`; marker `OpenSSH_for_Windows`; `PTY_RESIZE_INTERVAL_MS 100`; ids `IDC_STATIC_ANCHOR 1030`, `IDC_COMBO_ANCHOR 1031`; the three combo rows, the `PH_RESIZE` text (343 bytes) and every log field name exactly as spec 4.5 and 6.2 give them.
- **The task check**, at every task's verification step: `make test 2>&1 | tail -1` (0 failed; record the baseline count on the branch before Task 1), `make test SAN=1 2>&1 | tail -1` (0 failed, no leak), `make lint-gate` (exit 0), then `make -j3 release 2>&1 | grep -E "error|warning"` (no output) followed at once by `git restore build/win/nutshell.exe`. The "failing" step of every task runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Where this meets `feat/terminal-ssh-batch`

That branch (worktree `~/nutshell-wt/terminal-ssh-batch`, spec `docs/superpowers/specs/2026-12-05-terminal-ssh-fixes-design.md` on it) is built in parallel and may merge first. Before each task's commit, and before the final review, `git fetch origin && git log --oneline HEAD..origin/main`: if it has merged, `git rebase origin/main` and rerun the task check. The files where the two meet, and the rule for each:

| File | That branch | This branch | Rule when rebasing |
|---|---|---|---|
| `src/ui/window.c`, `WM_TIMER` id 1 poll loop (`:5288` on) | rewrites the paint decision (repaint storm) | `prt_take()` per session before `io.poll` (Task 3) | positional: the take stays before `io.poll`, outside the paint decision |
| `src/ui/window.c`, `on_status_click` reconnect branch (`:2969` on) | title clear beside `term_reset_mouse` | push to scrollback after the `session.reconnect` log line (Task 2) | keep both; the push stays after the log line, before the local/SSH/telnet split |
| `src/ui/window.c`, `create_session()` and the settings apply | sets its new setting on every terminal | `prt_init(&s->resize_thr)` (Task 3), `why=settings` (Task 4) | positional |
| `src/config/ssh_io.c`, `ssh_io_poll()` size step | sends a pending pty size ahead of queued writes | size step uses `channel->want_cols/want_rows` (Task 3) | the size sent is always the channel's wanted size, never `term->cols/rows` (spec 9) |
| `src/term/ssh_channel.h` (and `ssh_channel.c`), `SSHChannel` | write-queue fields | `want_cols`, `want_rows` (Task 3) | keep both sets of fields; `tests/test_ssh.c`'s stack-built `SSHChannel`s initialise all of them |
| `src/term/term.h`, `src/term/buffer.c` | adds `term_clear_scrollback`, `term_has_dirty_rows_in_view`, `term_mark_blink_rows_dirty` (and fields) | `TermAnchor`, `anchor`, reflow top branch, `term_resize_why`, `term_push_screen_to_scrollback` | positional; that branch does not touch `term_reflow_buffer`/`term_resize` |
| `src/config/loader.c`, `tests/test_config.c` | a new setting in the settings object and `k_setting_keys` | a profile key (Task 2) | different sections; both survive |
| `tests/runner.c`, `README.md` | new declarations; attribute line | new declarations; profile table row | positional |

## Review Focus

1. **A new transport inheriting the old one's throttle state.** A local shell that died after the window was resized, then reconnected at the new size, then resized back to the size last sent before it died: the throttle would see "equal to last sent" and send nothing, leaving ConPTY at the wrong size. Every new transport starts a fresh throttle. Test in Task 3 (`test_prt_init_forgets_last_sent`); the `prt_init()` calls are reviewed in `window.c`.
2. **Typing a long command line that began above the screen top when the window narrows.** The cursor sits on the straddling line's continuation; after the split and the rewrap it must still be on the same character. Test in Task 1 (`test_anchor_top_cursor_in_straddling_line`).
3. **The window squeezed to one row and restored.** Every line must be in history exactly once, nothing pulled back onto the screen, the cursor's text on the screen. Test in Task 1 (`test_anchor_top_one_row_and_back`).
4. **A prompt that exactly fills the width (pending wrap) on the last screen row, then a narrowing.** With a full screen there is nothing below the cursor, so top mode must give exactly what bottom mode gives, cursor included. Test in Task 1 (`test_anchor_top_pending_wrap_matches_bottom`).
5. **A stale `wrapped` flag on a blank row past the segment** (ConPTY's EL repaint leaves such rows). It must not widen row `E_src` to `old_cols` cells (spec 3.3 decision 3), which no spec test pins. Test in Task 1 (`test_anchor_top_stale_wrapped_past_segment`).

---

### Task 1: Top-anchored reflow and the push to scrollback

**Files:**
- Modify: `src/term/term.h` (LF): `TermAnchor`, `Terminal.anchor`, `term_push_screen_to_scrollback()`
- Modify: `src/term/buffer.c` (CRLF): `term_init()` (`:71`), `term_reflow_buffer()` (`:170`), `term_resize()` (`:404`), new static `term_row_extent()`, new `term_push_screen_to_scrollback()`
- Modify: `tests/conpty_expect.h`, `tests/conpty_expect.c`: gain `cpx_model_view()`
- Modify: `tests/test_local_pty.c`: delete `model_view()` (`:1148`), call `cpx_model_view()`; `test_local_pty_resize_parity`'s model terminal set to `TERM_ANCHOR_TOP`
- Create: `tests/test_term_anchor.c`
- Modify: `tests/runner.c`

**Interfaces:**
- Consumes: nothing from other tasks.
- Produces:

```c
/* term.h */
typedef enum { TERM_ANCHOR_BOTTOM = 0, TERM_ANCHOR_TOP = 1 } TermAnchor;
/* Terminal gains:  TermAnchor anchor;   set to TERM_ANCHOR_BOTTOM in term_init() */
void term_push_screen_to_scrollback(Terminal *term);   /* NULL tolerated */

/* buffer.c, static: three parameters appended after out_dropped */
static bool term_reflow_buffer(/* existing parameters */, TermAnchor anchor,
                               int view_src, int *out_view_row);
static int  term_row_extent(const TermRow *row, int old_cols);

/* tests/conpty_expect.h (includes term.h) */
void cpx_model_view(const Terminal *term, CpxView *v);  /* today's model_view(), moved verbatim */
```

- [ ] **Step 1: Write the failing tests** in `tests/test_term_anchor.c`

Helpers in the file (static): `feed(term, const char *s)` over `term_process()`; `screen_row_text(term, r, buf, cap)` through `term_screen_to_phys()`, trailing blanks trimmed; `history_count(term, "needle")` counting occurrences in `term_extract_last_n_dup(term, term_logical_rows(term), &len)`; `make_numbered(rows, cols, n)` that feeds lines `L000`..`L<n-1>` separated by `\r\n`. A top-mode terminal is `term_init()` then `t->anchor = TERM_ANCHOR_TOP`. Each test is the spec 7.1 bullet of the same subject, with its exact sizes and expectations:

```c
int test_anchor_default_is_bottom(void);              /* term_init() -> TERM_ANCHOR_BOTTOM */
int test_anchor_top_grow_cursor_bottom(void);         /* 10x20, 30 lines, cursor row 9 -> 20 rows:
                                                         row 0 text unchanged, cursor.row 9, rows 10-19 blank,
                                                         lines_count - rows unchanged */
int test_anchor_top_grow_cursor_mid(void);            /* 24 rows, 5 lines, cursor row 5 -> 40: cursor.row 5,
                                                         screen row 0 is "L000", lines_count == 40 */
int test_anchor_top_shrink_cursor_bottom(void);       /* 24 full rows, cursor 23 -> 14: lines_count - rows
                                                         grew by 10, row 0 is old row 10, cursor.row 13 */
int test_anchor_top_shrink_blank_below(void);         /* cursor row 5 of 24 -> 14: rows 0-5 unchanged, cursor.row 5,
                                                         lines_count - rows unchanged */
int test_anchor_top_shrink_below_fits(void);          /* 12 rows, cursor row 6, text on row 10 -> 8: old rows 0-2
                                                         in scrollback, the text on row 7, cursor.row 3 */
int test_anchor_top_shrink_below_pushes_cursor_out(void); /* cursor row 5, text on row 20, 24 -> 14: row 0 is
                                                         old row 7, cursor.row 0 (pinned; unprobed) */
int test_anchor_top_stale_len_extent(void);           /* 10x80: 60-wide row, then "\r" "ab" "\x1b[K": row len stays 60;
                                                         -> 30 cols: one row "ab"; "PS C:\\>" with len 60 and
                                                         cursor col 8 keeps col 8; a zero-cell row is blank */
int test_anchor_top_straddle_height_only(void);       /* 30-char line on 20 cols, continuation on screen row 0;
                                                         +5 rows: screen row 0 is the continuation, wrapped false,
                                                         last scrollback row is the head, each char once in history */
int test_anchor_top_straddle_width(void);             /* same line -> 10 cols: head rewrapped in scrollback,
                                                         continuation from screen row 0, no char lost or doubled */
int test_anchor_top_width_rewrap(void);               /* 30-char line at top on 20 cols -> 10: 3 rows; -> 40: 1 row */
int test_anchor_top_capacity_drops_oldest(void);      /* term_init(10, 20, 2), L000-L009 fill the screen, cursor row 9,
                                                         -> 5 rows: excess 5, dropped 3; lines_recycled += 3,
                                                         epoch and reflow_seq +1 each; scrollback is L003,L004;
                                                         screen L005-L009; cursor.row 4 */
int test_anchor_top_scroll_offset_kept(void);         /* 24 rows, 100 lines, cursor row 23, scrollback_offset 12;
                                                         -> 14 rows: offset 22 and the same top visible text;
                                                         a width change keeps the top row's text on top;
                                                         offset 0 stays 0; a dropped top row gives
                                                         term_max_scroll_offset(); bottom mode gives today's
                                                         clamp-only result (witness) */
int test_anchor_top_round_trip(void);                 /* 24 rows, cursor row 5, -> 40 -> 24: every screen row's
                                                         text and wrapped flag, cursor, lines_count equal */
int test_anchor_top_alt_screen(void);                 /* "\x1b[?1049h" up, resize: alt buffer equals a bottom-mode
                                                         twin's; after "\x1b[?1049l" the primary is top-anchored
                                                         at the new size (row 0 text kept, nothing pulled down) */
int test_anchor_push_screen_to_scrollback(void);      /* text rows 0-4, cursor row 5; push then feed
                                                         "\x1b[2J\x1b[m\x1b[2;1H": each old line once in history,
                                                         screen blank, epoch unchanged; with ?1049h up it leaves
                                                         the alt screen first; with lines_count at capacity
                                                         lines_recycled grows by 6 (rows 0..5 pushed) */
int test_anchor_bottom_witness_log_sequence(void);    /* 48x124, 120 lines + "PS C:\\> ", -> 38x103 -> 87x292:
                                                         bottom cursor.row 86, top cursor.row 37 */
int test_anchor_fixture_replays(void);                /* see below */
/* Review Focus */
int test_anchor_top_cursor_in_straddling_line(void);  /* a 50-char typed line on 20 cols whose head is in
                                                         scrollback, cursor on its char 45 (screen row 1, col 5);
                                                         -> 10 cols: the cell under the cursor holds the same char */
int test_anchor_top_one_row_and_back(void);           /* 24 rows, 40 lines, cursor row 23 -> 1 row -> 24: every
                                                         "Lnnn" exactly once in history; screen row 0 is the
                                                         cursor's line; rows below it blank */
int test_anchor_top_pending_wrap_matches_bottom(void);/* 10x20 full screen, last row exactly 20 chars, cursor in
                                                         the pending-wrap state; top and bottom twins -> 10x13:
                                                         identical screen text, wrapped flags and cursor */
int test_anchor_top_stale_wrapped_past_segment(void); /* 10x30, cursor row 3 after "abc"; force row 4 (zero cells)
                                                         wrapped = true; -> 10 cols: row 3 still "abc" on one
                                                         output row (not three), cursor col 3 */
```

`test_anchor_fixture_replays`: for each of `grow`, `shrink_bottom`, `shrink_below`, `width`, read `tests/fixtures/conpty_resize_<name>.bin` as `tests/test_term_conpty.c`'s `read_fixture()` does (skip with a printed line when unreadable, fail under `CI`, as `test_profile_help_every_editable_field_is_mapped` does); split it at `\x1b]9999;resize=`…`\x07`; feed the head to a top-mode `term_init(s->old_rows, s->old_cols, 1000)`; `term_resize(t, s->new_rows, s->new_cols)`; `cpx_model_view()` vs `cpx_expected_after()`: `ASSERT_EQ(cpx_view_diff(...), 0)`; feed the tail; diff again: 0. Then the `grow` fixture in bottom mode before its tail: `ASSERT_EQ(diff, 21)`. If that count is not 21, stop and report it; do not change the number.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | grep -E "FAIL|error|Tests Run"`
Expected: build failure (`TERM_ANCHOR_TOP` undeclared).

- [ ] **Step 3: Implement**

- `term.h`/`term_init()`: the enum and field; `anchor = TERM_ANCHOR_BOTTOM` set beside `log_id` (`xmalloc` does not zero).
- `term_row_extent()`: one past the last cell with a non-zero codepoint within `min(len, old_cols)`; 0 means blank.
- `term_reflow_buffer()`: with `TERM_ANCHOR_BOTTOM` the body is unchanged and `*out_view_row` is -1. With `TERM_ANCHOR_TOP`, spec 3.3's five decisions, in the existing loop: `E_src` before pass 0 (the loop stops after it); row `T` treated as unwrapped at the new-row test (`:229`) and the cursor-continuation case (`:249`); `cell_limit` from `term_row_extent()`, the continuation rule (`:241-244`) only when the next row is `<= E_src`; `total = max(end + 1, S + new_rows)` with `dropped`/`needed` from it as today (`:298-302`); `new_count = needed`, skipping the strip (`:317-323`) and the top padding (`:332-350`). The per-cell copy (`:257-277`) stays the one loop both modes run (spec 3.3, 9). `*out_view_row`: the output row on which source row `view_src` starts, minus `dropped`; -1 when that row is below `dropped` or `view_src` is -1.
- `term_resize()`: active buffer `anchor = alt_screen_active ? TERM_ANCHOR_BOTTOM : term->anchor`; saved primary `term->anchor`, `view_src` -1. `view_src = old_count - old_rows - scrollback_offset` only when top, main screen and `scrollback_offset > 0`, else -1. After the commit, when `view_src != -1`: `scrollback_offset = out_view_row == -1 ? term_max_scroll_offset(term) : (lines_count - rows) - out_view_row`, then today's clamp (`:497-501`) runs. Counters as today (spec 3.4).
- `term_push_screen_to_scrollback()`: spec 3.5. Leave the alt screen first if up (`term_alt_screen_exit()`), set `scroll_top = 0`, `scroll_bot = rows - 1`, call `term_scroll()` `last + 1` times where `last` is the later of `cursor.row` and the last screen row with a non-zero extent, then cursor to (0,0). It must not touch `epoch`.
- `cpx_model_view()`: move the body; `test_local_pty.c` calls it; the parity case's model terminal gets `anchor = TERM_ANCHOR_TOP` (spec 7.2).

- [ ] **Step 4: Run the task check** (Global Constraints), plus `xvfb-run -a make wintest 2>&1 | tail -3` (0 failed; `test_local_pty.c` changed).

Expected: every new test passes; the baseline count rises by the new tests only; no existing test edited.

- [ ] **Step 5: Commit**

```bash
git add src/term/term.h src/term/buffer.c tests/conpty_expect.h tests/conpty_expect.c \
        tests/test_local_pty.c tests/test_term_anchor.c tests/runner.c
git commit -m "feat(term): top-anchored reflow and push to scrollback"
```

---

### Task 2: Who is top-anchored: the decision, the profile field, the editor, the apply points

**Files:**
- Create: `src/core/conpty_anchor.h`, `src/core/conpty_anchor.c`, `tests/test_conpty_anchor.c`
- Modify: `src/config/profile.h` (`top_anchor` after `platform`), `src/config/loader.c` (CRLF; `config_profile_new()` `:706`, load `:1185-1190`, save `:1510-1512`)
- Modify: `src/core/profile_help.h`, `src/core/profile_help.c` (`PH_RESIZE`)
- Modify: `src/term/ssh_session.h`, `src/term/ssh_session.c` (`ssh_session_banner()`), `tests/stubs/libssh2.h` (declaration of `libssh2_session_banner_get`)
- Modify: `src/ui/resource.rc`, `src/ui/resource.h`, `src/ui/session_manager.c`, `src/ui/help_guide.c` (`:51-55`)
- Modify: `src/ui/window.c`: `on_session_connect()` (`:2299-2310`), `WM_CONN_DONE` (`:5970`), `on_status_click` reconnect (`:2982`)
- Modify: `tests/test_config.c`, `tests/test_profile_help.c`, `tests/runner.c`

**Interfaces:**
- Consumes: `TermAnchor`, `Terminal.anchor`, `term_push_screen_to_scrollback()` (Task 1).
- Produces:

```c
/* conpty_anchor.h (includes term.h for TermAnchor, profile_kind.h for ProfileKind) */
typedef enum { TOP_ANCHOR_AUTO = 0, TOP_ANCHOR_OFF = 1, TOP_ANCHOR_ON = 2 } TopAnchorMode;
TopAnchorMode top_anchor_mode_from_name(const char *tok); /* "auto"/"off"/"on"; anything else Auto */
const char   *top_anchor_mode_name(TopAnchorMode m);      /* "auto", "off", "on"; out of range "auto" */
int           ssh_banner_is_windows(const char *banner);  /* "OpenSSH_for_Windows", ASCII case-insensitive */
TermAnchor    session_anchor_for(ProfileKind kind, TopAnchorMode mode, const char *banner);
#define SSH_BANNER_LOG_MAX 64
void          ssh_banner_for_log(const char *banner, char *out, size_t cap); /* see Step 3 */

/* profile.h */   char top_anchor[8];   /* "auto" (default), "off" or "on" */
/* profile_help.h */  PH_RESIZE, inserted immediately before PH_AI_NOTES
/* ssh_session.h */   const char *ssh_session_banner(const SshSession *s); /* NULL for NULL or no banner */
```

- [ ] **Step 1: Write the failing tests**

`tests/test_conpty_anchor.c`, spec 7.1's bullet:

```c
int test_top_anchor_mode_names_round_trip(void);  /* each of 3 modes: from_name(name(m)) == m; names exact */
int test_top_anchor_mode_unknown_is_auto(void);   /* NULL, "", "ON", "top" -> TOP_ANCHOR_AUTO */
int test_ssh_banner_is_windows_accepts(void);     /* "SSH-2.0-OpenSSH_for_Windows_9.5",
                                                     "OpenSSH_for_Windows_8.1", "ssh-2.0-openssh_for_windows_9.5" */
int test_ssh_banner_is_windows_rejects(void);     /* "SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13",
                                                     "SSH-2.0-Cisco-1.25", "", NULL */
int test_session_anchor_for_table(void);          /* local: TOP for all 3 modes x {NULL, Windows, Ubuntu};
                                                     telnet: BOTTOM for all; SSH Off BOTTOM, On TOP for every
                                                     banner; Auto TOP only with the Windows banner */
int test_ssh_banner_for_log(void);                /* NULL -> "-"; "SSH-2.0-a\x01b\xC3" -> "SSH-2.0-a?b?";
                                                     a 100-byte printable banner -> its first 64 bytes;
                                                     cap 8 -> 7 bytes and a terminator */
```

`tests/test_config.c`, beside `test_config_profile_platform_*`:

```c
int test_config_profile_top_anchor_default_auto(void);    /* config_profile_new(): "auto" */
int test_config_profile_top_anchor_roundtrip(void);       /* "on" and "off" survive save + load */
int test_config_profile_top_anchor_missing_no_notice(void); /* a profile without the key loads "auto";
                                                     the load report's missing_count equals that of the same
                                                     file with "top_anchor":"auto" (report call as in
                                                     test_config_ai_enabled_missing_no_key_off) */
int test_config_profile_top_anchor_unknown_kept(void);    /* "sideways" loads verbatim, is saved verbatim,
                                                     and top_anchor_mode_from_name() reads it as Auto */
```

`tests/test_profile_help.c`: `test_profile_help_resize_text`: `profile_help_get(PH_RESIZE)` has label `"Resize"`, text equal to spec 4.5's quote, contains `"Auto-detect"` and `"OpenSSH for Windows"`, `strlen == 343 <= PROFILE_HELP_TEXT_MAX`. Update the comment above `ASSERT_EQ(editable, (int)PH_COUNT)` to list Resize; the mapping test then holds `IDC_COMBO_ANCHOR` to `PH_RESIZE`.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | grep -E "FAIL|error|Tests Run"`
Expected: build failure (`conpty_anchor.h` missing).

- [ ] **Step 3: Implement**

- `conpty_anchor.c`: spec 4.1. `ssh_banner_for_log()`: `"-"` for NULL; otherwise copies at most `min(SSH_BANNER_LOG_MAX, cap - 1)` bytes, each byte outside 0x20-0x7E written as `?`; always terminated.
- `profile.h`/`loader.c`: spec 4.2 (`field_copy` on load, unknown token kept; `"platform"` gains its trailing comma on save, `"top_anchor"` becomes the last key). No upgrade-notice change (spec 4.3).
- `profile_help`: `PH_RESIZE` in the enum and in `TABLE` at the same position, label `"Resize"`, spec 4.5's text verbatim.
- `ssh_session_banner()`: `libssh2_session_banner_get(s->session)` or NULL (spec 4.4). Stub: `const char *libssh2_session_banner_get(LIBSSH2_SESSION *session);`.
- `resource.rc`/`resource.h`: spec 4.5's two lines at y 150/152; "AI Notes:" label to y 171 and `IDC_EDIT_AI_NOTES` to `237, 168, 267, 99` (still ends at 267).
- `session_manager.c`: spec 4.5. In `toggle_kind_fields()` the two ids join `ssh_ids` (hidden for local) and `telnet_hide_ids`, and the non-local branch's explicit `SW_SHOW` list shows them for SSH. `k_help_map` gains `{ IDC_COMBO_ANCHOR, PH_RESIZE }`.
- `help_guide.c`: after the Platform entry, in the same `\r\n`-continued form: `- Resize: what stays in place when the window is resized. Auto-detect (default) keeps the top line for OpenSSH for Windows servers; Off keeps the bottom line; On always keeps the top line`.
- `window.c`, `on_session_connect()` after `create_session()`: `s->term->anchor = (kind == PROFILE_KIND_SSH) ? TERM_ANCHOR_BOTTOM : session_anchor_for(kind, TOP_ANCHOR_AUTO, NULL);`.
- `window.c`, `WM_CONN_DONE` on SSH success right after `s->ssh = job->ssh`, before the transport is published and `sync_session_grid()`: `s->term->anchor = session_anchor_for(PROFILE_KIND_SSH, top_anchor_mode_from_name(s->conn_profile.top_anchor), ssh_session_banner(s->ssh));` then `ssh.anchor` (`DLOG_SSH`, Info, `s->log_id`): `"mode=%s banner=%s anchor=%s"` with `top_anchor_mode_name()`, `ssh_banner_for_log()` into a `char[SSH_BANNER_LOG_MAX + 1]`, `top`/`bottom`.
- `window.c`, reconnect branch: right after the `session.reconnect` line, `if (s->term->anchor == TERM_ANCHOR_TOP) term_push_screen_to_scrollback(s->term);` (spec 3.5). The local path's `term_process("\r\n")` stays.

- [ ] **Step 4: Run the task check.** Expected: new tests pass, `test_profile_help_every_editable_field_is_mapped` passes with 13 editable fields, `test_ui_tokens_*` gates unchanged.

- [ ] **Step 5: Commit**

```bash
git add src/core/conpty_anchor.h src/core/conpty_anchor.c tests/test_conpty_anchor.c \
        src/config/profile.h src/config/loader.c src/core/profile_help.h src/core/profile_help.c \
        src/term/ssh_session.h src/term/ssh_session.c tests/stubs/libssh2.h \
        src/ui/resource.rc src/ui/resource.h src/ui/session_manager.c src/ui/help_guide.c \
        src/ui/window.c tests/test_config.c tests/test_profile_help.c tests/runner.c
git commit -m "feat: top anchoring for local shells and Windows SSH servers (profile Resize setting)"
```

---

### Task 3: The throttle and the SSH wanted size

**Files:**
- Create: `src/core/pty_resize_throttle.h`, `src/core/pty_resize_throttle.c`, `tests/test_pty_resize_throttle.c`
- Modify: `src/term/ssh_channel.h` (`want_cols`, `want_rows`), `src/term/ssh_channel.c` (`ssh_channel_open()` sets them), `src/term/ssh_pty.c` (`ssh_pty_request`, `ssh_pty_resize` set them), `src/config/ssh_io.c` (`ssh_io_poll()` `:26`)
- Modify: `src/ui/window.c`: `Session` (`:154`), `create_session()` (`:1055`), `session_send_resize()` (new), `sync_session_grid()` (`:767`), `WM_CONN_DONE` (`:6067-6068`), `WM_SIZE` (`:6211-6212`), `WM_TIMER` id 1 (`:5288`), `WM_EXITSIZEMOVE` (new case)
- Modify: `tests/test_ssh.c` (real libssh2 only), `tests/runner.c`

**Interfaces:**
- Consumes: `Terminal.anchor` (Task 1); the anchor values set in Task 2.
- Produces:

```c
/* pty_resize_throttle.h: spec 5.1 verbatim */
#define PTY_RESIZE_INTERVAL_MS 100
typedef struct { int sent_once; unsigned last_send_ms; int pending;
                 int sent_cols, sent_rows, cols, rows; } PtyResizeThrottle;
void prt_init(PtyResizeThrottle *t);
int  prt_request(PtyResizeThrottle *t, int cols, int rows, unsigned now_ms); /* 1 = send now */
int  prt_take(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows);  /* 1 = send pending, once due */
int  prt_flush(PtyResizeThrottle *t, unsigned now_ms, int *cols, int *rows); /* 1 = send pending now */

/* ssh_channel.h: SSHChannel gains */  int want_cols; int want_rows;
/* window.c */ static void session_send_resize(Session *s, int cols, int rows);
```

- [ ] **Step 1: Write the failing tests**

`tests/test_pty_resize_throttle.c`. The drag's twelve requests (ms after 15:55:59, rows fixed at 40) use these columns, chosen so the spec's five sends follow: .091 157, .135 150, .171 144, .202 140, .234 136, .284 132, .323 130, .354 128, .378 126, .416 124, .457 122, .489 121.

```c
int test_prt_drag_with_takes_five_sends(void);  /* prt_take() every 10 ms from 90 to 520, requests
                                                   interleaved by time (a take at t runs before a request at t):
                                                   sends exactly (157,91,lead) (144,200,trail) (132,300,trail)
                                                   (126,400,trail) (121,500,trail) */
int test_prt_drag_no_takes_flush(void);         /* same requests, no takes, prt_flush at 520: sends exactly
                                                   157@91, 140@202, 130@323, 122@457 from prt_request() and
                                                   121@520 from the flush; a second flush returns 0 */
int test_prt_lone_request_sends_at_once(void);  /* after a send at 0, a request at 500 returns 1 */
int test_prt_equal_to_sent_clears_pending(void);/* sent 100x30 at 0; request 90x30 at 20 (0); request 100x30
                                                   at 40 returns 0; prt_take at 200 and prt_flush return 0;
                                                   also returns 0 when 100x30 is asked again at 500 */
int test_prt_no_pending_no_send(void);          /* prt_take and prt_flush on a fresh and on a just-sent state: 0 */
int test_prt_init_first_request_sends(void);    /* prt_init then request at now 7: returns 1 */
int test_prt_wraps_at_2_32(void);               /* send at 0xFFFFFFF0u; request at 0x10u (+32 ms) returns 0;
                                                   take at 0x50u (+96) 0; take at 0x54u (+100) 1 */
int test_prt_init_forgets_last_sent(void);      /* Review Focus 1: send 100x30; prt_init; request 100x30: 1 */
```

`tests/test_ssh.c`: `test_pty_resize_records_wanted_size`: the existing sentinel channel (`last` 80x24) with `want_cols/want_rows` 0; `ssh_pty_resize(&ch, 80, 24)` returns 0 and leaves `want_cols == 80`, `want_rows == 24` (the same-size path never reaches libssh2). Every stack-built `SSHChannel` in that file sets the two new fields.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | grep -E "FAIL|error|Tests Run"`
Expected: build failure (`pty_resize_throttle.h` missing).

- [ ] **Step 3: Implement**

- The throttle, the rule in full: `prt_request()` with a valid size equal to `sent_cols/sent_rows` (and `sent_once`) clears `pending` and returns 0; else, when `!sent_once` or `now_ms - last_send_ms >= PTY_RESIZE_INTERVAL_MS` (unsigned subtraction), records it as sent at `now_ms`, clears `pending`, returns 1; else stores it as pending and returns 0. `prt_take()` sends the pending size only once the interval has passed; `prt_flush()` at once. A send records `sent_*`, `last_send_ms`, `sent_once = 1`, `pending = 0`. Non-positive sizes and NULL return 0.
- SSH (spec 5.3): `ssh_pty_request()` on success and every `ssh_pty_resize()` call with a valid size set `want_cols/want_rows` (before any early return); `ssh_io_poll()` calls `ssh_pty_resize(channel, channel->want_cols, channel->want_rows)` when `want_cols > 0`, never with `term->cols/rows`; update its comment. `ssh_channel_open()` uses `xmalloc` (not zeroed) and sets each field by hand: it sets `want_cols = want_rows = 0` beside `pending_*`.
- `window.c` (spec 5.2): `Session.resize_thr`; `prt_init()` in `create_session()` **and** wherever a transport is published (SSH and telnet success in `WM_CONN_DONE` before its explicit size send; `start_local_shell()` after a successful open), so no connection inherits another's state. `session_send_resize()` returns at once when `!s->io.ctx || !s->io.resize`; top anchor: `prt_request(&s->resize_thr, cols, rows, (unsigned)GetTickCount())` and calls `io.resize` only on 1 (`edge=lead`); bottom: `io.resize` at once (`edge=direct`). It replaces the three direct calls. `WM_TIMER` id 1: for each connected session, before its `io.poll`, `prt_take()` and send (`edge=trail`). New `case WM_EXITSIZEMOVE:` `prt_flush()` for every session and send (`edge=flush`), then let the message reach `DefWindowProc` as it does today. Iterate sessions the way the poll does.
- `resize.send` (spec 6.2), from those four paths only: `DLOG(local ? DLOG_SHELL : DLOG_SSH, DLOG_DEBUG, s->log_id, "resize.send", "cols=%d rows=%d edge=%s", ...)`.

- [ ] **Step 4: Run the task check**, plus `make selftest-wine 2>&1 | tail -3` (passes: the launch's resizes now go through the sender).

- [ ] **Step 5: Commit**

```bash
git add src/core/pty_resize_throttle.h src/core/pty_resize_throttle.c tests/test_pty_resize_throttle.c \
        src/term/ssh_channel.h src/term/ssh_channel.c src/term/ssh_pty.c src/config/ssh_io.c src/ui/window.c \
        tests/test_ssh.c tests/runner.c
git commit -m "feat: throttle top-anchored resizes to one per 100 ms"
```

---

### Task 4: DPI order, `term.resize` fields, `why`, and the snapshot

**Files:**
- Modify: `src/term/term.h`, `src/term/buffer.c` (CRLF): `term_resize_why()`, `term.resize` fields (`:503-506`)
- Modify: `src/core/dlog_snapshot.h`, `src/core/dlog_snapshot.c` (`DlogSnapTerm.anchor`)
- Modify: `src/ui/window.c`: `WM_DPICHANGED` (`:6224-6266`), `g_size_why`, `WM_SIZE` (`:6146`), `relayout_main` (`:2524`), the settings apply (`:2494`), `apply_zoom_size` (`:3464`), `sync_session_grid()`, the snapshot build (`:4241`)
- Modify: `tests/test_term_anchor.c`, `tests/test_dlog_snapshot.c`, `tests/runner.c`
- Modify: `docs/superpowers/specs/2026-10-17-debug-logging-design.md` (section 2: a `term` table)

**Interfaces:**
- Consumes: `Terminal.anchor` (Task 1); `resize.send`, `ssh.anchor` (Tasks 2, 3) for the logging spec's table.
- Produces:

```c
/* term.h */
bool term_resize_why(Terminal *term, int rows, int cols, const char *why); /* NULL why logs "other" */
bool term_resize(Terminal *term, int rows, int cols);  /* now term_resize_why(t, r, c, "other") */
/* dlog_snapshot.h, DlogSnapTerm gains, last: */
const char *anchor;   /* "top", "bottom"; NULL = "-" */
```

- [ ] **Step 1: Write the failing tests**

In `tests/test_term_anchor.c` (fake dlog, `term` category at Debug, set up and read back as `tests/test_dlog.c` does around `:689`):

```c
int test_anchor_resize_log_fields(void); /* top terminal, cursor (5,3), a shrink: the term.resize line keeps its
                                            current fields first, then contains "cursor_before=5,3",
                                            "cursor=<r>,<c>" of the result, "anchor=top", "dropped=0", "why=other" */
int test_anchor_resize_why_log(void);    /* term_resize_why(t, r, c, "dpi"): "why=dpi"; bottom terminal:
                                            "anchor=bottom"; a capacity overflow logs its dropped count */
```

`tests/test_dlog_snapshot.c`: the existing `issue.term` case sets `anchor = "top"` and the fields end `" anchor=top"`; a second case with `anchor = NULL` ends `" anchor=-"`. Any existing exact-match expectation of the `issue.term` fields is updated for the new tail.

- [ ] **Step 2: Run the tests to verify they fail**

Run: `make test 2>&1 | grep -E "FAIL|error|Tests Run"`
Expected: build failure (`term_resize_why` undeclared).

- [ ] **Step 3: Implement**

- `term.resize`: after `alt=%d` append `" cursor_before=%d,%d cursor=%d,%d anchor=%s dropped=%llu why=%s"` (0-based rows; `dropped` is the active buffer's; `top`/`bottom` from `term->anchor`).
- `dlog_snapshot.c`: `anchor=%s` through `val()` at the end of `issue.term`; `window.c` fills it from the active terminal.
- `window.c`: `static const char *g_size_why;` the synthetic `SendMessage(WM_SIZE)`s save it, set `"ai_dock"` (`relayout_main`), `"settings"` (settings apply), `"zoom"` (`apply_zoom_size`), `"dpi"` (both in `WM_DPICHANGED`), and restore it after; `WM_SIZE` calls `term_resize_why(..., g_size_why ? g_size_why : "size")`; `sync_session_grid()` passes `"sync"`.
- `WM_DPICHANGED`: spec 6.1's order. The renderer rebuild block moves above `SetWindowPos`, no message pumped in between; `SetWindowPos` and the explicit `WM_SIZE` both run under `why=dpi`.
- Logging spec: section 2 gains a `term` table: `term.resize` (Debug, every field old and new), `resize.send` (Debug, `shell`/`ssh`, `cols rows edge=direct|lead|trail|flush`), `ssh.anchor` (Info, `mode banner anchor`), and `issue.term`'s `anchor=`.

- [ ] **Step 4: Run the task check**, plus `make selftest-wine 2>&1 | tail -3`.

- [ ] **Step 5: Commit**

```bash
git add src/term/term.h src/term/buffer.c src/core/dlog_snapshot.h src/core/dlog_snapshot.c \
        src/ui/window.c tests/test_term_anchor.c tests/test_dlog_snapshot.c tests/runner.c \
        docs/superpowers/specs/2026-10-17-debug-logging-design.md
git commit -m "feat: fonts before SetWindowPos on a DPI change; resize log fields and why"
```

---

## After the last task

Run by the main session, in this order. Each task above was reviewed by **claude-opus-5-5** (a fresh agent per task, given the task's diff); the maintainer sees each review's findings before a fixer is dispatched (CLAUDE.md).

1. **Integration cases and README** (one commit, `claude-sonnet-5-5`, before the final review so it is reviewed with the rest; PowerShell, which `automaton` cannot parse or run, so it is first run on the Windows box):
   - `tests/integration/cases/80-local-shell.ps1`: new case `local_resize_keeps_history` and the `local_shell` case's `RECONNECT_MARKER` check, exactly as spec 7.2 gives them.
   - `tests/integration/cases/10-terminal.ps1` (the SSH cases' file): new case `ssh_anchor_follows_profile`, spec 7.2, with an `-ExtraProfiles` copy carrying `top_anchor = "on"` as `85-telnet.ps1` passes extra profiles.
   - `tests/integration/NutshellIT.psm1`: `top_anchor` in the `-ExtraProfiles` help text (`:674-689`) only; the generated profile is unchanged (spec 4.6). `tests/integration/README.md`: the three cases in its case list.
   - `README.md`: a **Resize** row after **Platform** in the session profile table (`:76`): SSH only; **Auto-detect** (the default) keeps the top line when the server says it is OpenSSH for Windows; **Off** keeps the bottom line, as before; **On** always keeps the top line; local shells always keep the top line, Telnet the bottom. `make test` still passes (`tests/test_shortcuts.c` reads `README.md`).
2. **Final review** of the whole branch diff against `main` by **claude-fable-5-2** (not Opus, which reviewed the tasks; effort set explicitly), given the diff, the spec and this plan's Review Focus. The maintainer sees its findings; then one fix wave by `claude-sonnet-5-5`, and the task check.
3. **Once, after that fix wave**: `git fetch origin`; the version is one above both `main`'s `APP_VERSION` and this branch's last build at that moment (patch never past 99). Bump `APP_VERSION` and `APP_VERSION_BINARY` in `src/ui/resource.h` and README's `**Version**:` line; `make clean && make release` (on `automaton` only); `make test`; `xvfb-run -a make wintest`; `make selftest-wine`; commit `build/win/nutshell.exe` with the bump.
4. **The Windows test log**, `docs/test-log/vX.Y.Z-conpty-anchor.md` in `docs/test-log/README.md`'s format: spec section 8's five checks and nothing the automated suites prove.
5. **Notes**: in `docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`'s Open list, replace "top-anchored ConPTY reflow" with: the Windows checks pending in the new test log; Win32-OpenSSH without ConPTY (`ssh-shellhost`) unmeasured, Off is the escape hatch (spec 13.4); the cursor-pushed-out case unprobed (spec 3.3).
6. **The gate**: push; `gh pr create --draft` with the `Models:` line (`claude-opus-5-5 (spec, plan, task reviews, orchestration); claude-sonnet-5-5 (implementation, fixes); claude-fable-5-2 (final review)`); then CLAUDE.md's flow: `gh pr ready N`, `gh pr checks N --watch` until every check is green (CodeQL included), `gh pr merge N --merge --auto`, and tell the maintainer what went in. If `feat/terminal-ssh-batch` merged meanwhile, rebase per the table above, rebuild with a fresh bump if `main`'s version passed this one, and rerun step 3's checks first.
