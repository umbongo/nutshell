# Voice: one provider and one key

**Status**: approved 2026-12-26 (the tickbox page, chosen from pictures of three designs)

## Why

The Voice page showed 18 settings and 4 buttons with one provider, 23 and 5
with two. Only the provider, its key and the talk key matter at the start.

## What the user sees

One provider hears the user and reads replies aloud. A second provider and key
appear only when a tickbox asks for them. Everything else has a default behind
"Show advanced settings".

**Service**

| Row | Notes |
|---|---|
| Enable voice | as today, with the "needs the AI assistant" note |
| Provider | Mistral, Google Gemini, OpenAI, Groq, Custom |
| Server address | Custom only, with the clear-text warning |
| API key, Check | empty and the same provider (and server) as the assistant: the assistant's key is used, and the box says so |
| where it goes | "Recordings, and replies you have read aloud, go to api.mistral.ai", or "Recordings go to ..." |
| key missing | a warning while voice is ticked and the provider has no key |
| Check's result | the status line |
| Use a different provider to read aloud | the tickbox |
| Read aloud with | ticked: Windows voice, then every speech provider |
| Reading server address (Custom), API key, Check, status, where it goes | ticked, and only when that provider needs a key of its own |
| Voice, Play | the Windows voices or the provider's voices, whichever reads |
| who reads | unticked, and the provider does not read aloud: "The Windows voice on this PC reads replies" |

**Talking**: When I finish speaking (Put my words in the message box; Send them
straight away; Hold a conversation), Talk key, Microphone with Test and the
meter, Show advanced settings.

**Advanced** (only the rows that apply): Language; Talk key works by (dictation);
start delay (dictation, Hold); Microphone gain; Speech-to-text model; Live text
model (OpenAI, Mistral); Reading model; Reading server address (a built-in
provider); Accent and style (a provider that takes one); Pause before sending,
Mute the microphone during replies and the ducking note (conversation).

The tickbox is not saved: the page opens without the advanced rows. Choosing
Custom ticks it, because a Custom server needs a model. A tick the page made
itself, and the user has not touched, goes when the provider stops being Custom.

Gone from the page: "Use current AI assistant", Speech, Mode, Send
automatically, Play sample and the four refresh buttons. No label is cut.

## Rules

### Which provider the page shows

The page is worked out from the saved fields. The one new config key,
`stt_api_key_for`, is written only beside a key that cannot be read here (see
Keys).

1. `voice_stt_use_ai` is on and the assistant can transcribe: the assistant's
   provider, key box empty. For Custom the address is the assistant's base URL.
2. The assistant cannot transcribe and no provider was set up (the stored one
   is `openai` with no key and no kept key), whether `voice_stt_use_ai` is on or
   off: Mistral, empty box.
3. Otherwise the stored provider, address and key.

The runtime picks the same way, in one core function (`voice_stt_source`): with
`voice_stt_use_ai` on, an assistant that cannot transcribe and a provider of the
user's own set up (Custom without a key included), that provider hears, as the
page shows and any save stores.

While voice is on in the file and the page as opened would store other voice
settings than the file holds, Save is on from the start.

While the page follows the assistant (cases 1 and 2, box and provider
untouched), changing the assistant's provider on its own page changes this one.

On save, an empty box with the assistant's provider (Custom: the same
normalised base) stores `voice_stt_use_ai = 1` and leaves the stored provider
and key alone. Anything else stores 0, the provider and the address. In case 2
with nothing chosen and no key, all of it is left as it was, so a later change
of assistant still works by itself.

The speech-to-text and live model boxes show the saved model for the saved
provider and the new provider's default for any other: a model is never carried
from one provider to another. A new Custom address keeps it.

Choosing by hand the provider the page opened with (or was last saved with)
restores what it opened with: following or not, the key box, Custom's address,
the model, and the tick while the user has not touched it. An assistant changed
meanwhile counts with its present values.

### Who reads

- *Same provider* is possible for Mistral, Gemini and Custom. Groq has no
  speech in Nutshell. OpenAI's speech models shut down on 2027-01-06, so it does
  not read by default either; it can still be chosen under the tickbox.
- Unticked: the same provider reads, or the Windows voice when it cannot.
- On opening, the box is ticked when what is saved differs from that. So two
  providers, a speech address on another host, and a saved Windows voice with a
  provider that could read all open ticked and filled in.
