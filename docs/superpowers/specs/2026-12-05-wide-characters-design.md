# Wide characters: design

**Date**: 2026-12-05
**Status**: Approved by the maintainer on 2026-12-05 ("proced with all 3"). Built after feat/conpty-anchor merges.
**Branch**: `feat/wide-chars`, built after `feat/conpty-anchor` merges
**Version**: one above main's and the branch's last build, at build time
**Follows**: the "Wide characters" item in the notes' Open list
(`2026-09-06-ui-redesign-notes.md`)

Calls marked **(main session's call)** were made before this spec was written; calls marked
**(my call)** are this spec's.

## 1. Why

The parser gives every codepoint one cell (`term_put_char`, `src/term/parser.c:108-146`).
ConPTY, xterm, Windows Terminal and every shell that uses `wcwidth()` count East Asian wide
characters (CJK ideographs, kana, Hangul syllables, fullwidth forms) and most emoji as two
columns. After one such character, every cell to its right on that row is one column left of
where the program thinks it is. readline redraws in the wrong place, vim's status line and
tmux's borders are misaligned, and the cursor sits on the wrong character. The maintainer wants
the same two-cell model the other terminals use.

Combining marks have the same root problem in the other direction. Today a mark such as
U+0301 takes a cell of its own. The text is kept, but the row drifts one column right per mark.

## 2. Goals

- A character whose width is 2 takes two cells, drawn as one glyph across both. The cursor
  advances by two, as the remote shell and ConPTY expect.
- A zero-width codepoint (combining marks, ZWJ, variation selectors, other format characters)
  takes no cell. It is attached to the character before it, drawn with that character and
  copied with it. No mark is lost in ordinary text.
- One width table, generated from the Unicode Character Database. The generator is kept in the
  tree, and the table names its Unicode version.
- Every consumer of cells agrees with the model: the renderer, selection and copy, text
  extraction, the AI command capture and prompt detection, reflow in both anchor modes, and
  mouse reporting.
- Overwriting, erasing, inserting or deleting half of a wide character never leaves half a
  character behind. One repair helper does this for every path.

## 3. Non-goals

- **Grapheme clusters.** Emoji ZWJ sequences (family, profession emoji) and VS16 clusters as one
  two-cell grapheme are a later phase. For now each codepoint gets its own width: 👨‍👩‍👧 is three
  two-cell emoji with the ZWJs attached as marks, and ❤️ (U+2764 U+FE0F) is one cell. Section
  6.9 says why this is not cheap to do now. **(main session's call; reasons are mine)**
- **An "ambiguous is wide" setting.** Ambiguous-width characters (East_Asian_Width A: Greek,
  Cyrillic, box drawing, many symbols) are always one cell. That is the default in xterm,
  Windows Terminal, ConPTY and glibc's `wcwidth()`.
- **Colour emoji.** GDI's `ExtTextOutW` draws emoji in one colour. A DirectWrite renderer is a
  separate project.
- **Typed non-ASCII input, IME included.** The main window class is ANSI (`RegisterClassEx`
  with no `UNICODE`, `src/ui/window.c:6964-6983`), and `key_on_char` (`:4643-4665`) sends the low
  byte of `WM_CHAR` as one byte. So a character typed with a non-ASCII key or committed by an
  IME does not reach the host as UTF-8 today, wide or not. That is an input bug of its own and
  goes in the notes as a new Open item. This spec is about display. Pasting works: it reads
  `CF_UNICODETEXT` and converts it to UTF-8 (`window.c:3170-3200`).
- **Positioning the IME composition window** at the cursor. No code does this today (no
  `WM_IME_*` or `ImmSet*` anywhere in `src/ui`).
- **Word selection across CJK text.** `selection_char_class` gives each ideograph a class of
  its own, so a double-click selects one character, now both of its cells. Treating a run of
  ideographs as one word is a separate change.
- **REP and DECAWM.** The parser implements neither, so autowrap is always on.

## 4. Anti-goals

- ASCII-only output must behave byte for byte as in the previous build: same cells, same
  cursor, same copy, same paint. The width lookup's fast path (`cp < 0x300` is width 1) keeps it
  just as cheap.
- No state may hold half a pair: a continuation cell with no wide character to its left, or a
  wide character (in a row of two columns or more) with no continuation to its right. The fuzz
  target checks this after every input (section 7).
- A resize must not drop, duplicate or reorder text because of pairs or marks. A narrow-then-
  widen round trip gives back the same text, with no extra spaces where pads were.

## 5. Approaches

**Cell model**

1. **Keep `TermCell`, mark the right half with a sentinel codepoint** (chosen, **main
   session's call**). The left cell of a pair holds the character; the right cell holds
   `TERM_CELL_CONT` and a copy of the left cell's attributes. Row length, erase, scroll and
   the ring are unchanged, and every column index still means one screen column. Most consumers
   need only "skip the continuation".
2. **A width field in the cell, or width bits in the codepoint's spare high bits.** Every
   reader of `codepoint` would have to mask, and the renderer, the selection and the colour
   resolver all read it raw. Rejected: a larger change, with the same result as 1.
3. **Draw wide glyphs over two cells but keep one cell per codepoint.** Cursor columns still
   disagree with the host, which is the bug. Rejected.
4. **Cells hold grapheme clusters** (Windows Terminal's newer text buffer). This is the
   eventual shape for ZWJ sequences, but it needs a cluster store and a width policy the
   remote shells do not share (6.9). Rejected for now.

**Combining marks**

1. **A lazily allocated side store per row, keyed by column** (chosen, **main session's
   call**). A row with no marks pays one NULL pointer.
2. **Their own cell, as today.** Rejected: it is the drift being fixed.
3. **Drop them, as some terminals do.** Rejected: loses text.

**Where widths come from**

1. **A generated table compiled in** (chosen). It is the same on every host, testable in the
   native suite, and close to what the remote `wcwidth()` returns.
2. **The C library's `wcwidth()`.** MinGW's runtime has none, and the native test build would
   use whatever the host's glibc says. Rejected.
3. **Measure the glyph in the font** (`GetCharWidth32`, `GetStringTypeW`). This puts the
   local font in charge of a column count that the remote program decides. It cannot be tested
   natively. Rejected.

## 6. Design

### 6.1 The cell model

- `TermCell` is unchanged: a 4-byte `codepoint` and a 16-byte `TermAttr`, 20 bytes in all.
  New in `term.h`: `#define TERM_CELL_CONT 0x7FFFFFFFu`. No decoded codepoint can have that
  value (the decoder stops at U+10FFFF), and it differs from the display buffer's
  `0xFFFFFFFF` "never matches" sentinel.
- **A pair** is a cell at column `c` whose codepoint has width 2 (the *lead*), followed by
  `TERM_CELL_CONT` at `c + 1` with the lead's attributes. The invariant, in every row of two or
  more columns: every continuation cell follows a lead, and every lead is followed by a
  continuation. So a lead never sits in the last column.
- **One-column terminals** (reachable by resizing, and in the fuzz target): no pair fits. A wide
  character takes the single cell alone, with no continuation, and draws clipped. Section 6.4's
  repair helper leaves rows narrower than 2 alone. **(my call)**
- `TermRow` gains two fields:
  - `bool wide_pad`: the row's last cell, when it is blank, is padding left by a wide character
    that did not fit and wrapped (6.4), not a space. Text consumers skip it (6.5); reflow
    drops it (6.6.5). Windows Terminal keeps the same per-row flag (as recalled).
    `term_row_fill` clears it, and any write, insert or delete that reaches the last column
    clears it.
  - `TermMarks *marks`: the side store, NULL when the row has no marks (6.2).
- `term_row_alloc` (`src/term/buffer.c:20-28`) uses `xmalloc` and sets each field by hand, so
  it must set both new fields. `term_row_try_alloc` gets them zeroed from `calloc`.
- `len` keeps its meaning: one past the last written column. A pair written at `c` makes
  `len >= c + 2`. The continuation is not 0, so the existing trims (`row_erase_tail_len`, the
  ICH/DCH loops) count it as content, which is correct. A pad is codepoint 0, so they trim it,
  which is also correct.

### 6.2 The combining-mark store

- **Contents.** Per row, for any column, the zero-width codepoints attached to that cell, in
  arrival order. Marks live only on a narrow cell or on a lead, never on a continuation.
- **At most 16 marks per cell.** Further marks for that cell are dropped. Only stacked "Zalgo"
  text reaches the cap; ordinary text uses one to three. **(my call)**
- **Operations**, each a function so that no caller handles the layout itself:
  - attach a mark to a column;
  - read a column's marks;
  - clear a column range;
  - shift a range left or right by n, dropping what leaves the row (ICH, DCH, insert mode);
  - copy one cell's marks to a cell of another row (reflow);
  - free the whole store.
- **Allocation** goes through the replaceable allocator (`term_set_calloc`), so tests and the
  fuzz target can make it fail. If an attach fails, that one mark is dropped and nothing else
  changes. If a copy fails during reflow, the whole resize fails and leaves the terminal exactly
  as it was, as every other reflow allocation does (`term_resize`'s contract, `term.h`).
- **Lifetime.** `term_row_free` and `term_row_fill` free the store. Every way a row is recycled
  or blanked goes through one of the two: scroll, RIS, the alternate screen, reflow's failure
  path, and the ED 3 of the batch branch (6.10). Rows that move whole (scroll regions, IL/DL,
  the alternate-screen swap) take their store with them, because it hangs off the row.
- **Writes and erases.** Overwriting a cell replaces its grapheme, so the cell's marks are
  cleared. Erases (ED, EL, ECH) clear the marks of the cells they erase. The repair helper clears
  the marks of any half it blanks.

### 6.3 The width table

- **`uc_width(uint32_t cp)`** returns 0, 1 or 2. It lives in `src/core/unicode_width.{c,h}`:
  pure, portable, native-tested. The fast path is `cp < 0x300`, which returns 1. Beyond that, a
  binary search over two sorted range tables (zero-width and wide) in the generated
  `src/core/unicode_width_table.h`, which only `unicode_width.c` includes.
- **The rules, in order:**
  1. **Width 0:** General_Category Mn, Me or Cf, plus Hangul Jamo medial vowels and final
     consonants U+1160-U+11FF and U+D7B0-U+D7FF. Excluded: U+00AD SOFT HYPHEN and the
     Prepended_Concatenation_Mark characters (U+0600-U+0605, U+06DD and the others PropList
     lists), which are width 1. That is glibc's rule, as recalled.
  2. **Width 2:** East_Asian_Width W or F, minus anything rule 1 already took (U+302A-U+302D
     and U+3099-U+309A are Mn and W, so they are width 0). Unassigned codepoints take the
     file's `@missing` defaults, so the reserved CJK blocks and planes 2 and 3 are wide.
  3. **Width 1:** everything else. That includes ambiguous (A), private use, unassigned
     codepoints outside the wide ranges, U+FFFD, and the regional indicators U+1F1E6-U+1F1FF
     (two of them draw one flag across two cells, which is what glibc counts).
  4. C0, DEL and C1 below U+0300 stay width 1, which is today's behaviour. Changing how
     control codepoints show is out of scope.
- **Unicode version: 16.0.0** **(my call)**. Unicode 17.0 exists, but the remote hosts
  Nutshell talks to run older glibc. 16.0 is what glibc 2.41 (early 2025) carries (as recalled;
  the builder checks the glibc NEWS file). Between 16 and 17 only newly assigned emoji and
  ideographs differ, and a new ideograph block in planes 2 or 3 is already wide by default.
  Moving to a newer version is a re-run of the generator.
- **The generator: `build-support/unicode/gen_width.py`.** Python 3, standard library only,
  run by hand, never by `make`. It takes a directory holding four UCD files from the pinned
  version:
  - `EastAsianWidth.txt`;
  - `extracted/DerivedGeneralCategory.txt`;
  - `PropList.txt`;
  - `emoji/emoji-data.txt`.

  It writes the header to stdout. The header starts with the Unicode version, the generator's
  name and the SHA-256 of each input. The UCD files are not committed.

  The generator **fails** if any Emoji_Presentation=Yes codepoint other than the regional
  indicators comes out narrow. Since Unicode 9 every other one is W. A future version that broke
  that would otherwise go unnoticed.

  `build-support/` is already in `Native tests`' path list, so a change to the generator runs
  the suite.
- **Ambiguous is 1, with no setting** (section 3).

### 6.4 Parser rules

All width handling sits in the print path (`term_put_char`) and in the erase and shift
handlers. The state machine (`term_process`) and the UTF-8 decoder are not touched, so this
branch and the batch branch's state-machine work meet only at the edges (6.10).

**Printing codepoint `c`, width `w = uc_width(c)`:**

- **`w == 0`:** the mark attaches to the cell *before* the cursor, and the cursor does not
  move. A pending wrap (`cursor.col == cols`) is kept and does **not** fire: the mark goes on
  column `cols - 1`. Which cell is "before":
  - column `cursor.col - 1` (or `cols - 1` while a wrap is pending);
  - if that cell is a continuation, its lead;
  - if that cell is blank (codepoint 0), it first becomes U+0020, a written space, so that
    `len` and the trims count it as content. xterm combines a mark with the blank too (as
    recalled);
  - at column 0 of a row whose `wrapped` flag is set, the last cell of the row above (the
    lead before it, if that row's last cell is a pad);
  - at column 0 of a row that is not a continuation, there is no cell before. The mark is
    written as today: a cell of its own, width 1, and the cursor advances. This is malformed
    text (a mark with no base), and keeping the text matters more than one column. **(my
    call)**
- **`w == 1`:** as today, then the repair helper runs over the written cell, so a pair it
  overwrote half of is blanked.
- **`w == 2`:**
  1. A pending wrap fires first, as today.
  2. If `cursor.col == cols - 1` (one cell left) and `cols >= 2`, the last cell is blanked (a
     space, its attributes kept), the row's `wide_pad` is set, and the wrap the deferred-wrap
     code performs happens now. It uses the same code: scroll the region, or move down, or stay
     on a last row below the region, setting `wrapped` on the new row when the cursor moved.
     xterm and Windows Terminal do the same (as recalled).
  3. In insert mode the cells from the cursor shift right by two, not one.
  4. Write the lead at `cursor.col` and `TERM_CELL_CONT` at `cursor.col + 1`, both with
     `current_attr`, and clear both cells' marks.
  5. Run the repair helper over the two cells, set `len`, mark the row dirty, and
     `cursor.col += 2`. The cursor may now equal `cols`, a pending wrap.
- **The cursor may sit on a continuation** (after CUP, BS, HT or DECRC). Nothing special
  happens until a write or an erase reaches it, and then the repair helper blanks the lead.
- **BS moves one column**, wide or not, as xterm and Windows Terminal do. Shells erase a wide
  character with two BS, or with BS BS and EL. The batch branch's new C0 executor keeps this
  one-column rule wherever it runs BS.

**The repair helper (main session's call: one helper for every erase and shift path).**
`term_row_fix_pairs(row, cols, from, to)` runs *after* cells `[from, to)` changed. It looks at
columns `from - 1` to `to` (clamped to the row) and:

- blanks any continuation whose left neighbour is not a lead;
- blanks any lead whose right neighbour is not a continuation, a lead in the last column
  included.

"Blank" means codepoint 0, the cell's own attributes kept, and its marks cleared. Windows
Terminal and xterm also blank the other half (as recalled); which attribute that half gets is
not defined anywhere, and nothing depends on it. The helper does nothing in a row narrower than
2. It changes no `len`: each caller already trims `len` after its change, and the trims skip
blank cells. Each caller runs the helper before that trim.

| Path | Cells changed | Helper range |
|---|---|---|
| print, `w` 1 or 2 | the written cell(s); in insert mode, from the cursor to the end | `[col, col + w)`; insert mode `[col, cols)` |
| ED 0, ED 1 (cursor row only; other rows are whole-row erases) | `parser.c:510-519`, `:546-562` | the erased span |
| EL 0, EL 1 (EL 2 erases the whole row) | `:586-616` | the erased span |
| ECH | `:758-774` | `[col, col + n)` |
| ICH | `:710-734` | `[col, cols)` |
| DCH | `:735-757` | `[col, cols)` |

Whole-row erases (ED 2, EL 2, the other rows of ED 0 and ED 1), scrolls and the alternate
screen need no repair. A pair cannot straddle a row boundary.

ICH, DCH and the insert-mode print also shift the mark store with the cells, and clear
`wide_pad` (the last cell is no longer the pad it was).

### 6.5 Turning a cell into text: one helper

Several consumers walk cells and encode them, each with its own copy of the loop:

- `selection_copy_text` and `sel_copy_block` (`src/core/selection.c:440-523`);
- `row_byte_len`, `extract_rows`, `row_emit` and `term_extract_cursor_prefix`
  (`src/core/term_extract.c`);
- `term_cursor_row_text` (`src/term/buffer.c:951-999`);
- `describe_cursor_row` (`src/ui/ai_chat_dispatch.c:891-953`).

They all call `cell_text_codepoint` (`src/core/string_utils.c:142`). Today a continuation
would be skipped only by accident, because `utf8_encode` returns 0 for it. That must become
explicit.

One helper, beside `cell_text_codepoint`, gives a cell's text: the base (as
`cell_text_codepoint` maps it) followed by its marks, as UTF-8, and nothing for a continuation.
A second gives a row's text width: `cols`, less one when `wide_pad` is set and the last cell is
blank. Every consumer above uses the two:

- **Continuation:** contributes nothing.
- **Pad:** contributes nothing, and is not a space. A logical line wrapped at a pad joins with
  no space where the pad was.
- **Marks:** follow their base. A cell with marks is content for trailing-blank trimming.
- **Prompt detection** (`term_cursor_row_text` and `describe_cursor_row`): one `?` (or one
  `\xNN`) per character, with continuations skipped, so `中文$ ` reads `??$ `. The "nothing
  after the cursor" test treats a continuation as content, so a cursor placed on the right half
  of a character is not at a prompt.

### 6.6 Consumers

**6.6.1 Renderer (`src/ui/renderer.c`).** The run builder is duplicated inline (`:266-342`)
and cannot be tested natively. It moves into a pure function in `src/core`, the **run
builder**. The renderer then only resolves colours, calls it and draws. The contract:

- **Inputs:** a row's cells and marks, a start column, the right paint bound, the cell width
  in pixels, and each column's resolved style (fg, bg, bold, plus whether a blink phase hides
  it, 6.10).
- **Outputs:** the WCHARs and the `dx` array for one `ExtTextOutW`, the run's end column, and
  for each drawn unit its column, its width in cells (1 or 2) and its WCHAR span. The fallback
  overdraw and the underline bar need these.
- **A unit** is a narrow cell or a pair:
  - a narrow cell is one WCHAR (two for a surrogate pair, the second with `dx` 0) with
    `dx = charWidth`, or L' ' for a blank;
  - a pair is its lead's WCHAR(s), the first with `dx = 2 * charWidth`. The continuation
    contributes nothing;
  - a unit's marks follow its base as WCHARs with `dx` 0.
- **A run never starts on a continuation.** A start on one backs up to the lead, so a paint
  rectangle whose left edge falls mid-pair redraws the whole glyph (GDI clips to the update
  region). A run never ends between a lead and its continuation. A unit that would overflow the
  WCHAR buffer ends the run before it, never split.
- **C1 controls** U+0080-U+009F that reach a cell draw as a space, matching copy.
- **A pair's style is its lead's.** Cursor and selection are resolved so that both halves agree
  (below). The run breaks on a style change only between units.
- **Dirtiness:** a pair is clean only if both halves are clean in the display buffer, so the
  cursor-ghost invalidation (`:178-190`, one cell) still repaints the whole glyph. A cell with
  marks is never clean (below).
- **The fallback overdraw** (`:379-403`) clips each missing unit to its own rectangle: one cell
  or two. It draws the unit's whole WCHAR span (base and marks), where today it draws one or
  two WCHARs. No new font is added in this change (item 1 of the test log, section 8, decides whether CJK
  needs one).
- **Underline:** `draw_underlines` already works per cell. The continuation carries the lead's
  attributes, so the bar spans both cells.
- **Cursor:** `resolve_cell` (`:108-125`) sets `TERM_DRAW_CURSOR` on both halves when the
  cursor is on either half of a pair. The block cursor covers the whole glyph, as Windows
  Terminal draws it on a wide character (as recalled). **(my call)**
- **The display buffer** (`src/core/display_buffer.h`): `DisplayCell` gains a `uint8_t marks`
  in its existing padding: 0 when the cell was painted with no marks, 1 otherwise. A cell that
  has marks is always repainted when its row is drawn. A cell that had marks at the last paint
  and has none now fails the comparison through this byte, so stale mark pixels are cleared.
  Marks are rare, and a hash would add nothing but risk.

**6.6.2 Selection and copy (`src/core/selection.c`).**

- `sel_cp` reads a continuation as its lead. Word and line bounds then treat a pair as one
  character, and neither ever ends between its halves.
- `sel_unit` in character mode returns the whole pair for a point on either half, so a drag
  starts and ends on whole characters. Windows Terminal widens its selection over wide glyphs
  the same way (as recalled).
- **Block selection:** per row, a pair is inside the rectangle when either half is.
  `selection_contains` answers true for a half whose partner is inside, and `sel_copy_block`
  copies it whole.
- **Copy** uses 6.5. The comment above `sel_copy_block` ("Cells hold one codepoint each, so
  there is no half of a wide character to cut", `:432-439`) is rewritten.
- The combining-mark stepping in `sel_word_bounds` and the edge trims in `sel_copy_block` stay
  for the one case where a mark still has a cell of its own (6.4, column 0).
  `selection_is_combining`'s five ranges stay as they are.
- `selection_pixel_to_cell` stays purely geometric. The snapping is in `sel_unit`.

**6.6.3 Text extraction and the AI capture (`src/core/term_extract.c`).**

- `term_extract_visible`, `term_extract_last_n` and `term_extract_abs_range_dup` use 6.5.
  `join_cells` uses the row text width, so the run-command echo match (the command the host
  echoed, joined over its wrapped rows) finds a command that wrapped at a pad.
- `term_extract_cursor_prefix` emits cells `[0, cursor.col)` through 6.5. A cursor on a
  continuation includes its lead.
- `run_command`'s capture and `term_at_prompt` and its siblings change only through these
  helpers.

**6.6.4 Colours (`src/core/term_colors.c:46-47`).** The dim test treats any non-zero, non-space
codepoint as content. A continuation is non-zero, so it dims like its lead. No change.

**6.6.5 Reflow (`term_reflow_buffer`, `src/term/buffer.c:170-402`), both anchor modes.**

The anchor branch adds a `TERM_ANCHOR_TOP` branch (`2026-10-18-conpty-resize-anchor-design.md`
§1.3). That branch decides *which* output rows are scrollback and which are screen. Both modes
keep one walk that rewraps cells into output rows, run once to count and once to write in the
bottom branch, and once in the top branch. The rules below belong to that shared walk, so they
hold in both modes and in both passes. The count must see the same pads the write makes, or
the drop-oldest arithmetic is wrong.

1. **The walk copies units, not cells.** A unit is a narrow cell or a pair, with its marks. A
   source continuation is never copied on its own: it belongs to the pair already copied. A
   continuation that follows no lead (the invariant forbids it, but the code must not trust
   that) is copied as a blank.
2. **The wrap test becomes "the next unit does not fit"**: `cur_new_col + unit_width >
   new_cols`, replacing `cur_new_col >= new_cols` (`:261`). A row that ends exactly at
   `new_cols` still gains no blank wrapped row.
3. **A pair never splits.** When a pair arrives with one column left (`cur_new_col ==
   new_cols - 1`, `new_cols >= 2`), that column is left blank, the output row's `wide_pad` is
   set, and the pair starts the next output row, which is marked `wrapped`.
4. **Source pads are dropped.** A source row with `wide_pad` set and a blank last cell has its
   last cell excluded. That holds whichever rule set the row's cell count: the bottom mode's
   `len` or "whole width when the next row is a continuation" (`:236-244`), or the top mode's
   scanned extent (a pad is codepoint 0, so the extent already excludes it).
5. **Marks travel with their unit**: copied to the cell where the unit lands. A failed copy
   fails the resize (6.2).
6. **`new_cols == 1`:** a pair is written as its lead alone (6.1). A lead met later with no
   continuation behind it becomes a pair again when the output has room, because a unit's width
   is `uc_width` of its lead.
7. **The cursor:**
   - a cursor on a continuation maps to the continuation's new column (the lead's new column
     plus one);
   - a cursor on a dropped pad falls under the existing "past the content" rule (`:282-288`)
     at distance 0, so it lands just after the row's last unit;
   - the `cursor_after_full_row` pending-wrap rule is unchanged: a pad makes a row end at
     `new_cols - 1` with blank content after it, never at `new_cols`.
8. **`len`** of an output row is one past its last copied cell. A pad is not counted.

The alternate screen is reflowed bottom-anchored with the same walk. The selection is cleared by
the existing `epoch` bump.

**6.6.6 Mouse reporting (`src/core/mouse_report.c`).** No change. xterm reports the raw cell
under the pointer, the right half of a wide character included (as recalled), and so does
Nutshell.

### 6.7 Edge cases

| Case | Nutshell after this change | xterm / Windows Terminal (as recalled) |
|---|---|---|
| Wide character at the last column | last cell blanked and flagged as a pad; wrap; pair at column 0 of the next row | same; WT flags the row as padded and copy skips the pad |
| Wide character while a wrap is pending | wrap, then the pair at 0-1 | same |
| Narrow character over a lead | the continuation is blanked | same |
| Narrow character over a continuation | the lead is blanked | same |
| Wide character starting on a continuation | the old lead is blanked; the new pair covers the continuation and the next cell; any pair cut there is repaired | same |
| ICH or DCH with the cursor on a continuation | both halves of the cut pair blanked | the cut halves are erased |
| ICH pushes a lead into the last column | the lead is blanked (its continuation fell off) | same |
| EL 0 or ECH starting on a continuation | the lead is blanked as well | the whole character is cleared |
| BS after a wide character | the cursor moves one column, onto the continuation | same |
| Mark after a wide character | attached to the lead | same |
| Mark while a wrap is pending | attached to column `cols - 1`, no wrap | same |
| Mark after a blank | the blank becomes a space carrying the mark | xterm combines with the blank |
| Mark at column 0 of a fresh line | its own cell, as today | xterm drops it |
| ZWJ sequence 👨‍👩‍👧 | three pairs (6 cells), the ZWJs as marks | xterm the same; WT 1.22's grapheme mode makes it one 2-cell cluster |
| ❤️ (U+2764 U+FE0F) | 1 cell, the VS16 as a mark | xterm 1; WT grapheme mode 2 |
| Flag 🇦🇺 | two width-1 regional indicators, drawn as one glyph over 2 cells | same in total width |
| One-column terminal | a wide character takes the single cell, clipped | xterm the same |
| Narrow to one column, then widen | pairs restored, pads dropped, text identical | WT the same |

### 6.8 Debug log

No new events. The issue snapshot's text comes through the extraction helpers, so it reads
correctly.

### 6.9 Why ZWJ and VS16 clusters wait

Drawing them is nearly free: the mark store already carries the ZWJ, and could carry the emoji
after it, so the run builder could draw the whole sequence as one glyph. The cost is the width.
Shells and editors on the remote host count each emoji at 2 with `wcwidth()`. If Nutshell made
👨‍👩‍👧 one 2-cell cluster, every row holding one would drift by 4 columns, which is the bug this
change fixes. Windows Terminal's grapheme mode gets away with it because programs can ask for it
(mode 2027) and check what they got. A later phase can implement mode 2027 with the store
already in place. Until then each codepoint keeps its own width. **(main session's call,
reasoning mine)**

### 6.10 Where this meets the branches in flight

- **`feat/conpty-anchor`** (`TERM_ANCHOR_TOP`, `term_push_screen_to_scrollback`) merges first.
  The 6.6.5 rules sit in the walk both branches share. The top branch's extent scan needs no
  change (continuation non-zero, pad zero). `term_push_screen_to_scrollback` scrolls whole rows,
  so marks and pads go with them. The anchor branch's tests (`tests/test_term_anchor.c`) gain the
  pair and mark cases of section 7 in top mode.
- **`feat/terminal-ssh-batch`:**
  - **Parser state machine.** C0 inside CSI, ESC restarts, CAN and SUB, and the DCS/APC/PM/SOS
    string state all change `term_process`, not the print path. The overlap is only `BS`
    (one column, 6.4) and the new `execute_c0` helper calling it.
  - **ED 3** (`term_clear_scrollback`) frees rows through `term_row_free`, which frees marks.
  - **Blink rendering:** the run builder's style input carries the blink-off phase. A hidden
    unit draws as blanks across its full width, with its marks left out.

  Whichever branch merges second rebases onto the other. Neither changes `term_put_char` or
  the erase loops in a way the other depends on.

## 7. Tests

Tests are written before the code they test (CLAUDE.md), native first.

- **`tests/test_unicode_width.c`** (new):
  - U+0041 1; U+00AD 1; U+0300 0; U+0600 1; U+1100 2; U+1160 0; U+200B 0; U+200D 0;
  - U+2764 1; U+3000 2; U+302A 0; U+3099 0; U+4E00 2; U+AC00 2; U+D7B0 0;
  - U+E000 1; U+FE0F 0; U+FF01 2; U+FF61 1; U+FFFD 1;
  - U+1F1E6 1; U+1F600 2; U+20000 2; U+2FFFD 2; U+3FFFD 2; U+E0100 0; U+10FFFF 1; and an
    ambiguous U+00A1 1;
  - both tables sorted, non-overlapping and disjoint from each other;
  - the header's version string is "16.0.0".
- **Parser** (`tests/test_term.c` and a new `tests/test_term_wide.c`):
  - **Printing:** advance by 2; the wide character at the last column (pad, wrap, `wrapped`,
    `wide_pad`); a pending wrap followed by a wide character; the last row below the scroll
    region; insert mode with a wide character.
  - **Overwrites:** a lead, a continuation, and a wide character over a continuation.
  - **Erases and shifts:** ICH, DCH, ECH, EL 0/1/2 and ED 0/1 with the cursor on a lead and
    on a continuation; ICH pushing a pair off the end.
  - **Other:** BS; a one-column terminal; a wide character split across two `term_process`
    calls (byte by byte).
  - The existing UTF-8 tests (`test_term.c:413-645`) keep their single cells for U+FFFD and
    U+10FFFF, both width 1.
  - `test_term_fuzz_utf8_4byte` (`tests/test_term_fuzz.c:180-189`) also asserts the cursor at
    column 2.
- **Marks:**
  - where a mark attaches: after a narrow character, after a pair, while a wrap is pending,
    after a blank, at column 0 of a wrapped row, and at column 0 of a fresh row (its own cell);
  - overwrite, ECH and EL clear marks; ICH and DCH move them;
  - the 16-mark cap;
  - a failed attach drops one mark and leaves the cell;
  - scroll and the alternate screen keep marks; RIS frees them;
  - a test-only `term_check_pairs()` asserts the pair invariant and that no continuation
    holds marks. It runs at the end of every case here.
- **Reflow** (`tests/test_reflow_fixes.c`, plus top-mode cases in `tests/test_term_anchor.c`):
  - narrowing never splits a pair (a pad is made); widening drops the pad;
  - a narrow-then-widen round trip gives the same text;
  - marks follow their cell;
  - the cursor on a continuation, and on a pad;
  - `new_cols` 1 and back;
  - drop-oldest with pads (the count and write passes agree);
  - a failed mark copy leaves the terminal unchanged.
- **Selection and copy** (`tests/test_selection*.c`):
  - a click on a continuation selects the pair;
  - a drag ending on a lead includes its continuation;
  - a double-click on an ideograph;
  - a block edge through a pair (highlight and copy);
  - a stream copy over a padded wrap has no space;
  - marks are copied after their base;
  - a mark on a blank is copied as a space plus the mark.
- **Extraction:**
  - `term_extract_last_n` and `term_extract_abs_range_dup`, including an echo match across a
    padded wrap;
  - `term_extract_cursor_prefix` with the cursor after a pair and on a continuation;
  - `term_at_prompt` on `中文$ `;
  - `tests/test_run_command.c`: a command whose output holds wide characters and marks.
- **Run builder** (`tests/test_term_runs.c`, new), against the pure function:
  - one WCHAR per pair, `dx` 2 cells; a surrogate-pair emoji (`dx` 2 cells then 0);
  - marks at `dx` 0;
  - starting on a continuation backs up;
  - a style break never splits a pair; a buffer-full stop never splits a unit;
  - both halves dirty or clean together;
  - the cursor on either half;
  - a blink-off unit drawn as blanks (once the batch branch has merged).
- **Display buffer** (`tests/test_display_buffer.c`): the `marks` byte. A cell that lost its
  marks is not clean.
- **Fuzz** (`tests/fuzz/fuzz_term.c`): `check_invariant` also runs `term_check_pairs()`. The
  target already resizes down to one column and fails allocations (`0xFE`), which reaches the
  mark store. Corpus seeds: CJK text, an emoji ZWJ sequence, stacked marks, and a wide
  character at the last column.
- **Wine (`make wintest`):** `src/core/unicode_width.c` joins `WIN_TEST_SRCS` (buffer.c and
  parser.c need it). `tests/test_local_pty.c` gets a probe that prints `中a` and `❤️a` through
  ConPTY and records which column `a` lands in. It records and does not assert: Wine's conhost
  is not Windows'. A pixel test of `renderer_draw` on a memory DC is added only if `renderer.c`
  links into the wintest harness without `window.c`. Otherwise the run builder's native tests
  are the proof and the Windows log carries the look.

## 8. Windows test log

`docs/test-log/vX.Y.Z-wide-characters.md` lists only what no suite reaches:

1. **CJK in the configured font** (Cascadia Mono or Consolas, neither of which has CJK glyphs),
   at 100% and at 200% (zoom or DPI). `printf '中文テスト한국어|\n'` over SSH. Expect each
   character drawn whole across two cells and the `|` aligned under column 16. Note any boxes,
   since that decides whether a CJK fallback font is needed (the only fallback today is "Segoe
   UI Symbol", `renderer.c:42-49`).
2. **Emoji:** `printf '😀🎉|\n'` and a ZWJ family. Expect two-cell monochrome glyphs, the `|`
   at column 5, and the family as three emoji. Note any clipping.
3. **Combining marks:** `printf 'e\xcc\x81 a\xcc\x8a \xe1\x84\x80\xe1\x85\xa1|\n'`. Expect é,
   å and the composed Hangul 가 drawn as single characters, and the `|` at column 6.
4. **A real program:** over SSH to Linux, readline editing of a line with CJK (move left and
   right across it, delete a wide character), vim on a CJK file, and `ls` of CJK file names.
   Expect the cursor always on the character the program means.
5. **Local shell (ConPTY):** in PowerShell, `Write-Host "中文a"`, then `"❤️a"` and a ZWJ
   family. Note the column `a` lands in. That records whether Windows' ConPTY counts VS16 and
   ZWJ clusters as 6.3 does.
6. **IME (records only, section 3):** commit 中文 with the Microsoft Pinyin IME at a bash
   prompt and note what arrives. Expected today: not UTF-8. The result sizes the input item.
7. **Selection look:** drag across a mixed CJK and ASCII line and a block selection through a
   pair. Expect whole glyphs highlighted.

## 9. Left to the builder

- The mark store's layout and its function names; where the pair helper and the store live
  (`src/term/`, used by both `parser.c` and `buffer.c`).
- The run builder's exact API and file name, and how `renderer.c` hands it the resolved styles.
- The generated header's format, and the table search: binary search, or a two-level lookup if
  profiling asks for one.
- The names of the two text helpers in 6.5.
- Whether `selection_is_combining` should come from `uc_width` instead of its five ranges (only
  the column-0 case still reaches it).
- The README file tree (`README.md` around line 699): add `unicode_width.{c,h}`, the generated
  header, the run builder and `build-support/unicode/`.
- A new Open item in the notes for typed non-ASCII input and the IME (section 3), and the
  "Wide characters" item rewritten to the ZWJ and VS16 clusters phase once this merges.
