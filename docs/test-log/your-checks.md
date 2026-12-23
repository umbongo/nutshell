# Your checks

A Claude session ran these six on v1.3.41 on 2026-12-23, with scratch configs,
window messages and test builds: no real microphone, mouse, SSH server or
Narrator voice. Nothing here has to be done by hand. Two things only you can
judge are marked **Your call**.

1. **Session Manager on your screens**. Opened at 100%, 150% and 200%, and
   dragged between the 150% and the 100% monitor, on a dark and a light theme.
   **Answer**: pass for the buttons: none overlap or touch the bottom edge.
   Two faults: "Type:" has its tail cut off at every scaling, and after a drag
   the text changes to another, smaller font and the list row keeps its old
   height.

2. **Passphrase prompt**. Opened with its real options at 100%, 150% and 200%,
   on a dark and a light theme.
   **Answer**: pass: readable, nothing cut off.

3. **Mic key**. Its colour on screen, read about 7,000 times a second.
   **Answer**: fail: the pulse is smooth (about 33 small steps a second), but
   the key is blank for about 1 ms at each step, 5% of the time, which can show
   as flicker. In a conversation the brightness also jumps with the voice, by
   up to two thirds of its range (made-up speech levels). **Your call**: how
   that looks with your own voice.

4. **Hovering**. Every tab bar key, header key, level key, Send, and the copy
   key on a code block, on a dark and a light theme.
   **Answer**: pass: each changes at once by a small, even step and goes back.
   On the dark theme most keys get lighter, but the allowed levels and
   Auto-approve get darker. Not tried: Mic. **Your call**: whether the shading
   looks right.

5. **Narrator**. What Windows gives a screen reader for the page list and every
   page, read through UI Automation.
   **Answer**: part pass: 60 of 61 controls have the right name, and the arrow
   keys select one page at a time. Microphone gain has no name or value, and
   the refresh buttons are named by their symbol. Not tried: hearing it.

6. **Message box**. Grown to seven lines five times on two themes, reading what
   is on screen between repaints.
   **Answer**: fail: each time the box grows it is half drawn for about 13 ms
   (up to 24 ms): it covers the bottom of the level keys and has no lower
   border. That is about two refreshes on a 164 Hz screen.

## Checks that come from v1.3.35 to v1.3.40

| Yours | Test log |
| --- | --- |
| 1 | `v1.3.35-tactile-ui.md` 1 and 2 |
| 2 | `v1.3.35-tactile-ui.md` 1 |
| 3 | `v1.3.35-tactile-ui.md` 7 |
| 4 | `v1.3.35-tactile-ui.md` 8, `v1.3.37-key-shading.md` 1 |
| 5 | `v1.3.35-tactile-ui.md` 9 |
| 6 | `v1.3.40-growing-message-box.md` 1 |

Older builds still have open checks in their own files. No session has gone
through those yet to see which it can run.
