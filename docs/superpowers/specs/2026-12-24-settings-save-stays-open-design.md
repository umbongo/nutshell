# Settings: Save stays open, Close asks

**Status**: approved 2026-12-24 (from a mockup of the four states)

## Why

Save closed the Settings window, so changing two things and looking at the
first meant opening it again. Cancel and the close box dropped changes without
a word.

## What the user sees

- **Save** applies and writes every page at once and the window stays open.
  It is greyed out until something differs from what was last saved, and again
  when a change is put back. Its greyed label is quieter than other disabled
  buttons' (3:1 on its face), so that on and off cannot be mixed up.
- **"Saved"**, with a tick, shows left of Save for 2.5 seconds after a save,
  or until the next change.
- **Close** replaces Cancel. With nothing unsaved it closes.
- **Closing with unsaved changes** (Close, the close box, Escape) asks "Save
  your changes?": Save, Don't save or Keep editing. Escape there means Keep
  editing.
- A new colour scheme or font shows in the Settings window too, at the save.
- Enter in a box saves. A held Enter or Escape acts once.

## Rules

- "Changed" compares what the pages would save with what they held when the
  window opened or last saved (`settings_same()`), and the text of the boxes
  whose entry can be refused. A refused entry turns Save on; the save then
  shows the value that was kept.
- A save goes through the main window's one apply function
  (`ui_settings_apply()`), which the AI's settings tool uses too. Closing
  applies nothing.
- When the file cannot be written the changes are in effect for this run, the
  notice says so, and Save stays on to try again.
- Answering No to "Turn off the AI assistant?" saves nothing. Answering No to
  the Critical and Auto-approve question puts the stored policy back on the
  page and saves the rest.
- The question is the shared notice dialog with an optional third button.

## Not chosen

- An Apply button beside Save and Cancel: three buttons, and Save would still
  close the window.
- Applying every change at once: half-typed keys and addresses would take
  effect.
