<img src="images/nutshell_acorn_transparent.png" alt="Nutshell" width="80">

# Nutshell SSH

**Version**: v1.3.58 \
**Author**: Thomas Sulkiewicz

## Overview

Nutshell is a lightweight, AI-enabled, native C terminal for Windows that opens SSH, telnet and local shell sessions. It pairs a full-featured terminal with a built-in AI assistant that can read your terminal output, suggest commands, and run them in the session — with your approval at every step.

Built entirely with the Win32 API, no external UI frameworks. Cross-compiled from Linux with MinGW-w64, or built natively under MSYS2. The release binary is ~3.4 MB (UPX compressed).

## AI Chat Assistant

The standout feature: an integrated AI panel that sits alongside your terminal session. It sees what you see — a configurable window of recent terminal output — and can act on it.

- **Context-aware** — the AI reads a configurable window of your live terminal output (1,000 lines by default, up to 50,000) and tailors responses to what's happening on screen
- **Command execution** — suggested commands land in an approval card (checkboxes, a risk tag per command, `Deny all` / `Run N selected`) that never blocks the input; keep chatting and every reply that suggests commands gets its own pending card, up to eight per session
- **Streaming responses** — real-time token streaming, with a collapsible "Thinking" disclosure for chain-of-thought / reasoning
- **Multi-provider** — Anthropic (default), OpenAI, Gemini, Moonshot, DeepSeek, or any OpenAI-compatible endpoint
- **Per-session context** — attach notes to each server profile (e.g. "production database — read-only") that guide the AI's behaviour
- **Safety controls** — one policy scale (Read › Sensitive › Write › Critical) for how far the AI is *allowed* to go, plus an **Auto-approve** button that lets it run commands up to that level without asking — sits directly above the input, next to a context-usage meter
- **Guided empty states** — the panel always opens: it shows starter suggestions with nothing to ask yet, a button straight to Settings when no API key is set, and a button to the Session Manager when no session is connected

**Voice input** (off by default; Settings > Voice, needs the AI assistant): choose a **Provider** (Mistral, Google Gemini, OpenAI, Groq or a custom server) and give its **API key**; a new setup uses the AI assistant's provider and key where it can. The same provider reads replies aloud where it can (otherwise a Windows voice does); tick **Use a different provider to read aloud** for another one (a Windows voice, Mistral, Alibaba Qwen, Azure AI Speech, ElevenLabs, Google Cloud TTS, Google Gemini, MiniMax, OpenAI, SiliconFlow or a custom OpenAI-compatible server). With the AI panel focused, press **Right Shift** (the **Talk key**), speak, and press it again. **When I finish speaking** decides what happens: your words go into the message box for you to review and send with Enter, they are sent straight away through the chat's normal send path (so every approval works as before), or you hold a conversation. With OpenAI or Mistral the words appear as you speak (live, up to 10 minutes; typing is paused until the last words arrive, and pressing Send stops the recording and sends once they are in); if the live connection fails, the whole recording is transcribed once when you stop. **Esc** with the AI panel focused cancels and removes the recording's words; in the terminal Esc goes to the terminal. The level meter's **Test** checks the microphone. **Show advanced settings** has the language (English (UK) by default, with British spelling where the provider supports it; Other... takes any ISO 639-1 code), holding the key instead of pressing it, microphone gain, the models and the reading server address. **Speed** (under the voice, 0.7× to 1.95×, `voice_speed` in the config as a percentage) sets how fast replies are read aloud, keeping the pitch; **Play** tries the speed before you save. Nothing of the audio code is loaded while voice is off, and Right Shift keeps its usual chords (capitals, Shift+click, Shift+arrows, Ctrl+Shift+C).

## Pre-built Binary

A ready-to-run Windows executable is available at `build/win/nutshell.exe` — no compilation needed.

## Features

