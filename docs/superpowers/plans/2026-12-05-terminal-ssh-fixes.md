# Terminal and SSH Fixes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** SSH writes never block the UI thread, the parser follows xterm's rules for controls inside sequences and swallows string sequences, `ESC[3J` clears the scrollback behind a Settings switch, the terminal answers OSC 10/11, the program title shows in the caption, blinking text blinks, and a scrolled-back view with no output stops repainting.

**Architecture:** Every rule lives in a pure module the native suite reaches (`src/core`, `src/term`): the outgoing byte queue and its drain step, the stall tracker, the caption text, the blink phase, the poll-storm counter, and the parser and buffer changes. `window.c`, `renderer.c`, `tabs.c`, `settings.c` and the SSH transport only call them. Each libssh2 call stays in `src/term/ssh_channel.c`, behind a function-pointer seam, the way `pty_size_apply` already works.

**Tech Stack:** C11, Win32 (MinGW cross-compile), libssh2, the repo's `test_framework.h` native tests, `make selftest-wine`.

**Spec:** `docs/superpowers/specs/2026-12-05-terminal-ssh-fixes-design.md` (approved by the maintainer on 2026-12-05; binding; read it, this plan argues from it and does not repeat it). Code locations: `.superpowers/sdd/surveys/fixes-survey.md` (line numbers are `main` at 2de38cd). Where the survey and the spec differ, the spec wins: the reply buffer is 256 bytes, not 64, and the caption is "Nutshell - <title>", not "<title> - Nutshell".

**Decomposition:** six tasks, run in order, one implementer at a time. The SSH queue is a task of its own (Task 1). The stall warning it feeds is Task 2. The two OSC items (replies, caption) share Task 5. The two paint-path items (blink, repaint storm) share Task 6.

## Global Constraints

- **No version bump and no committed exe in any task.** `make -j3 release` is a compile check only. Run `git restore build/win/nutshell.exe` straight after it. The bump and the build happen once, after the final review.
- Both builds use `-Werror`. MinGW adds `-Wpedantic -Wshadow -Wformat=2 -Wconversion`. Cast explicitly between `size_t`, `long` and `int`. No local may have a parameter's name (`msg` in a WndProc). Print a `size_t` as `%llu` with an `(unsigned long long)` cast, never `%zu`.
- `src/ui/*.c` is not in the native build. Logic that needs a test goes in `src/core`, `src/term` or `src/config`. New `src/core/*.c` files join the build through the Makefile's wildcard.
- **`parser.c` and `buffer.c` call no new `src/core` file.** The `wintest` binary links both through an explicit `WIN_TEST_SRCS` list (Makefile, CRLF). Their new helpers stay `static` in the same file.
- Every new native test is declared and called in `tests/runner.c`. There is no new `wintest` case (spec section 8).
- Keep each file's line endings. CRLF files this plan touches: `src/term/parser.c`, `src/term/buffer.c`, `src/config/loader.c`, `src/core/tooltip.c`, `src/core/tooltip.h`, `src/core/tab_manager.c`, `src/core/tab_manager.h`, `tests/test_channel_write.c`, `tests/test_tooltip.c`, `tests/test_tabs.c`, `tests/test_term_extract.c`. Check any other file with `file`. Before every commit, `git diff --stat --ignore-cr-at-eol` must equal `git diff --stat`.
- Stage new files by path and read every `??` line of `git status --short`. Never `git add -u` alone. Fuzz seeds go under `tests/fuzz/corpus/term/` and are staged by path.
- Design system: no `RGB(` literal in `src/ui`; colours from `ns_tokens()` (the stall dot uses the `warning` intent); sizes through `ns_scale()`; no new `MessageBox`. The gates in `tests/test_ui_tokens.c` are unchanged.
- Secrets: queue blocks are wiped with `secure_zero()` (`src/core/secure_zero.h`), never `memset`.
- `automaton` has 4 cores and 7 GB. Never run a plain `make -j`: use `make -j3` or none. Run one Wine job at a time (`wintest` and `selftest-wine` share the prefix).
- Values from the spec, used verbatim: blocks of **16 KiB** (16384); a cap of **16 MiB** (16777216); writes of **at most 64 bytes** may go **64 KiB** past the cap; **64** writes per drain; the stall warning at **5 s** (5000 ms); the blink phase is **500 ms** in every **1000 ms**; **30** poll invalidations with no output make a storm; the reply buffer is **256** bytes; the title is **128** bytes; the caption prefix is `"Nutshell - "`. User-visible texts are the spec's, word for word. Task 4 names the one addition.
- **The task check**, run at every task's Step 4:
  - `make test 2>&1 | tail -1`: 0 failed. Record the baseline count on the branch before Task 1.
  - `make test SAN=1 2>&1 | tail -1`: 0 failed, no leak.
  - `make lint-gate`: exit 0.
  - `make -j3 release 2>&1 | grep -E "error|warning"`: no output. Follow it at once with `git restore build/win/nutshell.exe`.
- **Step 2** of every task runs `make test 2>&1 | grep -E "FAIL|error|Tests Run"` and expects a build failure or the new cases failing.
- Every commit ends with these two lines (the implementing model):
  `Models: claude-sonnet-5-5 (implementation)` and
  `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`.

## Review Focus

1. **A push after the queue drained to empty.** The emptied head block is freed. If the tail pointer still names that block, the next keystroke writes into freed memory. Each push to an empty queue must start a fresh block and restart the progress clock. Test in Task 1: `test_outq_push_after_drain_to_empty`, under `make test SAN=1`.
2. **`libssh2_channel_write` returning 0** (no window, some libssh2 builds). Treated as an error, it disconnects a live session. Treated as progress, the drain spins 64 times for nothing. It is "try later": one call, nothing consumed, not dead. Test in Task 1: `test_ssh_drain_zero_is_try_later`.
3. **A large string sequence split across many reads:** kitty graphics and sixel send megabytes. Every byte is swallowed with no buffer. Output after the terminator prints normally, and the parser is back in NORMAL. Test in Task 3: `test_term_large_apc_split_reads`.
4. **A reply left from a dead connection.** A query in the final chunk before EOF leaves its reply in `term->reply`. Without care, the next connection receives it as typed input. Closing a transport drops the pending reply. Test in Task 5: `test_term_drop_reply`.
5. **`clear` and then vim, then quit:** ED 3 compacts the primary ring, and the alternate screen saves and restores that ring at once. The screen comes back intact and history grows again from the compacted start. Test in Task 4: `test_ed3_then_alt_screen_roundtrip`, under `make test SAN=1`.

---

### Task 1: The SSH write queue and its non-blocking drain

