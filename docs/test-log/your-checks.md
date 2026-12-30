# Your checks

**Two checks are waiting for you.** A new line starts at number 25; the README
says how to add one.

23. **The assistant and the internet** (1 minute, an AI key):
    `v1.3.56-web-tools-removed.md` 2.
24. **Putting the PC to sleep** (5 minutes, an SSH tab):
    `v1.3.58-wake-from-sleep.md` 1 and 2.

## Closed on 2026-12-28

The maintainer closed the whole list, 1 to 22: "close out all these tests, ive
tested most of them, i dont want to test the rest." Which ones were tested was
not recorded, so each check says `not run` and not `pass`, with what a session
had seen before. The exception is the sound of the faster reading speeds
(part of 22), of which they said "Sounds good".

So a fault in one of these places is still possible, and no log here rules it
out: real speech and AI providers, real speakers and headsets, input methods,
Narrator, a Windows SSH server, and Windows's prompt for an administrator shell.

The numbers are never reused. Other documents name them, so this is where each
one went:

| Number | What | Test log and check |
| --- | --- | --- |
| 1 | Right-click paste | `done/v1.3.30-rclick-paste-hold.md` 1 to 4, 6, 7 |
| 2 | Hover tips, touchpad scrolling | `done/v1.3.28-ai-command-marker.md` 2, `done/v1.3.35-tactile-ui.md` 8, `done/older-backlog.md` 14, `done/v1.3.48-title-bar-and-wheel.md` 3 |
| 3 | Tab dots | `done/v1.3.14-terminal-ssh-fixes.md` 2 |
| 4 | Closing a notice | `done/v1.2.90-91-ai-switch-and-notices.md` 22, 23 |
| 5 | Locking Windows | `done/v1.2.92-94-voice-input.md` 19, `done/v1.2.99-voice-conversation.md` 17, `done/v1.3.8-voice-read-aloud.md` 14, 15 |
| 6 | Colours | `done/v1.3.12-light-palette.md` 2, `done/older-backlog.md` 13 |
| 7 | AI with real keys | `done/v1.3.43-sweep-faults.md` 1, `done/v1.3.29-ai-settings-tool.md` 11, `done/v1.3.7-web-tools.md` 1, `done/older-backlog.md` 10, 20, `harness.md` 8, 12, `done/v1.3.49-command-box.md` 2 |
| 8 | Dictation with real keys | `done/v1.2.92-94-voice-input.md` 29, 30, 31, 33, 35, `done/v1.3.15-small-fixes.md` 1, `done/v1.2.95-voice-live-dictation.md` 1, 2, 16, `done/v1.3.1-voice-ai-speech.md` 17, `harness.md` 13 |
| 9 | Read aloud with real keys | `done/v1.3.1-voice-ai-speech.md` 5, 8, `done/v1.3.22-tts-providers-a.md` 1 to 5, `done/v1.3.23-tts-providers-b.md` 1 to 11, `done/v1.3.7-ai-speech-followups.md` 2 |
| 10 | A conversation on speakers | `done/v1.2.99-voice-conversation.md` 1, 2, 4, 5, 7, 9, 13, 24, 26, `done/v1.3.1-voice-ai-speech.md` 1, 2, 21, `done/v1.3.7-voice-mute.md` 4, 10, `done/v1.3.35-tactile-ui.md` 7 |
| 11 | A Bluetooth headset | `done/v1.2.92-94-voice-input.md` 22, `done/v1.2.99-voice-conversation.md` 3, 6, 22, 23, `done/v1.3.1-voice-ai-speech.md` 18 |
| 12 | Plugging devices in and out | `done/v1.2.92-94-voice-input.md` 10, 20, 21, 23, 24, `done/v1.3.15-small-fixes.md` 9, `done/v1.3.1-voice-ai-speech.md` 19, 20 |
| 13 | A Linux server | `done/v1.3.14-terminal-ssh-fixes.md` 3 |
| 14 | A server that asks for a one-time code | `done/v1.3.15-small-fixes.md` 2, `done/older-backlog.md` 12 |
| 15 | A Windows SSH server | `done/v1.3.13-conpty-anchor.md` 5 |
| 16 | Other keyboards and input methods | `done/v1.3.16-ai-assistant-batch.md` 1, 2, `done/v1.3.19-wide-characters.md` 7, `done/v1.2.92-94-voice-input.md` 14 |
| 17 | Narrator | `done/v1.2.90-91-ai-switch-and-notices.md` 15, `done/v1.3.35-tactile-ui.md` 9, `done/older-backlog.md` 14 |
| 18 | Taskbar at the top or left, animations off | `done/v1.2.90-91-ai-switch-and-notices.md` 21, `done/v1.2.92-94-voice-input.md` 35, `done/v1.3.14-terminal-ssh-fixes.md` 8 |
| 19 | A 350% screen; the OpenSSL config file is never read | `done/v1.3.15-small-fixes.md` 4, 6 |
| 20 | Administrator shell | `done/v1.3.52-admin-local-shell.md` 1 to 5 |
| 21 | The simpler Voice page | `done/v1.3.54-simpler-voice.md` 5 to 7 |
| 22 | How fast replies are read | `done/v1.3.55-voice-speed.md` 5, 6 |
