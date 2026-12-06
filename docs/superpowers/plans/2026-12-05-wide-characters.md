# Wide Characters Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A codepoint of width 2 takes two cells and advances the cursor by two, a zero-width codepoint attaches to the cell before it, and every consumer of cells (renderer, selection and copy, extraction, prompt detection, reflow in both anchor modes) agrees with that model.

**Architecture:** `TermCell` stays 20 bytes; the right half of a pair holds the sentinel `TERM_CELL_CONT` with the lead's attributes. Each `TermRow` gains a `wide_pad` flag and a lazily allocated combining-mark store. The width comes from a generated Unicode 16.0.0 table (`uc_width`, `src/core`); the pair repair, the mark store and the cell-text helpers live in one new module, `src/term/term_wide.{c,h}`, used by the parser, the reflow, extraction and selection; the renderer's run builder moves into a pure, natively tested `src/core/term_runs.{c,h}`.

**Tech Stack:** C11, Win32 GDI (MinGW cross-compile), the repo's `test_framework.h` native tests, the `wintest` harness under Wine, libFuzzer (`make fuzz-run`), Python 3 standard library for the table generator.

**Spec:** `docs/superpowers/specs/2026-12-05-wide-characters-design.md` (approved 2026-12-05; binding; read it, this plan argues from it and does not repeat it). Survey: `.superpowers/sdd/surveys/wide-chars-survey.md` (its "4-byte TermCell" is wrong: the cell is 20 bytes, spec 6.1).

**Prerequisite:** execution starts only after `feat/conpty-anchor` (top-anchored reflow, `TERM_ANCHOR_TOP`, `tests/test_term_anchor.c`) has merged to `main`, and, probably, `feat/terminal-ssh-batch` (parser state machine, `execute_c0`, ED 3, blink, renderer repaint fix). Task 1 checks both and re-verifies every reference below. Spec 6.6.5 cites the top branch as `2026-10-18-conpty-resize-anchor-design.md` §1.3; the design that branch implements is `2026-12-05-conpty-anchor-design.md` §3.3 (one per-cell copy loop shared by both modes, extent-based cell limits), and Task 8 follows that one.

**Decomposition:** ten tasks, run in order, one implementer at a time. Task 3 (cell model and helpers) is the base every later task consumes; Tasks 4-5 are the parser, 6-7 the text consumers, 8 the reflow, 9 the renderer, 10 the fuzz and Wine proof.

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only; run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once, after the final review ("After the last task").
- Both builds use `-Werror`; MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Explicit casts between `size_t`, `int` and `uint16_t`; no local named like a parameter.
- `src/ui/*.c` is not in the native build. Logic that needs a test goes in `src/core` or `src/term`. `renderer.c` and `ai_chat_dispatch.c` only call tested helpers.
- Every new native test is declared and called in `tests/runner.c`; every new `wintest` test in `tests/win_runner.c`. A new `tests/*_win.c` file goes into `WIN_ONLY_TESTS`, and every source `buffer.c`/`parser.c` now need (`src/core/unicode_width.c`, `src/term/term_wide.c`) into `WIN_TEST_SRCS` (Makefile).
- Keep each file's line endings. CRLF files this plan touches: `src/term/buffer.c`, `src/term/parser.c`, `src/core/term_extract.c`, `src/core/term_extract.h`, `src/core/display_buffer.c`, `tests/test_display_buffer.c`, `tests/test_term_extract.c`, `Makefile`. New files are LF. Check any other with `file`. Before every commit `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`; never `git add -u` alone.
- `automaton` has 4 cores and 7 GB: never a plain `make -j`; use `make -j3` or none. One Wine run at a time (`wintest` and `selftest-wine` share the prefix).
- Values from the spec, used verbatim: `TERM_CELL_CONT` = `0x7FFFFFFFu`; at most **16** marks per cell; Unicode **16.0.0**; fast path `cp < 0x300` is width 1; ambiguous is width 1 with no setting.
- ASCII-only output behaves byte for byte as before: same cells, cursor, copy and paint (spec section 4). Every existing test keeps passing unchanged, except `test_term_fuzz_utf8_4byte`, which gains an assertion (Task 4).
- **The task check**, run at every task's verification step: `make test 2>&1 | tail -1` (0 failed; count above Task 1's baseline), `make test SAN=1 2>&1 | tail -1` (0 failed, no leak), `make lint-gate` (exit 0), then `make -j3 release 2>&1 | grep -E "error|warning"` (no output) followed at once by `git restore build/win/nutshell.exe`. The failing-test step of every task runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **Extraction's byte count with marks.** `row_byte_len` sizes the buffer `row_emit`/`extract_rows` then fill; a cell's text can now be up to 68 bytes (base plus 16 marks). If the two disagree, a dup overruns its buffer. Test in Task 6 (`test_extract_full_marks_row_sizes_match`, under `make test SAN=1`).
2. **A pending wrap after a pair that ends in the last column**, then a mark, EL 0, ECH or DCH: the cursor sits at `cols`, the clamped column is a continuation. Expect the mark on the lead at `cols - 2`, and an erase that blanks the whole pair or leaves it whole, never half. Tests in Task 4 (`test_wide_mark_pending_wrap_after_pair`) and Task 5 (`test_wide_erase_pending_wrap_after_pair`).
3. **A mark at column 0 of a wrapped row whose row above ends in a pad**: it belongs to the last character before the pad, never to the pad. Test in Task 4 (`test_wide_mark_col0_after_padded_row`).
4. **Pairs in scrollback**: selection, highlight and copy of a pair on a row above the screen, where `sel_row` reads absolute lines and the cursor is never drawn. Test in Task 7 (`test_sel_pair_in_scrollback`).
5. **The alternate screen and the saved primary screen across a resize** (vim on a CJK file, then the window is resized): both are reflowed bottom-anchored, with pads and pairs kept whole in each. Test in Task 8 (`test_reflow_alt_screen_and_saved_primary_keep_pairs`).

## Code map (main at ce84b54, v1.3.14; re-verified by Task 1 after the rebase)