- **A saved Windows voice is never switched to a provider by itself.** Until the
  user touches the box or the list, changing the provider works the tick out
  again from the saved Windows voice.
- Voice never set up (off, everything at its default): opens unticked, so the
  provider reads. With a Custom assistant it opens ticked on Windows voice,
  because a Custom server may not have speech.
- Never set up means voice is off and every saved voice field but Enable voice
  and `voice_stt_use_ai` is at its default. v1.3.52 wrote `voice_stt_use_ai`
  off at any save when the assistant could not transcribe, so such a file with
  voice off and an assistant that can follows it, like a fresh one. With voice
  on, whatever the assistant, the file is in use (the Windows voice reads), so
  it keeps the Windows voice.
- So voice ticked in the open window and saved with no key stores the Windows
  voice, and the page then opens ticked on it.
- While voice is off and was never set up, a save leaves the provider and
  reading fields as they were.
- Case 2 with nothing chosen and voice ticked: a save leaves the reading fields
  as they were too, unless the reader tickbox is on. OpenAI chosen to read
  there stores `voice_stt_use_ai = 1`, so that it is read with its own key and
  not offered the missing key of the untouched default.
- A voice that was used with every default and then switched off looks the same
  as one never set up. The page names who reads before the user saves it on.

### Keys

- The speech-to-text key gets a binding, as the speech key has:
  `Settings.stt_api_key_for`, a provider id. It is sent only to
  that provider. This fixes the old fault where changing the provider sent the
  old provider's key to the new one.
- Changing the provider empties the box; changing back shows the saved key.
- A saved key goes only when the user types a new one or empties its box. A key
  kept unreadable counts too: a user edit of the box, even one that ends empty,
  lets the assistant's key be used, and the kept key is dropped at Save. When
  the provider changes and no key is typed, the old key stays in the file, bound
  to its provider.
- In the file: a key for the stored provider is written as before, so older
  versions read it. One kept for another provider is written
  `"<provider>\n<key>"` inside the encrypted value, the speech key's format.
  Loading a value with no binding binds it to the stored provider. v1.3.52
  sends a parked key's whole stored value, as it did with any wrong key.
- Custom is bound by its id, not its address, as the assistant's Custom key is.
- One provider hearing and reading on one address uses the hearing key. When
  there is none, a reading key bound to exactly that address is used.
- A key that cannot be decrypted on this PC is kept as it is, with its provider
  written beside it in `stt_api_key_for` (only then). When it decrypts again, a
  binding inside it wins, else that field, else the stored provider. v1.3.52
  forgets that field when it saves. While it is
  kept, `voice_stt_use_ai` does not change from 0 to 1 unless the box is touched.
  This holds for the blob's own provider only: a blob of another provider stays
  stored with it, and the assistant's key is used.
- A key or blob with no binding is bound to the stored id before an unknown id is
  replaced by the default.
- The text before a line break is a binding only when more than line breaks
  follows it (and, for this key, when it has the shape of a binding: 1 to 31 of
  `a-z`, `0-9`, `_` and `-`); else it is the key,
  without its trailing line breaks.
- Dictation, live text and conversation check for a key before recording:
  "Enter an API key for Mistral in Settings > Voice."

### An address that is not one

Unticked Custom with an address that does not normalise copies it as typed to the
reading address, so reading is refused and nothing goes to the old server.

### Built-in voice names

A built-in voice whose id says nothing shows in the list's "name · id" form
(Mistral's and ElevenLabs' seeds); the saved value stays the id.

### Check

One button per key. The first asks for the speech-to-text models and, when the
same key reads aloud, the voices and reading models. The second asks for the
voices and models of its own provider. Nothing is fetched without a click, and
both stay grey until voice has been saved on, as the refresh buttons were.

### Words

Messages stop saying "speech-to-text" and "AI speech" where the page no longer
does: "The voice key was refused (HTTP 401). Check it in Settings > Voice."

## Left alone

The talk key's behaviour, Escape, the microphone and speaker buttons, the
recording states, the AI settings tool's keys, and every stored field.

## Not chosen

- A list "Read replies with: Same provider, Windows voice, ..." in place of the
  tickbox: shorter to use, but everyone sees one more choice.
- The PC's voice by default with a tickbox for an AI voice: free, but robotic.
