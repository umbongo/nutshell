/* siphash.h -- SipHash-2-4, a 64-bit keyed hash (Aumasson and Bernstein, public
 * domain). The AI-command marker keys it per terminal so that hostile output
 * cannot be built to collide with a sealed row. Portable. */
#ifndef NUTSHELL_SIPHASH_H
#define NUTSHELL_SIPHASH_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t v0, v1, v2, v3;
    uint64_t tail;      /* bytes not yet a whole 8-byte block, little endian */
    int ntail;
    uint64_t total;     /* bytes fed so far */
} SipHash;

void siphash_init(SipHash *s, const uint8_t key[16]);
void siphash_update(SipHash *s, const void *data, size_t len);
uint64_t siphash_final(SipHash *s);

/* One call over a whole buffer. */
uint64_t siphash24(const uint8_t key[16], const void *data, size_t len);

#endif
