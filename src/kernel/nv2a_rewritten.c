/* Textures the port rewrote in place, on their way to the renderer
 * (nv2a_rewritten.h). */
#include "nv2a_rewritten.h"

#define ROOM 8u

static struct { uint32_t va, bytes; } s_at[ROOM];
static uint32_t s_put, s_got;           /* counts, never wrapped to ROOM */
static uint32_t s_all;                  /* a post found no room */

void nv2a_rewritten_post(uint32_t va, uint32_t bytes)
{
    const uint32_t put = __atomic_load_n(&s_put, __ATOMIC_RELAXED);
    if (!bytes) return;
    if (put - __atomic_load_n(&s_got, __ATOMIC_ACQUIRE) >= ROOM) {
        __atomic_store_n(&s_all, 1u, __ATOMIC_RELEASE);
        return;
    }
    s_at[put % ROOM].va = va;
    s_at[put % ROOM].bytes = bytes;
    __atomic_store_n(&s_put, put + 1, __ATOMIC_RELEASE);
}

int nv2a_rewritten_take(uint32_t *va, uint32_t *bytes)
{
    const uint32_t got = __atomic_load_n(&s_got, __ATOMIC_RELAXED);
    if (got != __atomic_load_n(&s_put, __ATOMIC_ACQUIRE)) {
        *va = s_at[got % ROOM].va;
        *bytes = s_at[got % ROOM].bytes;
        __atomic_store_n(&s_got, got + 1, __ATOMIC_RELEASE);
        return 1;
    }
    if (!__atomic_load_n(&s_all, __ATOMIC_RELAXED) || !__atomic_exchange_n(&s_all, 0u, __ATOMIC_ACQ_REL))
        return 0;
    *va = 0;
    *bytes = 0xFFFFFFFFu;
    return 1;
}
