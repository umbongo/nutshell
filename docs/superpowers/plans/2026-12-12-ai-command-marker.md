# AI Command Marker Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A bar in the terminal's left margin beside every row of a command line the AI assistant sent, in the live screen and the scrollback, that never sits beside a line the AI did not send.

**Architecture:** Each `TermRow` gains a 16-bit `origin` id (in existing padding). The dispatcher stamps the cursor row when it sends a command; the id follows auto-wrap while open and is sealed at the next prompt, which checks the rows show the command and records a 32-bit print of their text. At paint time a sealed run is drawn only while its rows still have that print. The lifecycle is `src/core/term_origin.{c,h}` plus small hooks in the parser and the reflow; the bar geometry is a pure `src/core/origin_bar.{c,h}`; the Win32 side paints the margin, shows a tooltip and wires the dispatcher.

**Tech Stack:** C11, Win32 GDI (MinGW cross-compile), the repo's `test_framework.h` native tests, the `wintest` harness under Wine.

**Spec:** `docs/superpowers/specs/2026-12-05-ai-command-marker-design.md` (approved 2026-12-05, merge of PR #142; binding). Sections cited below by number: §5 lifecycle (and its "Wide cells and combining marks"), §6 the keep/clear table, §7 ConPTY, §8 the visual, §10 testing.

**Decomposition:** seven tasks. 1-3 are the terminal model (`src/term`, `src/core/term_origin`), 4 the pure bar geometry, 5 the Win32 paint and tooltip, 6 the dispatcher wiring, 7 the demo state, README and gallery. Order: 1, 2, then {3, 4, 6} in any order or in parallel, then 5 (needs 4), then 7 (needs 2 and touches `window.c` after 5).

## Global Constraints

- **No version bump and no committed exe in any task.** Where a task changes `src/ui`, `make -j3 release 2>&1 | grep -E "error|warning"` (no output) is a compile check only; run `git restore build/win/nutshell.exe` straight after it. The bump and the one build happen after the final review ("After the last task").
- **No new config field.** The marker has no setting (spec §2 non-goals, §3: not an optional feature), so `src/config/loader.c`, the selftest config and the harness configs are not touched.
- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Cast explicitly between `int`, `size_t`, `uint16_t` and `uint32_t`; no local named like a parameter (`msg` in a WndProc).
- `src/ui/*.c` is not in the native build. Logic that needs a test goes in `src/core` or `src/term`.
- Design-system rules (CLAUDE.md): no `RGB(` literal in `src/ui`; sizes through `ns_scale(px, dpi)` and the `ns_type.h` names (`SP_XS`, `STROKE_HAIRLINE`); colours from `ns_tokens()`; tooltips through `ns_tip`; hover through `ns_hover`.
- Every new native test is declared and called in `tests/runner.c`; every new `wintest` test in `tests/win_runner.c`. A new `tests/*_win.c` goes into `WIN_ONLY_TESTS`; every source that `buffer.c`, `parser.c` or `renderer.c` newly needs goes into `WIN_TEST_SRCS` (`Makefile`), or `make wintest` stops linking.
- Keep each file's line endings. CRLF files this plan touches: `src/term/buffer.c`, `src/term/parser.c`, `tests/test_ui_theme.c`, `Makefile`. New files are LF. Before every commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone.
- Use `make -j3` or no `-j`; one Wine run at a time per prefix.
- **The task check**, at every task's verification step: `make test 2>&1 | tail -1` (0 failed; count up by the task's new tests), `make test SAN=1 2>&1 | tail -1` (0 failed, no leak), `make lint-gate` (exit 0). Tasks that change Win32 code add the compile check above; tasks that change `renderer.c`, `buffer.c`, `parser.c` or `WIN_TEST_SRCS` add `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest 2>&1 | tail -3` (0 failed). The failing-test step runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with: `Models: claude-sonnet-5-5 (implementation)` and `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **The dispatcher's terminal changes while a command is open** (tab switch, disconnect, session close, panel undock, the assistant switched off): the seal must run on the terminal that was stamped, before the pointer changes, and never on another terminal. No native test can reach it; the Task 6 reviewer reads every path that assigns `d->active_term`.
2. **The user types while an id is open** (an AI command that waits for input, or a slow prompt): a long typed line that wraps must stay unmarked. Test in Task 1 (`test_origin_wrap_user_line_after_echo_unmarked`).
3. **The view scrolled back across a run** (a run starting above the view or ending below it): the run is returned with `starts_here`/`ends_here` false and gets no top inset. Tests in Task 2 (`test_origin_runs_scrolled_view`) and Task 4 (`test_origin_bar_run_continues_above`).
4. **Id reuse after 65535 stamps**: an old row deep in the scrollback carrying a reused id must lose its bar (print fails), never borrow the new run's. Test in Task 2 (`test_origin_reused_id_old_row_hidden`).
5. **A seal while the alternate screen is up** (an AI command that leaves tmux or vim running at the prompt the dispatcher sees): the seal reads the saved primary ring, not the alternate one. Test in Task 2 (`test_origin_seal_while_alt_up`).

## Code map (main at d54d99f, v1.3.23)

| What | Where |
|---|---|
| `TermRow` (add `origin` after `wide_pad`) | `src/term/term.h:57-66` |
| `Terminal` (add the origin fields near `anchor`, the last field) | `src/term/term.h:82-246` |
| `term_init` (allocates with `xmalloc`: not zeroed) | `src/term/buffer.c:82` |
| `term_row_alloc`, `term_row_fill` | `src/term/buffer.c:26-56` |
| `term_reflow_buffer`; its per-source-row start `:293-298`; empty-continuation step `:319-325`; cell write `:373-390`; padding fill `:471` | `src/term/buffer.c:210-...` |
| `term_push_screen_to_scrollback`, `term_reset` (RIS), `term_clear_scrollback`, `term_scroll` | `src/term/buffer.c:667`, `:768`, `:810`, `:854` |
| `term_view_to_logical`, `term_logical_rows`, `term_screen_to_phys` | `src/term/buffer.c:954`, `term.h` (inline), `buffer.c:940` |
| `term_alt_screen_enter`/`_exit` | `src/term/buffer.c:1166`, `:1224` |
| `wrap_line` (auto-wrap), `term_put_char` (wide pad wrap at `:218-232`) | `src/term/parser.c:151-168`, `:207-259` |
| ED (`'J'`): ED 0 `:656-680`, ED 1 `:681-705`, ED 2 `:706-723`, ED 3 `:724-728` | `src/term/parser.c:654-729` |
| `uc_width` | `src/core/unicode_width.h:12` |
| `execute_command` (`runcmd_capture_start` at `:660`, writes at `:672-686`) | `src/ui/ai_chat_dispatch.c:628-688` |
| `ai_chat_dispatch_cancel` | `src/ui/ai_chat_dispatch.c:796-880` |
| tick: entry completed before the next send / at batch end | `src/ui/ai_chat_dispatch.c:1171`, `:1332` |
| `AiChatData` dispatcher fields | `src/ui/ai_chat_internal.h:256-264` |
| `ai_chat_set_session` (assigns `active_term` at `:2542`, no cancel) | `src/ui/ai_chat.c:2537` |
| `do_session_switch` (cancel `:2805` before `active_term` `:2844`); panel `WM_DESTROY` cancel `:2335` | `src/ui/ai_chat.c` |
| `TERM_LEFT_MARGIN` 6, `g_left_margin` | `src/ui/window.c:122`, `:125` |
| WM_PAINT margin fill (`/* Left margin gutter */`) | `src/ui/window.c:6803-6807` |
| `WM_MOUSEMOVE`; `WM_DPICHANGED`; `renderer_apply_theme(` calls | `src/ui/window.c:7246`, `:6688`, `:2642 :2883 :3665 :5265 :6709` |
| `create_demo_session` (`term_say(s->term, term_buf, ...)`) | `src/ui/window.c:~2790-2840` |
| `ns_tip_create`, `ns_tip_add_rect`, `ns_tip_move_rect` | `src/ui/ns_tip.h` |
| `STATE_NAMES`, transcript choice | `src/core/ui_demo.c:24-31`, `:689-696` |
| `WIN_ONLY_TESTS`, `WIN_TEST_SRCS` | `Makefile:164`, `:292` |
| Fixture replays to copy from | `tests/test_term_conpty.c:307` (ps51), `tests/test_term_anchor.c:579-620` (resize) |

---

### Task 1: The origin field, the stamp, and what keeps or clears an id

**Files:**
- Create: `src/core/term_origin.h`, `src/core/term_origin.c`, `tests/test_term_origin.c`
- Modify: `src/term/term.h` (TermRow field; Terminal fields), `src/term/buffer.c` (`term_init`, `term_row_alloc`, `term_row_fill`), `src/term/parser.c` (`wrap_line`, ED), `tests/runner.c`, `Makefile` (`WIN_TEST_SRCS` += `src/core/term_origin.c`)
- Do not touch: `term_reflow_buffer` (Task 3), anything in `src/ui`.

**Interfaces:**
- Produces, in `term.h`:
  - `TermRow.origin` — `uint16_t`, 0 = none, placed right after `bool wide_pad` (offset 20; `sizeof(TermRow)` stays 40).
  - `typedef struct { uint16_t id; uint32_t print; } TermOriginSeal;` and `#define TERM_ORIGIN_SEALS 64`.
  - In `Terminal`: `uint16_t origin_next;` (next id, never 0), `uint16_t origin_open;` (0 = none), `TermOriginSeal origin_seals[TERM_ORIGIN_SEALS];` (slot = `id % 64`).
- Produces, in `term_origin.h` (includes `term.h`):
  - `uint16_t term_origin_stamp(Terminal *t);`
  - `void term_origin_seal(Terminal *t, const char *cmd);` — declared here; Task 1 implements only the form `cmd == NULL` (close the open id: `origin_open = 0`, store nothing). Task 2 replaces the body.
  - `void term_origin_on_wrap(const Terminal *t, const TermRow *from, TermRow *to);`
  - `void term_origin_on_erase(const Terminal *t, TermRow *row, bool clear_open);`

**Rulings:**
- `term_init` uses `xmalloc` (not zeroed): set `origin_next = 1`, `origin_open = 0`, zero `origin_seals`. `term_row_alloc` and `term_row_fill` set `origin = 0` (every recycle, refill, RIS, region scroll's refilled rows, reflow padding and alternate-screen rows go through these: spec §6 "cleared").
- **Stamp** (spec §5 item 1): NULL returns 0. Otherwise first `term_origin_seal(t, NULL)` if an id is open. Then return 0 with nothing stamped when `alt_screen_active` or `cursor.row` is outside `[0, rows)`. Else take `id = origin_next`, advance `origin_next` (65535 wraps to 1, never 0), set the cursor row's `origin = id` and `dirty = true`, set `origin_open = id`, return `id`. Read the cursor row with `term->lines[term_screen_to_phys(t, cursor.row)]` (do not stamp `gen`).
- **Wrap** (§5 item 2): in `wrap_line`, read the cursor's row pointer before the move (unstamped, as `put_mark` does). After the new row is marked `wrapped`, call `term_origin_on_wrap(term, from, row)`: when `t->origin_open != 0 && from && from->origin == t->origin_open`, set `to->origin = t->origin_open`. Otherwise leave `to->origin` as it is. A wide character's pad-and-wrap goes through `wrap_line`, so it is covered.
- **Erase** (§6): `term_origin_on_erase(t, row, clear_open)` sets `row->origin = 0` when `clear_open`, or when `row->origin != t->origin_open`. In ED: `wipe = (n == 2) || (n == 0 && after_home && !term->alt_screen_active)`. With `wipe`, every screen row gets `on_erase(..., true)` (ED 2 does not move the cursor; ED 0 after home is at row 0, so it reaches every row). Without `wipe`, ED 0 calls `on_erase(..., false)` on each row below the cursor and ED 1 on each row above it. The cursor row of ED 0/1 is never touched. EL, ECH, ICH, DCH and ED 3 need no change.
- Keep: LF, scrolls into the scrollback, region-scroll moved rows, `term_clear_scrollback`, `term_push_screen_to_scrollback`, alternate screen enter/exit all keep ids by moving row pointers; nothing to add, only tests.

- [ ] **Step 1: Write the failing tests** in `tests/test_term_origin.c` (helpers: `feed(t, s)`, a `screen_row(t, r)` returning the live `TermRow *`). Declare and call each in `tests/runner.c`.
  - `test_origin_row_size_unchanged`: `_Static_assert(sizeof(TermRow) == 40, ...)` at file scope plus `ASSERT_EQ((int)sizeof(TermRow), 40)`.
  - `test_origin_init_state`: fresh 5x20 terminal: `origin_next == 1`, `origin_open == 0`, every row `origin == 0`.
  - `test_origin_stamp_cursor_row`: feed `"$ "`, clear dirty flags, stamp: returns non-zero; cursor row carries it and is dirty; other rows 0; `origin_open` equals it.
  - `test_origin_stamp_ids_differ_and_seal_previous`: two stamps return different ids; after the second, `origin_open` is the second.
  - `test_origin_stamp_wraps_to_one`: set `origin_next = 65535`; stamps return 65535 then 1.
  - `test_origin_stamp_refused`: NULL returns 0; on the alternate screen (`ESC[?1049h`) returns 0 and no row of either ring changes; with `cursor.row = rows` forced returns 0.
  - `test_origin_wrap_echo_three_rows`: 5x20, `"$ "`, stamp, 45 echoed characters: screen rows 0-2 carry the id. Then `"\r\n"` and a 50-character output line: its rows carry 0.
  - `test_origin_wrap_prompt_ends_at_edge`: 5x20, an 18-char prompt plus `"$ "` filling column 19, stamp, `"ls"`: rows 0 and 1 carry the id.
  - `test_origin_wrap_wide_pad`: 5x20, `"$ "`, stamp, 17 ASCII then `"日"` (U+65E5, width 2, lands with one column left): row 0 is `wide_pad`, row 1 carries the id.
  - `test_origin_wrap_from_unmarked_leaves_target`: give row 1 an id by hand (`origin = 7`, nothing open), `ESC[1;1H` and 25 characters (wraps row 0 into row 1): row 1 still 7, row 0 still 0.
  - `test_origin_wrap_user_line_after_echo_unmarked`: stamp, `"ls\r\n"`, then 45 characters (a line the user types while the id is open): none of its rows carry the id.
  - `test_origin_erase_ed2_and_clear_wipe_open`: stamp on row 2, `ESC[2J`: every row 0. Again with `ESC[H ESC[J`: every row 0.
  - `test_origin_erase_transient_prompt_keeps_open`: stamp on row 2 at `"$ "`, `"cmd\r\n"`, then `"\r" ESC[1A ESC[J`: row 2 keeps the open id.
  - `test_origin_erase_ed0_ed1_clear_other_rows`: rows 0 and 4 given a sealed id (5, not open), open id on row 2 (stamp there); cursor on row 2: `ESC[J` clears row 4, keeps row 2; `ESC[1J` clears row 0, keeps row 2. An open id on row 3 under `ESC[J` from row 2 is kept.
  - `test_origin_erase_in_line_keeps`: stamped row, then `ESC[K`, `ESC[1K`, `ESC[2K`, `ESC[3X`, `ESC[2@`, `ESC[2P`: the id stays.
  - `test_origin_scroll_and_recycle`: 3x10 terminal with `max_scrollback` 2: stamp row 0, feed 2 lines: the id moves into the scrollback with its row; feed enough lines that the row is recycled: no live row carries the id.
  - `test_origin_ris_clears_screen_keeps_history`: id in a scrollback row and one on screen; `ESC c`: the screen row 0, the history row keeps it.
  - `test_origin_ed3_drops_history_keeps_screen`: `ed3_clears = true`; ids on a history row and a screen row; `ESC[3J`: the screen row keeps its id; no live row carries the history id.
  - `test_origin_reconnect_push_keeps`: stamp, `term_push_screen_to_scrollback`: the row (now in the scrollback) keeps the id.
  - `test_origin_alt_round_trip_keeps_primary`: stamp, `ESC[?1049h`, write and `ESC[2J` on the alternate screen, `ESC[?1049l`: the primary row keeps the id.
  - `test_origin_extract_unchanged`: the same feed with and without a stamp gives byte-identical `term_extract_last_n(t, 10, ...)`.
- [ ] **Step 2: Run them and see them fail** (build failure: no `origin`).
- [ ] **Step 3: Implement** the fields, `term_origin.c` (stamp, the NULL-only seal, `on_wrap`, `on_erase`), the `term_init`/`alloc`/`fill` lines, the `wrap_line` and ED hooks, and `src/core/term_origin.c` in `WIN_TEST_SRCS`.
- [ ] **Step 4: The task check** (native, SAN, lint, and `wintest`, since `parser.c`/`buffer.c`/`WIN_TEST_SRCS` changed). All green.
- [ ] **Step 5: Commit** `feat(term): per-row command origin, stamped and kept through wraps and erases`.

---

### Task 2: The seal, the print and the paint query

**Files:**
- Modify: `src/core/term_origin.h`, `src/core/term_origin.c`, `tests/test_term_origin.c`, `tests/runner.c`
- Do not touch: `parser.c`, `buffer.c`, `src/ui`.

**Interfaces:**
- Consumes (Task 1): `TermRow.origin`, `Terminal.origin_open/origin_next/origin_seals`, `TERM_ORIGIN_SEALS`, `term_origin_stamp`, `term_origin_seal` (declared).
- Produces, in `term_origin.h`:
  - `typedef struct { uint16_t id; int first_row; int last_row; bool starts_here; bool ends_here; } TermOriginRun;` — view rows (0 = top of the view as scrolled), inclusive; `starts_here` false when the run continues above the view, `ends_here` false when it continues below.
  - `void term_origin_seal(Terminal *t, const char *cmd);` (full behaviour)
  - `int term_origin_view_runs(const Terminal *t, TermOriginRun *out, int max);` — the runs to draw, in view order, at most `max`; 0 for NULL.

**Rulings:**
- **The ring.** The seal reads the primary ring: `lines`/`lines_start`/`lines_capacity`/`lines_count`/`cursor` normally, `primary_lines`/`primary_lines_start`/`primary_lines_capacity`/`primary_lines_count`/`primary_cursor` while `alt_screen_active`. The paint query returns 0 runs while `alt_screen_active` (the view shows the alternate screen).
- **One cell-reading rule** for the print and the check (spec §5, "Wide cells and combining marks"): a cell counts when its codepoint is not 0, not U+0020 and not `TERM_CELL_CONT`. Combining marks (`TermRow.marks`) are never read.
- **The command side** of the check: decode `cmd` as UTF-8 (an invalid byte decodes as U+FFFD, as the parser does); skip U+0020, codepoints below U+0020, U+007F and every codepoint with `uc_width(cp) == 0`. Take the first `min(16, n)` that remain. When `n == 0` the check fails.
- **Seal** (spec §5 item 3): when `origin_open == 0`, return. Find the run: from the cursor's logical row scan up through the live part for the first row carrying `origin_open`, then extend up while the row above carries it. No row found: `origin_open = 0`, return. With `cmd == NULL` skip the check. Otherwise the run's counted cells, in row order, must contain the command's codepoints as a contiguous sequence; if not, set `origin = 0` and `dirty = true` on every row of the run, store nothing, `origin_open = 0`, return. If so, store `{id, print}` in slot `id % 64` and `origin_open = 0`.
- **Print**: FNV-1a 32-bit (basis 2166136261, prime 16777619) over each counted cell's codepoint as 4 bytes little-endian, rows in order, **no separator between rows** (a reflow must not change it).
- **Paint query** (§5 item 4): walk view rows `r = 0..rows-1` through `term_view_to_logical`; group consecutive rows with the same non-zero id. For each group find the run's full logical extent (extend above and below the view while adjacent rows carry the id; `starts_here`/`ends_here` say whether it stopped inside the view). Return the run when its id equals `origin_open`, or slot `id % 64` holds a different id (evicted: kept), or the print over the full extent equals the stored one. Otherwise skip it; never clear it.

- [ ] **Step 1: Write the failing tests** (add to `tests/test_term_origin.c`; declare and call in `runner.c`):
  - `test_origin_seal_after_output`: `term_init(10, 40, 500)`, `"$ "`, stamp, `"ls -la /tmp\r\n"`, 100 output lines, `"$ "`, `term_origin_seal(t, "ls -la /tmp")`: `origin_open == 0`, slot holds the id; scrolled to the run (`scrollback_offset` set so it is in view), `term_origin_view_runs` returns it.
  - `test_origin_seal_check_prefix_absent_and_cuf_blanks`: the echo written as `"ls" ESC[1C "-la"` (no line-clear prefix, the blank as CUF): seal with `"ls -la"` passes.
  - `test_origin_seal_check_fails_rewritten`: stamp, then the row rewritten (`"\r" ESC[K "$ echo other"`) before the seal with `"ls -la"`: the run's rows carry 0 and are dirty; no runs returned.
  - `test_origin_seal_check_first_16`: a 40-character command echoed whole passes; the same echo with character 10 changed fails; with character 30 changed passes (only the first 16 count).
  - `test_origin_seal_wide_and_mark`: command `"echo 日本e\xCC\x81"` (U+65E5, U+672C, `e` + U+0301) echoed through the parser: the check passes and the run is returned.
  - `test_origin_seal_empty_command_fails`: seal with `"   "`: ids removed.
  - `test_origin_print_survives_sgr_and_same_text`: sealed run; rewrite its row with SGR colours only around the same text: still returned. Then `ESC[H` + the same text + `ESC[K` on that row: still returned. Then different text in place: not returned, and the row still carries the id (hidden, not cleared).
  - `test_origin_runs_two_adjacent`: two stamp/seal cycles on consecutive rows with no output between (command one produces none): two runs, each one row, both `starts_here` and `ends_here`.
  - `test_origin_runs_scrolled_view`: a 3-row run, view scrolled so only its last row is at view row 0: one run, `first_row 0`, `starts_here` false; scrolled so only its first row is the view's last row: `ends_here` false.
  - `test_origin_runs_evicted_unverified`: 65 stamp/seal cycles; the first run's slot now holds the 65th id; rewrite the first run's row with other text: it is still returned (evicted, kept).
  - `test_origin_reused_id_old_row_hidden`: with `origin_next = 9`, stamp and seal `"echo one"`; feed output so it scrolls into the history; set `origin_next = 9` again and stamp and seal `"echo two"`. With the view showing both, only the new run is returned (the old row's text is unchanged but its print is not the slot's).
  - `test_origin_seal_while_alt_up`: stamp, `"vim x\r\n"`, `ESC[?1049h`, seal with `"vim x"` while alternate: slot holds the id; `ESC[?1049l`: the run is returned.
  - `test_origin_open_returned_unverified`: stamped, not sealed, row text changed: returned.
  - `test_origin_ps51_fixture`: replay `tests/fixtures/conpty_ps51_commands.bin` (copy the reader and skip-when-unreadable pattern of `tests/test_term_conpty.c:307`, failing under `CI` when unreadable) at 29x71: process up to the end of the first `PS C:\Users\thoma>\x1b[1C` (byte 612 plus its length, of two occurrences), stamp, process to the end of the second occurrence (byte 918 plus its length), seal with `"Get-PSReadLineOption | Select-Object PredictionSource, PredictionViewStyle"` (only its first 16 non-blank codepoints count), process the rest. Exactly the first echo's two rows carry the id and the run is returned; the recalled `Get-Command pwsh ...` line after the second prompt is unmarked. If the result differs, report the rows marked rather than change a rule (spec §7).
- [ ] **Step 2: Run them and see them fail.**
- [ ] **Step 3: Implement** the seal, the print and `term_origin_view_runs` in `src/core/term_origin.c`.
- [ ] **Step 4: The task check** (native, SAN, lint). No `wintest` needed.
- [ ] **Step 5: Commit** `feat(term): seal AI command origins with a text check and a print`.

---

### Task 3: Reflow carries origins

**Files:**
- Modify: `src/term/buffer.c` (`term_reflow_buffer` only), `tests/test_term_origin.c`, `tests/runner.c`
- Do not touch: `parser.c`, `term_origin.c`, `src/ui`.

**Interfaces:**
- Consumes (Tasks 1-2): `TermRow.origin`, `term_origin_stamp`, `term_origin_seal`, `term_origin_view_runs`, `TermOriginRun`.
- Produces: nothing new; reflowed rows carry ids.

**Rulings (spec §6, "Reflow, both anchor modes"):**
- In the write pass, an output row takes `old_row->origin` when its own `origin` is 0 and the source row either **starts** it or **writes a cell** onto it. Concretely, one helper step `if (write && OUT_IDX(r) >= 0 && OUT_ROW(r)->origin == 0) OUT_ROW(r)->origin = old_row->origin;` applied: after the per-source-row start (the `!wrapped && i > 0` step and the top-mode split, i.e. after `if (OUT_IDX(cur_new_row) >= limit) break;` at `:298`, which also covers `i == 0`); after the empty-continuation-with-cursor step (`:319-325`); and inside the cell write block (`:373`). Rows filled as padding (`:471`) are cleared by `term_row_fill` (Task 1).
- The rule is per source row, so the top-mode split of a line straddling the old screen top marks both halves. The same function reflows the alternate screen and the saved primary ring; nothing else to change.

- [ ] **Step 1: Write the failing tests:**
  - `test_origin_reflow_narrow_wide_back`: 10x40, bottom anchor, a 60-character command stamped and sealed (two rows): resize to 20 columns (three rows carry the id), to 80 (one row), back to 40 (two rows); after each, one run is returned (the print matches).
  - `test_origin_reflow_top_mode_same`: the same in `TERM_ANCHOR_TOP`.
  - `test_origin_reflow_top_straddle_keeps_both_halves`: top anchor, a marked 50-character line straddling the old screen top (build it as `make_straddle` in `tests/test_term_anchor.c:255` does), resize: both output rows carry the id and the run is returned.
  - `test_origin_reflow_unmarked_join_stays_unmarked`: an unmarked line followed by a marked line: after a narrow-and-back, the unmarked rows carry 0.
  - `test_origin_reflow_empty_marked_row`: a stamped prompt row with nothing after the cursor keeps its id through a resize.
  - `test_origin_reflow_wide_pair`: a sealed command holding `"日本"` reflowed to a width that pads a row: every row of the line carries the id and the run is returned.
  - `test_origin_reflow_alt_up_keeps_primary`: stamp and seal, `ESC[?1049h`, resize, `ESC[?1049l`: the run is returned.
  - `test_origin_resize_fixture_keeps_print`: replay `tests/fixtures/conpty_resize_width.bin` in top mode (copy `replay()` from `tests/test_term_anchor.c:579-620`): after the head, give the last non-blank screen row above the cursor an id by hand, set `origin_open` to it and seal with `NULL`; then the resize and the tail. The run is still returned.
- [ ] **Step 2: Run them and see them fail.**
- [ ] **Step 3: Implement** the helper step in `term_reflow_buffer`.
- [ ] **Step 4: The task check** (native, SAN, lint, `wintest`: `buffer.c` changed).
- [ ] **Step 5: Commit** `feat(term): reflow keeps AI command origins in both anchor modes`.

---

### Task 4: The bar geometry and the colour floor

**Files:**
- Create: `src/core/origin_bar.h`, `src/core/origin_bar.c`, `tests/test_origin_bar.c`
- Modify: `tests/test_ui_theme.c` (CRLF), `tests/runner.c`
- Do not touch: `src/ui`, `src/term`, `Makefile` (Task 5 adds `origin_bar.c` to `WIN_TEST_SRCS`).

**Interfaces:**
- Consumes (Task 2): `TermOriginRun` from `term_origin.h`.
- Produces, in `origin_bar.h`:
  - `typedef struct { int top; int bottom; int run; } OriginBarSeg;` — a vertical band `[top, bottom)` in pixels; `run` is the index into the runs array for a bar, -1 for background.
  - `int origin_bar_layout(const TermOriginRun *runs, int n, int rows, int y0, int char_h, int inset, OriginBarSeg *out, int max);` — returns the number of segments written. The segments cover `[y0, y0 + rows * char_h)` exactly, in order, without overlap or zero-height segments. A run's bar spans `[y0 + first_row * char_h, y0 + (last_row + 1) * char_h)`, its top moved down by `inset` when `starts_here` (those pixels are background). Runs out of order, overlapping a previous one, or outside `[0, rows)` are clamped or skipped, never drawn twice. `2 * n + 1` segments always suffice; past `max`, stop.
  - `int origin_bar_hit(const TermOriginRun *runs, int n, int y0, int char_h, int inset, int y);` — the index of the run whose bar contains `y`, or -1 (the inset pixels are not a hit).
- The caller passes `inset = STROKE_HAIRLINE` (strokes are not DPI-scaled, `ns_type.h`).

- [ ] **Step 1: Write the failing tests** in `tests/test_origin_bar.c`:
  - `test_origin_bar_no_runs`: one background segment `[y0, y0 + rows * char_h)`.
  - `test_origin_bar_one_run`: rows 24, char_h 16, y0 30, run rows 3-4 starting and ending on view, inset 1: segments `[30,79) bg`, `[79,110) bar`, `[110,414) bg`.
  - `test_origin_bar_adjacent_runs_split`: runs rows 3 and 4: the second bar starts 1 px below the first's end; the pixel between is background.
  - `test_origin_bar_run_continues_above`: run rows 0-1 with `starts_here` false: the bar starts at `y0`, no inset.
  - `test_origin_bar_run_at_last_row`: run on row `rows - 1`: the last segment is the bar and ends at `y0 + rows * char_h`.
  - `test_origin_bar_inset_ge_char_h`: char_h 1, inset 1: no bar segment, no zero-height segment, full coverage.
  - `test_origin_bar_bad_runs`: overlapping, reversed and out-of-range runs: coverage stays exact and no pixel is in two segments.
  - `test_origin_bar_max_truncates`: `max` smaller than needed returns `max` and writes no more.
  - `test_origin_bar_hit`: inside a bar returns its index; on its inset pixel, in a gap, above `y0` and below the last row return -1.
  - In `tests/test_ui_theme.c`: `test_ui_theme_info_on_terminal_bg_floor`: for every theme `i < NUM_UI_THEMES`, resolve tokens and `ASSERT_TRUE(theme_contrast(tok.info.base, tok.terminal_bg) >= 3.0)` (spec §8; today 4.15, 5.53, 3.10, 4.93).
- [ ] **Step 2: Run them and see them fail.**
- [ ] **Step 3: Implement** `src/core/origin_bar.c`.
- [ ] **Step 4: The task check** (native, SAN, lint).
- [ ] **Step 5: Commit** `feat(core): the AI command bar's geometry, and info's contrast floor`.

---

### Task 5: Paint the margin and the tooltip (Win32)

**Files:**
- Create: `tests/test_origin_margin_win.c`
- Modify: `src/ui/renderer.h`, `src/ui/renderer.c`, `src/ui/window.c` (paint, mouse move, tip lifecycle only), `tests/win_runner.c`, `Makefile` (`WIN_ONLY_TESTS` += the new test; `WIN_TEST_SRCS` += `src/core/origin_bar.c` and the new test)
- Do not touch: `create_demo_session` in `window.c` (Task 7), `src/ui/ai_chat*.c` (Task 6), `src/core`, `src/term`.

**Interfaces:**
- Consumes: `term_origin_view_runs`, `TermOriginRun` (Task 2); `OriginBarSeg`, `origin_bar_layout`, `origin_bar_hit` (Task 4).
- Produces: `void renderer_draw_origin_margin(HDC hdc, int x0, int w, int bar_w, const OriginBarSeg *segs, int n, COLORREF bg, COLORREF bar);` — for each segment, a bar segment fills `[x0, x0 + bar_w)` with `bar` and `[x0 + bar_w, x0 + w)` with `bg`; a background segment fills `[x0, x0 + w)` with `bg`. Each pixel painted once. No tokens and no `RGB(` in `renderer.c`.

**Rulings (spec §8):**
- **Paint.** Replace the `/* Left margin gutter */` `FillRect` in WM_PAINT with: `TermOriginRun runs[64]`, `n = term_origin_view_runs(term, runs, 64)`, `OriginBarSeg segs[129]`, `origin_bar_layout(runs, n, term->rows, g_tab_height, g_renderer.charHeight, STROKE_HAIRLINE, segs, 129)`, then `renderer_draw_origin_margin(hdc, 0, g_left_margin, bar_w, ...)`, `bg = g_renderer.defaultBg`, `bar` = `ns_tokens()->info.base` converted with `theme_cr()` (`src/ui/themed_button.h`), as `window.c` does for other tokens. `bar_w = ns_scale(SP_XS, g_dpi)`, clamped to `g_left_margin`; the rest of the margin is the gap before the text (no literal 2). Every terminal invalidate already covers the whole width, so no other invalidation is needed.
- **Tooltip.** One tip for the main window, created lazily on the first mouse move over a bar (so no window exists while no bar has been hovered): `ns_tip_create(hwnd, g_dpi, <the main window's UI font>, ns_tokens())`, then `ns_tip_add_rect(tip, hwnd, ORIGIN_TIP_ID, NULL, "Sent by the AI assistant")`. In `WM_MOUSEMOVE`, before the mouse-reporting route and without consuming the message: when `x < g_left_margin` and a session has a terminal, hit-test with `origin_bar_hit`; feed the hit run's id (or -1) to a file-static `NsHover` with `ns_hover_move`; on a change, `ns_tip_move_rect` to the bar's rectangle (`{0, top, bar_w, bottom}` from the layout), or `NULL` off a bar. Outside the margin, `ns_hover_leave` and move to `NULL` if it was on a bar. Destroy the tip (and forget it) wherever `window.c` calls `renderer_apply_theme(hwnd, ...)` for the main window and in `WM_DPICHANGED`, so it is recreated with the current theme and DPI.
- The marker is not an optional feature (spec §3): the paint and the tip run whatever the assistant's switch says; bars stay visible with it off (maintainer's decision 3).

- [ ] **Step 1: Write the failing `wintest` tests** in `tests/test_origin_margin_win.c` (copy the 32-bpp DIB section setup of `tests/test_renderer_wide_win.c`), declared and called in `tests/win_runner.c`:
  - `test_origin_margin_bar_and_gap_pixels`: at 96 DPI (`w = 6`, `bar_w = 4`, char_h 16, rows 6), one run on rows 1-2: pixels in columns 0-3 of rows 1-2 (below the 1 px inset) are `bar`; columns 4-5 are `bg`; the inset row and rows 0, 3-5 are `bg` in every column.
  - `test_origin_margin_adjacent_split`: runs on rows 1 and 2: the first pixel row of row 2 is `bg`, the rest `bar`.
  - `test_origin_margin_192_dpi_same_shape`: the same run at 192 DPI (`w = 12`, `bar_w = 8`, char_h 32): the same pattern, scaled; the inset stays 1 px.
  - `test_origin_margin_no_runs_all_bg`: every pixel `bg`.
- [ ] **Step 2: Run** `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest 2>&1 | grep -E "FAIL|error|Tests Run"` and see the build fail.
- [ ] **Step 3: Implement** `renderer_draw_origin_margin`, the Makefile lines, then the `window.c` paint, mouse move and tip lifecycle.
- [ ] **Step 4: The task check** (native, SAN, lint, `wintest`, and the release compile check with `git restore build/win/nutshell.exe`). `make test SAN=1` and lint must still pass although they do not build `src/ui`.
- [ ] **Step 5: Commit** `feat(ui): paint the AI command bar in the terminal margin, with a tooltip`.

---

### Task 6: Stamp and seal from the dispatcher (Win32)

**Files:**
- Modify: `src/ui/ai_chat_internal.h`, `src/ui/ai_chat_dispatch.c`, `src/ui/ai_chat.c` (`ai_chat_set_session` only)
- Do not touch: `window.c`, `renderer.c`, `src/core`, `src/term`.

**Interfaces:**
- Consumes (Tasks 1-2): `uint16_t term_origin_stamp(Terminal *t)`, `void term_origin_seal(Terminal *t, const char *cmd)`.
- Produces: in `AiChatData`, `Terminal *origin_term;` (the terminal last stamped, or NULL; compared, never dereferenced unless equal to `active_term`) and `char origin_cmd[128];` (the command's head, for the check). In `ai_chat_internal.h`: `void ai_chat_origin_seal(AiChatData *d);`.

**Rulings (spec §5 items 1 and 3, §11):**
- **Stamp**, in `execute_command()`, right beside `runcmd_capture_start()` (after the unsafe-character refusal, before the first write): `if (term_origin_stamp(d->active_term)) { d->origin_term = d->active_term; utf8_cut_copy(d->origin_cmd, sizeof d->origin_cmd, cmd, 0); }`. (The stamp seals any open id itself, without a check.) When a write fails (`!wrote_ok`), call `ai_chat_origin_seal(d)` at once: the row does not show the command, so the check removes the id.
- **`ai_chat_origin_seal(d)`**: when `d->origin_term && d->origin_term == d->active_term`, `term_origin_seal(d->active_term, d->origin_cmd)` and invalidate the terminal so the margin repaints (the existing call the dispatcher uses to request a terminal repaint, or nothing if the window's poll already repaints dirty rows: check and say which in the commit body). Then always `d->origin_term = NULL; d->origin_cmd[0] = '\0';`.
- **Seal sites:** right after each `chat_approval_set_completed(&batch->q, d->dispatch_last_idx)` (`:1171` and `:1332`); in `ai_chat_dispatch_cancel()` after the `!d->dispatch_active` early return, before the batch is removed; and in `ai_chat_set_session()` before `d->active_term = term` when `term != d->active_term` (a disconnect sets it to NULL there while the terminal still exists). `do_session_switch` and the panel's `WM_DESTROY` already cancel before the terminal changes (confirmed at `ai_chat.c:2805`/`:2844` and `:2335`), so they seal through the cancel; the assistant's switch going off destroys the panel, so it seals too.
- Nothing is stamped while the assistant is off: only the dispatcher stamps.

- [ ] **Step 1: No native test is possible** (all three files are `src/ui`). Write down, in the commit body, each path that changes `d->active_term` or ends a dispatch and which seal call covers it.
- [ ] **Step 2: Implement** the fields, the stamp, the helper and the seal sites.
- [ ] **Step 3: The task check** (native, SAN, lint, and the release compile check with `git restore build/win/nutshell.exe`).
- [ ] **Step 4: Commit** `feat(ai): stamp the command row when the AI sends a command, seal it at the next prompt`.

---

### Task 7: The demo state, the README legend and the gallery

**Files:**
- Modify: `src/core/ui_demo.h`, `src/core/ui_demo.c`, `tests/test_ui_demo.c`, `tests/runner.c`, `src/ui/window.c` (`create_demo_session` only), `tests/integration/cases/30-ui-demo.ps1`, `README.md`, and any other list of demo states found by `grep -rn '"ansi"' src tests docs README.md` (CLI help, README)
- Do not touch: the paint and mouse code in `window.c` (Task 5), `src/ui/ai_chat*.c`, `src/term`.

**Interfaces:**
- Consumes (Tasks 1-2): `term_origin_stamp`, `term_origin_seal`, `term_origin_view_runs`.
- Produces, in `ui_demo.h`:
  - `typedef struct { size_t stamp_off; size_t seal_off; const char *cmd; } UiDemoOriginMark;`
  - `int ui_demo_origin_marks(const char *state, const UiDemoOriginMark **out);` — the count and the table for `"origin"`; 0 (and `*out` NULL) for every other state and NULL. Offsets are into the transcript `ui_demo_build` writes for that state.
  - `void ui_demo_feed_terminal(Terminal *t, const char *state, const char *text);` — feeds `text` with `term_process`; for `"origin"` it stops at each `stamp_off` to call `term_origin_stamp` and at each `seal_off` to call `term_origin_seal(t, cmd)`. NULL arguments do nothing.

**Rulings (spec §10 "Visual"):**
- New state `"origin"`, not part of `"all"`, inserted in `STATE_NAMES` right after `"local"`. Like `"local"` and `"ansi"` it only swaps the terminal transcript (SSH-style `web-01:~$ ` prompts): two typed commands with output, then two adjacent AI commands (the first with no output, e.g. `cd /var/log`, so the second's row is the next row), output, a typed command, then one AI command long enough to wrap below 240 columns, its output, and a final prompt. Each AI command's seal offset is the end of the prompt after it (where the dispatcher would see the prompt).
- `create_demo_session`: replace `term_say(s->term, term_buf, strlen(term_buf))` with `term_reset_parser(s->term); ui_demo_feed_terminal(s->term, state, term_buf);` (same behaviour for every other state).
- Gallery: add `"origin"` to `$galleryStates` in `30-ui-demo.ps1` (no `pwsh` on `automaton`: say in the commit body that the case was not run).
- README, in "### AI Chat Assistant" after its second paragraph, one legend line: a command line the assistant sent has a bar in the terminal's left margin, in the screen and the scrollback, and hovering it says "Sent by the AI assistant"; a line you typed never has one. Do not touch the `shortcuts:begin`/`shortcuts:end` block. Add `origin` wherever the README lists `--ui-demo` states.

- [ ] **Step 1: Write the failing tests** in `tests/test_ui_demo.c`:
  - `test_ui_demo_origin_state_listed`: `ui_demo_state_valid("origin")`; update the order test's positions (`"origin"` right after `"local"`, so `"local"`, `"ansi"` and `"runlist"` each move one place further from the end).
  - `test_ui_demo_origin_offsets_on_prompts`: for each mark, the transcript before `stamp_off` ends with `"$ "`, the text at `stamp_off` starts with `cmd`, and the text before `seal_off` ends with `"$ "` with `seal_off > stamp_off + strlen(cmd)`; offsets strictly increase; other states return 0.
  - `test_ui_demo_origin_feed_marks_three_runs`: a 40x100 terminal fed with `ui_demo_feed_terminal(t, "origin", text)`: `term_origin_view_runs` (view scrolled to show the whole transcript if needed) returns exactly the two adjacent one-row runs and the wrapped run (two rows or more); no typed command's row carries an id.
  - `test_ui_demo_origin_conversation_untouched`: like `test_ui_demo_build_local_swaps_terminal_text_only`, the conversation holds only the system message and both queues are empty.
- [ ] **Step 2: Run them and see them fail.**
- [ ] **Step 3: Implement** the state, the marks table, `ui_demo_feed_terminal`, the `window.c` lines, the gallery list and the README line.
- [ ] **Step 4: The task check** (native, SAN, lint, and the release compile check with `git restore build/win/nutshell.exe`). README is compared byte for byte only inside the shortcuts block, which is untouched.
- [ ] **Step 5: Commit** `feat(demo): --ui-demo=origin shows AI command bars; README legend`.

---

## After the last task (main session, not a task)

1. One whole-branch review by whichever of Opus and Fable did not review the tasks; its findings are shown to the maintainer before a fix wave.
2. Then, once: bump the patch version (`src/ui/resource.h` `APP_VERSION` and `APP_VERSION_BINARY`, README `**Version**:`), `make clean && make release` on `automaton`, `make test`, `make test SAN=1`, `make lint-gate`, `make fuzz-run`, `WINEPREFIX="$PWD/build/wineprefix" xvfb-run -a make wintest`, `make selftest-wine`. Commit `build/win/nutshell.exe` with the version files.
3. Write `docs/test-log/v<version>-ai-command-marker.md` from "Windows hand checks" below, in the format of `docs/test-log/README.md`.

## Windows hand checks

Only what no automated suite reaches: real ConPTY and Win32-OpenSSH repaints (Wine has no `ResizePseudoConsole`, spec §7), and the look. Spec §7 W1-W5.

- **W1** (PowerShell 7 with PSReadLine prediction, local tab): have the AI run a command long enough to wrap twice. Expect the bar beside exactly its rows: not the grey prediction, the output or the next prompt. On failure note the rows marked and save the debug log's `term.rx` lines.
- **W2** (same tab): with bars on screen, grow, shrink and narrow the window; again while `ping -n 8 127.0.0.1` runs from the AI. Expect every bar to stay beside its command. Note a bar that moves onto other text (a breach) apart from one that disappears (accepted).
- **W3** (PowerShell and cmd): `cls`, then `Clear-Host`. Expect the screen's bars to go; with Settings' ED 3 switch off, scrollback bars stay. Save `term.rx` for `cls`.
- **W4** (SSH tab to a Win32-OpenSSH server, Resize on Auto): W1 and W2 again.
- **W5** (look): `.\nutshell.exe --ui-demo=origin` on all four themes at 100% and 200%: the bar, the hairline split between the two adjacent commands, the tooltip on hover, no flicker in the margin while output scrolls; then switch the AI assistant off and check the bars stay.
