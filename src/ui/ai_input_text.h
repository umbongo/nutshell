/* src/ui/ai_input_text.h */
#ifndef NUTSHELL_AI_INPUT_TEXT_H
#define NUTSHELL_AI_INPUT_TEXT_H

/*
 * The AI message box is a Unicode EDIT (CreateWindowW(L"EDIT")). Every read,
 * write and paste of its text goes through these: UTF-8 outside, UTF-16
 * inside, so any character survives. A multiline EDIT breaks lines on CR LF
 * only, so a write turns each bare LF into CR LF and a read turns CR LF back
 * into LF. Win32 only.
 */

#include <windows.h>

/* The box's text as UTF-8, CR LF as LF. Heap (the caller frees it); NULL on
 * out of memory. */
char *ai_input_get_utf8(HWND edit);

/* Replace the whole text; LF is written as CR LF. 0, or -1 on failure. */
int ai_input_set_utf8(HWND edit, const char *utf8);

/* Replace the selection (the caret when nothing is selected) with utf8; LF
 * is written as CR LF. 0, or -1 on failure. */
int ai_input_replace_sel_utf8(HWND edit, const char *utf8);

/* The same, with the undo entry optional (live dictation passes 0). */
int ai_input_replace_sel_utf8_ex(HWND edit, const char *utf8, int can_undo);

/* Replace everything from character `from` to the end with utf8, no undo
 * entry. The text is converted first: on failure (-1) the selection is left
 * as it was. */
int ai_input_replace_from_utf8(HWND edit, size_t from, const char *utf8);

/* Paste the clipboard's CF_UNICODETEXT at the selection, bare LF as CR LF.
 * 0 when text was inserted, -1 when the clipboard held none. */
int ai_input_paste(HWND edit);

#endif /* NUTSHELL_AI_INPUT_TEXT_H */
