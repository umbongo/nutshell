#include "ns_random.h"

#ifdef _WIN32
#include <windows.h>
/* RtlGenRandom (advapi32), as in voice_stt_win.c.  The exe imports bcrypt.dll
 * too (the static OpenSSL needs it), but nothing here needs BCryptGenRandom. */
BOOLEAN WINAPI SystemFunction036(PVOID buf, ULONG len);

int ns_random_bytes(void *out, size_t n)
{
    unsigned char *p = (unsigned char *)out;
    while (n > 0) {
        ULONG chunk = n > 65536u ? 65536u : (ULONG)n;
        if (!SystemFunction036(p, chunk)) return 0;
        p += chunk;
        n -= chunk;
    }
    return 1;
}
#else
#include <stdio.h>

int ns_random_bytes(void *out, size_t n)
{
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return 0;
    size_t got = fread(out, 1u, n, f);
    fclose(f);
    return got == n;
}
#endif
