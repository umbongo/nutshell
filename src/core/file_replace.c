#include "file_replace.h"

#include <stdio.h>

#ifdef _WIN32
#include <windows.h>

#define REPLACE_TRIES   40
#define REPLACE_WAIT_MS 10

/* The two errors a rename gives while another program has a file open: access
 * denied for the file being replaced, sharing violation for the temp file.
 * A folder or a read-only file at path gives access denied as well, and no
 * wait changes that. */
static int held_for_now(DWORD err, const char *path)
{
    if (err == ERROR_SHARING_VIOLATION) return 1;
    if (err != ERROR_ACCESS_DENIED) return 0;
    const DWORD attrs = GetFileAttributesA(path);
    return attrs == INVALID_FILE_ATTRIBUTES ||
           !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY));
}

int file_replace(const char *tmp_path, const char *path)
{
    for (int tries = 1;; tries++) {
        /* WRITE_THROUGH: return once the rename is on the disk, not cached,
         * so a crash right after a save cannot lose it. */
        if (MoveFileExA(tmp_path, path,
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return 0;
        if (tries >= REPLACE_TRIES || !held_for_now(GetLastError(), path))
            return -1;
        Sleep(REPLACE_WAIT_MS);
    }
}
#else
int file_replace(const char *tmp_path, const char *path)
{
    return rename(tmp_path, path) == 0 ? 0 : -1;
}
#endif
