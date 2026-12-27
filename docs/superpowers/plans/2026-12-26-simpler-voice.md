# Plan: voice, one provider and one key

Spec: `docs/superpowers/specs/2026-12-26-simpler-voice-design.md`.
Branch `feat/simpler-voice`. The version is one above `main`'s at build time.

## Task 1: the portable part

- `stt_api_key_for` in `Settings`; load, save, validate, default, wipe, digest,
  `settings_same`; one accessor `voice_stt_key()` used by every sender; the
  key check before recording.
- `src/core/voice_page.{h,c}`: open (Settings to page view), apply (page choice
  to Settings), who can read, whose key, the three-way "finish speaking" map,
  the rows' conditions, and the "goes to" lines.
- The reworded messages.
- Tests first: every rule of the spec, each with its opposite.

## Task 2: the page

- `settings_pages`, `settings_help`, `settings.c`, `settings_vlist.c`,
  `resource.h`, the AI settings tool's labels, README, the harness.
- Tests first for the tables and help; screenshots of the real page for the rest.

## After

Final review, its fixes, hosted checks green, then the version bump, build,
Windows checks and the test log, in one commit.