| What | Where |
|---|---|
| `TermCell`, `TermRow` | `src/term/term.h:45-58` |
| `TermAnchor` enum; the anchor field | `src/term/term.h:72`; `Terminal.anchor` (`term.h:233`, init `term.h:127`) |
| `term_set_calloc`, `term_row_alloc`, `term_row_free`, `term_row_fill`, `term_row_try_alloc`, `term_ring_free` | `src/term/buffer.c:16-69` |
| `term_row_extent` (the top mode's cell limit: last non-zero codepoint; its comment already names a "future wide-character sentinel") | `src/term/buffer.c:166-170` |
| `term_reflow_buffer` | `src/term/buffer.c:198-472` |
| ... top branch's extent rule for the source rows to carry (`loop_end`, `e_src`) | `src/term/buffer.c:227-237` |
| ... per-row cell limit (top: `term_row_extent`; bottom: `len` clamped; continuation rule widens it to `old_cols`) | `src/term/buffer.c:288-304` |
| ... shared per-cell copy loop (wrap test `cur_new_col >= new_cols`, cursor map, the `cells[cur_new_col] = old_row->cells[c]` copy, `len`) | `src/term/buffer.c:316-337` |
| ... past-content cursor rule | `src/term/buffer.c:338-350` |
| ... top-mode row count (`total < seg_start + new_rows`) and strip skip (`if (!top)`) | `src/term/buffer.c:361-366`, `:380-391` |
| `term_reflow_buffer`'s callers (alt screen bottom, top only when `!alt_screen_active`) | `src/term/buffer.c:501-532` |
| `term_reset_parser` | `src/term/buffer.c:670-683` |
| `term_reset` (RIS) | `src/term/buffer.c:688` |
| `term_clear_scrollback` | `src/term/buffer.c:730` |
| `term_cursor_row_text` | `src/term/buffer.c:1203-1251` |
| `term_put_char` (deferred wrap, insert mode) | `src/term/parser.c:108-146` |
| `row_erase_tail_len`, `row_erase_head_len` | `src/term/parser.c:90-99` |
| ED, EL, ICH, DCH, ECH | `src/term/parser.c:541-630`, `:631-661`, `:755-779`, `:780-802`, `:803-819` |
| `execute_c0` (BS: `else if (c == '\b')`, `if (term->cursor.col > 0) term->cursor.col--;`) | `src/term/parser.c:828-844` (BS at `:838-839`) |
| `cell_text_codepoint`, `utf8_encode` | `src/core/string_utils.c:142`, `src/core/string_utils.h:33` (`utf8_encode` at `string_utils.c:105`) |
| `row_byte_len`, `extract_rows`, `row_emit`, `join_cells`, `row_trimmed_cells`, `term_extract_cursor_prefix` | `src/core/term_extract.c:9`, `:35`, `:191`, `:206`, `:214`, `:289` |
| `sel_cp`, `sel_word_bounds`, `sel_unit`, `selection_contains`, `sel_copy_block` and its comment, `selection_copy_text` | `src/core/selection.c:38`, `:72`, `:131`, `:402`, `:430-465`, `:467` |
| `describe_cursor_row` | `src/ui/ai_chat_dispatch.c:900-965` |
| `resolve_cell`, cursor-ghost invalidation, run builder, fallback overdraw | `src/ui/renderer.c:111-128`, `:190-203`, `:285-370`, `:372-420` |
| renderer repaint fix: `paint_force_rows` call setting `force_all_rows` (declared `src/core/paint_poll.h:43`, defined `paint_poll.c:14`), `last_paint_offset` (field `renderer.h:28`, init `renderer.c:28`, stored at `:444-445` once `rows_covered == term->rows`) | `src/ui/renderer.c:205-220`, `:28`, `:444-445` |
| blink: where the renderer reads a cell's codepoint (`cp = cell->codepoint; ... blink_cell_apply(r->blink_hidden, &cp, &aflags)`, first cell of a run and the accumulate loop) and the underline helper | `src/ui/renderer.c:297-299`, `:340-342`, `cell_underlined` `:131-136`; `blink_cell_apply` `src/core/blink.c:12` |
| `DisplayCell`, `dispbuf_cell_clean`, `dispbuf_cell_update` | `src/core/display_buffer.h:9-14`, `:44-67` |
| `check_invariant` (fuzz) | `tests/fuzz/fuzz_term.c:39` |
| `test_term_fuzz_utf8_4byte` | `tests/test_term_fuzz.c:180-189` |
| `WIN_TEST_SRCS` | `Makefile:282` |

**Baseline** (Task 1, on main ce84b54 plus the spec, this plan and Task 2's commit): ANCHOR = yes, BATCH = yes. `make test`: Tests Run 5121, Failed 0, Skipped 3 (libssh2 stub). `wintest`: Tests Run 312, Failed 0, Skipped 8 (under Wine). Task 2 is done (commit `9870b15`).

---

### Task 1: Rebase on main and re-verify the plan

**Files:**
- Modify: `docs/superpowers/plans/2026-12-05-wide-characters.md` (this file: the code map and any task reference that moved)

**Interfaces:**
- Consumes: nothing.
- Produces: a code map true on the rebased branch; a recorded baseline; two facts later tasks read: **ANCHOR** (merged, always yes) and **BATCH** (`feat/terminal-ssh-batch` merged: yes or no).

- [x] **Step 1: Rebase.** `git fetch origin && git rebase origin/main`. The branch holds only the spec and this plan, so there is no conflict to resolve in code.
- [x] **Step 2: Check the prerequisites.** `grep -n TERM_ANCHOR_TOP src/term/term.h` must print the enum; if it does not, stop and report that `feat/conpty-anchor` has not merged. BATCH is yes when `grep -n "execute_c0\|term_clear_scrollback\|blink" src/term/parser.c src/term/buffer.c src/ui/renderer.c` finds the batch branch's work.
- [x] **Step 3: Re-verify every reference.** For each row of the code map and each `file:line` in the tasks, open the file and find the symbol; correct the line numbers in place. Also record where the top branch's extent rule and the shared per-cell copy loop now sit in `term_reflow_buffer`, the anchor field's name on `Terminal`, and, if BATCH, where `execute_c0` runs BS, where the renderer reads a cell's codepoint for blink, and the renderer repaint fix's changes to the run loop.
- [x] **Step 4: Record the baseline.** `make test 2>&1 | tail -1` and `xvfb-run -a make wintest 2>&1 | tail -3`; write both counts and the facts ANCHOR and BATCH into a "Baseline" line under the code map.
- [x] **Step 5: Commit.** `git add docs/superpowers/plans/2026-12-05-wide-characters.md` and commit `docs(plan): wide characters references re-verified on main <short-sha>`, then `git push --force-with-lease`.

---

### Task 2: The width table

**Files:**
- Create: `build-support/unicode/gen_width.py`
- Create: `src/core/unicode_width_table.h` (generated, committed)
- Create: `src/core/unicode_width.h`, `src/core/unicode_width.c`
- Test: `tests/test_unicode_width.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes: nothing.
- Produces (`src/core/unicode_width.h`):

```c
typedef struct { uint32_t lo, hi; } UcRange;           /* inclusive */
int uc_width(uint32_t cp);                               /* 0, 1 or 2 */
const char *uc_width_unicode_version(void);              /* "16.0.0" */
size_t uc_width_ranges(int width, const UcRange **out);  /* width 0 or 2: the table and its length;
                                                            any other width: 0, *out NULL */
```

**Who downloads the data: the implementer**, at the time this task runs, into a scratch directory outside the tree. The UCD files are never committed and `make` never runs the generator, so no build needs the network; the generated header is the committed artifact. If the download fails, stop and ask the maintainer to put the four files in that directory.

- [x] **Step 1: Write the failing tests** in `tests/test_unicode_width.c`:

```c
int test_uc_width_spec_values(void);      /* every value of spec section 7, as a table: */
/* {0x41,1},{0xAD,1},{0x300,0},{0x600,1},{0x1100,2},{0x1160,0},{0x200B,0},{0x200D,0},
   {0x2764,1},{0x3000,2},{0x302A,0},{0x3099,0},{0x4E00,2},{0xAC00,2},{0xD7B0,0},
   {0xE000,1},{0xFE0F,0},{0xFF01,2},{0xFF61,1},{0xFFFD,1},{0x1F1E6,1},{0x1F600,2},
   {0x20000,2},{0x2FFFD,2},{0x3FFFD,2},{0xE0100,0},{0x10FFFF,1},{0xA1,1}
   ASSERT_EQ(uc_width(cp), want) for each */
int test_uc_width_fast_path_below_0x300(void);   /* every cp in [0, 0x300) is 1, controls included */
int test_uc_width_tables_sorted_disjoint(void);  /* each table: lo <= hi, hi < next lo, first lo >= 0x300;
                                                    no range of one overlaps a range of the other */
int test_uc_width_version(void);                 /* ASSERT_STR_EQ(uc_width_unicode_version(), "16.0.0") */
```

- [x] **Step 2: Run them to see them fail** (the failing-test command of the Global Constraints): a build failure, `unicode_width.h` missing.
- [x] **Step 3: Download the inputs.** `UCD=$(mktemp -d)/ucd-16.0.0`, then fetch into it, keeping the paths, from `https://www.unicode.org/Public/16.0.0/ucd/`: `EastAsianWidth.txt`, `extracted/DerivedGeneralCategory.txt`, `PropList.txt`, `emoji/emoji-data.txt`. Check that glibc 2.41's NEWS names Unicode 16.0.0 (spec 6.3, "the builder checks"); note the result in the commit body. If it does not, do not change the version: report it with the task.
- [x] **Step 4: Write `build-support/unicode/gen_width.py`.** Usage `python3 -I build-support/unicode/gen_width.py <ucd-dir> > src/core/unicode_width_table.h`. Standard library only. `UNICODE_VERSION = "16.0.0"` is a constant; each input's first line names its version (`# EastAsianWidth-16.0.0.txt`), and the script exits non-zero when any differs. The rules are spec 6.3's, in its order: width 0 is General_Category Mn, Me, Cf plus U+1160-U+11FF and U+D7B0-U+D7FF, minus U+00AD and every Prepended_Concatenation_Mark of `PropList.txt`; width 2 is East_Asian_Width W or F, applying the file's `# @missing:` defaults first and its explicit lines over them, minus width 0. Ranges below U+0300 are left out (the fast path covers them). Adjacent codepoints merge into one range. It exits non-zero, naming the codepoints, when an `Emoji_Presentation` codepoint outside U+1F1E6-U+1F1FF comes out narrow. Output: a comment with the version, the script's path and the SHA-256 of each input; `#define UC_WIDTH_UNICODE_VERSION "16.0.0"`; `static const UcRange UC_ZERO_WIDTH[]` and `static const UcRange UC_WIDE[]`, one range per line, `{0x0300, 0x036F},`.
- [x] **Step 5: Generate and implement.** Run the script into `src/core/unicode_width_table.h`; run it a second time into a scratch file and `cmp` the two (deterministic). `unicode_width.c` is the only file that includes the table; `uc_width` returns 1 below 0x300, else 0 or 2 by binary search of the two tables, else 1.
- [x] **Step 6: Verify.** The task check; the four tests pass.
- [x] **Step 7: Commit.**

```bash
git add build-support/unicode/gen_width.py src/core/unicode_width.h src/core/unicode_width.c \
        src/core/unicode_width_table.h tests/test_unicode_width.c tests/runner.c
git commit -m "feat(term): Unicode 16.0.0 width table and its generator"
```

---

### Task 3: The cell model, the mark store and the pair repair

**Files:**
- Modify: `src/term/term.h` (`TERM_CELL_CONT`, `TermMarks`, two `TermRow` fields)
- Modify: `src/term/buffer.c` (CRLF): `term_calloc`; `term_row_alloc`, `term_row_free`, `term_row_fill`
- Create: `src/term/term_wide.h`, `src/term/term_wide.c`
- Modify: `Makefile` (CRLF): `src/term/term_wide.c` and `src/core/unicode_width.c` into `WIN_TEST_SRCS`
- Test: `tests/test_term_wide.c` (new), `tests/runner.c`

**Interfaces:**
- Consumes: Task 2 `uc_width` (a *lead* is a cell whose codepoint has width 2; `term_row_fix_pairs` and `term_check_pairs` need it).
- Produces:

```c
/* term.h */
#define TERM_CELL_CONT 0x7FFFFFFFu
typedef struct TermMarks TermMarks;          /* opaque; term_wide.c */
/* TermRow gains: */  bool wide_pad;  TermMarks *marks;   /* NULL: no marks */

/* term_wide.h */
#define TERM_MARKS_MAX 16
#define TERM_CELL_TEXT_MAX (4 * (1 + TERM_MARKS_MAX))   /* 68: a base and 16 marks as UTF-8 */
void *term_calloc(size_t n, size_t size);   /* buffer.c: term_set_calloc's allocator, else calloc */
int  term_marks_attach(TermRow *row, int col, uint32_t cp);  /* 0 attached; -1 dropped (cap or OOM), row unchanged */
int  term_marks_get(const TermRow *row, int col, const uint32_t **out);  /* count 0..16; *out valid until the store changes */
void term_marks_clear(TermRow *row, int from, int to);       /* columns [from, to) */
void term_marks_shift(TermRow *row, int cols, int from, int n);  /* n > 0: marks of [from, cols - n) move right by n,
                                                                    [from, from + n) end empty; n < 0: [from - n, cols) move
                                                                    left by -n, [from, from - n) dropped; what leaves dropped */
int  term_marks_copy(const TermRow *src, int src_col, TermRow *dst, int dst_col);  /* 0; -1 OOM, dst unchanged */
void term_marks_free(TermRow *row);                          /* frees the store; row->marks = NULL */
void term_row_fix_pairs(TermRow *row, int cols, int from, int to);
int  term_unit_start(const TermRow *row, int cols, int col); /* col - 1 when col is a continuation after a lead, else col */
int  term_unit_cells(const TermRow *row, int cols, int col); /* 2 for a lead whose continuation follows, else 1 */
bool term_cell_has_cursor(const Terminal *term, int screen_row, int col);  /* visible, offset 0, cursor's row,
                                                                              same unit start as the cursor */
bool term_check_pairs(const Terminal *term);  /* every live row, the saved primary's too: spec 6.1's invariant
                                                 (rows of 2+ columns) and no marks on a continuation */
```

The store's layout is the implementer's (spec section 9). Every allocation goes through `term_calloc` and is released with `free`; nothing reallocates in place, so a failed growth leaves the old store intact.

- [ ] **Step 1: Write the failing tests** in `tests/test_term_wide.c`. Rows are built with `term_init` and filled through `term->lines` (a `static TermRow *srow(Terminal *t, int r)` helper using `term_screen_to_phys`); a failing allocator is installed with `term_set_calloc` and removed (`term_set_calloc(NULL)`) before each test ends.

```c
int test_marks_attach_get_order(void);     /* attach 0x301 then 0x302 to col 3: get returns 2, {0x301,0x302}; col 2 returns 0 */
int test_marks_cap_16(void);               /* 16 attaches return 0, the 17th -1; get returns 16 */
int test_marks_attach_oom_drops_one(void); /* failing calloc: -1, row->marks stays NULL; with marks already on col 1,
                                              a failed attach on col 5 leaves col 1's marks */
int test_marks_clear_range(void);          /* marks on 1,2,3; clear [2,4): 1 kept, 2 and 3 gone */
int test_marks_shift_right_left(void);     /* cols 10, marks on 2 and 9: shift(from 2, n 2): marks on 4, 9's dropped;
                                              shift(from 2, n -2): marks back on 2; shift(from 2, n -3) drops col 2-4's */
int test_marks_copy_between_rows(void);    /* copy col 3 of row 0 to col 0 of row 1: same marks; OOM: -1, dst unchanged */
int test_row_fill_and_free_release_marks(void);  /* RIS (term_process "\033c") leaves every row's marks NULL; SAN: no leak */
int test_scroll_and_alt_screen_keep_marks(void); /* a row with marks scrolled up by LF keeps them on its new line;
                                                    ?1049h then ?1049l: the primary row's marks are back */
int test_fix_pairs_orphan_cont_blanked(void);    /* lead at 2 overwritten by 'x', fix(2,3): col 3 becomes 0, attr kept */
int test_fix_pairs_orphan_lead_blanked(void);    /* continuation at 5 overwritten, fix(5,6): col 4 becomes 0, marks cleared */
int test_fix_pairs_lead_in_last_column(void);    /* lead in col cols-1, fix(cols-1, cols): blanked */
int test_fix_pairs_narrow_row_untouched(void);   /* cols 1: a lead stays */
int test_unit_start_and_cells(void);             /* pair at 4-5: start(5)=4, start(4)=4, cells(4)=2, cells(5)=1, cells(3)=1 */
int test_cell_has_cursor_either_half(void);      /* cursor at col 5 (continuation): true for 4 and 5, false for 6;
                                                    scrollback_offset 1: false */
int test_check_pairs_detects_breaks(void);       /* valid pair: true; lone continuation: false; lead without
                                                    continuation in a 10-col row: false; marks on a continuation: false */
```

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement.** `term.h`: the define, the opaque type and the two fields. `buffer.c`: `term_calloc` beside `term_set_calloc`; `term_row_alloc` sets `wide_pad = false` and `marks = NULL` (it uses `xmalloc`); `term_row_free` and `term_row_fill` call `term_marks_free` and `term_row_fill` clears `wide_pad`. `term_wide.c`: the functions above. `term_row_fix_pairs` scans `[from - 1, to]` clamped to `[0, cols)` and blanks per spec 6.4 (codepoint 0, attributes kept, marks cleared); it does nothing when `cols < 2` and never changes `len`. Makefile: the two sources into `WIN_TEST_SRCS`.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(term): two-cell pairs, the combining-mark store and the pair repair` (stage `src/term/term_wide.h`, `src/term/term_wide.c`, `tests/test_term_wide.c` by path).

---

### Task 4: Printing wide characters and marks

**Files:**
- Modify: `src/term/parser.c` (CRLF): `term_put_char` and a new `static void put_mark(Terminal *, uint32_t)`
- Test: `tests/test_term_wide.c`, `tests/test_term_fuzz.c` (`test_term_fuzz_utf8_4byte`), `tests/runner.c`

**Interfaces:**
- Consumes: Task 2 `uc_width`; Task 3 `TERM_CELL_CONT`, `term_marks_attach`, `term_marks_clear`, `term_marks_shift`, `term_row_fix_pairs`, `term_check_pairs`.
- Produces: the print rules of spec 6.4. Every test in `test_term_wide.c` from this task on ends with `ASSERT_TRUE(term_check_pairs(t))`.

- [ ] **Step 1: Write the failing tests** (UTF-8 literals; 中 is U+4E2D, é is `e\xcc\x81`; `cell(t,r,c)` reads a screen cell):

```c
int test_wide_advances_two(void);        /* "中": cell(0,0)=0x4E2D, cell(0,1)=TERM_CELL_CONT with the same attr,
                                            cursor.col 2, len 2 */
int test_wide_at_last_column_pads(void);  /* 10 cols, 9 x 'a' then 中: cell(0,9) codepoint 0, row0 wide_pad, row1 wrapped,
                                            pair at (1,0)-(1,1), cursor (1,2) */
int test_wide_after_pending_wrap(void);   /* 10 x 'a' then 中: pair at (1,0)-(1,1), row0 not wide_pad */
int test_wide_last_row_below_region(void);/* DECSTBM 1;5, cursor on row 23 col 79, 中: row 23 last cell 0 and
                                            wide_pad, the pair at (23,0), row 23 not wrapped, nothing scrolled */
int test_wide_insert_mode_shifts_two(void);  /* "abc", CUP to column 2 (cursor.col 1), ESC[4h, 中: "a", pair at
                                                1-2, "bc" at 3-4 */
int test_wide_overwrite_lead(void);       /* "中", CR, 'x': cell(0,1)=0 */
int test_wide_overwrite_continuation(void);  /* "中", CUP col 2 (1-based), 'x': cell(0,0)=0, cell(0,1)='x' */
int test_wide_over_continuation(void);    /* "中中", CUP col 2, 文: cell(0,0)=0, pair at 1-2, cell(0,3)=0 */
int test_wide_bs_moves_one(void);         /* "中\b": cursor.col 1 */
int test_wide_one_column_terminal(void);  /* term_init(5, 1, 0), 中: cell(0,0)=0x4E2D, no continuation, cursor.col 1 */
int test_wide_split_across_calls(void);   /* E4 B8 AD fed one byte per term_process: same cells as one call */
int test_wide_mark_after_narrow(void);    /* "e\xcc\x81": one cell 'e' with marks {0x301}, cursor.col 1 */
int test_wide_mark_after_pair(void);      /* "中\xcc\x81": marks on col 0, none on col 1, cursor.col 2 */
int test_wide_mark_pending_wrap(void);    /* 10 cols, 10 x 'a', U+0301: marks on col 9, cursor.col 10, row 1 not wrapped */
int test_wide_mark_pending_wrap_after_pair(void);  /* 8 x 'a', 中, U+0301: marks on col 8 (the lead) */
int test_wide_mark_after_blank(void);     /* empty row, CUP to column 3 (cursor.col 2), U+0301: cell(0,1)=' ' with
                                            the mark, len 2, cursor.col 2 */
int test_wide_mark_col0_wrapped_row(void);   /* 10 x 'a', 'b' (row 1 wrapped), CR, U+0301: marks on (0,9) */
int test_wide_mark_col0_after_padded_row(void);  /* 7 x 'a', 中 at 7-8, 中 (pads 9, wraps), CR, U+0301:
                                                    marks on (0,7), none on (0,9) */
int test_wide_mark_col0_fresh_row(void);  /* U+0301 first: cell(0,0)=0x301 with no marks, cursor.col 1 */
int test_wide_write_clears_marks(void);   /* "e\xcc\x81", CR, 'x': col 0 has no marks */
int test_wide_zwj_family_three_pairs(void);  /* U+1F468 U+200D U+1F469 U+200D U+1F467: pairs at 0, 2, 4, the ZWJs
                                                as marks on leads 0 and 2, cursor.col 6 */
int test_wide_vs16_heart_one_cell(void);  /* U+2764 U+FE0F: cell 0 with marks {0xFE0F}, cursor.col 1 */
int test_wide_ascii_unchanged(void);      /* "hello\tworld\r\n" twice: the same cells, len and cursor as before
                                             (compare with a literal expectation) */
```

  In `test_term_fuzz_utf8_4byte` add `ASSERT_EQ(t->cursor.col, 2);` and `ASSERT_EQ(fuzz_get_cell(t, 0, 1).codepoint, TERM_CELL_CONT);`.

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement** in `term_put_char`, per spec 6.4. Order for `w == 2`: the pending wrap fires; with one cell left and `cols >= 2`, blank the last cell (codepoint 0, attributes kept: spec 6.4 says "a space" for how it looks, 6.1 and 6.6.5 need a pad to be codepoint 0), set `wide_pad`, and run the same wrap code (factor today's wrap block into `static void wrap_line(Terminal *)` and call it from both places); in insert mode shift cells and marks right by 2; write lead and `TERM_CELL_CONT` with `current_attr`, clear both cells' marks; fix pairs, set `len`, dirty, `cursor.col += 2`. For `w == 1`: today's code, plus clear the cell's marks and, in insert mode, shift marks by 1; then fix `[col, col + 1)` (insert mode `[col, cols)`). Any write or shift that reaches column `cols - 1` clears `wide_pad`. `w == 0` goes to `put_mark`: target column per spec 6.4's list; at column 0 of a wrapped row the target is the last cell of the logical row before the cursor's (for cursor row 0, the newest scrollback row; none when it is not live), or the cell before it when that row is padded; a continuation target moves to its lead, a blank becomes U+0020 (raising `len`); attach, mark the target row dirty; the cursor does not move. With no cell before (column 0, row not wrapped) the mark goes through the `w == 1` path.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(term): print wide characters as pairs and attach combining marks`.

---

### Task 5: Erases and shifts keep pairs whole

**Files:**
- Modify: `src/term/parser.c` (CRLF): ED, EL, ECH, ICH, DCH; a new `static void row_erase(Terminal *, TermRow *, int from, int to)`
- Test: `tests/test_term_wide.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 3 `term_marks_clear`, `term_marks_free`, `term_marks_shift`, `term_row_fix_pairs`.
- Produces: no new interface.

- [ ] **Step 1: Write the failing tests.** Fixture: 10 columns, `"a中b中"` (pairs at 1-2 and 4-5). "On a lead" is column 1, "on a continuation" column 2.

```c
int test_wide_ech_on_lead(void);          /* ECH 1 at col 1: cells 1 and 2 are 0 */
int test_wide_ech_on_continuation(void);  /* ECH 1 at col 2: cells 1 and 2 are 0, 'a' and the second pair kept */
int test_wide_el0_on_continuation(void);  /* EL 0 at col 2: col 1 blank too; len 1 */
int test_wide_el1_on_lead(void);          /* EL 1 at col 1: col 2 (continuation) blank too */
int test_wide_el2_frees_marks(void);      /* marks on col 0; EL 2: row->marks NULL, wide_pad false */
int test_wide_ed0_ed1_on_continuation(void);  /* ED 0 at col 2: col 1 blank; ED 1 at col 4: col 5 blank */
int test_wide_ich_on_continuation(void);  /* ICH 1 at col 2: both halves of the cut pair are 0, the second pair at 5-6 */
int test_wide_ich_pushes_pair_off(void);  /* U+0301 on 'b' (col 3); ICH 5 at col 0: the lead pushed into col 9 is
                                             blank, its continuation gone; the mark is on 'b' at col 8 */
int test_wide_dch_on_continuation(void);  /* U+0301 on 'b'; DCH 1 at col 2: col 1 (the cut lead) blank, 'b' and its
                                             mark at col 2, the second pair at 3-4 */
int test_wide_erase_clears_marks(void);   /* "e\xcc\x81" then ECH 1 at col 0: no marks */
int test_wide_ich_dch_clear_wide_pad(void);  /* a padded row: ICH 1 at col 0 clears wide_pad; same for DCH */
int test_wide_erase_pending_wrap_after_pair(void);  /* 8 x 'a', 中 (cursor at 10): EL 0 (clamped to col 9)
                                                       blanks cols 8 and 9; on a fresh copy ECH 1 and DCH 1 erase
                                                       nothing at the pending-wrap column, as today, and the pair
                                                       stays whole */
```

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement.** `row_erase` blanks `[from, to)` with `current_attr`, clears the marks there (frees the store and clears `wide_pad` when the range is the whole row), then runs `term_row_fix_pairs(row, cols, from, to)`. ED, EL and ECH replace their cell loops with it, whole-row erases included, and keep their own `len` trims and `wrapped` updates after it. ICH and DCH keep their cell loops, then shift marks (`term_marks_shift` by `n` or `-n` from the cursor), clear `wide_pad` and fix `[col, cols)`, all before their `len` trims. The helper ranges are spec 6.4's table.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(term): erases and character shifts never leave half a pair`.

---

### Task 6: Cell text, extraction and prompt detection

**Files:**
- Modify: `src/term/term_wide.h`, `src/term/term_wide.c`: the two text helpers
- Modify: `src/core/term_extract.c` (CRLF): `row_byte_len`, `extract_rows`, `row_emit`, `join_cells`, `row_trimmed_cells`, `term_extract_cursor_prefix`
- Modify: `src/term/buffer.c` (CRLF): `term_cursor_row_text`
- Modify: `src/ui/ai_chat_dispatch.c`: `describe_cursor_row`
- Test: `tests/test_term_extract.c` (CRLF), `tests/test_term.c`, `tests/test_run_command.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 3 `term_marks_get`, `TERM_CELL_TEXT_MAX`.
- Produces (`term_wide.h`; spec 6.5's two helpers, placed in `term_wide.c` rather than `string_utils.c` because `string_utils` has no `term.h` dependency; they call `cell_text_codepoint` and `utf8_encode`):

```c
size_t term_cell_text(const TermRow *row, int col, char *out);  /* out holds TERM_CELL_TEXT_MAX; returns the byte
                                                                   count: 0 for a continuation, else the base as
                                                                   cell_text_codepoint maps it, then its marks */
int    term_row_text_cols(const TermRow *row, int cols);        /* cols, less 1 when wide_pad and the last cell is 0 */
```

  Every trailing-blank trim treats a cell with marks as content.

- [ ] **Step 1: Write the failing tests.**

```c
int test_cell_text_pair_and_marks(void);        /* "中e\xcc\x81": col 0 "中", col 1 "" (0 bytes), col 2 "e\xcc\x81" */
int test_row_text_cols_pad(void);               /* padded row of 10: 9; unpadded: 10; padded with a written last cell: 10 */
int test_extract_last_n_wide_and_marks(void);   /* "中文e\xcc\x81|": term_extract_last_n gives exactly that text */
int test_extract_padded_wrap_joins(void);       /* 10 cols, 9 x 'a' then "中b": last_n_dup gives "aaaaaaaaa中b",
                                                   no space */
int test_extract_abs_range_echo_across_pad(void);  /* the same row pair as a command echo: term_extract_abs_range_dup
                                                      with echo "aaaaaaaaa中b" reports the echo found */
int test_extract_cursor_prefix_wide(void);      /* "中a", cursor at 3: "中a"; cursor on col 1 (continuation): "中" */
int test_extract_mark_on_trailing_space(void);  /* "ab", CUP col 4, U+0301 (a space with a mark at col 2):
                                                   the mark is kept, "ab \xcc\x81" */
int test_extract_full_marks_row_sizes_match(void);  /* 20 cols, every cell 'e' with 16 x U+0301: the dup's length
                                                       equals strlen, and its first row is 20 * 33 bytes; clean
                                                       under SAN */
int test_term_at_prompt_wide(void);             /* "中文$ ": term_at_prompt true */
int test_term_at_prompt_cursor_on_continuation(void);  /* "中文$ " then CUP col 4: false */
```

  In `tests/test_run_command.c`: `test_runcmd_capture_wide_and_marks` — a command whose output is `"中文 e\xcc\x81\r\n"`; the captured output holds that text exactly (use the file's existing capture fixture pattern).
- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement.** Each consumer walks cells through `term_cell_text` and stops at `term_row_text_cols`; `row_byte_len` and `row_emit` share that walk so their counts agree; `join_cells` returns `term_row_text_cols` for a row followed by a wrapped row. `term_cursor_row_text` and `describe_cursor_row` emit one `?` (or `\xNN` as today) per character, skipping continuations; their "nothing after the cursor" scan is unchanged (a continuation is non-zero, so it is content).
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(term): cell text helpers; extraction and prompt detection read pairs and marks`.

---

### Task 7: Selection and copy

**Files:**
- Modify: `src/core/selection.c`: `sel_cp`, `sel_unit`, `selection_contains`, `sel_copy_block` (and its comment), `selection_copy_text`
- Test: `tests/test_selection.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 3 `term_unit_start`, `term_unit_cells`; Task 6 `term_cell_text`, `term_row_text_cols`.
- Produces: no new interface. `selection_is_combining` keeps its five ranges (spec 9 left it open; only the column-0 mark still reaches it, so changing it buys nothing).

- [ ] **Step 1: Write the failing tests.** Fixture row: `"ab中文cd"` (pairs at 2-3 and 4-5).

```c
int test_sel_click_continuation_selects_pair(void);  /* begin/finish at col 3: copy "中" */
int test_sel_drag_end_on_lead(void);                 /* drag 0..2: copy "ab中" */
int test_sel_drag_start_on_continuation(void);       /* drag 3..6: copy "中文c" */
int test_sel_double_click_ideograph(void);           /* double click col 5: copy "文" */
int test_sel_block_edge_through_pair(void);          /* two such rows, block cols 3..4: selection_contains true for
                                                        2..5 on both rows; copy "中文\n中文" */
int test_sel_stream_copy_padded_wrap(void);          /* 10 cols, 9 x 'a' then "中b", select all: no space before 中 */
int test_sel_copy_marks_follow_base(void);           /* "e\xcc\x81x": copy "e\xcc\x81x" */
int test_sel_copy_mark_on_blank(void);               /* a space carrying U+0301 at col 2 of "ab": copy "ab \xcc\x81" */
int test_sel_pair_in_scrollback(void);               /* "中文" pushed 30 rows into scrollback, view scrolled to it:
                                                        click its col 1, copy "中"; selection_contains true for cols 0-1 */
```

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement** per spec 6.6.2: `sel_cp` reads a continuation as its lead's codepoint; `sel_unit` in character mode widens a point to its unit (`term_unit_start`, `term_unit_cells`); in block mode, `selection_contains` answers true for a half whose partner is inside the rectangle, and `sel_copy_block` starts each row at the unit start of the left edge; stream and block copy emit through `term_cell_text` up to `term_row_text_cols`. Rewrite the comment above `sel_copy_block` to say pairs are copied whole and pads are skipped.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(selection): select and copy whole pairs, marks with their base`.

---

### Task 8: Reflow keeps pairs whole, in both anchor modes

**Files:**
- Modify: `src/term/buffer.c` (CRLF): the shared walk of `term_reflow_buffer`
- Test: `tests/test_reflow_fixes.c`, `tests/test_term_anchor.c` (top mode), `tests/runner.c`

**Interfaces:**
- Consumes: Task 2 `uc_width`; Task 3 `term_marks_copy`, `term_check_pairs`; Task 6 `term_cell_text` (tests compare text).
- Produces: no new interface.

- [ ] **Step 1: Write the failing tests** in `tests/test_reflow_fixes.c`, each ending with `term_check_pairs` true; then the same set, prefixed `test_anchor_top_`, in `tests/test_term_anchor.c` with the terminal in top mode (the anchor field Task 1 recorded):

```c
int test_reflow_narrow_never_splits_pair(void);  /* 10 cols, "aaaaaaaa中" (pair 8-9), resize to 9: row 0 = 8 x 'a',
                                                    cell 8 codepoint 0, wide_pad set, row 1 wrapped with the pair at 0-1 */
int test_reflow_widen_drops_pad(void);           /* that state back to 10: one row, pair at 8-9, wide_pad false */
int test_reflow_round_trip_same_text(void);      /* 3 lines of mixed CJK, ASCII and marks; 80 -> 7 -> 80: the visible
                                                    text (term_extract_visible) is byte-identical */
int test_reflow_marks_follow_cell(void);         /* "abcde\xcc\x81" at 6 cols -> 3: the mark is on 'e' at (1,1) */
int test_reflow_cursor_on_continuation(void);    /* cursor on the continuation of a pair that moves to row 1 col 0:
                                                    cursor (1,1) */
int test_reflow_cursor_on_pad(void);             /* cursor on a pad cell at 9 cols, resize to 12: cursor just after
                                                    the row's last unit */
int test_reflow_one_column_and_back(void);       /* "中a" at 10 -> 1 -> 10: the pair is restored, text "中a" */
int test_reflow_drop_oldest_with_pads(void);     /* max_scrollback 2, enough pairs that narrowing pads every row and
                                                    overflows: lines_recycled equals the rows dropped, the screen
                                                    text is the newest rows (count and write passes agree) */
int test_reflow_mark_copy_oom_unchanged(void);   /* marks on several cells; an allocator that succeeds k calls then
                                                    fails: for every k until term_resize succeeds, a failed resize
                                                    leaves rows, cols, cursor, text and marks as before */
int test_reflow_alt_screen_and_saved_primary_keep_pairs(void);  /* CJK on the primary, ?1049h, CJK on the alt screen,
                                                    narrow and widen: both screens' text identical, invariant holds */
```

- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement** spec 6.6.5's eight rules in the one per-cell walk both branches share, so they hold in pass 0 and pass 1 and in both anchor modes. The cell loop becomes a unit loop: the unit width is `uc_width` of the source cell when that is 2 and `new_cols >= 2`, else 1; a source continuation after its lead is skipped (its cursor column maps to the lead's new column plus one), one with no lead is copied as a blank; the wrap test is `cur_new_col + unit_w > new_cols`; a pair with one column left blanks that column, sets the output row's `wide_pad` (write pass only) and starts the next row as `wrapped`; the write pass writes lead and `TERM_CELL_CONT` (the continuation's attributes from the source continuation) and copies the unit's marks with `term_marks_copy`, whose failure frees the new rows through the existing failure path and returns false. A source row with `wide_pad` and a blank last cell loses that cell from its `cell_limit` in every rule that sets it (bottom: `len` and the continuation rule; top: the extent already excludes it). `len` is one past the last copied cell.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(term): reflow keeps pairs whole and drops pads, both anchor modes`.

