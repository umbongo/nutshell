# Your checks

These need your eyes, ears or hardware. A session ran the rest of the v1.3.35
to v1.3.40 checks on 2026-12-22. The results, and the few small steps it did
not try, are in each version's file.

Use v1.3.40 or newer (`nutshell.exe -v` shows the version). It takes about 15
minutes, in any order, and you can stop at any point. Write `ok` or what you
saw after **Answer**, or just tell a Claude session.

1. **Session Manager on your screens** (needs 100% and 200% scaling, or two
   monitors with different scaling). Open it at each scaling, then drag it from
   one monitor to the other. The buttons should not overlap or touch the bottom
   edge.
   **Answer**:

2. **Passphrase prompt** (needs an SSH key with a passphrase that is not saved
   in the profile). Connect, and look at the prompt's buttons: readable, with
   nothing cut off.
   **Answer**:

3. **Mic key** (needs a microphone, with voice turned on). Speak for a few
   seconds. The red pulse should look smooth, not jumpy.
   **Answer**:

4. **Hovering**. Move the mouse over the tab bar keys, the AI panel's keys and
   the copy key on a code block. Each should light up gently, and the shading
   should look right to you.
   **Answer**:

5. **Narrator** (Ctrl+Win+Enter turns it on and off). Open Settings and go down
   the page list with the arrow keys, then Tab through a page. Note anything it
   reads wrongly or not at all.
   **Answer**:

6. **Message box**. Type in the AI panel and add lines with Shift+Enter up to
   seven. The box should grow without flickering.
   **Answer**:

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
