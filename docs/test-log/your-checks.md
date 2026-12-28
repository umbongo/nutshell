# Your checks

On 2026-12-23 a Claude session went through every open check in this folder on
v1.3.42 and v1.3.43 and ran what it could, with scratch configs, posted window messages,
a small SSH server on this PC, stand-in AI and speech servers, a sound file as
the microphone and silent speech. This is what is left: it needs your hands,
ears, keys or devices. Do them in any order, and skip any for a key or device
you do not have. Tell a session what you saw and it fills in the logs.

## New (about 12 minutes)

22. **How fast replies are read** (v1.3.55 or later). On Settings > Voice, under
    Voice, move Speed and press Play: try 1.25×, 1.4×, 1.75× and 0.8× with your
    usual voice. Is it clean, at the same pitch, with no clicks or echo? Pick the
    speed you like, press Save and have one long reply read aloud.
21. **The simpler Voice page** (v1.3.54 or later). Open Settings > Voice and
    change nothing: are your providers right, are your keys filled in, and is
    Save grey? If not, close without saving. Then press Check beside each key and
    Play beside Voice. Last, dictate one sentence, send it and have the reply read
    aloud.
20. **Administrator shell** (v1.3.52 or later). In the Session Manager pick your
    local shell, set Run as to Administrator, press Save and connect. Say
    **Yes** to Windows: `whoami /groups | findstr S-1-16-12288` prints a line,
    and in a normal tab it prints none. Click the tab's status dot to disconnect
    and again to reconnect: Windows asks again. Say **No**: the tab says so. Was
    Windows's prompt in front, and not only flashing on the taskbar? If you have a
    login without administrator rights, try it once there too, with an
    administrator's password in the prompt.

## Quick ones (about 15 minutes)

1. **Right-click paste.** Copy a short text. Right-click the terminal and hold
   for a quarter of a second: it pastes once. Letting go early pastes nothing,
   also when you drag out of the window and let go there at once. Then try one
   other time in Settings > Terminal, and "Off" (never pastes). In vim with `:set mouse=a`, try Shift + hold. If you use your
   left hand: swap the buttons in Windows and try once more.
2. **Hover.** Point at a purple bar beside a command the AI ran, at a few
   labels in Settings, and at the panel's keys. Do the tips appear in a
   sensible place and read well, and does the shading of the keys look right?
   With a touchpad, also scroll a long Settings page slowly with two fingers:
   the page follows smoothly (v1.3.48 or later).
3. **Tab dots.** Compare the dot of a tab that is connecting with one whose
   server has stopped answering. They are the same amber; the connecting one
   has a thin ring. Can you tell them apart?
4. **Closing a notice.** Open and close Help > About and an error notice. Does
   any other window flash up? Do you hear one Windows sound for the notice?
5. **Lock Windows (Win+L) three times**: while dictating, in a conversation,
   and while a reply is read aloud a few seconds after a dictation. Each stops,
   and nothing goes on talking or recording.
6. **Colours.** Look at the AI panel's greens on each theme, and at the grey
   suggestion text in a recent PowerShell on the two light themes (it is faint
   on purpose, 1.9:1). Good enough?

## With your keys (about 20 minutes)

7. **AI.** With Anthropic and one other provider: ask something, ask "what is
   my theme?" and "make the font bigger", watch a thinking model's Thinking
   box, and ask it to search the web once with DuckDuckGo. With Anthropic,
   also paste a screenshot into the message box and send it with no words: the
   reply describes it. Approve two or more commands at once: their box stays
   while they run and is gone when the last is done (v1.3.49 or later).
8. **Dictation.** With each speech-to-text key you have, dictate one sentence
   with "the colour of the organisation". Once, with OpenAI or Mistral, let a
   live dictation run to ten minutes and cut the network just before the end.
   While the AI runs a command, look at the microphone key: it shows it is busy.
9. **Speech.** For each speech key: choose its provider under Read aloud
   with, press Check, press Play, then have one long reply read aloud. Listen for
   pitch, clicks and gaps. Try a Mandarin voice on Azure, SiliconFlow, Google,
   MiniMax and Qwen, one wrong Google key, and your Kokoro server with and
   without a key. Then look at Mistral's usage page.

## With speakers, a headset and devices (about 25 minutes)

10. **A conversation on your speakers.** Ask for ten sentences about tides, at
    normal and at high volume, and stay silent: the reply must finish without
    stopping itself or dipping. Then talk over a reply, cough, and cut in
    early and late. Watch the mic key follow your voice. Do it once with
    Windows speech, once with Mistral, once with a named voice, and once with
    "Mute the microphone during replies" ticked. Do you like that box?
11. **The same on a Bluetooth headset with music on.** Listen for the music
    dropping, also with Windows' Communications setting at "Do nothing". Press
    Ctrl+C with Right Ctrl as the voice key. Pull out a wired headphone
    during a reply.