---

### Task 9: The run builder, the display buffer and the renderer

**Files:**
- Create: `src/core/term_runs.h`, `src/core/term_runs.c`
- Modify: `src/core/display_buffer.h`, `src/core/display_buffer.c` (CRLF): the `marks` byte
- Modify: `src/ui/renderer.c`, `src/ui/renderer.h`: call the builder; `resolve_cell` uses `term_cell_has_cursor`; the fallback overdraw per unit
- Test: `tests/test_term_runs.c` (new), `tests/test_display_buffer.c` (CRLF), `tests/runner.c`

**Interfaces:**
- Consumes: Task 3 `term_marks_get`, `term_unit_start`, `term_unit_cells`, `term_cell_has_cursor`.
- Produces:

```c
/* term_runs.h */
#define TERM_RUN_MAX 1024
typedef struct { uint32_t fg, bg; bool bold, hidden, clean; } TermRunStyle;  /* per column, resolved by the caller;
                                     hidden: blink-off phase; clean: the display buffer already shows this column */
typedef struct { int col, cells, wstart, wcount; } TermRunUnit;  /* cells 1 or 2; its WCHAR span */
typedef struct {
    int start_col, end_col;                 /* [start_col, end_col) */
    uint32_t fg, bg; bool bold;             /* the run's style: its first unit's lead */
    int n;  uint16_t text[TERM_RUN_MAX];  int dx[TERM_RUN_MAX];
    int n_units;  TermRunUnit units[TERM_RUN_MAX];
} TermRun;
bool term_run_next(const TermRow *row, int cols, int col, int right_col, int char_w,
                   const TermRunStyle *styles, TermRun *out);
/* false when no dirty unit starts in [term_unit_start(col), right_col). Otherwise the run starts at the first
   unit that is not clean (a unit is clean when all its columns are clean and it has no marks), takes units while
   the lead's style matches, ends between units, and ends before a unit whose WCHARs would not fit. As today,
   right_col bounds where a run starts, not where it ends (the row's end does). */

/* display_buffer.h: DisplayCell gains uint8_t marks (in its padding); both inline helpers gain a final
   uint8_t marks parameter. dispbuf_cell_clean is false whenever marks != 0, and when the stored byte differs. */
```

  `renderer.c` keeps one `TermRun` in its `Renderer` struct (22 KB, off the stack) and a per-column `TermRunStyle` array sized to the row.

