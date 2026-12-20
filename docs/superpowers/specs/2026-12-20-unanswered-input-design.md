# Unanswered input: spot a dead SSH link within seconds of a keystroke

**Date**: 2026-12-20
**Status**: approved by the maintainer on 2026-12-20 ("build it")

## Problem

On 2026-12-20 an SSH tab stopped responding (issue mark
`nutshell-20261220-201238-p5732.issue1.log`). The snapshot showed the tab
connected, the keystroke written (`last_write_rc=1 write_fails=0`), nothing
queued (`out_queued=0`) and nothing received for 9.9 s. The UI was healthy;
the link had gone silent. The only rail that catches that is the network rail,
`NETWORK_FAILURE_TIMEOUT_MS` (90 s of no socket bytes at all), with SSH
keepalives every 30 s. The maintainer closed the tab after about 70 s, so
Nutshell never said what was wrong.

The existing write-stall warning (`src/core/write_stall.h`) does not help: it
fires only when the outgoing queue backs up, and one keystroke always fits in
the socket's send buffer.

## Why "no echo" alone is not enough

Silence after a keystroke is normal in three cases: a password prompt (no
echo), a command that prints nothing for a while (`sleep 60`), and output
paused with Ctrl+S. Warning on "no echo" would be wrong in all three. What
tells a dead link from a quiet program is the SSH server itself: it answers a
keepalive (`want_reply=1`) whatever the program in the session is doing. Any
received byte, a keepalive reply included, raises
`SshSession.bytes_read_total`.

## Design

A pure state machine, `src/core/input_stall.{h,c}`, tested natively, fed from
the SSH branch of the poll loop in `src/ui/window.c` (next to the network rail).
SSH sessions only: telnet and the local shell are unchanged.

1. **Arm.** A user keystroke or paste written to the session successfully
   (the same writes `wstats` records) arms the check if it is not armed,
   remembering the tick and the current `bytes_read_total`. Writes while armed
   do not move the start tick.
2. **Probe fast.** While armed, the session's SSH keepalive interval is
   `INPUT_STALL_PROBE_S` (2 s, libssh2's minimum) instead of 30 s, so the
   poll loop's existing once-a-second `libssh2_keepalive_send()` sends a probe
   about 2 s after the keystroke and every 2 s after that. Disarming restores
   30 s. No other code sends anything.
3. **Disarm on any byte.** When `bytes_read_total` moves, the check disarms:
   echo, program output or a keepalive reply all prove the link is alive.
   A password prompt costs one probe; a slow typist re-arms at most once per
   probe round trip.
4. **Warn.** Armed for `INPUT_STALL_WARN_MS` (6000 ms) with no byte back: the
   tab shows the warning dot and a tooltip line, "No response from the server
   for N s", through the tab manager like the write stall
   (`tabmgr_set_*` in `src/core/tab_manager.c`, the tooltip line in
   `src/core/tooltip.c`, `tabs_set_*` in `src/ui/tabs.c`). It clears the moment
   a byte arrives.
5. **Time out.** Armed for `INPUT_STALL_TIMEOUT_MS` (20000 ms) with no byte
   back: the session closes exactly as the network rail closes it
   (`[Connection timed out]`, `session_close_io()`, `TAB_DISCONNECTED`, the AI
   panel detached). The 90 s network rail stays for idle sessions.

Events are logged at WARN so they reach the log with debugging off:
`ssh.input_stall.begin silent_ms=N` (the warning shows),
`ssh.input_stall.end silent_ms=N` (a byte arrived after the warning),
`ssh.timeout.input silent_ms=N` (the session was closed). Arming, probing and
a disarm before the warning log at DEBUG (`ssh.input_stall.arm`,
`ssh.input_stall.clear`). `issue.term` gains `unanswered_ms` (0 when not
armed).

## Cost

A few tick comparisons per SSH session per poll tick; no thread, timer,
allocation or file. Network: one keepalive packet (about 100 bytes) every 2 s,
only while a keystroke is unanswered. Disk: the WARN lines above, a few hundred
bytes per stall, inside the log folder's existing size cap.

## Not in scope

- A Ctrl+S ("output paused") hint: the probe cannot see it, because the server
  still answers keepalives while output is paused.
- The recorder capturing Errors only while debug logging is off
  (`compute_levels()` in `src/core/dlog.c`).

## Tests

Native (`tests/test_input_stall.c`): arming and the first-write tick; a byte
before the warning disarms with no BEGIN; BEGIN exactly at the warn threshold,
not before; END when a byte arrives after BEGIN; TIMEOUT at the timeout
threshold; a write while armed does not move the start; re-arming after a
disarm; tick wrap-around (start near `0xFFFFFFFF`); the keepalive interval the
machine asks for in each state; NULL safety. Tab manager and tooltip: the new
flag on and off, the tooltip line's wording and seconds, and that the dot shows
for either warning.

Windows only (the test log): a real server whose traffic is dropped mid-session
shows the dot at about 6 s and `[Connection timed out]` at about 20 s; a
password prompt typed slowly, `sleep 30` and Ctrl+S show no warning.
