#include "session_io.h"

uint32_t session_io_next_conn(void)
{
    static uint32_t s_last;
    uint32_t n;
    do {
        n = __atomic_add_fetch(&s_last, 1u, __ATOMIC_RELAXED);
    } while (n == 0u);
    return n;
}