- [ ] **Step 1: Write the failing tests** in `tests/test_term_runs.c` (char_w 10; styles all equal and dirty unless a test says otherwise):

```c
int test_runs_ascii_one_wchar_per_cell(void);   /* "ab": text {'a','b'}, dx {10,10}, end_col 2; a blank is L' ' dx 10 */
int test_runs_pair_one_wchar(void);             /* "中a": text {0x4E2D,'a'}, dx {20,10}; units {0,2,0,1},{2,1,1,1} */
int test_runs_surrogate_emoji(void);            /* U+1F600 pair: text {0xD83D,0xDE00}, dx {20,0} */
int test_runs_marks_zero_dx(void);              /* 'e' + U+0301: text {'e',0x0301}, dx {10,0}; unit wcount 2 */
int test_runs_start_on_continuation_backs_up(void);  /* col 1 of "中a": start_col 0 */
int test_runs_style_break_between_units(void);  /* "中a": styles differ at col 1 (the continuation) only: one run,
                                                   the lead's style; differ at col 2: the run ends at 2 */
int test_runs_buffer_full_never_splits(void);   /* a row of 600 surrogate-pair emoji pairs (1200 cols): every run
                                                   ends on a unit boundary and n <= TERM_RUN_MAX */
int test_runs_pair_clean_only_if_both(void);    /* lead clean, continuation dirty: the run starts at the lead;
                                                   both clean: skipped */
int test_runs_marks_never_clean(void);          /* a unit with marks and both columns clean: not skipped */
int test_runs_hidden_unit_blank(void);          /* hidden pair with a mark: one L' ' with dx 20, the mark left out */
int test_runs_none_left(void);                  /* all clean: false */
```

  In `tests/test_display_buffer.c`: `test_dispbuf_marks_never_clean` (update with marks 1, compare with marks 1: false) and `test_dispbuf_lost_marks_not_clean` (update with marks 1, compare with marks 0 and the same colours: false).
