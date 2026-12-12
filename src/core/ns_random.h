/* ns_random.h -- unpredictable bytes from the operating system, for the few
 * places in the portable core that need a per-run secret (the AI-command
 * marker's hash key). Windows: RtlGenRandom (advapi32, already imported by the
 * app); elsewhere /dev/urandom. */
#ifndef NUTSHELL_NS_RANDOM_H
#define NUTSHELL_NS_RANDOM_H

#include <stddef.h>

/* Fill out[0..n) with random bytes. Returns 1 on success, 0 when the source
 * could not be read (the buffer is then left as it was). */
int ns_random_bytes(void *out, size_t n);

#endif
