# Your checks

A Claude session ran these six on v1.3.41 on 2026-12-23, and ran the ones that
failed again on v1.3.42 the same day, with scratch configs, window messages and
test builds: no real microphone, mouse, SSH server or Narrator voice. All six
pass on v1.3.42, and nothing here has to be done by hand. Two things only you
can judge are marked **Your call**.

1. **Session Manager on your screens**. Opened at 100%, 150% and 200%, and
   dragged between the 150% and the 100% monitor, on a dark and a light theme.
   **Answer**: pass on v1.3.42: no button overlaps or touches the bottom edge,
   "Type:" shows whole, and the text and the list row keep their right size
   after every drag. (v1.3.41 cut the tail of "Type:" and changed to a smaller
   font after a drag. 200% was seen in a test build.)

2. **Passphrase prompt**. Opened with its real options at 100%, 150% and 200%,
   on a dark and a light theme.
   **Answer**: pass on v1.3.41: readable, nothing cut off.

3. **Mic key**. Its colour on screen, read about 7,000 times a second.
   **Answer**: pass on v1.3.42: about 33 small steps a second and never blank.
   (On v1.3.41 it was blank for about 1 ms at each step.) In a conversation the
   brightness jumps with the voice, by up to two thirds of its range (made-up
   speech levels). **Your call**: how that looks with your own voice.

4. **Hovering**. Every tab bar key, header key, level key, Send, Mic, and the
   copy key on a code block, on a dark and a light theme.
   **Answer**: pass: each changes at once by a small, even step and goes back.
   On the dark theme most keys get lighter, but the allowed levels and
   Auto-approve get darker. **Your call**: whether the shading looks right.

5. **Narrator**. What Windows gives a screen reader for the page list and every
   page, read through UI Automation.
   **Answer**: pass on v1.3.42: all 61 controls have a name, and the arrow keys
   select one page at a time. Microphone gain is read as a slider with its
   place from 0 to 100, not in dB. The refresh buttons are named by their
   symbol. Not tried: hearing it.

6. **Message box**. Grown to seven lines five times on two themes, and back
   down, reading what is on screen between repaints.
   **Answer**: pass on v1.3.42: half drawn for 1 to 2 ms as it grows (5 ms at
   most) and up to 6 ms as it shrinks, about one refresh on a 164 Hz screen.
   (On v1.3.41 it was 13 ms, up to 24 ms.)

## Checks that come from v1.3.35 to v1.3.40

| Yours | Test log |
| --- | --- |
| 1 | `v1.3.35-tactile-ui.md` 1 and 2 |
| 2 | `v1.3.35-tactile-ui.md` 1 |
| 3 | `v1.3.35-tactile-ui.md` 7 |
| 4 | `v1.3.35-tactile-ui.md` 8, `done/v1.3.37-key-shading.md` 1 |
| 5 | `v1.3.35-tactile-ui.md` 9 |
| 6 | `done/v1.3.40-growing-message-box.md` 1 |

Older builds still have open checks in their own files. No session has gone
through those yet to see which it can run.
