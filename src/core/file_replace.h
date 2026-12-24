/* file_replace.h -- put a finished temp file in place of the real one, for the
 * saves that write beside the file and then rename (config, known hosts). */
#ifndef NUTSHELL_FILE_REPLACE_H
#define NUTSHELL_FILE_REPLACE_H

/* Renames tmp_path over path, which need not exist. Returns 0 when done, -1
 * when not: both files are then as they were, and the caller removes tmp_path.
 *
 * On Windows another program (a virus scanner, a backup, the search indexer)
 * may have either file open for a moment, and the rename is refused until it
 * lets go. That is tried again for up to about half a second, so a save can
 * take that long to fail. */
int file_replace(const char *tmp_path, const char *path);

#endif
