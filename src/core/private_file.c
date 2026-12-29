/* src/core/private_file.c -- see private_file.h.
 *
 * The descriptor is built with the ACL calls, not from SDDL as admin_pty.c's
 * pipe is: nothing here may allocate, because the logger's crash path opens a
 * file while another thread may hold the heap lock. */
#include "private_file.h"

#ifdef _WIN32

#include <errno.h>
#include <string.h>

typedef struct {
    SECURITY_ATTRIBUTES sa;
    SECURITY_DESCRIPTOR sd;
    union { ACL head; unsigned char room[512]; } acl;   /* three ACEs take under 256 */
} PrivateSa;

static int g_fail_acl, g_foreign_user;

void private_file_fail_acl_for_test(int on) { g_fail_acl = on; }

void private_file_foreign_user_for_test(int mode) { g_foreign_user = mode; }

/* A protected DACL of full access for the process token's user (not "owner
 * rights": an elevated process's files are owned by Administrators), SYSTEM and
 * Administrators. inherit: for a folder. 0 on failure. */
static int private_sa(PrivateSa *p, int inherit)
{
    union { TOKEN_USER u; unsigned char b[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } user;
    union { DWORD align; unsigned char b[SECURITY_MAX_SID_SIZE]; } sys, adm;
    DWORD n = 0, sys_len = sizeof(sys), adm_len = sizeof(adm);
    const DWORD flags = inherit ? (OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE) : 0u;
    HANDLE tok = NULL;

    if (g_fail_acl) return 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    const BOOL got = GetTokenInformation(tok, TokenUser, &user, (DWORD)sizeof(user), &n);
    CloseHandle(tok);
    if (got && g_foreign_user) {        /* tests: S-1-5-21-1-2-3-1001 */
        SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
        const DWORD sub[5] = { 21, 1, 2, 3, 1001 };
        if (!InitializeSid(sys.b, &nt, 5)) return 0;
        for (DWORD i = 0; i < 5; i++) *GetSidSubAuthority(sys.b, i) = sub[i];
        if (!InitializeAcl(&p->acl.head, (DWORD)sizeof(p->acl), ACL_REVISION) ||
            !AddAccessAllowedAceEx(&p->acl.head, ACL_REVISION, flags, FILE_ALL_ACCESS, sys.b) ||
            !AddAccessAllowedAceEx(&p->acl.head, ACL_REVISION, flags, DELETE, user.u.User.Sid))
            return 0;
    } else if (!got ||
        !CreateWellKnownSid(WinLocalSystemSid, NULL, sys.b, &sys_len) ||
        !CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, adm.b, &adm_len) ||
        !InitializeAcl(&p->acl.head, (DWORD)sizeof(p->acl), ACL_REVISION) ||
        !AddAccessAllowedAceEx(&p->acl.head, ACL_REVISION, flags, FILE_ALL_ACCESS, user.u.User.Sid) ||
        !AddAccessAllowedAceEx(&p->acl.head, ACL_REVISION, flags, FILE_ALL_ACCESS, sys.b) ||
        !AddAccessAllowedAceEx(&p->acl.head, ACL_REVISION, flags, FILE_ALL_ACCESS, adm.b))
        return 0;
    if (!InitializeSecurityDescriptor(&p->sd, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&p->sd, TRUE, &p->acl.head, FALSE) ||
        !SetSecurityDescriptorControl(&p->sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
        return 0;
    p->sa.nLength = sizeof(p->sa);
    p->sa.lpSecurityDescriptor = &p->sd;
    p->sa.bInheritHandle = FALSE;
    return 1;
}

static int is_slash(char c) { return c == '\\' || c == '/'; }

/* 1 when a file made beside path with these permissions is shut to us: a server
 * reached with another account does not know the user they name. Asked of a file
 * of our own that goes when its handle closes (the right to delete it comes with
 * creating it, whatever its permissions say), so nothing is deleted by name. */
static int permissions_shut_us_out(const char *path, PrivateSa *p)
{
    char trial[MAX_PATH + 64];
    size_t dir = strlen(path);
    if (g_foreign_user == 2) return 0;
    while (dir > 0 && is_slash(path[dir - 1])) dir--;
    while (dir > 0 && !is_slash(path[dir - 1]) && path[dir - 1] != ':') dir--;
    const int n = snprintf(trial, sizeof(trial), "%.*s%lx-%lx.nutshell-trial", (int)dir, path,
                           (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    if (dir > MAX_PATH || n < 0 || (size_t)n >= sizeof(trial)) return 0;

    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    HANDLE made = CreateFileA(trial, GENERIC_WRITE | DELETE, share, &p->sa, CREATE_NEW,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (made == INVALID_HANDLE_VALUE) return 0;     /* no answer: the real one is tried */
    HANDLE again = CreateFileA(trial, GENERIC_READ | GENERIC_WRITE, share, NULL, OPEN_EXISTING, 0, NULL);
    const int shut = again == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED;
    if (again != INVALID_HANDLE_VALUE) CloseHandle(again);
    CloseHandle(made);
    return shut;
}

static int is_there(const char *path)
{
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

FILE *private_fopen_append(const char *path, int *unrestricted)
{
    PrivateSa p;
    HANDLE made = INVALID_HANDLE_VALUE;
    int refused = 0;    /* a new file that could not be given the permissions */

    if (private_sa(&p, 0) && (is_there(path) || !permissions_shut_us_out(path, &p))) {
        /* Born private, or left alone if it is there already. Held open, and
         * not shared for delete, until fopen() has the same file. */
        made = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           &p.sa, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (made == INVALID_HANDLE_VALUE) {
            const DWORD err = GetLastError();
            refused = err != ERROR_FILE_EXISTS && err != ERROR_ALREADY_EXISTS;
        }
    } else {
        refused = !is_there(path);
    }

    errno = 0;
    FILE *f = fopen(path, "ab");
    int open_err = errno;
    if (made != INVALID_HANDLE_VALUE) {
        CloseHandle(made);
        /* Ours, and still empty. If its permissions shut us out all the same,
         * the log is worth more than they are. */
        if (!f && DeleteFileA(path) && open_err == EACCES) {
            errno = 0;
            f = fopen(path, "ab");
            open_err = errno;
            refused = 1;
        }
    }
    if (unrestricted) *unrestricted = f && refused;
    errno = open_err;
    return f;
}

HANDLE private_create_file(const char *path, DWORD access, DWORD share,
                           DWORD disposition, DWORD flags)
{
    PrivateSa p;
    if (private_sa(&p, 0) && (is_there(path) || !permissions_shut_us_out(path, &p))) {
        HANDLE h = CreateFileA(path, access, share, &p.sa, disposition, flags, NULL);
        if (h != INVALID_HANDLE_VALUE) return h;
    }
    /* No permissions to be had here: the log is worth more. */
    return CreateFileA(path, access, share, NULL, disposition, flags, NULL);
}

BOOL private_create_dir(const char *path)
{
    PrivateSa p;
    if (private_sa(&p, 1) && (is_there(path) || !permissions_shut_us_out(path, &p))) {
        if (CreateDirectoryA(path, &p.sa)) return TRUE;
        if (GetLastError() == ERROR_ALREADY_EXISTS) return FALSE;
    }
    return CreateDirectoryA(path, NULL);
}

#endif