**Files:**
- Create: `src/core/out_queue.h`, `src/core/out_queue.c`, `src/core/ssh_drain.h`, `src/core/ssh_drain.c`, `tests/test_out_queue.c`
- Modify: `src/term/ssh_channel.h`, `src/term/ssh_channel.c` (the whole write path), `src/config/ssh_io.c` (`ssh_io_poll`)
- Modify (comments only): `src/core/write_stats.h` ("an SSH write's success means queued", spec 6.1.6), `src/core/paste_write.h` (the lines about blocking mode), `src/ui/window.c` (`session_send_bytes_to`'s comment: the poll is kept but no longer needed for correctness)
- Test: `tests/test_out_queue.c`, `tests/test_channel_write.c` (CRLF; its model of the blocking switch is deleted and replaced), `tests/test_paste_write.c`, `tests/runner.c`

**Why `ssh_drain` is a separate pure file:** `tests/stubs/libssh2.h` only declares functions. `ssh_channel.c` is left out of the native build when there is no libssh2 (on `automaton`). In CI it links the real libssh2, so a test cannot script `libssh2_channel_write` there. The drain rule is therefore written against callbacks, as `pty_size_apply` is, and `ssh_channel.c` only adapts it (spec section 10 leaves this choice to the builder).

**Interfaces:**
- Consumes: `PtySizeState`, `pty_size_pending`, `pty_size_apply`, `PtySizeSendFn` (`src/core/pty_size.h`, unchanged).
- Produces:

```c
/* out_queue.h */
#define OUTQ_BLOCK_SIZE  16384u
#define OUTQ_CAP_DEFAULT (16u * 1024u * 1024u)
#define OUTQ_SMALL_WRITE 64u              /* pushes of at most this many bytes ... */
#define OUTQ_SMALL_ROOM  (64u * 1024u)    /* ... may go this far past the cap */
typedef struct OutBlock OutBlock;         /* private: next, start, end, data[OUTQ_BLOCK_SIZE] */
typedef struct {
    OutBlock *head, *tail;
    size_t len;                 /* queued total */
    size_t cap;
    const char *span;           /* in flight; NULL when none */
    size_t span_len;
    unsigned long progress_tick;
} OutQueue;
void          outq_init(OutQueue *q, size_t cap);     /* cap 0 = OUTQ_CAP_DEFAULT */
long          outq_push(OutQueue *q, const void *data, size_t len, unsigned long now_tick);
              /* len when queued; 0 for len 0; -1 refused (cap) or out of memory: nothing queued */
const char   *outq_head(OutQueue *q, size_t *len);    /* NULL and *len 0 when empty */
void          outq_consume_at(OutQueue *q, size_t n, unsigned long now_tick); /* n outside 1..span_len: ignored */
size_t        outq_len(const OutQueue *q);
unsigned long outq_stalled_ms(const OutQueue *q, unsigned long now_tick);  /* 0 when empty */
void          outq_free(OutQueue *q);                 /* wipes and frees; leaves an empty queue */
void          outq_set_hooks_for_test(void *(*alloc)(size_t),
                                      void (*release)(const unsigned char *data, size_t n));
              /* NULL restores malloc / no hook; release sees a block's data area before free */

/* ssh_drain.h */
#define SSH_DRAIN_MAX_WRITES 64
typedef long (*OutqSendFn)(void *ctx, const char *data, size_t len);
typedef struct { size_t sent; int writes; int dead; long last_rc; } SshDrainResult;
SshDrainResult ssh_drain(OutQueue *q, PtySizeState *pty, PtySizeSendFn pty_send, void *pty_ctx,
                         OutqSendFn send, void *send_ctx, long again_rc, unsigned long now_tick);

/* ssh_channel.h: SSHChannel gains */
OutQueue outq;
int dead;                         /* the drain met a hard error */
int ssh_channel_drain(SSHChannel *ch);   /* 0, or -1 when the channel is dead */
```

Rules:
- `outq_push`: a push of more than `OUTQ_SMALL_WRITE` bytes is refused when `len + queued > cap`. A push of at most `OUTQ_SMALL_WRITE` bytes is refused only when `len + queued > cap + OUTQ_SMALL_ROOM`. Bytes are copied into the tail block, with new blocks appended as needed, and no block ever moves. When a needed block cannot be allocated, the blocks added by this push are freed and the queue is left exactly as it was. A push to an empty queue sets `progress_tick = now_tick`.
- `outq_head` returns the unsent part of the head block and records it as the span. While a span is in flight, it returns that same pointer and length even after pushes append to the head block. `outq_consume_at(n, now_tick)` wipes the first `n` bytes of the span with `secure_zero`, then clears the span and sets `progress_tick`. A block it empties is wiped whole, passed to the release hook, and freed. When that block was also the tail, `tail` becomes NULL (Review Focus 1).
- `outq_stalled_ms` is `(unsigned long)(now_tick - progress_tick)`, which is wrap-safe.
- `ssh_drain`:
  1. When `pty_size_pending(pty)`, it calls `pty_size_apply(pty, pty->pending_cols, pty->pending_rows, pty_send, pty_ctx, (int)again_rc)`. If the request is still pending afterwards: retry whatever is in flight (one `send` of the same span, same pointer and length, if `q->span` is set); new data waits behind a pending size request.
  2. Then, up to `SSH_DRAIN_MAX_WRITES` times while the queue is not empty, it calls `send` on the span:
     - `rc > 0` consumes `rc` bytes (at most `span_len`).
     - `rc == again_rc` or `rc == 0` stops the drain and leaves the span in flight.
     - Any other `rc < 0` sets `dead` and stops, consuming nothing.
- `ssh_channel.c`:
  - `ssh_channel_open` calls `outq_init(&ch->outq, 0)` and sets `dead = 0`. `ssh_channel_free` calls `outq_free` before anything else.
  - `ssh_channel_write`:
    1. Returns -1 for a NULL or dead channel.
    2. Pushes, using a file-static `now_tick()`: `GetTickCount()` on `_WIN32`, `clock_gettime(CLOCK_MONOTONIC)` in milliseconds otherwise.
    3. Returns -1 when the push is refused.
    4. Otherwise calls `ssh_channel_drain` once and returns `(int)len`. A hard error found here sets `dead`, and the next poll reports it.
  - `ssh_channel_drain` builds a `PtySizeState` from the channel's four size fields exactly as `ssh_pty_resize` does, calls `ssh_drain` with a sender wrapping `libssh2_channel_write`, `libssh2_channel_request_pty_size_ex` and `LIBSSH2_ERROR_EAGAIN`, then writes the four fields back.
  - The `SO_SNDTIMEO` code, both `libssh2_session_set_blocking` calls and the comment that justified them are deleted.
- `ssh_io_poll` returns -1 at once for a dead channel. It keeps its order (size check, reads), then calls `ssh_channel_drain`. When the drain reports dead, it returns -1, after any EOF or read error has already returned.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_out_queue.c`:
    - `test_outq_order_across_blocks`: push 40,000 bytes of `i % 251`. Repeated `outq_head` + full `outq_consume_at` gives spans of at most 16,384 bytes that concatenate to the input. `outq_len` is then 0.
    - `test_outq_span_stable_across_pushes`: push `"abc"`; `p = outq_head(&q, &n)` gives `n == 3`. Push `"def"`; `outq_head` returns `p` again with `n == 3`. Consume 3; `outq_head` gives `"def"` with `n == 3`.
    - `test_outq_partial_consume`: push `"hello"`, take the head, consume 2. The head is now `p + 2` with `n == 3`.
    - `test_outq_consume_out_of_range_ignored`: `outq_consume_at(&q, 0, t)` and `outq_consume_at(&q, 6, t)` on a 5-byte span change nothing (`outq_len` 5, same span).
    - `test_outq_cap_refuses_whole`: cap 1000. Push 900 returns 900. Push 101 returns -1 and the length stays 900. Push 100 returns 100.
    - `test_outq_small_write_room`: cap 1000, filled to 1000. 1,024 pushes of 64 bytes are each accepted (66,536 total). The next 64-byte push returns -1, a 1-byte push returns -1, and a 65-byte push into a queue at 999 returns -1.
    - `test_outq_default_cap`: `outq_init(&q, 0)` gives `q.cap == 16777216`.
    - `test_outq_zero_length_push`: `outq_push(&q, NULL, 0, 5)` returns 0, `outq_len` is 0, and `outq_stalled_ms(&q, 9000)` is 0.
    - `test_outq_progress_clock`:
      - Empty: `outq_stalled_ms(&q, 5000)` is 0.
      - Push at tick 1000; at 1500 it is 500.
      - Push at 2000 into the non-empty queue; at 2500 it is 1500.
      - Consume 1 at 3000; at 3100 it is 100.
      - Consume the rest; it is 0.
      - Wrap: push at `0xFFFFFF00UL`; at `0x100UL` it is `0x200`.
    - `test_outq_wipes_consumed_bytes`: push `"secret"`, `p = outq_head`, consume 3. `p[0]`, `p[1]` and `p[2]` are `'\0'` (the block still holds `"ret"`).
    - `test_outq_wipes_freed_blocks`: a release hook records whether every byte it is handed is 0. Push 20,000 bytes and consume through the first block: the hook ran once, all zero. `outq_free` with bytes still queued: the hook ran for the remaining block, all zero. Restore the hooks.
    - `test_outq_push_oom_leaves_queue`: an alloc hook fails the 2nd allocation. Pushing 30,000 bytes into an empty queue returns -1, `outq_len` is 0, and SAN reports no leak. With the hook restored, a push of 5 works.
    - `test_outq_push_after_drain_to_empty` (Review Focus 1): three times over:
      1. Push `"ab"`, take the head, consume 2. `outq_len` is 0.
      2. Push `"cd"` at tick 50. The head is `"cd"` with `n == 2`, and `outq_stalled_ms(&q, 60)` is 10.

      It runs clean under SAN.
  - `tests/test_channel_write.c` (CRLF): delete the old retry and blocking model and its cases. A scripted `OutqSendFn` returns values from an array and records each call's pointer and length. A scripted `PtySizeSendFn` does the same. A shared counter records the order of the calls.
    - `test_ssh_drain_sends_all`: push `"hello"`; the sender accepts all. `sent == 5`, `writes == 1`, the queue is empty.
    - `test_ssh_drain_eagain_repeats_same_span`: the first call returns -37 (`again_rc` -37). The queue still holds 5. Push `"more"`. The second drain's first call has the same pointer and length 5.
    - `test_ssh_drain_partial_write`: 10 bytes; the sender returns 4, then -37. `sent == 4`, `outq_len == 6`. The next drain's call is at the first pointer + 4 with length 6.
    - `test_ssh_drain_pty_first`: pending 100x30; the pty sender returns 0. The pty call comes before the data call, and `pty_size_pending` is 0 afterwards.
    - `test_ssh_drain_pty_pending_holds_data`: the pty sender returns -37, no span in flight. No data call, `sent == 0`, `dead == 0`, the queue is intact.
    - `test_ssh_drain_pty_pending_retries_inflight_span`: the pty sender returns -37, a span in flight from an earlier -37: exactly one data call with the same pointer and length.
    - `test_ssh_drain_pty_hard_error_sends_data`: the pty sender returns -1. The data goes in the same drain.
    - `test_ssh_drain_hard_error_is_dead`: the sender returns -7. `dead == 1`, `last_rc == -7`, `outq_len` is still 5.
    - `test_ssh_drain_zero_is_try_later` (Review Focus 2): the sender returns 0. Exactly one call, `sent == 0`, `dead == 0`, the queue is intact.
    - `test_ssh_drain_bound_64`: 100 bytes; the sender accepts 1 byte per call. 64 calls, `outq_len == 36`.
    - `test_ssh_drain_empty_queue_no_calls`.
    - `test_ssh_channel_source_never_blocks`: read `src/term/ssh_channel.c` from the repo root, as `tests/test_ui_tokens.c` reads sources. It contains none of `libssh2_session_set_blocking`, `setsockopt`, `SO_SNDTIMEO`.
  - `tests/test_paste_write.c`: `test_paste_write_stops_at_queue_cap`. A write function pushes into an `OutQueue` with cap 65,536. A 100,000-byte paste of `'a'` with chunk 4096 gives `stopped == 1`, `accepted == 65536`, `expected == 100000`. Then `outq_push` of `"\x1b[201~"` (6 bytes) returns 6.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, then `grep -n "set_blocking\|SO_SNDTIMEO" src/term/ssh_channel.c`: no output.

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
fix(ssh): queue writes and drain them without blocking the UI thread

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 2: The stall warning

**Files:**
- Create: `src/core/write_stall.h`, `src/core/write_stall.c`, `tests/test_write_stall.c`
- Modify: `src/term/session_io.h` (new member), `src/config/ssh_io.c` (`queued` implementation)
- Modify: `src/core/tab_manager.h`, `src/core/tab_manager.c` (CRLF), `src/core/tooltip.h`, `src/core/tooltip.c` (CRLF)
- Modify: `src/core/dlog_snapshot.h`, `src/core/dlog_snapshot.c` (`issue.term`)
- Modify: `src/ui/tabs.h`, `src/ui/tabs.c` (stall flag, dot, tooltip line; `tip_buf` grows from 256 to 512)
- Modify: `src/ui/window.c` (Session gains a `WriteStall`; the 10 ms poll tick; `session_close_io`; the Mark Issue snapshot fill)
- Test: `tests/test_write_stall.c`, `tests/test_tabs.c` (CRLF), `tests/test_tooltip.c` (CRLF), `tests/test_dlog_snapshot.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 1's `OutQueue`, `outq_len`, `outq_stalled_ms`, and `SSHChannel.outq`.
- Produces:

```c
/* session_io.h: new last member; NULL for local and telnet (constructors memset to 0) */
size_t (*queued)(void *ctx, unsigned long now_tick, unsigned long *stalled_ms);

/* write_stall.h */
#define WRITE_STALL_MS 5000u
typedef struct { int shown; unsigned long episode_ms; } WriteStall;
typedef enum { WRITE_STALL_NONE, WRITE_STALL_BEGIN, WRITE_STALL_END } WriteStallEvent;
void            write_stall_init(WriteStall *st);
WriteStallEvent write_stall_step(WriteStall *st, size_t queued, unsigned long stalled_ms);
size_t          write_stall_kb(size_t queued);     /* KB rounded up: 0 -> 0, 1..1024 -> 1 */

/* tab_manager.h: TabEntry gains size_t stalled_bytes (0 = not stalled) */
void   tabmgr_set_stalled(TabManager *m, int index, size_t queued);
size_t tabmgr_get_stalled(const TabManager *m, int index);

/* tooltip.h */
void tooltip_append_stall(char *buf, size_t n, size_t queued);

/* tabs.h */
void tabs_set_stalled(HWND hwnd, int index, size_t queued);

/* dlog_snapshot.h, DlogSnapTerm gains */
unsigned long long out_queued;
unsigned long      out_stalled_ms;
```

Rules:
- `write_stall_step`:
  - When not shown, and `queued > 0` and `stalled_ms >= 5000`: set `shown`, record `episode_ms = stalled_ms`, return BEGIN.
  - While shown, with `queued > 0` and `stalled_ms >= 5000`: update `episode_ms` and return NONE.
  - While shown, when `queued == 0` or `stalled_ms < 5000`: clear `shown`, return END. `episode_ms` keeps the last stalled time seen.
  - NONE otherwise.
- `tooltip_append_stall` appends this line, NUL-terminated and cut to `n`: `"\nWaiting for the server to accept input: %llu KB not sent yet. Close the tab to give up."` (with `write_stall_kb(queued)`).
- `tabmgr_set_status` to anything but `TAB_CONNECTED` sets `stalled_bytes` to 0. `tabmgr_set_stalled` ignores a bad index.
- `tabs_set_stalled` stores the bytes and repaints the strip only when stalled turns on or off. While `stalled_bytes > 0` and the status is `TAB_CONNECTED`, the status dot uses `ns_tokens()->warning.base`. The tooltip handler calls `tooltip_append_stall` when `stalled_bytes > 0`. `on_status_click` still reads the unchanged `TabStatus`.
- The poll tick, for every connected session with `io.queued`:
  1. It gets `queued` and `stalled`, then runs `write_stall_step`.
  2. On BEGIN, it logs `DLOG(DLOG_SSH, DLOG_INFO, s->log_id, "ssh.write_stalled", "queued=%llu", ...)`.
  3. On END, it logs `ssh.write_resumed` with `queued=%llu stalled_ms=%lu`, using `episode_ms`.
  4. While shown, it calls `tabs_set_stalled(tab, queued)`; on END, `tabs_set_stalled(tab, 0)`.

  `session_close_io` re-inits the tracker.
- `issue.term`: `window.c` fills the two new fields from `io.queued` (0 when NULL). The format puts `out_queued=%llu out_stalled_ms=%lu` **before** `dirty=`, so a long dirty list is what the 640-byte line cuts, never these fields.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_write_stall.c`:
    - `test_write_stall_begins_at_5s`: the steps `(100, 4999)`, `(100, 5000)`, `(100, 9000)`, `(80, 10)`, `(0, 0)` give NONE, BEGIN, NONE, END, NONE. After the END, `episode_ms == 9000`.
    - `test_write_stall_empty_queue_ends`: BEGIN at `(10, 6000)`, then `(0, 0)` gives END.
    - `test_write_stall_empty_never_begins`: `(0, 60000)` gives NONE.
    - `test_write_stall_kb`: 0→0, 1→1, 1024→1, 1025→2, 8000000→7813.
  - `tests/test_tooltip.c`:
    - `test_tooltip_append_stall`: `"Name\nuser@host"` plus 8,000,000 bytes gives `"Name\nuser@host\nWaiting for the server to accept input: 7813 KB not sent yet. Close the tab to give up."`.
    - With `n` 10, the result is NUL-terminated within 10 bytes.
  - `tests/test_tabs.c`:
    - `test_tabmgr_stalled_cleared_by_status`: CONNECTED, then `tabmgr_set_stalled(&m, 0, 5000)` gives `get == 5000`. Setting DISCONNECTED gives 0.
    - Index 99 is ignored.
  - `tests/test_dlog_snapshot.c`:
    - `test_dlog_snapshot_out_queue_fields`: `out_queued` 8000000, `out_stalled_ms` 6200, and a dirty array with every other row of 100 dirty. The `issue.term` line holds `out_queued=8000000` and `out_stalled_ms=6200`.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check.

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
feat(ssh): warn on the tab when the server stops accepting input

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 3: Parser: controls inside sequences, ESC intermediates, string state

**Files:**
- Modify: `src/term/term.h` (`TermState`), `src/term/parser.c` (CRLF; `term_process`)
- Create: seeds `tests/fuzz/corpus/term/35-csi-c0`, `36-csi-esc-restart`, `37-can-sub`, `38-esc-intermediates`, `39-dcs-xtgettcap`, `40-apc-kitty`, `41-pm-sos-bel`
- Test: `tests/test_term_escapes.c`, `tests/runner.c`

**Interfaces:**
- Consumes: nothing from Tasks 1-2.
- Produces: `TermState` loses `TERM_STATE_SCS` and gains `TERM_STATE_ESC_INTER` (collecting 0x20-0x2F after ESC) and `TERM_STATE_STRING` (DCS, APC, PM, SOS). `static void execute_c0(Terminal *term, unsigned char c)` in `parser.c`. Later tasks add nothing here except Task 5's `process_osc` change.

Rules (spec 6.2, and only these):
- `execute_c0` runs CR, LF, BS and HT exactly as NORMAL does today, ignores every other C0, and clears `after_cup_home`. NORMAL calls it for those four.
- **CSI:**
  - ESC goes to the ESC state and clears `csi_private` and `csi_ignore`.
  - CAN (0x18) and SUB (0x1A) go to NORMAL.
  - Any other C0 is run by `execute_c0`, and the sequence continues.
  - DEL is ignored.
- **ESC:**
  - ESC stays in ESC.
  - CAN and SUB go to NORMAL.
  - Any other C0 is run by `execute_c0`, and the state stays.
  - `P`, `_`, `^` and `X` enter STRING.
  - 0x20-0x2F enters ESC_INTER (this replaces the `( ) * + #` branch).
  - DEL is ignored.
  - Everything else is unchanged.
- **ESC_INTER:**
  - 0x20-0x2F stays.
  - 0x30-0x7E goes to NORMAL, ignored.
  - ESC, CAN, SUB, other C0 and DEL follow the ESC rules.
  - Bytes 0x80 and above go to NORMAL.
- **OSC:**
  - BEL processes and goes to NORMAL.
  - ESC processes and goes to ESC.
  - CAN and SUB go to NORMAL **unprocessed**.
  - Other C0 are dropped, not stored.
  - DEL and the 255-byte buffer are unchanged.
- **STRING:**
  - Every byte is swallowed, BEL included, with no buffer.
  - ESC goes to ESC.
  - CAN and SUB go to NORMAL.
- State survives between `term_process` calls.

- [ ] **Step 1: Write the failing tests** in `tests/test_term_escapes.c`, each on a fresh terminal (24x80 unless stated). Cases marked *(split)* also run through a helper that feeds the same bytes one per `term_process` call and asserts the same result.
  - `test_term_c0_inside_csi_executes` *(split)*:
    - Setup: rows `"AAA"`, `"BBB"`, `"CCC"`, then `"\x1b[H"` and `"\x1b[\nJ"`.
    - Row 0 is still `"AAA"`, rows 1 and 2 are blank, and `cursor.row == 1`.
    - `erase_seq` is unchanged: the LF sat between the CUP home and the ED.
  - `test_term_esc_inside_csi_restarts` *(split)*: `"\x1b[1"` then `"\x1b[1mX"`. Cell (0,0) is `'X'` with `TERM_ATTR_BOLD`, and cell (0,1) is empty (no `"1m"` printed).
  - `test_term_can_sub_cancel`: each case is followed by `"Z"`, and `'Z'` lands at (0,0) unless stated otherwise.
    - `"\x1b[1\x18mX"`: the screen reads `"mX"`, and X is not bold.
    - `"\x1b\x18"`.
    - `"\x1b(\x1a"`.
    - `"\x1b]2;abc\x18"`: the title is unchanged (`""`).
    - `"\x1bPxyz\x18"`.
  - `test_term_esc_esc_restarts`: `"junk"` then `"\x1b\x1b[2J"` leaves row 0 blank.
  - `test_term_c0_inside_esc_executes`: `"\x1b\n[1mX"` puts a bold `'X'` at (1,0).
  - `test_term_esc_intermediates_swallowed` *(split)*: each of `"\x1b(B"`, `"\x1b#8"`, `"\x1b F"` and `"\x1b((B"`, followed by `"Z"`, leaves only `'Z'` at (0,0).
  - `test_term_dcs_xtgettcap_swallowed` *(split)*: `"\x1bP+q544e\x1b\\Z"` leaves only `'Z'` at (0,0).
  - `test_term_apc_pm_sos_swallowed_with_bel`: `"\x1b_Gf=24;\x07AAAA\x1b\\Z"`, `"\x1b^pm\x07x\x1b\\Z"` and `"\x1bXsos\x07x\x1b\\Z"` each leave only `'Z'` at (0,0).
  - `test_term_string_ended_by_csi`: `"\x1bPabc\x1b[1mX"` puts a bold `'X'` at (0,0).
  - `test_term_osc_c0_not_stored`: `"\x1b]2;ab\ncd\x07"` sets the title to `"abcd"`, and `cursor.row` stays 0.
  - `test_term_osc_esc_then_csi`: `"\x1b]2;t\x1b[1mX"` sets the title to `"t"` and puts a bold `'X'` at (0,0).
  - `test_term_large_apc_split_reads` (Review Focus 3):
    - Input: `"\x1b_G"`, then 1,048,576 `'A'`, then `"\x1b\\after"`, fed in 4096-byte reads.
    - Row 0 begins `"after"`, no cell on the screen holds `'A'`, and `state == TERM_STATE_NORMAL`.
  - Seeds: the bytes of cases 1, 2, 3 (CSI form), the four intermediates, XTGETTCAP, the APC case and the PM/SOS case, one file each, as named under Files.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the rules above.

- [ ] **Step 4: Run** the task check, then `make fuzz-run` (it includes `fuzz_term`; no crash).

- [ ] **Step 5: Commit** the changed files and the seeds by path:

```
fix(term): controls inside sequences and swallowed string sequences

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 4: ED 3 and its setting

**Files:**
- Modify: `src/term/term.h` (`ed3_clears`, the `erase_seq` comment), `src/term/buffer.c` (CRLF; `term_init`, new `term_clear_scrollback`), `src/term/parser.c` (CRLF; `case 'J'`)
- Modify: `src/config/config.h`, `src/config/loader.c` (CRLF; defaults beside `paste_confirm = 1` :700, validate :642, load :902, save :1398, `k_setting_keys` after `paste_confirm` :567)
- Modify: `src/core/settings_help.h`, `src/core/settings_help.c` (new `SH_CLEAR_SCROLLBACK` after `SH_PASTE_CONFIRM`)
- Modify: `src/ui/resource.h` (`IDC_CLEAR_SCROLLBACK 3131`), `src/ui/settings.c` (Terminal page after the paste checkbox at :2632; save at :4066), `src/ui/window.c` (`create_session`, `on_settings_clicked_page`)
- Modify: the five `tests/selftest/*.config` (`"clear_erases_scrollback": true,` after `"paste_confirm": true,`), `tests/integration/NutshellIT.psm1` (`clear_erases_scrollback = $true` beside `paste_confirm = $true` at :738)
- Test: `tests/test_term_scrollback.c`, `tests/test_selection.c`, `tests/test_term_extract.c` (CRLF), `tests/test_config.c`, `tests/test_notice.c`, `tests/test_settings_help.c` (`SH_COUNT` 78 to 79), `tests/runner.c`

**Interfaces:**
- Consumes: nothing from Tasks 1-3.
- Produces:

```c
/* term.h, Terminal gains */
bool ed3_clears;                          /* term_init sets true */
void term_clear_scrollback(Terminal *term);   /* buffer.c */

/* config.h, Settings */
int clear_erases_scrollback;              /* "clear_erases_scrollback" (JSON bool): 1 = on (default) */
```

Rules:
- `case 'J'` with n 3 (`ESC[3J` and `ESC[?3J` both reach it) calls `term_clear_scrollback` only when `ed3_clears` is set. Otherwise it does nothing, as today.
- `term_clear_scrollback` (spec 6.3):
  - It does nothing on the alternate screen, and nothing to the ring in the sparse state (`lines_count <= rows`).
  - It frees the `lines_count - rows` history rows and sets their slots to NULL.
  - It moves the screen's rows to slots 0..rows-1 **in place, with no allocation**: rotate the whole slot array left by the screen's first slot (three reversals).
  - Then: `lines_start = 0`, `lines_count = rows`, `lines_recycled += dropped`, `scrollback_offset = 0`, every screen row dirty, `full_redraw_needed = true`.
  - Unchanged: `epoch`, `erase_seq`, the cursor and the screen cells.
  - It logs `DLOG(DLOG_TERM, DLOG_DEBUG, term->log_id, "term.scrollback_clear", "dropped=%d", ...)`.
- The `erase_seq` comment in `term.h` loses "ED 3 is not handled by the parser". It says ED 3 moves nothing that `erase_seq` counts.
- Config:
  - Default 1. Loaded with `json_obj_bool` and normalised to 0 or 1, as `paste_confirm` is. Saved as `"clear_erases_scrollback": true|false` after `paste_confirm`.
  - Key entry: `CK("clear_erases_scrollback", NULL, NULL, SH_CLEAR_SCROLLBACK, NULL)`.
  - The upgrade notice and the re-save at launch need no new code (spec 6.3.1).
  - Spec 6.3.1 asks for the value in the launch log "if they are logged". No setting is logged at launch today (`paste_confirm` appears in no `DLOG`), so nothing is added.
- Help entry: `E(SH_CLEAR_SCROLLBACK, SETTINGS_PAGE_TERMINAL, SH_KIND_SETTING, "Let clear erase the scrollback", NULL, <text>, "on", 0, 0, 0u)`. The text is the spec's hover text with the backticks dropped, followed by `"\nDefault: on."`. `tests/test_settings_help.c` requires every setting's text to end with `"\nDefault: <default_text>."`; that line is the one addition to the spec's words. In full:
  `"Let clear erase the scrollback\n\nWhen a program asks the terminal to erase its saved lines (clear does on most Linux systems), the scrollback above the screen is removed, as in other terminals. Turn this off to keep the history: clear then blanks only the screen, and earlier output stays reachable with the wheel and Page Up.\nDefault: on."`
- Settings: `make_check2(nd, IDC_CLEAR_SCROLLBACK, SH_CLEAR_SCROLLBACK)`, checked from the setting, added with the same `add_ctrl` arguments as the paste checkbox, straight after it. Save reads it as `paste_confirm` is read. `IDC_CLEAR_SCROLLBACK` is 3131 because the parallel AI-assistant branch takes 3129 and 3130. If both branches move `SH_COUNT`, the one that lands second rebases the count.
- `window.c`: a static `apply_terminal_settings(Session *s)` sets `s->term->ed3_clears = g_config->settings.clear_erases_scrollback != 0`. `create_session` calls it after `term_init`. `on_settings_clicked_page` calls it for every session once the dialog returns saved, so open tabs follow at once.
- The builder confirms, and the tests below prove:
  - a selection reaching into the dropped lines is trimmed or cleared by the existing `selection_sync`;
  - the AI capture's range read reports a start in the dropped lines through `TERM_RANGE_START_RECYCLED`.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_term_scrollback.c` (helpers `feed`, `ring_ok` exist). The base terminal has 5 rows, 20 cols and scrollback 100. 30 lines `"L00"`..`"L29"` are fed, and the offset is 3.
    - `test_ed3_clears_history`: `"\x1b[3J"` gives:
      - `lines_count == 5`, `lines_start == 0`, `lines_recycled == before + 25`;
      - every slot from 5 to `lines_capacity - 1` NULL;
      - screen rows reading `L25`..`L29`, the cursor unchanged, and `term_abs_cursor_line` unchanged;
      - `epoch` and `erase_seq` unchanged, `scrollback_offset == 0`, `full_redraw_needed`, `term_dirty_row_flags == 5`, and `ring_ok`.
    - `test_ed3_private_form`: the same with `"\x1b[?3J"`.
    - `test_ed3_ring_wrapped`: scrollback 10 and 50 lines fed, so `lines_start != 0` before. The screen is in slots 0..4 in order (`L45`..`L49`).
    - `test_ed3_ignored_on_alt_screen`: `"\x1b[?1049h\x1b[3J\x1b[?1049l"`. Primary `lines_count` is still 30.
    - `test_ed3_sparse_ring_untouched`: 3 lines, then `term_resize(t, 10, 20)`. `"\x1b[3J"` leaves `lines_count`, `lines_start` and `lines_recycled`.
    - `test_ed3_then_scroll_and_reflow`: after the clear, 20 more lines give `lines_count == 25` and `ring_ok`. `term_resize(t, 5, 12)` keeps `ring_ok`, and the last line's text is on screen.
    - `test_ed3_switch_off_ignores`: `t->ed3_clears = false`. `"\x1b[3J"` and `"\x1b[?3J"` leave unchanged:
      - `lines_count`, `lines_start`, `lines_recycled` and the offset;
      - every row's dirty flag (snapshot through `term_dirty_row_flags`);
      - `full_redraw_needed` false.
    - `test_ed3_term_init_on`: `term_init(...)->ed3_clears == true`.
    - `test_ed3_then_alt_screen_roundtrip` (Review Focus 5): the clear, then `"\x1b[?1049hvim\x1b[?1049l"`.
      - The screen rows equal those before the alternate screen, `lines_count == 5`, and `ring_ok`.
      - 10 more lines give `lines_count == 15`.
      - It runs clean under SAN.
  - `tests/test_selection.c`, with a selection built as that file builds one:
    - `test_ed3_selection_partly_dropped`: a selection from `L20`'s line to `L27`'s stays valid after `selection_sync`, with `start.line == lines_recycled`.
    - `test_ed3_selection_wholly_dropped`: `L10` to `L15` becomes invalid.
  - `tests/test_term_extract.c`:
    - `test_ed3_capture_start_recycled`: `first` is `L10`'s absolute line, taken before the clear. `term_extract_abs_range_dup(t, first, first + 30, NULL, &len, &flags)` sets `TERM_RANGE_START_RECYCLED`, and the text begins `"L25"`.
  - `tests/test_config.c`:
    - `test_config_clear_scrollback_default_on`.
    - `test_config_clear_scrollback_roundtrip`: 0 is saved as `"clear_erases_scrollback": false` and loads 0. 1 is saved as `true` and loads 1.
    - `test_config_clear_scrollback_normalised`: 7, after `settings_validate`, is 1.
    - `test_config_clear_scrollback_missing_reported`: through `config_load_report`, the setting is 1 and `cfg_report_has_missing(&rep, "clear_erases_scrollback")`.
    - `test_selftest_configs_carry_every_key`: each of the five `tests/selftest/*.config` contains `"<key>":` for every key of `config_setting_keys` (all 70 are present on `main` today).
    - The existing key-table-against-saved-file test passes with the new key.
  - `tests/test_notice.c`:
    - `test_notice_upgrade_clear_scrollback_item`: a report missing only that key gives one item, label `"Let clear erase the scrollback"`, value `"on"`.
  - `tests/test_settings_help.c`: `SH_COUNT` is 79. `N(SH_CLEAR_SCROLLBACK)` goes after `N(SH_PASTE_CONFIRM)`, and the flag switch gains `case SH_CLEAR_SCROLLBACK: flag = s->clear_erases_scrollback; break;`.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, with `make selftest-wine` between the release build and the restore: PASS, no upgrade notice in any mode.

- [ ] **Step 5: Commit**:

```
feat(term): ESC[3J clears the scrollback, with a switch in Settings

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 5: Replies to the host (OSC 10/11) and the program title in the caption

**Files:**
- Modify: `src/term/term.h`, `src/term/buffer.c` (CRLF; `term_init`, the reply and colour helpers), `src/term/parser.c` (CRLF; `process_osc`, its two call sites, the title copy)
- Modify: `src/term/session_io.h` (`write_reply`), `src/core/telnet_session.h`, `src/core/telnet_session.c`, `src/ui/telnet_io.c` (`write_reply`)
- Create: `src/core/caption_text.h`, `src/core/caption_text.c`, `tests/test_caption_text.c`, `tests/test_term_osc.c`, seed `tests/fuzz/corpus/term/42-osc-queries`
- Modify: `src/ui/window.c`:
  - `apply_config_colors`, `create_session`;
  - the reply drain after both `io.poll` calls (the poll tick, `session_send_bytes_to`);
  - `session_close_io`, the reconnect path (:2979);
  - `window_caption_refresh` and its callers;
  - the Mark Issue flash (:4333, :5566).
- Test: `tests/test_term_osc.c`, `tests/test_caption_text.c`, `tests/test_telnet_session.c`, `tests/runner.c`

**Interfaces:**
- Consumes: Task 3's OSC state (ESC ends an OSC and is processed; CAN and SUB abandon it).
- Produces:

```c
/* term.h, Terminal gains */
char     reply[256];
size_t   reply_len;
uint32_t default_fg, default_bg;          /* 0xRRGGBB */
bool     default_colors_set;
uint32_t title_seq;                       /* bumped by every OSC 0/2 and by term_clear_title */

/* buffer.c */
size_t term_take_reply(Terminal *term, char *buf, size_t cap);
       /* copies and empties; 0 when empty, or when cap < reply_len (then kept) */
void   term_drop_reply(Terminal *term);
void   term_set_default_colors(Terminal *term, uint32_t fg, uint32_t bg);
void   term_clear_title(Terminal *term);  /* title "" and title_seq++ */

/* session_io.h: new member; NULL means write() is used */
int (*write_reply)(void *ctx, const char *data, size_t len);

/* telnet_session.h */
int tn_session_reply_write(TnSession *s, const char *data, size_t len);
    /* tn_session_user_write without tn_login_on_user_input */

/* caption_text.h */
#define CAPTION_PREFIX "Nutshell - "
size_t caption_format(const char *title_utf8, const char *app_title, char *out, size_t cap);
       /* bytes written, without the NUL; out NUL-terminated when cap > 0 */
```

Rules:
- **Replies:**
  - `process_osc(term, bool st)`: `st` is true when ESC ended the sequence, false for BEL.
  - When `default_colors_set` holds and the text after `"10;"` or `"11;"` is exactly `"?"`, the parser appends `ESC ] 1 0 ;` (or `1 1`) `rgb:RRRR/GGGG/BBBB` plus `ESC \` when `st`, else BEL. Each channel is printed as `%02x%02x` of the same byte, in lower case.
  - A static append in `parser.c` adds a reply whole or not at all. On success it logs `term.reply code=%d bytes=%d` at debug. A reply that does not fit is dropped and logged as `term.reply_dropped bytes=%d` at debug.
- **Draining:** a static `session_send_reply(Session *s)` in `window.c` runs after every `io.poll` call.
  - It takes up to 256 bytes and writes them through `io.write_reply`, or `io.write` when that is NULL.
  - It does not call `session_note_write` and touches no input tick, `wstats` or scroll offset.
  - `telnet_io.c` sets `write_reply` to a function that calls `tn_session_reply_write`, then `flush_out`. SSH and local leave it NULL.
- `apply_config_colors` calls `term_set_default_colors(s->term, g_theme->terminal_fg, g_theme->terminal_bg)` for every session. `create_session` does the same for the new one.
- `session_close_io` calls `term_drop_reply` (Review Focus 4). The reconnect path calls `term_clear_title` beside `term_reset_mouse`.
- **Title copy:** OSC 0/2 copies the text into `title`, cut to at most 127 bytes and never inside a UTF-8 sequence (back off over continuation bytes 0x80-0xBF to the last lead byte, and drop that lead if its sequence does not fit). It then bumps `title_seq`. An empty text clears the title (and bumps). `term_reset` (RIS) keeps the title, as today.
- **`caption_format`:**
  - Empty, NULL, or empty after cleaning: the output is `app_title` (cut as below).
  - Otherwise `CAPTION_PREFIX` plus the cleaned title.
  - Cleaning drops C0 (0x00-0x1F), DEL, C1 (U+0080-U+009F), U+200E, U+200F, U+202A-U+202E and U+2066-U+2069, then trims leading and trailing ASCII spaces.
  - Invalid UTF-8 becomes U+FFFD (`EF BF BD`): one for each byte that cannot start a sequence, and one for a valid lead byte whose continuation bytes run short.
  - The output is cut to `cap - 1` bytes at a whole code point.
  - The code comment says why the prefix and the bidi stripping are the only defence against spoofing (spec 6.5).
- **`window_caption_refresh(HWND hwnd, bool force)`** (static in `window.c`):
  1. It builds the text from `g_active_session`'s terminal title, or `""` when there is no session, through `caption_format(..., APP_TITLE, buf, 512)`.
  2. It records the session, its `title_seq` and the text.
  3. While a static `g_issue_flash` is set it shows nothing. Otherwise it calls `SetWindowTextW` (after `MultiByteToWideChar(CP_UTF8, ...)`) when the text differs from the one shown, or when `force` is set.

  It is called:
  - from `on_tab_select`;
  - after the active session closes;
  - at connect, disconnect and reconnect;
  - from the poll tick, when the active session or its `title_seq` differs from the recorded pair.

  The Mark Issue flash sets `g_issue_flash` before its `SetWindowTextA`. `IDT_ISSUE_TITLE` clears it and calls `window_caption_refresh(hwnd, true)` in place of `SetWindowTextA(hwnd, APP_TITLE)`.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_term_osc.c`. Unless stated, `term_set_default_colors(t, 0xCDD6F4, 0x1E1E2E)`.
    - `test_osc11_query_bel`:
      - `"\x1b]11;?\x07"`: `term_take_reply` gives exactly `"\x1b]11;rgb:1e1e/1e1e/2e2e\x07"` (24 bytes).
      - A second take gives 0.
    - `test_osc10_query_st`: `"\x1b]10;?\x1b\\"` gives `"\x1b]10;rgb:cdcd/d6d6/f4f4\x1b\\"`, and row 0 is empty.
    - `test_osc_query_split_reads`: the same two cases fed one byte per call give the same replies.
    - `test_osc_reply_lower_case`: bg `0xA0B0FF` gives `"rgb:a0a0/b0b0/ffff"`.
    - `test_osc_query_before_colors_set`: with no colours set, no reply.
    - `test_osc_set_or_double_query_ignored`: `"\x1b]11;#ffffff\x07"`, `"\x1b]11;?;?\x07"`, `"\x1b]11;rgb:0/0/0\x07"` and `"\x1b]12;?\x07"` give no reply.
    - `test_osc_two_queries_in_order`: `"\x1b]10;?\x07\x1b]11;?\x07"` gives the fg reply, then the bg reply, in one take.
    - `test_osc_reply_full_drops_whole`:
      - Eleven `"\x1b]11;?\x07"` queries in one read give `reply_len == 240`.
      - The take holds exactly 10 whole replies.
    - `test_term_take_reply_small_cap_keeps`: cap 10 gives 0, and `reply_len` is unchanged.
    - `test_term_drop_reply` (Review Focus 4):
      - Query, `term_drop_reply`, take: 0.
      - A new query is then answered.
    - `test_osc_title_utf8_cut_whole_char`: an OSC 2 of 100 `"é"` (200 bytes) gives `strlen(title) == 126` (63 whole `C3 A9` pairs), and `title_seq` grows by 1.
    - `test_osc_title_empty_clears`: `"\x1b]2;abc\x07\x1b]2;\x07"` gives title `""`, and `title_seq` grows by 2.
    - `test_osc0_sets_title`: `"\x1b]0;x\x07"` gives title `"x"`.
    - `test_title_survives_ris_cleared_by_clear_title`:
      - `"\x1bc"` keeps the title.
      - `term_clear_title` empties it and bumps `title_seq`.
  - `tests/test_caption_text.c`, with app title `"Nutshell - v1.3.12"` and cap 512 unless stated:
    - `test_caption_plain`: `"vim main.c"` gives `"Nutshell - vim main.c"`, returning 21.
    - `test_caption_empty_gives_app_title`: NULL, `""` and `"   "` give the app title.
    - `test_caption_controls_removed`: `"a\x01b\x7f" "c\xc2\x85" "d\x1b"` gives `"Nutshell - abcd"`.
    - `test_caption_bidi_removed`: `"x\xe2\x80\x8ey\xe2\x80\xaez\xe2\x81\xa9"` gives `"Nutshell - xyz"`, and `"\xe2\x80\xae\x01"` gives the app title.
    - `test_caption_invalid_utf8`:
      - `"a\xffb"` gives `"Nutshell - a\xef\xbf\xbd" "b"`.
      - `"\xff\xfe"` gives two U+FFFD.
      - `"\xe2\x82x"` gives U+FFFD then `x`.
    - `test_caption_trims_spaces`: `"  vim  "` gives `"Nutshell - vim"`.
    - `test_caption_cut_whole_code_point`: the title `"\xf0\x9f\x98\x80"`.
      - Cap 16: all 15 bytes.
      - Cap 15: `"Nutshell - "` (11).
      - Cap 0: returns 0 and writes nothing.
  - `tests/test_telnet_session.c`:
    - `test_telnet_reply_write_keeps_login_armed`: arm the automatic login as the existing cases do.
      - `tn_session_reply_write(s, "\x1b]11;rgb:1e1e/1e1e/2e2e\x07", 24)` returns 24, `tn_session_login_armed(s) == 1`, and the bytes are queued.
      - A `tn_session_user_write` then disarms it.
  - Seed `42-osc-queries`: the bytes of `test_osc_two_queries_in_order`, then an `ESC \` form.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed; `telnet_io.c`, `parser.c` and `buffer.c` are linked there).

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
feat(term): answer OSC 10/11 and show the program title in the caption

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

### Task 6: Blink, and the scrolled-back repaint storm

**Files:**
- Create: `src/core/blink.h`, `src/core/blink.c`, `tests/test_blink.c`
- Modify: `src/term/term.h`, `src/term/buffer.c` (CRLF; `term_mark_blink_rows_dirty`, `term_has_dirty_rows_in_view`)
- Modify: `src/core/render_stuck.h`, `src/core/render_stuck.c` (the storm counter)
- Modify: `src/ui/renderer.h`, `src/ui/renderer.c`:
  - `blink_hidden` and `last_paint_offset`;
  - the cell loop at :279 and :321;
  - `draw_underlines`;
  - `force_all_rows` at :196.
- Modify: `src/ui/window.c`:
  - timer 2 (:5545);
  - `WM_SETTINGCHANGE` (:6269);
  - the poll tick (:5517, and the three bare `dispbuf_invalidate` calls at :5412, :5439 and :5459);
  - Session gains a `RenderStorm`.
- Test: `tests/test_blink.c`, `tests/test_dirty.c`, `tests/test_render_stuck.c`, `tests/runner.c`

**Interfaces:**
- Consumes: nothing from earlier tasks.
- Produces:

```c
/* blink.h */
int  blink_text_visible(unsigned long long now_ms, int reduced_motion);
     /* 1 when reduced_motion, or now_ms % 1000 < 500 */
void blink_cell_apply(int hidden, uint32_t *cp, uint8_t *flags);
     /* hidden and TERM_ATTR_BLINK set: *cp = 0, TERM_ATTR_UNDERLINE cleared; else unchanged */

/* term.h / buffer.c */
int  term_mark_blink_rows_dirty(Terminal *term);         /* rows of the view holding a blink cell, now dirty */
bool term_has_dirty_rows_in_view(const Terminal *term);  /* term_has_dirty_rows at offset 0 */

/* render_stuck.h (includes paint_poll.h) */
#define RENDER_POLL_STORM_PAINTS 30
typedef struct { int streak; int fired; } RenderStorm;
void render_storm_init(RenderStorm *st);
int  render_storm_poll(RenderStorm *st, PaintPollAction act, int got_output, int *streak_out);

/* renderer.h, Renderer gains */
bool blink_hidden;
int  last_paint_offset;     /* renderer_init sets -1 */
```

Rules:
- `term_mark_blink_rows_dirty` and `term_has_dirty_rows_in_view` walk the rows the view shows. They map each through `term_view_to_logical`, then to a slot with the existing logical-to-slot mapping, and skip a logical index at or past `term_logical_rows(t)` or a NULL row (the sparse state).
- `render_storm_poll`:
  - INVALIDATE with `got_output == 0` extends the streak.
  - INVALIDATE with output, or NONE, ends the episode (streak 0, re-armed).
  - COOLDOWN_SKIP leaves it.
  - It returns 1 once per episode, on the call where the streak reaches 30, with the streak in `*streak_out`.
  - The NONE reset is what keeps the blink's own invalidations, each followed by a clean tick, from counting.
- **Renderer:**
  - Both cell reads (the first cell and the run cells) call `blink_cell_apply(r->blink_hidden, &cp, &aflags)` before the `dispbuf_cell_clean` check and the run buffer.
  - `draw_underlines` gains a `bool blink_hidden` and treats a `TERM_ATTR_BLINK` cell as not underlined while it is set.
  - When `term->scrollback_offset != r->last_paint_offset`, `force_all_rows` is set without invalidating the shadow. At the end of the paint, `last_paint_offset = term->scrollback_offset`.
- **Timer 2:** after the connect dots, `vis = blink_text_visible(GetTickCount64(), ns_reduced_motion())`. When `g_renderer.blink_hidden == (vis != 0)`, it sets `blink_hidden = !vis`. If the active terminal exists and `term_mark_blink_rows_dirty` returns more than 0, it calls `invalidate_terminal_why(hwnd, "blink")`.
- **`WM_SETTINGCHANGE`:** after `refresh_reduced_motion()`, if `ns_reduced_motion()` and `g_renderer.blink_hidden`, it clears the flag, marks the blink rows and invalidates the same way.
- **Poll tick:**
  - `paint_poll_decide` gets `term_has_dirty_rows_in_view(s->term)` in place of `term_has_dirty_rows`.
  - For the active session, after the decision, `render_storm_poll(&s->poll_storm, act, poll_rc > 0, &n)` returning 1 logs `DLOG(DLOG_RENDER, DLOG_INFO, s->log_id, "render.poll_storm", "rows=%d offset=%d", term_dirty_row_flags(s->term, NULL, 0), s->term->scrollback_offset)`.
  - `create_session` inits it.
- **Follow-up (b):** the network-failure, idle-timeout and EOF branches set `s->term->full_redraw_needed = true` in place of `dispbuf_invalidate(&g_renderer.dispbuf)`. The `poll_rc > 0` invalidate stays, with a comment saying it only reaches dirty rows, which are painted anyway.

- [ ] **Step 1: Write the failing tests.**
  - `tests/test_blink.c`:
    - `test_blink_phase`: visible at 0 and 499; hidden at 500 and 999; visible at 1000; visible at 4294967296ULL; hidden at 4294967796ULL.
    - `test_blink_reduced_motion_steady`: with `reduced_motion` 1, visible at 500 and 999.
    - `test_blink_cell_apply`:
      - Hidden, `'A'` with BLINK|UNDERLINE: `cp == 0`, flags == BLINK.
      - Visible: unchanged.
      - Hidden, `'A'` with UNDERLINE only: unchanged.
  - `tests/test_dirty.c`:
    - `test_mark_blink_rows_dirty`: 5 rows; `"\x1b[5mX\x1b[0m"` on rows 1 and 3. After `term_clear_dirty`:
      - It returns 2, with only rows 1 and 3 dirty.
      - A screen with no blink returns 0 and marks nothing.
    - `test_mark_blink_rows_follows_view`: 5 rows. A blink line is fed, then 10 plain lines, so it lies in the history.
      - At offset 0 it returns 0.
      - At the offset that shows it, it returns 1, and that history row is dirty.
    - `test_dirty_in_view_scrolled_back_storm`, the reproduction of spec 8:
      - Setup: 10 rows, 30 lines, `term_mark_all_dirty`, offset 6. Then each view row's dirty flag is cleared through `term_view_to_logical`.
      - `term_has_dirty_rows` is still true, `term_has_dirty_rows_in_view` is false, and `paint_poll_decide(1, 0, 0, 0, 1000, 16) == PAINT_POLL_NONE`.
    - `test_dirty_in_view_offset0_matches`: at offset 0, with nothing dirty, one row dirty and all dirty, it equals `term_has_dirty_rows`.
    - `test_dirty_in_view_output_while_scrolled`: after the storm setup, feeding `"x\r\n"` gives `term_has_dirty_rows_in_view` true, and `paint_poll_decide(1, 1, 1, 0, 1000, 16) == PAINT_POLL_INVALIDATE`.
    - `test_dirty_in_view_sparse`: 5 rows, 3 lines, `term_resize(t, 10, 20)`. It equals `term_has_dirty_rows` and runs clean under SAN.
  - `tests/test_render_stuck.c`:
    - `test_render_storm_fires_once_at_30`:
      - 29 INVALIDATE calls without output return 0; the 30th returns 1 with streak 30; the 31st returns 0.
      - A NONE call, then 30 more INVALIDATE calls: it fires again.
    - `test_render_storm_output_resets`: 20 INVALIDATE, 1 INVALIDATE with output, then 29 INVALIDATE: all return 0.
    - `test_render_storm_cooldown_skip_keeps_streak`: 15 INVALIDATE, 5 COOLDOWN_SKIP, 15 INVALIDATE: it fires on the 30th INVALIDATE.

- [ ] **Step 2: Run** the Step 2 command (Global Constraints).

- [ ] **Step 3: Implement** the interfaces and rules above.

- [ ] **Step 4: Run** the task check, then `xvfb-run -a make wintest 2>&1 | grep "^Tests Run"` (0 failed; `buffer.c` is linked there).

- [ ] **Step 5: Commit** the new files by path and the changed ones:

```
fix(render): blinking text blinks; no repaint storm when scrolled back

Models: claude-sonnet-5-5 (implementation)
Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>
```

---

## After the last task

1. **Reviews:** claude-opus-5-5 reviews each task as it lands. The branch then gets one final whole-branch review by claude-fable-5-2. Its findings are shown to the maintainer before any fix. One fix wave follows.
2. **Then, once:**
   - **Version.** Bump to one above both `main`'s and this branch's last build at that moment (`src/ui/resource.h` `APP_VERSION` and `APP_VERSION_BINARY`, README's `**Version**:` line; the patch never passes 99). Run `make clean && make release` and commit `build/win/nutshell.exe`.
   - **Test log.** Write `docs/test-log/vX.Y.Z-terminal-ssh-fixes.md` in the format of `docs/test-log/README.md`, with only what automation cannot reach: spec section 9's seven checks.
     1. The SSH stall on a real server.
     2. A paste past the cap.
     3. The caption in vim, tmux and printf, with the Mark Issue flash.
     4. Blink at 100 % and 150 %, and with animation effects off.
     5. Returning from the scrollback with no output.
     6. OSC 11 in vim on Onyx Light and on a dark theme.
     7. The scrollback switch in Settings, and the upgrade notice on an older config.

     The parser rules, ED 3 under both values of the switch and the paint count are proven by the native tests and get no check.
   - **Notes.** Update the Open list (`docs/superpowers/specs/2026-09-06-ui-redesign-notes.md`).
     - Close: both `ssh_channel_write` entries, "Parser gaps found in the review of PR #133", ED 3 from "Terminal escapes", title and blink from "Terminal attributes", the OSC 11 sentence of the light-theme palette item, "Scrolled-back repaint storm", and (b) of "Paint-path follow-ups".
     - Add the local shell's blocking pipe write (`local_pty_write`) as its own Open item.
   - **README.** Edit three lines and one entry:
     - :112 becomes the spec 6.6 wording: "Bold, dim, underline, blink and reverse video text attributes (blinking text is steady when Windows' animation effects are off)".
     - :117 becomes the program title shown in the window caption as "Nutshell - <title>", tab names unchanged.
     - "Let clear erase the scrollback" goes in both settings lists, beside "Confirm before pasting" (:148 and :218), default on.
   - **Checks.** Run `make test`, `make test SAN=1`, `make lint-gate`, `make fuzz-run`, `xvfb-run -a make wintest` and `make selftest-wine`.
   - **Pull request.** Drive it through the gate (`feature-workflow`). Its body says that with the switch on, `clear` now drops the history (spec 6.3).