- [ ] **Step 2: Run them to see them fail.**
- [ ] **Step 3: Implement** `term_run_next` per spec 6.6.1's contract and the block above; update the display buffer. In `renderer.c`: resolve each column's style from the first painted column's unit start to the row's end (cursor via `term_cell_has_cursor` in `resolve_cell`, selection via `selection_contains`, `clean` via `dispbuf_cell_clean` with the cell's marks byte), call `term_run_next` until it returns false, draw `out->text`/`out->dx` with one `ExtTextOutW` as today, update the display buffer for every column of the run, run the missing-glyph check on the run's WCHARs and overdraw each missing unit clipped to its own rectangle (`cells * charWidth` wide) with its whole WCHAR span and its `dx` values, and draw underlines per cell as today. The cursor-ghost invalidation needs no change (a pair is dirty when either half is). If BATCH, the blink-off phase sets `hidden` in the style instead of substituting the codepoint; otherwise `hidden` is always false.
- [ ] **Step 4: Verify.** The task check.
- [ ] **Step 5: Commit** `feat(renderer): pure run builder; pairs drawn as one glyph, marks with their base` (stage `src/core/term_runs.h`, `src/core/term_runs.c`, `tests/test_term_runs.c` by path).

---

### Task 10: Fuzz invariant and the Wine probe

**Files:**
- Modify: `tests/fuzz/fuzz_term.c` (`check_invariant`)
- Create: `tests/fuzz/corpus/term/35-cjk`, `36-zwj-family`, `37-stacked-marks`, `38-wide-last-column` (numbered after the highest existing seed, `34-erase-home-alt` at 2de38cd; renumber if the rebase added some)
- Modify: `tests/test_local_pty.c`, `tests/win_runner.c`
- Test: the above

**Interfaces:**
- Consumes: Task 3 `term_check_pairs`.
- Produces: no new interface.

- [ ] **Step 1: Write the failing check.** `check_invariant` calls `term_check_pairs(t)` and aborts (`__builtin_trap()`, as its other checks do) when it is false. Seeds: `"中文テスト한국어|\r\n"`; the 👨‍👩‍👧 sequence; `"e"` followed by 20 combining marks; `"\033[1;79H中\033[1;80H中"` plus a resize byte as the target encodes one. In `tests/test_local_pty.c`: `test_local_pty_records_wide_columns` runs a PowerShell or cmd child (the file's existing spawn helpers) that prints `中a` and `❤️a` on separate lines in UTF-8, drains into a `Terminal`, and prints the column `a` landed in for each. It records and does not assert (Wine's conhost is not Windows'); it fails only if the child cannot be started.
- [ ] **Step 2: Run them.** `make fuzz-run` (clean: the invariant holds on every input) and `xvfb-run -a make wintest 2>&1 | tail -3` (the new case runs and prints its two columns; count one above the baseline). If `make fuzz-run` finds a break, fix it in the code that owns it and add a native test reproducing it in that task's test file.
- [ ] **Step 3: The renderer pixel test** is added only if `renderer.c` links into the wintest harness without `window.c` (spec section 7). Check it once: add `src/ui/renderer.c` and the sources its includes need to `WIN_TEST_SRCS` and build the harness. If it links, add `tests/test_renderer_wide_win.c` (into `WIN_ONLY_TESTS`) with `test_renderer_pair_draws_one_glyph_win`: draw `"中a"` on a memory DC, assert ink in the column span `[2 * charWidth, 3 * charWidth)` for `a` and none past it. If it needs `window.c`, revert the Makefile change and name the reason in the commit body.
- [ ] **Step 4: Verify.** The task check, `make fuzz-run`, `xvfb-run -a make wintest`.
- [ ] **Step 5: Commit** `test(term): pair invariant in the fuzz target; ConPTY width probe` (stage each seed and any new test file by path).

---

## After the last task

Once, in this order:

1. **Final review** by `claude-fable-5-2` of the whole branch diff against `main` (tasks were reviewed by `claude-opus-5-5`, so the final reviewer is the other model). Its findings go to the maintainer before any fix; then one fix wave, Sonnet implementing.
2. **Version:** one patch above the higher of `main`'s `APP_VERSION` and this branch's last build, read at build time (after `x.y.99` comes `x.(y+1).0`): `src/ui/resource.h` (`APP_VERSION`, `APP_VERSION_BINARY`) and README's `**Version**:` line.
3. **Build:** `make clean && make release` (on `automaton`), then `make test`, `make test SAN=1`, `make lint-gate`, `make fuzz-run`, `xvfb-run -a make wintest`, `make selftest-wine`. Commit `build/win/nutshell.exe` with the version files.
4. **Windows test log** `docs/test-log/vX.Y.Z-wide-characters.md` (format in `docs/test-log/README.md`), holding only what no suite reaches: spec section 8's items 1-7 (CJK in the configured font at 100% and 200% and whether a fallback is needed; emoji clipping; combining marks drawn composed; readline, vim and `ls` over SSH; the local shell's ConPTY columns; the IME, records only; the selection look). Nothing the native, fuzz or Wine suites prove.
5. **Notes** (`docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`): the "Wide characters" Open item rewritten to the ZWJ and VS16 cluster phase (mode 2027, spec 6.9); a new Open item for typed non-ASCII input and the IME (spec section 3); the CJK fallback font question, pending test-log item 1.
6. **README:** the file tree (around line 699) gains `src/core/unicode_width.{c,h}`, `src/core/unicode_width_table.h` (generated), `src/core/term_runs.{c,h}`, `src/term/term_wide.{c,h}` and `build-support/unicode/`; the feature list says wide characters and combining marks are drawn.
7. **The gate:** push, `gh pr ready N`, `gh pr checks N --watch` until every check is green (CodeQL included), and the main session reads the diff; then `gh pr merge N --merge --auto`. The pull request body and the merge commit carry the `Models:` line naming every model.