12. **Devices.** Plug in and pull out a USB microphone with Settings open and
    while recording. Switch microphone access off in Windows and record. Press
    Shift + an arrow on the number pad. Change the default output during a
    reply. Talk right after waking the PC.

## Only if you have it

13. **A Linux server**: press Ctrl+C after a paste of more than 16 MB into a
    program that is not reading, then type a command: it runs clean.
14. **A server that asks for a one-time code**: log in with a profile set to
    SSH key and no key file. The code prompt appears.
15. **A Windows SSH server**: resize the window with a full screen of output.
16. **Other keyboards**: type Chinese or Japanese with an input method, é with
    a dead key, Alt+ф on a Russian layout, AltGr on a European one.
17. **Narrator**: open Settings, a notice and the AI panel, and listen.
18. **Taskbar at the top or left**: a notice stays clear of it. With animation
    effects off in Windows, `printf '\033[5mblink\033[0m steady\n'` over SSH
    does not blink, and the microphone key does not pulse while you dictate.

## Leave these untested?

19. Say yes and a session closes them: the font on a 350% screen
    (`v1.3.15-small-fixes.md` 6), and Process Monitor watching that Nutshell
    never reads `C:\etc\ssl\openssl.cnf` (`v1.3.15-small-fixes.md` 4; since
    v1.3.32 the exe's OpenSSL names `\mingw64\etc\ssl` instead).

## Where each one comes from

| Yours | Test log and check |
| --- | --- |
| 1 | `v1.3.30-rclick-paste-hold.md` 1 to 4, 6, 7 |
| 2 | `v1.3.28-ai-command-marker.md` 2, `v1.3.35-tactile-ui.md` 8, `older-backlog.md` 14, `v1.3.48-title-bar-and-wheel.md` 3 |
| 3 | `v1.3.14-terminal-ssh-fixes.md` 2 |
| 4 | `v1.2.90-91-ai-switch-and-notices.md` 22, 23 |
| 5 | `v1.2.92-94-voice-input.md` 19, `v1.2.99-voice-conversation.md` 17, `v1.3.8-voice-read-aloud.md` 14, 15 |
| 6 | `v1.3.12-light-palette.md` 2, `older-backlog.md` 13 |
| 7 | `v1.3.43-sweep-faults.md` 1, `v1.3.29-ai-settings-tool.md` 11, `v1.3.7-web-tools.md` 1, `older-backlog.md` 10, 20, `harness.md` 8, 12, `v1.3.49-command-box.md` 2 |
| 8 | `v1.2.92-94-voice-input.md` 29, 30, 31, 33, 35, `v1.3.15-small-fixes.md` 1, `v1.2.95-voice-live-dictation.md` 1, 2, 16, `v1.3.1-voice-ai-speech.md` 17, `harness.md` 13 |
| 9 | `v1.3.1-voice-ai-speech.md` 5, 8, `v1.3.22-tts-providers-a.md` 1 to 5, `v1.3.23-tts-providers-b.md` 1 to 11, `v1.3.7-ai-speech-followups.md` 2 |
| 10 | `v1.2.99-voice-conversation.md` 1, 2, 4, 5, 7, 9, 13, 24, 26, `v1.3.1-voice-ai-speech.md` 1, 2, 21, `v1.3.7-voice-mute.md` 4, 10, `v1.3.35-tactile-ui.md` 7 |
| 11 | `v1.2.92-94-voice-input.md` 22, `v1.2.99-voice-conversation.md` 3, 6, 22, 23, `v1.3.1-voice-ai-speech.md` 18 |
| 12 | `v1.2.92-94-voice-input.md` 10, 20, 21, 23, 24, `v1.3.15-small-fixes.md` 9, `v1.3.1-voice-ai-speech.md` 19, 20 |
| 13 | `v1.3.14-terminal-ssh-fixes.md` 3 |
| 14 | `v1.3.15-small-fixes.md` 2, `older-backlog.md` 12 |
| 15 | `v1.3.13-conpty-anchor.md` 5 |
| 16 | `v1.3.16-ai-assistant-batch.md` 1, 2, `v1.3.19-wide-characters.md` 7, `v1.2.92-94-voice-input.md` 14 |
| 17 | `v1.2.90-91-ai-switch-and-notices.md` 15, `v1.3.35-tactile-ui.md` 9, `older-backlog.md` 14 |
| 18 | `v1.2.90-91-ai-switch-and-notices.md` 21, `v1.2.92-94-voice-input.md` 35, `v1.3.14-terminal-ssh-fixes.md` 8 |
| 20 | `v1.3.52-admin-local-shell.md` 1 to 5 |
| 21 | `v1.3.54-simpler-voice.md` 5 to 7 |
| 22 | `v1.3.55-voice-speed.md` 5, 6 |