- AI chat assistant with terminal context, pending approval cards for command execution (never block the input, up to eight per session), a `run_command` tool as an alternative to `[EXEC]` markers, streaming, and a Thinking disclosure for reasoning
- Multi-tab sessions (SSH, telnet or local shell) with owner-drawn tab strip (status dots, log indicator, close button)
- **Telnet** sessions for devices that only speak telnet, with auto-login at the login and password prompts, and port checks ([see below](#telnet))
- **Local shell** sessions over ConPTY — the same window, terminal and assistant with no remote host at all ([see below](#local-shell))
- VT100/ANSI terminal emulator — 256-colour, truecolor, alt screen, scroll regions, app cursor keys; East Asian wide characters and emoji take two cells and combining marks are drawn composed
- Mouse reporting to programs that ask for it (htop, vim, tmux, mc, Claude Code), with Shift to select, paste and scroll as usual ([see below](#mouse-in-programs))
- Password, SSH key and keyboard-interactive authentication (one-time-password, PAM and TACACS-style prompts, shown one at a time), with a passphrase prompt, retry, and a hold-to-reveal eye on every password field
- Windows DPAPI password encryption at rest, per-user (legacy AES-256-GCM configs migrate automatically)
- TOFU host key verification (first-connect dialog, mismatch warning)
- Dynamic PTY resize on window resize and zoom
- Paste confirmation dialog with configurable inter-line delay
- Session file logging with ANSI stripping and configurable strftime filenames, started per tab or for every session
- 4 themed colour schemes with consistently themed tabs, dialogs, and buttons
- DPI-aware layout across all windows and dialogs
- A native unit-test suite (`make test`), libFuzzer targets, and a cppcheck gate that reports no errors or warnings

---

## User Guide

### Getting Started

1. Place `nutshell.exe` anywhere on your Windows machine. Configuration is stored in `nutshell.config` in the same directory.
2. Launch the application. The session manager opens on demand via **Ctrl+Shift+T** or the **+** area in the tab strip. To have it open automatically at launch, enable **Open Session Manager at startup** in Settings (Connection > Startup) — off by default.
3. Create a session profile by entering a hostname, port, username, and authentication credentials, then click **Connect**.

#### Configuration notices

When a newer Nutshell starts with a `nutshell.config` that lacks settings it has added, it writes them to the file at launch and lists them once in a notice. A first run, with no config at all, creates the file and says so, naming the optional features that start switched off. The warnings for a config folder that cannot be used, a config that cannot be read, an invalid config (kept as a `nutshell.config.bad-` copy) and a failed save use the same themed dialog. An older Nutshell drops settings it does not know when it saves, so the next launch of a newer one adds them again and says so (see also [Upgrading and downgrading](#upgrading-and-downgrading)).

### Connecting to a Server

Open the **Session Manager** with **Ctrl+Shift+T** or by clicking the **+** area in the tab strip.

| Field | Description |
|-------|-------------|
| **Type** | **SSH** (the default), **Telnet** or **Local shell**. Telnet shows Host, Port (23), User, Password and Platform — see [Telnet](#telnet). Local hides Host, Port, User and Auth and shows **Run as** and **Shell command** instead — see [Local shell](#local-shell) |
| **Name** | Optional friendly label (shown in the tab and tooltips) |
| **Host** | Hostname or IP address |
| **Port** | SSH port (default: 22); telnet's default is 23 |
| **Username** | Login username |
| **Auth Type** | Password or SSH Key |
| **Platform** | Which CLI this host speaks, used to classify command safety. **Auto-detect** (the default) reads the login banner and prompt; pin it explicitly to Linux/Unix, Cisco IOS/IOS-XE, Cisco NX-OS, Cisco ASA, HP ProCurve, HPE Comware, Aruba OS-CX, ArubaOS, PAN-OS, Junos, FortiOS, VyOS or RouterOS when you'd rather not rely on detection. An edit to it applies the next time the tab reconnects; a tab left on Auto-detect keeps what it had detected |
| **Resize** | SSH only: which line of the screen stays put when the window is resized. **Auto-detect** (the default) keeps the top line when the server says it is OpenSSH for Windows and the bottom line otherwise; **Off** keeps the bottom line, as before; **On** always keeps the top line. Local shells always keep the top line, Telnet the bottom |
| **Password / Key Path** | Password for password auth, or path to private key file for key auth |
| **Passphrase** | Passphrase for encrypted SSH keys (shown when auth type is Key) |
| **Run as** | Local sessions only: **Normal** or **Administrator**. Saved with the session — see [Running it as administrator](#running-it-as-administrator) |
| **Shell command** | Local sessions only: the command line to run, blank for automatic detection |
| **AI Notes** | Per-session context notes sent to the AI assistant (optional) |

Saved profiles appear in the list on the left. **Double-click** a profile to connect immediately. Use **New** to start a blank profile, **Edit** to change the selected one, **Save** to store changes and **Delete** to remove a profile.

On first connection to a new host, a **host key verification** dialog shows the server's fingerprint. Accept to save it; future connections verify against the stored key and warn if it changes.

### Working with Tabs

Each SSH connection runs in its own tab. The tab strip at the top of the window shows all open sessions.

| Action | How |
|--------|-----|
| **New tab** | **Ctrl+Shift+T** opens the session manager |
| **Close tab** | **Ctrl+Shift+W** or click the **x** button on the tab |
| **Switch tab** | Click the tab |
| **Tab tooltip** | Hover over a tab to see session name, user@host, connection status with elapsed time, and logging status |

Each tab shows a **status dot**:
- Grey = idle/disconnected
- Yellow = connecting
- Green = connected
- Red = connection lost

Click a tab's status dot: on a connected tab it asks whether to disconnect; on a lost tab it reconnects with the saved profile. **File > Disconnect** does the same for the active tab.

If the connection drops while a full-screen program such as vim or less is on
screen, its last screen stays, to be read or copied, with the reason on the
bottom line. Reconnecting puts the tab back to normal: the main screen and its
history return, and nothing the program had set (hidden cursor, scroll region,
colours, bracketed paste, the mouse) carries over.

Each tab has an **[L]** button, green while that tab is logging and grey otherwise. Click it to start or stop the log for that tab.

### Terminal

The terminal emulates a VT100/ANSI-compatible display. It supports:

- **16, 256, and truecolor** (24-bit RGB) rendering
- **Bold, dim, underline, blink and reverse video** text attributes (blinking text is steady when Windows' animation effects are off)
- **Alternate screen buffer** (used by vim, nano, less, htop, etc.)
- **Scroll regions** (DECSTBM — used by ncurses applications for smooth scrolling)
- **Application cursor keys** mode (programs like vim switch arrow key sequences)
- **xterm mouse tracking** (modes 9, 1000, 1002 and 1003, in SGR (1006) or the default encoding): a program that turns it on gets clicks, drags, motion and the wheel
- **OSC title** — the program's title is shown in the window caption as "Nutshell v<version> - <title>"; tab names are unchanged
- **10,000-line scrollback** by default (configurable 100 to 50,000)

#### Scrolling

- **Mouse wheel** scrolls through scrollback history when no program has the mouse, or with Shift held (see [Mouse in programs](#mouse-in-programs))
- **Page Up / Page Down** scroll a full page (screen height minus one line) at a time at a normal shell prompt (the primary screen); when a full-screen program is running (vim, less, man, Edit — the alternate screen) they're sent to the program instead
- **Shift+Page Up / Shift+Page Down** always scroll the history, even over a full-screen program
- One catch: a pager started with `-X` (git's default `LESS=FRX`) stays on the primary screen, so there Page Up scrolls the history rather than paging; Space and the arrows still page it
- **Vertical scrollbar** on the right tracks the scrollback position (drag to seek)

#### Mouse in programs

A program can ask for the mouse. htop, vim with `set mouse=a`, tmux with `set -g mouse on`, mc and Claude Code do. While one has it, Nutshell sends it clicks, drags, motion and the wheel instead of selecting, pasting or scrolling the history.

- **Hold Shift** to get the mouse back: Shift+drag selects (Shift+click starts a new selection; Shift+middle-click extends it; add Alt for a rectangle), Shift+wheel scrolls the history and a Shift+right-click pastes once the button has been held for the time set in Settings (250 ms by default)
- In a full-screen program that does not ask for the mouse (**less**, **man**, **screen**, **tmux** without its mouse mode), the wheel does nothing by default, so a stray turn can never answer a prompt. **Settings > Terminal > Wheel in full-screen apps** can be set to **Send arrow keys**, which scrolls less and man (and moves a menu selection). A program that sends `ESC[?1007h` or `ESC[?1007l` overrides the setting for the session. Shift+wheel never sends keys
- **Edit > Reset Terminal Modes** is the way out if a program leaves the terminal stuck (still on the alternate screen, the mouse on, application cursor keys, bracketed paste): it returns to the normal screen and turns those modes off; its text and the history are kept
- The mouse is the program's only while you are looking at the live screen; scroll back into history and it is yours again
- If a program crashes and leaves the mouse on, so that clicks print stray characters, type `reset` to clear it. A new connection starts with the mouse off

#### Text Selection and Clipboard

These apply when no program has the mouse. While one has it, hold Shift: Shift+click starts a selection, Shift+middle-click extends it and Shift+Alt+drag selects a rectangle.

- **Click and drag** on the terminal to select text. Dragging above or below the terminal scrolls the history and the selection follows, so a selection can be longer than the window; the wheel still scrolls while you drag. The selection is held in the history, not the window: scrolling with the wheel, the scrollbar or Page Up/Down keeps it. Hold Alt while dragging to select a rectangle; each row's slice is copied as its own line.
- **Double-click** selects a word (a path or a simple URL is one word, even when it wraps onto the next row); **triple-click** selects the whole line. Dragging after either extends by whole words or lines
- **Shift+click** or **middle-click** extends the selection to the pointer, moving the nearer end and keeping its word or line mode; a fourth rapid click starts over with a single cell (the click count cycles 1, 2, 3, 1, ...)
- The highlight stays until the next plain left-click in the terminal, until the program writes over the selected text, or until a resize or a full-screen program (vim, less) replaces the screen. Each tab keeps its own selection
- A soft-wrapped line copies as one line; lines end in CRLF and trailing blanks are trimmed. There is no size limit
- **Releasing the mouse button** copies the selection to the clipboard, and the highlight stays; **Ctrl+Shift+C** or **Edit > Copy** copies it again (never sent to the shell). **Ctrl+C** always sends SIGINT to the shell, with or without a selection, as in PuTTY
- **Edit > Select All** selects everything from the oldest line held to the last line with text, and copies it
- **Confirm before pasting** (Settings > Terminal, on by default) shows a preview dialog before every paste, so you can review what's about to be sent. The **Paste** button has the focus, so **Enter** pastes; **Tab** moves to **Cancel** (Enter then cancels) and **Escape** cancels
- **Let clear erase the scrollback** (Settings > Terminal, on by default): `clear` and other programs that ask for it also drop the history above the screen; untick it to keep the history
- **Paste delay**: an optional inter-line delay (0 to 5000 ms) can be set in Settings for servers that need time between lines. It is skipped when the program has turned on bracketed paste, which sends the whole paste at once
- **Control characters are stripped** from every paste: ESC, other C0 and C1 controls, DEL and bidi override characters. Tab, line feed and carriage return stay. The confirmation dialog shows each stripped character as a visible marker

Every copy, paste and selection chord is in [Keyboard Shortcuts](#keyboard-shortcuts).

#### Keyboard

Most keys reach the shell the way xterm sends them, so remote-side editing and program shortcuts work as expected: Alt+key arrives as Esc then the key (xterm's `metaSendsEscape`), and the arrows, Home, End, Insert, Delete, Page Up/Down and the F-keys carry their modifiers in xterm's form. Nutshell keeps a small set of chords for itself; plain Ctrl+T, Ctrl+W and Ctrl+Space reach the shell; with **AltGr** held none of the Ctrl shortcuts fire. **Edit > Send Key** sends a key Nutshell or Windows would otherwise keep, and has two one-shot items for the next keystroke: **Send Next Key Raw** and **Send Next Key with Alt**. When the AI panel's input box has focus, keys go to the panel; click the terminal to return focus. Every shortcut Nutshell handles itself is listed in [Keyboard Shortcuts](#keyboard-shortcuts) and in the app under **Help > Keyboard Shortcuts**; every other key goes to the shell, including F1-F12 (F11 alone is fullscreen), Shift+F11, and plain Ctrl+T and Ctrl+W.

### Zoom

Zoom the terminal font in discrete steps (6, 8, 10, 12, 14, 16, 18, 20 pt) with the zoom chords or Ctrl+mouse wheel listed in [Keyboard Shortcuts](#keyboard-shortcuts). Zoom changes trigger an automatic PTY resize so the remote shell adapts to the new column/row count.

### Command Line

```
nutshell.exe [option]
```

Only one option may be given at a time, except `--theme`, which goes with `--ui-demo`.

| Option | Effect |
|--------|--------|
| `-sn`, `--session-name <name>` | Connect to the saved session with this name |
| `-h`, `--host <host>` | Connect to the saved session with this host |
| `-nc`, `--no-connect` | Start without auto-connecting (and without opening the Session Manager at startup) |
| `--local` | Open a local shell instead of connecting by SSH |
| `-l`, `--list` | List saved sessions and exit |
| `-v`, `--version` | Show the version and exit |
| `-?`, `--help` | Show the usage text and exit |
| `--ui-demo[=<state>]` | Open a demo window in a panel state (default `all`) with no SSH session or API key; see [Design system](#design-system) |
| `--theme <name>` | With `--ui-demo` only: the colour scheme to show |

### Menus

- **File**: New Session, Close Tab, Session Manager..., Disconnect, Start Logging, Stop Logging, Save AI Chat..., Exit
- **Edit**: Copy, Paste, Select All, Send Key, Reset Terminal Modes, Settings...
- **View**: AI Assist, Undock AI Assist, AI Approval (the approval level and Auto, the same choice as the panel's pill), Fullscreen (the AI Assist and AI Approval items, and File > Save AI Chat..., are present only while the AI assistant is enabled, see [AI assistant > Provider](#ai-assistant--provider))
- **Help**: Keyboard Shortcuts..., User Guide, Mark Issue, Open Debug Log Folder, About

### Settings

Open from **Edit > Settings**. Changes take effect immediately — no restart needed.

The window is laid out like PuTTY: pick a page on the left, and its settings fill the panel on the right. The pages sit in four groups, each with its name above it, and the page you are on is marked with an accent bar. Up and Down (or Left and Right) in the list step from page to page.

A page opens with its name and its group's name under it. Its settings are in sections, each a heading with a rule: Behaviour, for example, has Context, Display, Permissions and Limits. A label sits to the left of its control, and most settings have a one-line hint under them in small, dimmer type, saying a unit, a range or a consequence. A warning (auto-connect, a clear-text URL, **Include terminal content**) shows in the warning colour. Hover a control, or press **F1** on it, for the long help.

The window opens at 880 x 590 and is resizable down to a minimum that still shows every page in the list; a page scrolls if you shrink the window below its content. **Save** saves your changes and leaves the window open, with "Saved" beside the button. **Close** (or **Esc**) closes it, and asks first when something is not saved: **Save**, **Don't save** or **Keep editing**. Both are raised keys, with **Save** in the accent colour.

| Group | Pages |
|-------|-------|
| **General** | Appearance, Terminal, Logging |
| **Connection** | SSH, Startup |
| **AI assistant** | Provider, Behaviour, Voice |
| **Help** | Debugging, About |

#### General > Appearance
- **Colour scheme** — choose from 4 built-in themes:
  - **Onyx Synapse** (dark, default) — dark background with blue accents
  - **Onyx Light** — light background variant
  - **Sage & Sand** — dark earthy tones
  - **Moss & Mist** — light pastel colours
- **Terminal font** — curated list of monospace fonts: Consolas (default), Cascadia Code, Cascadia Mono, Courier New, Inter, Lucida Console, Lucida Sans Typewriter, Fira Code, JetBrains Mono, Source Code Pro, Hack. Only fonts actually installed are offered.
- **Font size** — discrete sizes from 6 to 20 pt
- **AI assist font** — font for code blocks and commands in the AI chat panel (replies and your messages stay in the interface font); does not affect the terminal. The panel reads it when it is created: if it has been opened since Nutshell started, the change shows after Undock or Dock, or after a restart

#### General > Terminal
- **Scrollback lines** — lines kept above the screen once they scroll off, 100 to 50,000 (default: 10,000). A change applies to tabs opened after Save; tabs already open keep their size. Memory is used only as lines are kept: a new tab costs little, and a full buffer on a 200-column tab takes about 40 MB at 10,000 lines and 200 MB at 50,000, and briefly about as much again while the tab is resized. The assistant can read no more than the tab keeps, whatever Max terminal lines says
- **Paste delay** — inter-line delay in milliseconds (0 to 5000; default: 350)
- **Confirm before pasting** — show a preview dialog before every paste (default: on)
- **Let clear erase the scrollback** — `clear` also drops the history above the screen (default: on)
- **Right-click paste** — Off, Immediately, or Hold 250 ms / 500 ms / 1 second: with a hold, right-click pastes once the button has been held that long, so a quick click or a bump pastes nothing (default: Hold 250 ms)

#### General > Logging
- **Log directory** — where log files are saved (default: same directory as the executable)
- **Log name format** — strftime format string for log filenames (e.g. `%Y-%m-%d_%H-%M-%S`)

There is no on/off switch here. Start or stop logging for one tab with **File > Start Logging** / **Stop Logging** or the tab's **[L]** button. To log every session from connect, set `"logging_enabled": true` in `nutshell.config`.

#### Help > Debugging
- **Enable debugging** — see [Analysing an issue with AI](#analysing-an-issue-with-ai): the runtime debug log, the issue marker and the `read_debug_log` tool (replaces the old debug terminal log). Off by default; with it off only errors and warnings are written
- **Levels per category** — Rendering, Terminal, AI Assist, SSH connection, Local shell and General, each Off, Errors, Info, Debug or Trace (default: Info)
- **Keep detail for issue marks, at** — keeps the last few minutes of detail in a 4 MB memory buffer, at the level chosen beside it (default: on, at Trace), and writes it to a file when you mark an issue
- **Save a screenshot with each issue mark** and **Include terminal content** — both off by default. Include terminal content also logs the AI's commands, chat text and host names, and anything shown on screen; passwords and keys you type are not logged, but one that appears on screen is, so a warning shows under the box
- **Log folder** — default `logs` beside the exe; **Browse** and **Open** buttons
- **Max file size** — 1 to 100 MB (default: 10); a full file is closed and a new one started
- **Keep at most** — 5 to 5,000 MB for the folder (default: 50); the oldest files are deleted first

#### Connection > SSH
- **Idle timeout** — disconnect an SSH tab after this many minutes with no user activity, 0 to 10,080 (one week); 0 never disconnects (default). Local shell and telnet tabs are never disconnected by it. Keystrokes, mouse-wheel scrolling, tab switches and AI chat input all count as activity.

#### Connection > Startup
- **Open Session Manager at startup** — show the Session Manager as soon as Nutshell launches (default: on). Ignored when auto-connect fires, and suppressed by `-nc`, by naming a session on the command line (`-sn`, `-h`) and by `--local`.
- **Auto-connect at startup** — connect to a saved session as soon as Nutshell launches (default: off). Security risk: it connects without asking, so a config file from someone else could connect a session, or a local profile that runs any command, at launch; a warning shows while the box is ticked
- **Session** — which saved session to open. Command-line options override this; start with `-nc` to skip auto-connect once.

#### AI assistant > Provider
- **Enable AI assistant** — the first box on the page. Off on a new install; on when an API key was already saved in the config when this version first loaded it. While it is off nothing of the assistant is loaded: there is no panel, no View > AI Assist or Undock AI Assist and no File > Save AI Chat..., no **AI** button in the tab strip, **Ctrl+Shift+Space** goes to the terminal, the Keyboard Shortcuts sheet leaves out the AI Assist panel section, and no request is made to any provider. The other AI settings are disabled and kept as they are, and Refresh makes no request until the switch has been saved on. Turning it off while a reply is running asks first, then stops the reply and discards every open conversation (files you saved are untouched)
- **Provider** — Anthropic (default), OpenAI, Gemini, Moonshot, DeepSeek, or Custom
- **API key** — encrypted at rest with Windows DPAPI, per Windows user (same protection as saved passwords). Nutshell never follows a redirect on a request that carries the key: a provider that answers with one gives an error asking you to check the server address
- **Model** — type one, or press the refresh button to fetch the provider's model list. Left empty, each provider uses its own default model; the Custom provider has none (left empty it sends `deepseek-chat`), so type the name your server expects
- **Base URL** — shown only for the Custom provider, for self-hosted or alternative endpoints
- **Commands as tool calls** — Automatic (default), On or Off: how the assistant runs terminal commands, through its `run_command` tool or through `[EXEC]` markers. Automatic is On for Anthropic, OpenAI and Moonshot and Off for DeepSeek, Gemini and Custom; see [Commands as Tool Calls](#commands-as-tool-calls)

#### AI assistant > Behaviour
- **Max terminal lines** — how much of the terminal the assistant reads as context, from 1 to 50,000 lines (default: 1,000). Each line becomes part of the context sent with every message: a larger window gives the assistant more of your session to reason about, at a proportionate cost in tokens. It can read no more than the tab keeps, which is Scrollback lines plus the rows on screen.
- **System instructions** — global instructions included in every AI conversation (a session's AI Notes are sent after them and add detail for one server)
- **Let the AI type at a prompt in full-screen programs** — on (default): queued AI commands run at a shell prompt inside a full-screen program such as tmux, which lets a batch work in a tmux pane. Off: a batch waiting on a full-screen program stalls for 3 seconds and then says so, rather than typing into it
- **Let the AI change settings** — on (default): the assistant can read Nutshell's settings and change them when you ask, see [Changing settings](#changing-settings). Anything that lets it do more always asks you first. Off: it is not offered the settings tools at all
- **Thinking in saved chats** — Yes, No or Ask (default, asks at each save)
- **Thinking display** — how the Thinking row of a reply shows the model's reasoning: Automatic (default; the last 25 lines while a reply streams, collapsed once it has finished), Always collapsed, Always compact (the last four lines), Always extended (the last 25 lines) or Always open (all of it). Clicking a Thinking row in the chat cycles the same choice and saves it; Automatic is the reset; see [Thought Process](#thought-process)
- **Render AI markdown** — format AI replies as markdown; turn off to see raw text. Headings, list/blockquote markers, and table header text pick up the theme's link hue, and code (inline and fenced) picks up the theme's info hue, so the structure of a reply reads at a glance
- **Approval timeout** — how long a tool approval card waits before it expires: 15 to 3,600 seconds, 0 to wait until you answer (default: 60). See [Tool Calls](#tool-calls)
- **Automatic tool rounds** — how many rounds in a row the AI may change settings under Auto-approve before a card asks again, 1 to 20 (default: 3). See [Tool Calls](#tool-calls)
- **Allowed** — the highest level a new session may run: Read / Sensitive / Write / Critical (default: Read). Sensitive covers commands that expose secrets and commands Nutshell cannot identify. Commands above it are blocked outright and show as held; commands at or below it ask first unless Auto-approve is on.
- **Auto-approve by default** — start new sessions with Auto-approve on, so commands up to **Allowed** run without asking (default: off). With **Allowed** at Critical, Save asks you to confirm. The AI panel's status line changes both per session.

### AI Chat Assistant

With the AI assistant enabled (Settings > AI assistant > Provider), click the **AI** button (the nutshell) in the tab strip (or press **Ctrl+Shift+Space**, or use View > AI Assist) to open the panel. The panel opens whether or not an API key is configured; it shows one of the [empty states](#empty-no-key-and-no-session-states) below when there's nothing to display yet.

The AI assistant can see the recent history of your terminal output (1,000 lines by default, configurable up to 50,000) and run commands in the session. Each tab maintains its own independent conversation history.

A command line the assistant sent has a bar in the terminal's left margin, in the screen and in the scrollback; hover it and it says "Sent by the AI assistant". A line you typed never has one. `nutshell.exe --ui-demo=origin` shows the bars without a live session.

#### Header

- The panel's **status**, from the left edge and the full width up to the buttons: the activity dot and word (Processing, Thinking, Responding, Executing, Waiting) and any status note (Continuing, Retrying, Running 2/3 · waiting for prompt, the voice notes). It is cut with an ellipsis only when the header cannot hold it all, and hovering it shows the full text. The session name is not in the header (a floating panel's title bar names it); the model name is on each reply and in the context meter's tooltip
- Three icon buttons, each with a tooltip: **New chat** (clear the conversation and start fresh), **Save chat** (export the conversation as a plain text file; with **Thinking in saved chats** on Ask it first asks whether the model's thinking goes into the file), and **Undock/Dock** (pop the panel into its own window, or dock it back into the main frame)

#### Status Line

A line above the input box, always visible once a session is connected:

- **Policy control** — four latching keys, **Read** │ **Sensitive** │ **Write** │ **Critical**, and an **Auto-approve** key with a light on it at the right end of the line:
  - **the keys** set the level. The keys up to the level are latched on in its colour, the ones above it are not. Commands classified above the level are blocked outright and show as held on the card; commands at or below it ask you first. Click a key to move the level there
  - **Auto-approve** runs commands up to the level without asking, at Sensitive or above also those that expose secrets (see [How Commands Are Classified](#how-commands-are-classified)) — its light comes on and the keys it covers fill with the level's colour. Turning it on at Critical (or moving to Critical while it is on) asks you to confirm first. A reply that arrives while its tab is hidden always waits for you, so keep the tab shown to let the panel work unattended

  The control takes its colour from the level (green at Read, purple at Sensitive, amber at Write, red at Critical), so a permissive session stays visible at a glance. On a narrow panel the labels shorten to **R S W C** and **Auto**; hover any key for a short description. A new session starts from **Allowed** / **Auto-approve by default** in Settings under AI assistant > Behaviour; clicking here only changes the current session
- **Context meter** — a small bar plus `used / limit` numbers showing how much of the model's context window the conversation is using; hover it for the exact token counts and the model. Status notes no longer appear here; they are in the header (above). A conversation has no message cap: when it nears the model's context window the oldest turns stop being sent, stay readable above a divider that says "earlier messages not sent", and the meter drops after the next reply

#### Sending Messages

- Type in the input box at the bottom. It starts one line tall and grows with your text, wrapped lines included, up to five lines; longer text scrolls. Drag the line above it for a taller box. Sending the message, or New chat, takes it back to one line
- **Enter** sends the message
- **Shift+Enter** inserts a newline (for multi-line messages)
- **Ctrl+V** with an image on the clipboard attaches a screenshot (sent as base64 PNG to multimodal-capable providers)
- Click **Send**, the button with the up arrow (or press Enter), to submit; while a reply is streaming the button becomes **Stop**, which cancels the request at once

#### Selecting and Copying

Drag anywhere in the thread to select characters -- your messages, replies, the open Thinking text, commands, status lines -- across messages if you like; dragging past the top or bottom edge scrolls. Double-click selects a word (in a code block, the command token under the pointer) and triple-click the whole line. Nothing is copied just by letting go of the mouse: copying puts the selection on the clipboard as it reads on screen -- no markdown markers, list items with their bullet or number when the selection includes it, table cells separated by tabs, commands without their `[EXEC]` markers. The copy icons on code blocks and command rows still copy their raw text in one click. The panel's chords are in [Keyboard Shortcuts](#keyboard-shortcuts).

#### Command Execution

When the AI suggests commands, they land in an approval card in the chat thread:

- **Header** — "N commands · M held · K quoted", plus the reason (e.g. "Above the allowed ceiling") when any are held back. A row is **quoted, not run** when the assistant only showed a command marker inside a code block or inline code: it is listed for reference and never runs
- **Rows** — a checkbox, the command text, and a risk tag (**READ** / **SENSITIVE** / **WRITE** / **CRITICAL**). Held rows show a disabled checkbox and dimmed text. Pending allowed commands start checked. Click a held row's checkbox and it stays unticked: a one-line tip says which key to click, for example "Write commands aren't allowed yet: click Write below to allow them." (with Auto-approve on it adds "; they'll then run unasked while Auto-approve is on"), and that key in the strip below glows twice (a still glow while the tip shows, if Windows has animations off). On a panel too narrow to show the key, the tip asks you to widen the panel first. The list has no keyboard way to tick a row
- **Actions** — **Deny all** rejects every row; **Run N selected** executes the checked rows (disabled when nothing is checked)
- **Finished cards fold** — once every command of a card has reached a final state (ran, denied, not run, unfinished, skipped), the card folds to one row: a chevron, "N commands" ("1 command" for a single one) and the counts in dim text, for example "· 3 ran" or "· 1 ran, 1 unfinished, 2 not run" (in the warning colour when anything is unfinished, not run or held). Click the row to expand the rows exactly as they were, with the same row kept above them; click it again to fold. A card with any command still pending, queued, running or awaiting approval stays in full and never folds

A card never blocks the input — keep chatting, ask something else, or just scroll past it, and it stays right there, pending, for as long as the session lasts (a `run_command` card, see [Commands as Tool Calls](#commands-as-tool-calls), also ends when you send a message). Every reply that suggests commands gets its own card, so more than one can be pending at once; acting on one (or letting its approved commands finish running) never touches any other. Sending is only held up while a reply is actually streaming in or the dispatcher is mid-run sending an already-approved batch.

With **Auto-approve** on, rows at or below the level are approved and start running the moment they arrive — the card just shows them as executing instead of waiting for a click. One command that waits for you (one that opens a network share always does) or is held above the level makes the whole card wait: nothing on it runs until you click **Run N selected** or **Deny all**. A held command still runs only after you raise the level; a quoted one does not make a card wait. After 3 unattended rounds in a row the next batch pauses and waits for a click on its card; the button stays on. Approved commands are sent one at a time: each one waits for the terminal to return to a shell prompt before the next is typed, so a command that stops at a password or confirmation prompt simply holds the queue instead of racing ahead. The dispatcher treats a line ending in `$`, `#`, `%` or `>` as a shell prompt, so a REPL or a running program whose line ends that way can receive the next approved command. Once the last command's prompt has returned, the AI automatically reads the updated terminal output and continues the conversation, reporting results or running additional commands as needed; if another card's commands are waiting to run, they start the moment that continuation finishes. Commands are never sent while a reply is still streaming in: a card you run while a reply is still streaming waits, and its commands start when the reply ends.

A command you approve goes to the connection it was approved in, never to a later one: after a reconnect the host, the folder or the user may be another. When a connection ends, in the tab on screen or in another one, every approved command not yet sent shows as not run, with the line "[session ended -- remaining commands cancelled]", and the AI is told with its next request. A card on which nothing was approved yet stays, and runs in the connection you click **Run** in; one with an approved command ends as a whole, its undecided rows too. With **Auto-approve** on, commands that go back to before a reconnect wait on their card for your **Run**: a reply to a question you asked before it, and the reply to the request Nutshell sends by itself after a batch the reconnect cut short. A reply that arrives while nothing is connected does not wait: what Auto-approve takes of it shows as not run.

#### Tool Calls

Tools work with Anthropic, OpenAI, DeepSeek and Moonshot (Kimi); the gate below applies to every provider that has them. Gemini and a Custom endpoint get tools only with **Commands as tool calls** set to On, see [Commands as Tool Calls](#commands-as-tool-calls). Moonshot requests carry an output limit of 16384 tokens (half the context window for the small moonshot-v1-8k and -32k), and Kimi's reasoning travels back with its tool calls as its thinking models require. If a provider ends a reply at its output limit, the thread shows "reply cut off at the provider's output limit".

The tools are `read_debug_log` (while debugging is on), `get_settings` and `change_settings` (see [Changing settings](#changing-settings)) and `run_command` (see [Commands as Tool Calls](#commands-as-tool-calls)). The first two only read and run at once. A settings change may ask first, on a card with **Don't apply** and **Apply**, and the AI waits for your answer.

There is no web search or web fetch tool. When a task needs something from the internet, the AI writes a terminal command for it (`curl`, or `Invoke-RestMethod` in PowerShell); on a device that has no such command it says so and asks you to paste the text. It is an ordinary command: it is classified, shows on a command card and follows **Allowed** and **Auto-approve** like any other.

- **Auto-approve** — with Auto-approve on at **Sensitive** or above, a settings change that neither lets the AI do more nor is just look and feel, in the tab you are looking at, runs without asking, until the automatic-tool-round cap below; one from a background tab always asks. With Auto-approve off, or on at **Read**, it asks. Look and feel changes at once either way. The **Allowed** ceiling never holds or blocks a tool call. After N automatic tool rounds in a row (Settings > AI assistant > Behaviour, **Automatic tool rounds**, default 3, 1–20) the next one asks again; a typed message or a click on **Apply** resets the count
- **Waiting** — Stop, Retry and closing the tab release a waiting call. A card expires after the **Approval timeout** (default 60 s, 0 = never, **Settings > AI assistant > Behaviour**, 15 to 3600 s), then reads "expired, not run". A change applies to cards shown after you Save; a card already waiting keeps its timeout

#### Changing settings

With **Let the AI change settings** on (Settings > AI assistant > Behaviour), the AI can read your settings and change them when you ask ("make the font bigger", "switch to the light theme"). It never sees a key or a password.

- **Look and feel** — font, colours and the like change at once and are saved, and a row under the reply says what changed, with an **Undo** button. Other changes follow the tool approval rules above and may ask
- **Anything that lets the AI do more asks first** — a card headed "settings change" with **Don't apply** and **Apply**, in the warning colour. That covers the approval level, Auto-approve (the default and this session's), the AI model, turning on logging, voice and who reads replies aloud, and auto-connect: turning auto-connect on always asks, and so does choosing which session it connects
- **Undo** puts each setting back, once, only if it still holds the value the AI set; a setting you changed since is left alone and named. An Undo that would let the AI do more asks the same way, in the same themed dialog. Undo is your own click putting an earlier state back, so it still works with the switch off; it is kept for this session only (also across a tab switch, not across a restart) and is not offered while the Settings window is open
- **Never reachable** — API keys and passwords, the provider and its address, the AI's own instructions, and the two switches **Enable AI assistant** and **Let the AI change settings**. Only you can change those, in Settings
- It cannot change anything while the Settings window is open, and turning the switch off removes the tools at once

#### Commands as Tool Calls

With **Commands as tool calls** (Settings > AI assistant > Provider) On, the assistant runs terminal commands through a `run_command` tool instead of `[EXEC]` markers in its reply. Each call is an ordinary command card, with the same rows, risk tags, chips and summary line as an `[EXEC]` card, under the same rules: the **Allowed** ceiling holds or blocks it, a command that exposes secrets says so on its row, and **Auto-approve** and its 3-round pause work as described under [Command Execution](#command-execution). A reply can carry up to 16 commands, which land in one card. The card never expires: the **Approval timeout** is for tool cards (a settings change) and does not apply to it, so it waits for Run, Deny, Stop or New Chat. When all its commands are finished it folds to one "N commands" row like an `[EXEC]` card (see [Command Execution](#command-execution)). Unlike an `[EXEC]` card, a `run_command` card also ends when you send a message: its commands that were not decided are not run, they read "not run (the user sent a new message instead)", and the assistant is told so.

- **Which providers** — **Automatic** is On for Anthropic, OpenAI and Moonshot and Off for DeepSeek, Gemini and Custom, whose tool calls are written from their documentation and not yet verified against the live services. **On** enables the tool for any provider, and for Gemini and Custom it also brings the other tools (`get_settings` and `change_settings` while **Let the AI change settings** is on, and `read_debug_log` while debugging is on); with a Custom endpoint, On tells Nutshell the endpoint accepts the OpenAI `tools` field, and a server that silently ignores tools then leaves the assistant unable to run anything. **Off** keeps `[EXEC]` markers. If the provider rejects a request that carried the tool (HTTP 400 or 422) with an error that mentions tools, functions or reasoning_content, a row under the error says to set the option to Off
- **`[EXEC]` markers** — in a conversation where the tool is on, a marker in a reply is shown "quoted, not run" and never runs; a command comes only from a `run_command` call
- **Output** — the output of each command goes back to the assistant as data. Each command keeps up to 16 KiB (the first three quarters and the last quarter, with a marker where the middle was cut); when a reply has more than four commands they share 64 KiB, so each gets less. A prompt that changed while the command ran (a new host after `ssh`, a REPL after `python3`) is included as the last line of the output, so the assistant can see it. Older output is dropped to save room: only the two most recent rounds of commands keep theirs, and an older command stays in the conversation with a note that it ran
- **No new request without your action** — Stop, **Deny all**, and a reply in which no command could run (all refused or held, or the session had ended) start no new request, nor does a card cut short because the session ended; the results are kept and go with your next typed message. A card you Run, or one Auto-approve ran, continues the conversation when its commands finish, as an `[EXEC]` card does, and also when it ends early because the session, still connected, did not take a command, or because Nutshell could not tell that the prompt was free
- **A full conversation** — a conversation that cannot hold another message refuses a typed message in every case: the text stays in the input box and a row says "[conversation full: your message was not sent; start a New Chat]". A reply it cannot store is shown with "[reply not stored: conversation full; start a New Chat]", and a Nutshell note it cannot store shows a row too
- **Switching tabs** — a reply that was answered without a card (no command could run) keeps its status row when you switch away and back, and the rows of the last 16 finished, stopped or cancelled cards come back with their chips (a command Nutshell stopped waiting for reads "unfinished"), folded to one "N commands" row each until you click to expand it
- **Save chat** — the saved text lists each command as `$ command`, followed by its output block

#### How Commands Are Classified

Every command the AI proposes is classified before it can run, and the result drives all three
of: the risk tag on the card, whether the policy allows it at all, and whether Auto-approve
runs it without asking. The four categories are the four stops on the policy scale, in that order.

| Category | Meaning | Examples |
|----------|---------|----------|
| **READ** | Provably read-only — it matched an explicit rule saying so | `ls -la`, `show ip route`, `systemctl status nginx`, `apt list`, `kubectl get pods` |
| **SENSITIVE** | Two kinds of command: those that expose secrets, and those Nutshell cannot identify (unknown commands: they might read, they might wipe the disk) | exposes secrets: `cat ~/.ssh/id_rsa`, `printenv`, `show running-config`. Cannot be identified: a local script, an unusual tool, a vendor command Nutshell hasn't been taught |
| **WRITE** | Changes state, recoverable with another command | `mv`, `apt install`, `configure terminal`, `docker restart` |
| **CRITICAL** | Outage, data loss or lock-out | `rm -rf`, `reload`, `write erase`, `commit`, `no username admin`, `kubectl drain` |

**SENSITIVE also covers unknown commands.** "I don't recognise this" is a different claim from
"this writes", and it is the honest one for a command no rule matched. Such a command shares a stop
with the ones that expose secrets, one above Read: with the ceiling at **Read** both are held back,
because nothing proved the one read-only and the other shows what should stay private. The level was
called Unknown before v1.3.57.

**Commands that expose secrets are called out.** A command that would print passwords, keys,
tokens, shell history or a configuration that holds them carries a line below it on its row,
"Exposes secrets: reads credentials", and is never below SENSITIVE, so the default Read level holds
it. Names, sizes and public files are not secret: in their plain form `ls ~/.ssh`,
`stat ~/.ssh/id_rsa`, `wc -c .env`, `cat ~/.ssh/id_rsa.pub` and `cat .env.example` are READ. A command
that the rules recognise as sending a secret to another host (`cat ~/.ssh/id_rsa | curl …`,
`$r = irm … -Body (gc .env)`, PAN-OS `scp export`) is at least WRITE, except a `curl` that only logs in
with a token, in a header such as `Authorization` or with `-u` or `--oauth2-bearer`, which is SENSITIVE.
A token here is a secret variable, or what a command that prints one token or password gives
(`gh auth token`, `pass show ci/github`). Where the rules recognise a private key, a `.env` file or
another secret file read into the header, the command is WRITE, and so is one that loads such a file
into a variable (`read T < ~/.ssh/id_rsa`, `$x = gc .env`), because the next command could send it without
naming it. The line stays on the row whether the
command waits, is held or has run. It does not ask by itself: with **Auto-approve** on at Sensitive or above these commands run like any other
at their level. Two kinds always ask: opening a Windows network share (`\\host\share`), because it
sends your Windows sign-in hash to that host, and a line with so many commands inside each other that
Nutshell stops reading it (when that is for the time it takes, the line is CRITICAL too). Files count by their name:
`passwords.txt`, `credentials.csv` and `deploy_key` are marked, `tokenizer.c` is not. Recognition is best effort: a
command that Nutshell does not know to expose secrets is not marked.

**A local shell is classified by its kind**, unless the profile's Platform is set, which wins. PowerShell and cmd sessions (and a custom command Nutshell does not recognise as bash) are locked to the strictest ruleset, the one an unresolved platform uses. A local bash (Git for Windows or MSYS2) uses the Linux rules.

**Classification is per-device.** A profile's **Platform** decides which ruleset applies, since
the same word means different things on different systems — `reload` reboots a Cisco switch,
`commit` applies a firewall policy on PAN-OS and Junos, `undo` removes configuration on Comware.
Ten CLI families are covered: Linux/Unix, Cisco IOS/IOS-XE, NX-OS and ASA, HP ProCurve and HPE
Comware, Aruba OS-CX and ArubaOS, PAN-OS, Junos, FortiOS, VyOS and RouterOS.

With **Auto-detect** (the default) Nutshell reads the login banner and first prompt. It only
resolves on a positive signal and never guesses between families that share a prompt shape —
`hostname#` belongs to six of them, and `user@host>` to both Junos and PAN-OS. Until it resolves,
and for good if it never does, the session classifies with the Linux rules plus an overlay of
verbs that are destructive on some network CLI and aren't Linux commands at all (`reload`,
`erase`, `commit`, `rollback`, `undo`, `request system …`), so an unrecognised switch can't slip
a reboot through as a READ command. The overlay only ever raises a command's category.

**A pipeline is classified segment by segment**, and Auto-approve runs it only when *every*
segment is at or below the level. `my-script | tee /etc/hosts` is both SENSITIVE
(Nutshell cannot identify `my-script`) and WRITE, so with the level on **Sensitive** it is held — the card shows it
as WRITE, the worst single category. A command inside a loop, an `if`, a group or a function counts as
it would alone. One that `docker exec`, `kubectl exec`, `ssh` or `sh -c` runs counts at least as much when
it is WRITE or CRITICAL. A pipe into a shell or another interpreter is CRITICAL whatever wrapper stands
before it, and so is a download run without a pipe, as in `bash <(curl …)` or `eval "$(curl …)"`.

#### Thought Process

When a reply carries reasoning, a **Thinking** row appears above the reply text: a chevron, the word "Thinking" (coloured by its mode), and a dimmed summary (`· 240 words` once finished, `· streaming…` while still arriving). It has four modes, and each mode has its own colour for the word "Thinking" so you can tell them apart at a glance (pastel text on the dark themes, dark text on a pastel pill on the light ones): **collapsed** (just the row, chevron pointing right), **compact** (the row plus a box of the last four lines of the reasoning), **extended** (the same, but the box holds the last 25 lines) and **open** (the whole reasoning in a box that grows up to 50 lines and then scrolls inside itself with a thin scrollbar). While a reply streams, a compact or extended box follows the newest text; if its text is longer than the box, the mouse wheel over it scrolls the box (there is no scrollbar), a scroll up holds your place and scrolling back to the bottom follows the stream again. In every other case the wheel scrolls the chat thread: over a finished reply's box, over a box whose text fits, and for 300 ms after you last scrolled the thread, so scrolling back through history never catches on a box. The open box takes the wheel whenever its text overflows, finished or not, and while the reply streams it follows the newest text as long as you're scrolled to its bottom, and stops following if you scroll up until you scroll back down. Changing mode keeps your place in the box; a row that was collapsed follows the tail when it opens. A compact or extended box shorter than its line count takes its own height. Click anywhere on the row to cycle collapsed, compact, extended, open, collapsed. The choice is global and sticky: it restyles every Thinking row and is saved in `nutshell.config`, so it survives a restart. Until you click, the default is **Automatic**: extended while a reply is streaming, collapsed once it has finished (a failed reply's row counts as finished; Stop removes a stopped reply's row). **AI assistant > Behaviour > Thinking display** sets it too (Automatic, Always collapsed, Always compact, Always open, Always extended); choosing Automatic is the way back to the default. Copy includes the reasoning text (all of it, not only the visible lines) when the row is compact, extended or open, and Save includes it when the idle mode under your choice is not collapsed. Replies with no reasoning show no row at all. `nutshell.exe --ui-demo=thinking`, `--ui-demo=thinking-compact`, `--ui-demo=thinking-extended` and `--ui-demo=thinking-open` preview the four modes without a live session.

#### Empty, No-Key, and No-Session States

The panel always opens, even with nothing to show yet — there's no longer a dialog that blocks it:

| State | When | What it offers |
|-------|------|-----------------|
| **Ask about this session** | A connected session with an empty conversation | Three suggestion chips ("What's using disk?", "Why did that fail?", "Summarise the log") — click one to send it as a prompt |
| **Add an API key to use the assistant** | No AI API key configured | An **Open Settings** button that jumps straight to AI assistant > Provider |
| **Connect to a session first** | No connected SSH session | An **Open Session Manager** button |

#### Per-Session Notes

Each saved session profile has an **AI Notes** field in the session manager. These notes are included in the AI's system prompt for that session, giving it context about the server (e.g. "This is the production database server, be cautious with write operations").

Global **System instructions** (Settings > AI assistant > Behaviour) are included in every conversation across all sessions. A session's AI Notes are sent after them, under "About this server:", so they add detail for one server.

### Session Logging

A session writes a log file with ANSI escape codes stripped (plain text only). Start it for one tab with **File > Start Logging** (stop with **Stop Logging**) or by clicking the tab's **[L]** button. Setting `"logging_enabled": true` in `nutshell.config` starts a log for every session as it connects; Settings has no control for it. If the log file cannot be opened (an unwritable folder, say), the connection goes ahead and a yellow line in the terminal says so.

- Log files are named `<Log Name Format>_<name>.log` under the configured Log Directory — `<name>` is the session's profile name, falling back to its host. Log Name Format is a strftime format string (default: `%Y-%m-%d_%H-%M-%S`, e.g. `2026-09-07_14-30-00_myserver.log`). An empty or invalid format falls back to the default.
- The **[L]** button on a tab is green while that tab is logging and grey otherwise; click it to start or stop the log for that tab
- Logging status is also shown in tab tooltips
- If a log that is being written cannot be written any more (a full disk, an unplugged drive), a **Session Log** notice says so, names the tab, gives the system's reason and warns that the log may be incomplete. It is shown once for each log; logs that fail together share one notice. It waits until no other dialog is open and you have paused typing for a moment. Logging stays on, in case space comes back
- A log file or log folder that Nutshell creates (session, debug and issue logs) is readable only by you, SYSTEM and Administrators; one that already exists keeps its permissions, and FAT and exFAT drives have none to set. A copy of a log takes the permissions of the folder it is put in; a log moved on the same drive keeps its own

### Analysing an issue with AI

Nutshell can keep a debug log that an AI can read, so you can ask what went wrong instead of reconstructing it.

1. Turn on **Settings > Debugging > Enable debugging** and leave it on; the defaults cost almost nothing.
2. When something looks wrong, press **Ctrl+Shift+M** (or **Help > Mark Issue**) *before* clicking or resizing. Nutshell silently records the state of every tab and the last few minutes of detail, and flashes a short confirmation in the window title.
3. The logs are written to `logs\` beside `nutshell.exe` (or the folder set in Settings). `FORMAT.txt` in that folder describes the file format, levels and categories.
4. Ask AI Assist "read the debug log around the last issue". It uses the `read_debug_log` tool, which works only while debugging is on, and the log text it reads is sent to your AI provider.
5. Or give the folder to a Claude Code session: "Read `FORMAT.txt` and the newest `nutshell-*.issue*.log` in `C:\Tools\nutshell\logs` and tell me what happened."

Passwords, passphrases and keys are never logged, and neither are keystrokes or pastes as such. Terminal text, commands, chat and host names appear only if you tick **Include terminal content** (off by default); the terminal text then includes the shell's echo of the commands you type, so keep secrets off the command line while it is on, and a screenshot is saved only if you tick **Save a screenshot with each issue mark** (also off). Check a log before you share it.

### Security

- **Passwords and API keys** are encrypted at rest in `nutshell.config` with Windows DPAPI (`CryptProtectData`), tied to the current Windows user and machine — not a portable key. The rest of the config (settings, hostnames, etc.) still travels freely with the file; only the secret fields are locked down. A config moved to another PC or user account loses just its stored passwords/API key (you are prompted to re-enter them, as if none were saved) — the original encrypted value is kept untouched in the file in case it comes back to its original PC/user, and is only replaced once you enter a new one. Configs from before this change (AES-256-GCM with a PBKDF2-SHA256 derived key) are decrypted and migrated to DPAPI automatically the first time they load.
- **Host key verification** follows a Trust-On-First-Use (TOFU) model. Known hosts are stored at `%APPDATA%\sshclient\known_hosts`. A mismatch triggers a warning dialog (possible man-in-the-middle)
- **SSH key passphrases** are cached in memory only for the duration of the session and securely zeroed on close
- **Reporting a vulnerability** — see [SECURITY.md](SECURITY.md)
- **Threat model** — what Nutshell assumes and what it does not protect against:
  - The remote host and everything it prints are untrusted. Terminal output can carry text meant to steer the AI, which is why every command is classified and, unless you turn on Auto-approve, waits for your click.
  - The AI provider receives the last N terminal lines (the **Max terminal lines** setting) and anything the assistant reads: the debug log, its own settings and, with **Commands as tool calls** On, the output of every command it runs (up to 16 KiB each). Keep secrets off the screen while AI Assist is in use.
  - With **Auto-approve** on at Sensitive or higher, the AI can read credentials without asking: private keys, `.env` files, the environment, a device's running configuration. Their contents go to the AI provider like any other output. The row says "Exposes secrets", but by then the command has run. Leave Auto-approve off, or at Read, where that matters.
  - The AI has no web tool, but a command it suggests can reach the network (`curl` and the like) and send text from the session. Such a command goes through the same card and **Auto-approve** rules as any other: read it before you click **Run**.
  - A local shell runs with your Windows privileges, and so does anything the assistant runs in it.
  - A local shell set to **Administrator** runs with full administrator rights, but Nutshell's own window does not. Another program running under your account can send keys to that window, and so to the administrator shell. `sudo` for Windows has the same limit. Close the tab when you are done. Such a program could also replace a `nutshell.exe` kept in a folder it can write to, before you next say Yes; a folder only administrators can change prevents that.
  - `nutshell.config` kept in a shared folder exposes its non-secret fields (hosts, usernames, settings) to everyone who can read it. The secrets stay DPAPI-locked.

### Keyboard Shortcuts

The same list is in the app under **Help > Keyboard Shortcuts**. The tables
below are generated from `src/core/shortcuts.c`, and `make test` fails if the
two disagree: change the table, then regenerate this block (the recipe is in
`tests/test_shortcuts.c`).

<!-- shortcuts:begin -->

#### Sessions and tabs

| Shortcut | Action | Note |
| --- | --- | --- |
| **Ctrl+Shift+T** | New session (opens the Session Manager) | |
| **Ctrl+Shift+W** | Close the active tab | |
| **Ctrl+Tab, Ctrl+Shift+Tab** | Next tab, previous tab | |
| **Alt+F4** | Exit | |
| **Alt** | Open the menu bar | |
| **Alt+Space** | Open the system menu | |

#### Copy, paste and selection

| Shortcut | Action | Note |
| --- | --- | --- |
| **Ctrl+Shift+C** | Copy the selection | |
| **Ctrl+C** | Interrupt (^C); never copies | |
| **Ctrl+V** | Paste | a confirmation first when Settings says so; Enter confirms |
| **Ctrl+Shift+V, Shift+Insert** | Paste, as Ctrl+V | |
| **Edit > Select All** | Select everything held and copy it | Ctrl+A goes to the shell |

#### Scrolling and zoom

| Shortcut | Action | Note |
| --- | --- | --- |
| **Shift+PgUp** | History up a page | |
| **Shift+PgDn** | History down a page | |
| **PgUp** | History up a page; vim and less get it | |
| **PgDn** | History down a page; vim and less get it | |
| **Ctrl+PgUp, Ctrl+PgDn** | Sent to the program, always | |
| **Ctrl+=, Ctrl+-, Ctrl+0** | Zoom the terminal font in, out, reset to 10 pt | US layout |

#### Keys the terminal sends to the shell

| Shortcut | Action | Note |
| --- | --- | --- |
| **Ctrl+Space** | NUL (0x00) | |
| **Shift+Tab** | Back-tab | |
| **Ctrl+Arrows, Ctrl+Home, Ctrl+End** | Sent with the modifier | |
| **Alt+key** | ESC, then the key | with no live session: the menu |
| **Ctrl+Alt+letter** | ESC, then the control byte | unless the layout makes it a character |
| **F10, Shift+F10** | Sent to the shell, not the menu | F10 with no live session: the menu |
| **Backspace** | DEL; with Ctrl, BS over SSH or telnet | |
| **Edit > Send Key** | Send the next key raw, or with Alt | |

#### AI Assist panel

| Shortcut | Action | Note |
| --- | --- | --- |
| **Ctrl+Shift+Space** | Show or hide the panel | |
| **Enter** | Send | while a reply streams or commands run: stop them |
| **Shift+Enter** | New line | |
| **Ctrl+V** | Paste text, or attach an image from the clipboard | |
| **Ctrl+=, Ctrl+-, Ctrl+0** | Zoom the chat in, out or reset | US layout |
| **Ctrl+C** | Copy the selected text | conversation list focused |
| **Ctrl+A** | Select all messages | list focused |
| **Esc** | Clear the selection | list focused |
| **Right Shift** | Talk to the assistant: press, speak, press again (in Conversation mode, press to start and end a conversation, or to stop a spoken reply) | Voice on; key in Settings > Voice |
| **Esc** | Cancel a voice recording, stop a spoken reply or end a conversation | AI panel focused |
| **PgUp, PgDn, Home, End, Up, Down** | Scroll the conversation | list focused |

#### Window and help

| Shortcut | Action | Note |
| --- | --- | --- |
| **F11** | Fullscreen | |
| **Ctrl+Shift+M** | Mark an issue in the debug log | |
| **Esc, Enter** | Close a dialog | most dialogs |
| **Help > Keyboard Shortcuts** | This sheet | |

#### Mouse

| Shortcut | Action | Note |
| --- | --- | --- |
| **Drag** | Select and copy; Shift/middle-click extends | when no program has the mouse, or with Shift |
| **Double-click** | Select a word | |
| **Triple-click** | Select a line | a fourth click starts over |
| **Drag past the edge** | Scroll while selecting | |
| **Right-click** | Paste, as Ctrl+V (hold; see Settings) | when no program has the mouse, or with Shift |
| **Wheel** | Scroll three lines | when no program has the mouse, or with Shift |
| **Shift+drag, click, wheel** | Select, paste, scroll when a program has it | |
| **Wheel in less, man** | Nothing by default (see Settings) | |
| **Ctrl+Wheel** | Zoom the terminal font | |
| **Drag in the AI panel** | Select text | nothing copied until Ctrl+C |
| **Double-click in the AI panel** | Select a word | |
| **Triple-click in the AI panel** | Select a line | |
| **Right-click in the AI panel** | Copy, Select all, Paste into message | |

<!-- shortcuts:end -->

---

## Local shell

Nutshell can open a shell **on the machine it is running on**, with no SSH
host involved: the same window, the same terminal, the same AI assistant,
driving a shell on your own PC (PowerShell by default). Start one with

```
nutshell.exe --local
```

or pick **Local shell** in the Session Manager's **Type** dropdown and press
Connect. A saved profile named "Local shell" is added at the top of the
session list the first time this version starts, so it is also available as
an autoconnect target or as `-sn "Local shell"`. It is an ordinary profile:
rename it or edit it like any other. Nutshell adds it again at every start when no
local profile exists, so deleting it lasts only until the next start.

### Which shell it runs

Only shells actually installed on the PC are ever offered — there is no
bundled or downloaded shell any more (busybox support was removed
2026-09-24; see "Upgrading and downgrading" below). Resolved at session
start, first match wins:

1. the **Shell** field in the profile, if you set one — a full command line,
   used verbatim (see "Custom shell commands" below);
2. **PowerShell 7** — `%ProgramFiles%\PowerShell\7\pwsh.exe`;
3. **Windows PowerShell** — `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe`;
4. **Git for Windows** bash (`HKLM\SOFTWARE\GitForWindows\InstallPath`, else `%ProgramFiles%\Git\bin\bash.exe`);
5. **MSYS2** bash at `C:\msys64\usr\bin\bash.exe`;
6. **cmd.exe** at `%SystemRoot%\System32\cmd.exe`.

cmd.exe is part of every live Windows install, so step 6 is effectively a
guarantee: the "no shell found" message is only ever seen if `%SystemRoot%`
itself can't be read. The Session Manager's **Shell** field is an editable
dropdown listing "Automatic (⟨whatever step 2-6 currently picks⟩)" plus every
shell steps 2-6 actually found on this PC — pick one to fill in its full
command line, or leave it blank/on Automatic, or type any other command line
by hand.

The shell is always given `TERM=xterm-256color` and `NUTSHELL=<version>`.
`HOME=%USERPROFILE%`, `SHELL`, its own directory prepended to `PATH`, and (for
MSYS2 only) `MSYSTEM=MSYS` are added *only* for the two bash kinds (Git for
Windows, MSYS2) — PowerShell and cmd.exe get none of those, they mean nothing
there. Nothing is ever removed from your environment, so `git`, `python` and
the rest keep working. It starts in `%USERPROFILE%`.

### Custom shell commands

A custom **Shell** command whose executable is a bare name with no path
(`powershell.exe`, not `C:\...\powershell.exe`) is resolved to an absolute
path before it is ever run — searching only `%SystemRoot%\System32`,
`%SystemRoot%` itself, and absolute (never relative) `PATH` entries, the same
places Windows would eventually find it, but *never* the folder `nutshell.exe`
is running from and never the current directory. That is deliberate: letting
Windows' own default search run would try those two locations first, so a
malicious file dropped next to `nutshell.exe` under a well-known shell's name
would run instead of the real one. If the name can't be found there, the
session refuses to start rather than guess. A command that already names a
path (custom or one of the detected entries above) is unaffected.

### Running it as administrator

In the Session Manager, set **Run as** to **Administrator** and press Save. The
setting stays with the session, however you open it: a double-click, `-sn`,
connecting at startup or a reconnect. Such a session has a shield and the word
**Admin** in the session list, and a shield on its tab.

- Windows asks for permission each time the tab opens or reconnects. It names
  `nutshell.exe`, with an unknown publisher because the exe is not signed. "Show
  more details" shows the program it will run. After **No** the tab says so; click its
  status dot to try again.
- Only that shell is raised. Nutshell and its other tabs keep normal rights. A
  second `nutshell.exe` runs in Task Manager for as long as the tab is open.
- When Nutshell itself was started as administrator, Windows does not ask, and
  every local shell has administrator rights, also one set to Normal. Their tabs
  all have the shield.
- **Auto-approve** starts off in such a tab, whatever the default in
  Settings is. You can still turn it on for that tab.

### Safety

The AI assistant drives a local session exactly as it drives an SSH one, and
the command classifier does not know the difference — **`rm -rf` now runs on
your own disk**. The approval cards and auto-approve levels work the same
way; set them with that in mind.

### Upgrading and downgrading

The profile's `kind` and `shell` keys are new in v1.2.1. Opening the same
`nutshell.config` with v1.1.x or earlier and saving will **drop them**, which
turns a local profile back into an empty SSH one. Versions before v1.3.52 drop `run_as_admin` the same way, so an administrator session goes back to Normal. A telnet profile becomes an SSH profile the same way. Keep a copy of the config
if you need to move between versions.

The AI level Sensitive was called Unknown before v1.3.57, and `ai_policy_default` in the config stores its name.
This version reads both words. An older one does not know `sensitive`: it starts new sessions at the default,
**Allowed** at Read with Auto-approve off, and writes that back when it saves.

## Telnet

Some devices — old switches, console servers, lab gear — only speak telnet.
Pick **Telnet** in the Session Manager's **Type** dropdown, fill in Host, Port
(default 23), User, Password and Platform, and press Connect. The terminal, the
tab strip, logging and the AI assistant work as they do for SSH.

**Telnet is not encrypted.** Everything you type, including the password, and
everything the device sends crosses the network in clear text. The tab says so
when it connects: `Connected to host:port (telnet — not encrypted)`. Use it on
networks you trust, and prefer SSH wherever the device offers it.

### Auto-login

Whether Nutshell logs in for you depends on what the profile holds:

- **A username or a saved password** arms auto-login. Nutshell watches the
  device's output for a login prompt (`login:`, `username:`, `user name:` or
  `user:`) and sends the username, then for a password prompt (`password:` or
  `passcode:`) and sends the password. The password is sent only into a prompt
  it recognises, never blind and never on a timer.
- **Neither** makes the tab a plain **port check**: Nutshell connects, shows
  what the device sends and types what you type, and sends nothing of its own.
  Until the device says it will echo, Nutshell echoes your typing locally;
  the only options it negotiates are the ones a terminal needs (window size,
  terminal type).

Auto-login switches itself off, for the rest of the connection, when any of
these happens:

- you type anything yourself;
- a device prompt (`>`, `#` or `$`) appears;
- the password has been sent;
- a second login prompt appears (the first attempt failed — Nutshell does not
  retry and so cannot lock the account);
- 20 seconds pass with no prompt.

### The password box

A telnet profile with a username but no saved password asks for it when the
device shows its password prompt, in a box naming the profile and host. It has
one password field (with the reveal button), a **Save password to this
profile** tick, OK and Cancel. Leave the tick off and the password is used for
this connection only: it is not written to `nutshell.config` and it is not kept
for a reconnect, so the box appears again next time. Cancel sends nothing. The
password is never written to the session log, the debug log or the AI context.

An SSH profile that uses password authentication but has no saved password asks
with the same box.

An SSH server that offers keyboard-interactive authentication (the method behind
one-time passwords, PAM and TACACS-style logins, and push approval) is asked
what it offers before Nutshell tries anything, and the methods are tried in
this order. With a saved password and both password and keyboard-interactive on
offer, the password method goes first and the login is silent, as it always
was; otherwise keyboard-interactive goes first. The server's own prompts are
shown one at a time, each in a box that carries the server's text (scrolling if
it is long) and a field that shows what you type only when the server says it
may be echoed. A saved password answers only a prompt that is plainly a
password prompt (`Password:`, `user@host's password:`), never a passcode,
one-time, verification, token, PIN, code, new-password or confirmation prompt
(nor a plain one under server text that names a token or a code), and only once
per connection; every other prompt goes to you. On such a
password prompt a password profile also shows the **Save password to this
profile** tick, as the box above does; a key profile never does. If the server
refuses a saved password you are asked once more. A push approval (a phone
prompt, say) has to come within a minute of your answer (typed, or sent from the
saved password), and the time you spend typing never counts against that. A failed login names the methods the server
offers. Authentication through an SSH agent or Pageant is not supported.

### When the connection fails

A failed connect is reported in the tab and no message box opens. A host that
answers but has nothing listening reads `Connection refused by host:port`; one
that does not answer within 4 seconds per address reads `Connection to
host:port timed out`. A name that does not resolve reads `Could not resolve
host <host>`, any other failure to connect reads `Could not connect
to host:port`, and a device that hangs up reads `Connection closed by host:port`.
SSH's network-silence timeout, idle disconnect and keepalive do not apply to
telnet tabs.

A connected SSH tab whose server stops answering says so. If you type or paste
and nothing at all comes back for 6 seconds, the tab shows its warning dot and
the tooltip reads `No response from the server for N s`; the dot clears the
moment anything arrives. After 20 seconds the session disconnects: the terminal
shows `[Connection timed out]` and the tab stays, marked disconnected. About 1.5
seconds after a keystroke goes unanswered Nutshell starts sending an SSH
keepalive every 2 seconds instead of every 30, and the server answers it even
when the program in the session prints nothing, so a password prompt or a long
silent command raises no warning. A paste the server is not accepting keeps the
stall warning instead, with no 20 second timeout. A session you have not typed
into still disconnects after 90 seconds without any traffic from the server.

Time the PC spent asleep does not count against a session. After a wake
Nutshell asks each SSH server for a sign of life every 2 seconds, and
disconnects a session only when 30 seconds pass without one.

Setting the PC's clock back does not count either. The SSH library sends no
keepalive until the clock is back where it was, so for that time Nutshell does
not take silence for a lost connection.

---

## Directory Structure

Selected files by area, not a full listing.

```
.
├── src/
│   ├── main.c                          # Entry point
│   ├── config/                         # Configuration & JSON
│   │   ├── config.h, profile.h         #   Settings and profile structs
│   │   ├── json_parser.c/.h            #   Recursive-descent JSON parser
│   │   ├── json_tokenizer.c/.h         #   JSON lexer with Unicode escapes
│   │   ├── loader.c                    #   Config load and migrations
│   │   ├── saver.c                     #   Config save (atomic)
│   │   ├── secrets.c                   #   Encrypted secret fields
│   │   ├── config_file.c               #   Config file reading, bad-file backups, fallback path
│   │   ├── config_model.c              #   Defaults, validation, settings keys, profile lookup
│   │   ├── config_internal.h           #   Private header shared by the five above
│   │   └── ssh_io.c/.h                 #   SSH I/O helpers
│   ├── core/                           # Portable logic (testable on Linux)
│   │   ├── ai_agentic.c/.h            #   Agentic loop state (iteration count, rate limits per message)
│   │   ├── ai_http.c/.h               #   AI HTTP interface
│   │   ├── ai_panel_layout.c/.h       #   AI panel geometry (header/thread/status line/composer, Thinking disclosure)
│   │   ├── ai_panel_states.c/.h       #   Copy for the panel's empty/no-key/no-session states
│   │   ├── ai_prompt.c/.h             #   Conversations, request building, response parsing
│   │   ├── ai_tools.c/.h              #   AI tool-call registry and dispatch
│   │   ├── app_font.c/.h              #   Font management and size snapping
│   │   ├── base64.c/.h                #   Base64 encoding (OpenSSL)
│   │   ├── chat_activity.c/.h         #   Activity indicator state machine
│   │   ├── chat_approval.c/.h         #   Per-batch command approval queue
│   │   ├── chat_copy.c/.h             #   Visible text of an AI-panel selection (what Ctrl+C copies)
│   │   ├── chat_exec.c/.h             #   [EXEC] segment split of an AI reply, shared by painter and copier
│   │   ├── chat_msg.c/.h              #   Chat message list with secure wipe
│   │   ├── cheatsheet_layout.c/.h     #   Keyboard shortcuts sheet layout (columns, scroll, placement; pure)
│   │   ├── cli_args.c/.h              #   Command-line flag parsing (--local, --ui-demo, --theme, -sn/-h/-nc/-l/-v/-?)
│   │   ├── cmd_batch.c/.h             #   Set of pending command-approval batches per AI session (up to 8)
│   │   ├── cmd_classify.c/.h          #   Command safety classification: entry points, platform names, top level
│   │   ├── cmd_classify_token.c       #   Words, tokens and the shell quoting models
│   │   ├── cmd_classify_shell.c       #   Substitutions, redirections, sh -c / eval / xargs
│   │   ├── cmd_classify_pipe.c        #   Whether a pipe feeds a shell or an interpreter
│   │   ├── cmd_classify_tables.c      #   Linux command tables and the flag lists of the read commands
│   │   ├── cmd_classify_args.c        #   Checks on the arguments of a Linux command (flags, sed, curl, find, wrappers)
│   │   ├── cmd_classify_forms.c       #   Forms of a reading command that write or run something: options, dry runs, script blocks
│   │   ├── cmd_classify_db.c          #   Database CLIs (mysql, psql, sqlite3, redis-cli, mongosh)
│   │   ├── cmd_classify_linux.c       #   One segment under the Linux rules
│   │   ├── cmd_classify_device.c      #   One segment under every other platform, and the shell floor of a device line
│   │   ├── cmd_classify_sens*.c       #   Secret reads: paths and variables, command rules, UNC paths, shell expansions, paths put together on the line, where a secret goes
│   │   ├── cmd_classify_internal.h    #   What the classifier's files share (private to them)
│   │   ├── cmd_detect.c/.h            #   Device-platform detection from the login banner and prompt
│   │   ├── reconnect_platform.c/.h    #   An edited platform applies on reconnect
│   │   ├── cmd_netrules.c/.h          #   Matcher for the network-device rule tables (word patterns to levels)
│   │   ├── cmd_netrules_*.c           #   The rule tables, one file per vendor (Cisco, Aruba, Palo Alto, Fortinet), compiled in
│   │   ├── cmd_policy.c/.h            #   Allowed level and Auto-approve policy per session
│   │   ├── connect_anim.c/.h          #   Connection animation dots
│   │   ├── display_buffer.c/.h        #   Display invalidation tracking
│   │   ├── dlog*.c/.h                 #   Runtime debug log: categories, levels, issue marks, rotation, queries
│   │   ├── edit_scroll.c/.h           #   Scroll math for text editors
│   │   ├── json_validate.c/.h         #   JSON string escaping for AI request bodies
│   │   ├── key_encode.c/.h            #   Keystroke to xterm byte sequences
│   │   ├── link_watch.c/.h            #   Is an SSH link alive: 90 s without a byte, and a fresh 30 s chance after the PC slept
│   │   ├── local_shell.c/.h           #   Local shell resolver and command line (pure; probes injected)
│   │   ├── admin_shell.c/.h           #   Administrator shell: helper command line and pipe frames (pure)
│   │   ├── private_file.c/.h          #   Log files and folders private to the current user
│   │   ├── log_format.c/.h            #   Log filename formatting (strftime)
│   │   ├── markdown.h                 #   Header-only markdown line classifier and inline parser
│   │   ├── md_table.c/.h              #   Markdown table parsing/column layout (pure; src/ui/md_render.c paints them)
│   │   ├── net_guard.c/.h             #   Strict URL parser, plain-http check and text escaping
│   │   ├── ns_hover.c/.h              #   Hover/hot-state tracker for painted controls
│   │   ├── ns_layout.c/.h             #   Pure layout geometry (buttons, cards, approval card + hit-test)
│   │   ├── ns_motion.c/.h             #   Easing curves and animation progress (one timer, all panels)
│   │   ├── ns_scale.c/.h              #   The one DPI-scaling helper (round-half-up, base 96)
│   │   ├── ns_type.c/.h               #   Spacing grid, radii, strokes, type ramp, font-slot key
│   │   ├── paste_filter.c/.h          #   Control-character stripping for pastes
│   │   ├── paste_preview.c/.h         #   Paste preview with size constraints
│   │   ├── pw_prompt_layout.c/.h      #   Geometry of the modal secret prompt (optional server-text box, label, field, save tick, buttons)
│   │   ├── run_command.c/.h           #   The run_command tool: parsing and result shaping
│   │   ├── secure_zero.h              #   Volatile memset for secrets
│   │   ├── selection.c/.h             #   Text selection (buffer-absolute: drag, word/line, staleness, copy)
│   │   ├── settings_layout.c/.h    #   Settings window layout (pages, panes, rows)
│   │   ├── shell_prompt.c/.h          #   Detects a shell waiting at a prompt (gates one-at-a-time dispatch)
│   │   ├── shortcuts.c/.h             #   Every shortcut, once: the sheet, the menu accelerators and README's block
│   │   ├── snap.c/.h                  #   Window grid snapping
│   │   ├── ssh_auth_plan.c/.h         #   Authentication plan: which method next, from what the server offers; password-prompt matcher and server-text sanitiser (pure)
│   │   ├── ssh_kbd.c/.h               #   Keyboard-interactive round: prompts, saved-password rule, answer wipe, timeout re-arm
│   │   ├── ssh_timeout.c/.h           #   Network-failure rail (link declared dead after a socket-silence threshold)
│   │   ├── stick_scroll.c/.h          #   Stick-to-bottom / smart-scroll decision logic for the chat list and terminal
│   │   ├── string_utils.c/.h          #   String helpers, ANSI stripping, UTF-8
│   │   ├── tab_manager.c/.h           #   Tab data model
│   │   ├── telnet_*.c/.h              #   Telnet protocol, auto-login, session and status text (pure)
│   │   ├── term_extract.c/.h          #   Terminal text extraction
│   │   ├── term_runs.c/.h             #   Splits a terminal row into runs of cells drawn together (wide pairs, combining marks)
│   │   ├── text_lines.c/.h            #   LF <-> CR LF for the message box
│   │   ├── text_runs.c/.h             #   Painted word geometry and the hit-test behind chat selection
│   │   ├── unicode_width.c/.h         #   Display width of a codepoint (0, 1 or 2 cells) from the generated table
│   │   ├── unicode_width_table.h      #   Generated width table (build-support/unicode/gen_width.py); do not edit
│   │   ├── theme.c/.h                 #   Color calculations (luminance, bg detection, per-role contrast)
│   │   ├── thinking_mode.c/.h         #   The Thinking row's modes and the Automatic rule
│   │   ├── tooltip.c/.h               #   Connection tooltip formatting
│   │   ├── ui_demo.c/.h               #   Deterministic demo-state builder for --ui-demo and the gallery
│   │   ├── ui_theme.c/.h              #   Theme system (4 schemes) + resolved design tokens (ThemeTokens)
│   │   ├── vector.c/.h                #   Dynamic array
│   │   ├── xmalloc.c/.h              #   Aborting allocator wrappers
│   │   └── zoom.c/.h                  #   Zoom level calculations
│   ├── crypto/                         # Cryptography
│   │   ├── crypto.c/.h                #   DPAPI-backed secret encrypt/decrypt; legacy AES-256-GCM decrypt for migration
│   │   └── crypto_dpapi.c/.h          #   DPAPI backend (real CryptProtectData/CryptUnprotectData, runtime-loaded; test-injectable)
│   ├── term/                           # Terminal emulator & SSH
│   │   ├── buffer.c                   #   Ring buffer management (scrollback, resize, reflow)
│   │   ├── parser.c                   #   VT100/ANSI escape sequence parser
│   │   ├── session_io.c/.h            #   Transport-neutral session I/O (SSH, telnet, local)
│   │   ├── term.c/.h                  #   Terminal structs, init, dirty tracking
│   │   ├── term_wide.c/.h             #   Two-cell characters and the per-row combining-mark store
│   │   ├── ssh_session.c/.h           #   SSH session lifecycle (connect, auth, disconnect)
│   │   ├── ssh_channel.c/.h           #   SSH channel I/O with timeout
│   │   ├── ssh_pty.c/.h              #   PTY allocation and resize
│   │   └── knownhosts.c/.h           #   TOFU host key verification
│   └── ui/                             # Win32 UI (excluded from test builds)
│       ├── window.c                   #   Main window: window procedure, creation, layout, message loop
│       ├── window_internal.h         #   Message ids, types, state and prototypes shared by the window files
│       ├── window_connect.c          #   SSH and telnet connect thread, its prompts, host key check, authentication
│       ├── window_session.c          #   Sessions and tabs, reconnect, local shells, writes to a session
│       ├── window_term.c             #   Repaint requests, grid size, scrollbar, zoom, caption
│       ├── window_keys.c             #   Keyboard input and the main window's chords
│       ├── window_mouse.c            #   Selection, right-click paste hold, mouse reporting, AI command bar tooltip
│       ├── window_paste.c            #   Paste, line by line on a timer
│       ├── window_ai.c               #   AI panel docking, settings tools' host, AI feature on and off
│       ├── window_settings.c         #   Config path, saved passwords, applying a Settings save
│       ├── window_demo.c             #   --ui-demo session and notices
│       ├── window_menu.c             #   Owner-drawn menu bar
│       ├── window_about.c            #   About window
│       ├── window_log.c              #   Session logs, Mark Issue, debug log folder
│       ├── ai_chat.c/.h              #   AI chat panel: window class, WndProc, public API
│       ├── ai_chat_internal.h        #   Types, constants and prototypes shared by the ai_chat files
│       ├── ai_chat_stream.c          #   SSE stream parser and background stream thread
│       ├── ai_chat_input.c           #   Message box subclass, text and image paste, scroll sync
│       ├── ai_chat_dispatch.c        #   Command batch resolution and prompt-gated dispatch tick
│       ├── ai_chat_send.c            #   Tool registry, stream lifecycle, user and continue turns
│       ├── ai_chat_status.c          #   Status line, policy control, context meter, sash
│       ├── ai_chat_view.c            #   Layout, panel state, busy indicator, display rebuild, zoom
│       ├── ai_http_win.c             #   WinHTTP streaming implementation
│       ├── chat_listview.c/.h        #   Chat message rendering, sticky scroll
│       ├── md_render.c/.h             #   Markdown and plain-text layout for the AI panel (records runs, draws the selection)
│       ├── clipboard.c/.h            #   Clipboard text and image access
│       ├── cmd_detail_dlg.c/.h       #   Command Details dialog for approval cards
│       ├── local_pty.c/.h            #   ConPTY backend for local shells
│       ├── admin_pty.c/.h            #   Administrator local shell: the raised helper and its pipe
│       ├── pw_prompt.c/.h            #   Modal password and keyboard-interactive prompt
│       ├── pw_reveal.c/.h            #   Hold-to-reveal eye on password fields
│       ├── telnet_io.c/.h            #   Telnet socket backend
│       ├── session_manager.c/.h       #   Session manager dialog
│       ├── settings.c, settings_dlg.h #   Settings dialog (paged, resizable)
│       ├── tabs.c/.h                  #   Double-buffered tab strip widget
│       ├── renderer.c/.h             #   Terminal cell renderer
│       ├── help_guide.c/.h           #   Help guide dialog
│       ├── cheatsheet_dlg.c/.h       #   Help > Keyboard Shortcuts sheet
│       ├── paste_dlg.c/.h            #   Paste confirmation dialog
│       ├── icons.c/.h                #   Built-in vector icon set (GDI+ paths; no icon-font dependency)
│       ├── resource.h                 #   Version macros and resource IDs
│       ├── themed_button.h           #   Themed button widget (paints via ns_draw_button)
│       ├── custom_scrollbar.h        #   Custom scrollbar widget
│       ├── dpi_util.h                #   DPI-aware layout helpers
│       ├── ns_draw.c/.h              #   The one drawing module (grown from ui_draw): chips, cards, buttons, focus rings
│       ├── ns_font.c/.h              #   Font cache keyed on (role, dpi, face); replaces per-call CreateFont
│       ├── ns_tokens.h               #   Read-only accessor for window.c's resolved ThemeTokens
│       ├── ns_reduced_motion.h       #   SPI_GETCLIENTAREAANIMATION reduced-motion flag
│       ├── ai_dock.h, ai_chat_testable.h, menubar_line.h, ui.h
│       ├── nutshell.rc, resource.rc   #   Windows resource scripts
│       └── fonts/                     #   Embedded Inter Regular + Bold TTF
├── tests/                              # Native unit tests (make test), Win32 tests (make wintest)
│   ├── test_ssh_auth_plan.c            #   Authentication plan: method order, retries, attempt cap, failure text
│   ├── test_ssh_kbd.c                  #   Keyboard-interactive rounds, prompt matcher, sanitiser, cancel path
│   ├── test_pw_prompt_layout.c         #   Prompt dialog geometry and LF/CRLF text conversion
│   ├── fuzz/                           #   libFuzzer targets and seed corpora (make fuzz)
│   ├── integration/                    #   PowerShell harness that drives nutshell.exe against a live host (manual)
│   ├── manual/                         #   Hand tools, never run by make test (paramiko keyboard-interactive server)
│   └── stubs/libssh2.h                 #   libssh2 stub for test builds without the real library
├── build-support/                      # Build helpers: delay-load import libraries, unicode/ (generator of the width table)
├── build/win/                          # Build output (nutshell.exe)
├── docs/                               # Specs, retrospectives, audit tags
├── .github/                            # Workflows (checks, quality, CodeQL, release) and scripts
├── images/                             # Application icon and assets
├── CLAUDE.md                           # AI assistant project conventions
├── LICENSE
└── Makefile                            # Cross-compile (MinGW) + native test builds
```

## Build Instructions

The Makefile supports two build hosts and picks the right one automatically.

### Windows host (MSYS2 MINGW64)

Install the toolchain and libraries once:

```bash
pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-make mingw-w64-x86_64-libssh2 \
          mingw-w64-x86_64-openssl mingw-w64-x86_64-zlib upx
```

Then, from a MINGW64 shell (or any shell with `C:\msys64\mingw64\bin` on PATH):

```bash
mingw32-make clean && mingw32-make release
```

Use `mingw32-make`, not the MSYS `make` — the latter breaks gcc's temp-file handling. The build links libssh2, OpenSSL and zlib statically, so the exe has no MSYS2 DLL dependencies.

The committed exe is built this way, with the library versions MSYS2 has at the time: OpenSSL 4.1.1, libssh2 1.11.1 and zlib 1.4 in v1.3.56. About and `nutshell.exe -v` print the versions built in (`OpenSSL <v>, libssh2 <v>, zlib <v>`).

### Linux host (cross-compile)

-   GCC (MinGW-w64) — `x86_64-w64-mingw32-gcc` for Windows cross-compile, native `gcc` for tests
-   `g++-mingw-w64-x86-64` — required by vcpkg even for C-only builds
-   Make, `upx` (`sudo apt install upx`)
-   `libssl-dev` (OpenSSL headers for the native `make test`); optionally `libssh2-1-dev` and `zlib1g-dev`, so the native build uses the real libssh2 instead of the test stub
-   cppcheck (static analysis; the `Lint` check pins 2.13)
-   `clang` (libFuzzer, for `make fuzz`; set `FUZZ_CC` if it is not on PATH as `clang`, `clang-18`, `clang-17` or `clang-16`)
-   vcpkg with the custom `x64-mingw-gcc-static` triplet for MinGW-targeted OpenSSL and libssh2 (see `~/vcpkg/custom-triplets/`). The commit pinned in `vcpkg.json` has libssh2 1.11.1, OpenSSL 3.6.1 and zlib 1.3.1

```bash
make clean && make release
```

### Targets

Always clean before building to ensure a full rebuild.

| Command | Purpose |
|---------|---------|
| `make clean && make release` | **Recommended** — optimised + UPX compressed (~3.4 MB) |
| `make` | The same `-Os -flto` stripped build as `release`, without the UPX step. It is not a debug build: there is no debug target and the exe has no symbols |
| `make test` | Run unit tests natively on the build host |
| `make -j test` | The same, incremental and parallel (one object per source under `build/test`) |
| `make test SAN=1` | The suite under AddressSanitizer, UBSan and LeakSanitizer (`build/test-san`, Linux only); ASan and LeakSanitizer fail the run, UBSan reports (`runtime error:`) print but do not, so grep the output; the `Sanitizers` check fails on any report |
| `make wintest` | The Win32-only tests (icons, the ConPTY local shell, the chat painter and selection, the debug log, the parser and buffer, and others), run directly on Windows or under Wine on Linux |
| `make lint` | Static analysis with cppcheck |
| `make lint-gate` | The cppcheck gate the `Lint` check runs |
| `make fuzz` / `make fuzz-run` / `make fuzz-long` | Build the libFuzzer targets; replay their seed corpora (what the `Fuzz` check runs); fuzz each target for `FUZZ_TIME` seconds (default 60; the weekly run) |
| `make clean` | Remove all build artefacts |

(On Windows substitute `mingw32-make` for `make`.)

Each test has a time limit (300 s, four times that under the sanitizers): one that hangs ends the run with a non-zero exit and its name. `NUTSHELL_TEST_TIMEOUT_S` sets another limit, `0` none (for a debugger).

Every pull request that changes code also builds the app on a hosted Windows runner, checks that the exe imports only system DLLs and runs `wintest` and `test` there (`.github/workflows/windows.yml`; not a required check).

### Memory Audit (Windows)

To run Dr. Memory on the Windows release build:

1.  Build the executable: `make`. The exe is stripped and there is no debug build target, so Dr. Memory reports addresses without symbols.
2.  Transfer `build/win/nutshell.exe` to a Windows machine.
3.  Run with Dr. Memory:
    ```cmd
    drmemory.exe -- nutshell.exe
    ```

## Development Guidelines

1.  **No External UI Libs**: Raw Win32 API only.
2.  **Memory Management**: Strict `malloc`/`free` discipline. Use `xmalloc` from `src/core/` — it aborts on OOM so callers treat the return as unconditionally valid.
3.  **TDD**: Create a test file in `tests/` before writing code in `src/`.
4.  **Static Analysis**: Run `make lint` before committing; it must report no errors or warnings. cppcheck enforces `constVariablePointer` — declare pointers as `const T *` whenever the pointee is not mutated.
5.  **No format-string vulnerabilities**: `DLOG()` takes a literal format string. Never pass text from the host, the user or the AI as the format.
6.  **String copying**: Always use `snprintf(dst, sizeof(dst), "%s", src)`. Never use `strcpy` or `strncpy`.
7.  **Secrets**: Use `secure_zero()` from `src/core/secure_zero.h` to wipe passwords and keys. Never use plain `memset` for sensitive data.

### Design system

Every colour, size, font, animation and hover state in `src/ui` comes from
one tested source in `src/core`/`src/ui`: `ns_tokens()` (resolved `ThemeTokens`)
for colour, `ns_scale`/`ns_type` for spacing and type, `ns_font` for fonts,
`ns_motion` for animation, `ns_hover` for hover state, and `ns_draw` for the
actual painting. Two native tests (`tests/test_ui_tokens.c`) gate this: a
`RGB(` literal outside `ns_draw.c`, or a local DPI-scale macro anywhere in
`src/ui`, fails `make test`. See
`docs/superpowers/specs/2026-09-07-design-system-foundation-design.md` for
the full design, and run `nutshell.exe --ui-demo=all` (or any of the individual states, including `thinking`, `thinking-compact`, `thinking-extended`, `thinking-open` and `origin`) to preview every themed panel without a live SSH session
— the same states the integration suite's `ui_gallery` case screenshots
across all four themes.
