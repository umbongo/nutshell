# Voice: how fast replies are read

**Status**: approved 2026-12-28 ("Approve it")

The request (2026-12-28): "add an option in the settings to speed up and slow
down the the voice playback. include a means to test the speed to see if its
comfortable in the settings."

## What the user sees

One new row on Settings > Voice, directly under Voice, always shown (not behind
"Show advanced settings"), whichever voice reads:

    Voice   [ Hazel (UK)            v ] [ Play ]
    Speed   [ -----o--------------- ]   1.1x

- The app's own slider, as Microphone gain uses. Ten stops: 0.7x, 0.8x, 0.9x,
  Normal, 1.1x, 1.25x, 1.4x, 1.55x, 1.75x, 1.95x. Default Normal.
- Play reads its sample at the speed the slider shows, before Save. Pressing it
  again starts over at the new speed. No second button.
- The sample grows from "Hello. This is how replies will sound." (2 seconds) to
  about 8 seconds, because 2 seconds is too short to judge comfort. A
  provider's voice then costs about 100 more characters per press.
- The saved speed applies to every reply read aloud: Read aloud, and
  conversations. The app's own sounds are not touched.

## How the speed is made

| | How |
|---|---|
| Windows voice | its own rate setting, steps -3 to +6 |
| Every provider, and Custom | the app changes the speed as it plays, keeping the pitch |

Not the providers' own parameters (documentation read 2026-12-28):

- none: Mistral, Gemini (wording in the prompt only), Qwen (qwen3-tts-flash);
- ElevenLabs 0.7 to 1.2, and not on Eleven v3 or v4;
- Azure 0.5 to 2, MiniMax 0.5 to 2, Google Cloud 0.25 to 2, OpenAI and
  SiliconFlow 0.25 to 4. Custom servers: unknown, and may refuse the field.

So the same setting would do nothing on the default provider and differ on the
rest. One method in the app gives one speed everywhere, sends nothing new to a
provider, and does not depend on OpenAI's speech models, which its documentation
says shut down on 2027-01-06.

The stops are the Windows voice's own whole steps (3^(n/10)), because it takes
no value between them. Measured on this PC with Hazel: 0.72, 0.80, 0.90, 1,
1.11, 1.24, 1.39, 1.55, 1.73, 1.93. Zira runs up to 4% faster than that.

A trial of the app's method (overlap-add with a waveform match, about 100 lines
of C, no library) on both voices: the speed within 0.2% of what was asked, the
median pitch within 2.5% over the whole range, and about 0.7% of one processor
core or less. At Normal it is switched off and the sound is unchanged.

## Rules

- `voice_speed`, a whole percentage (70, 80, 90, 100, 110, 125, 140, 155, 175,
  195). Any other number goes to the nearest stop; not a number is 100.
- An old config without it reads at Normal. As for every new setting, it is
  added at the first start and named once in the upgrade notice.
- The speed is taken when a reply starts. A saved change stops a reply being
  read or a conversation, as every other voice setting does today.
- The place reached in a reply is counted in the provider's audio, before the
  speed change, so stopping, cutting in and resuming stay at the right word.
- Normal leaves the Windows voice at the rate the user set in Windows itself; the
  other stops are steps from that.
- The longer sample stops when Settings closes, so that it does not talk into a
  conversation that goes on then. Play with another Windows voice chosen while
  the sample still speaks starts over with that voice.
- Stop, a duck and the end of a reply act as promptly as now.
- The AI settings tool may read and set it, like the microphone gain.
- No new file, DLL, network call or device.

## Where

- `src/core/voice_speed.c`: the stops, labels, Windows steps (pure, tested).
- `src/core/voice_stretch.c`: the speed change, a stream in and out (pure,
  tested: length, pitch, silence, any block size gives the same bytes, ends).
- `voice_audio_win.c` between the play queue and the device; `voice_tts_win.c`
  sets the Windows rate; the Voice page, config, settings tool and help.

## Tests

Unit tests first for the two core files, config and page; `wintest` for the
render path and the Windows rate; harness cases for Settings and Voice. Needs
ears: whether 1.4x and up sounds clean with a real provider's voice.
