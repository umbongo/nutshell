/* src/core/private_file.h -- files and folders for logs, readable only by the
 * current user, SYSTEM and Administrators: a session transcript or a debug log
 * kept in a shared folder is not for everyone who can reach that folder.
 *
 * The permissions (a protected DACL, so nothing is inherited) are set as the
 * file or folder is created, never afterwards. Whatever already exists keeps
 * the permissions it has. Where they cannot be set (FAT, exFAT and some network
 * shares have no ACLs), or would shut us out as well (a share reached with
 * another account, whose server does not know this user), the file is made as
 * it always was rather than lose the log. */
#ifndef NUTSHELL_CORE_PRIVATE_FILE_H
#define NUTSHELL_CORE_PRIVATE_FILE_H

#include <stdio.h>

#ifdef _WIN32
#include <windows.h>

/* fopen(path, "ab"): the same sharing, the same binary append, the same errno
 * on failure. A file it creates is private. *unrestricted (may be NULL) is set
 * to 1 when the file had to be created with the folder's usual permissions. */
FILE *private_fopen_append(const char *path, int *unrestricted);

/* CreateFileA() with no template; a file it creates is private. Allocates
 * nothing, so the logger's crash path may use it. GetLastError() is as
 * CreateFileA() left it. */
HANDLE private_create_file(const char *path, DWORD access, DWORD share,
                           DWORD disposition, DWORD flags);

/* CreateDirectoryA(); a folder it creates, and what is made inside it, is
 * private. GetLastError() is as CreateDirectoryA() left it. */
BOOL private_create_dir(const char *path);

/* Tests only: behave as on a volume where the permissions cannot be built. */
void private_file_fail_acl_for_test(int on);

/* Tests only: 1 = the permissions name a user nobody here knows, as they do on
 * a server reached with another account; this user may only delete. 2 = that,
 * and it is found out late, by the file itself. 0 = off. */
void private_file_foreign_user_for_test(int mode);

#endif /* _WIN32 */
#endif
