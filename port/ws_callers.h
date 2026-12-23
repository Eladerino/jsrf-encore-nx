/*
 * ws_callers.h -- who set the camera: the chain of guest return addresses on
 * the stack when the game calls SetCamera (sub_00153FE0). recomp_manual.c's
 * JSRF_WS43_LOG census logs each new chain once, so a hardware session can
 * name the code behind the screens built for 4:3 (the map, the pause menu,
 * the load screen, the Garage's pages) before any of it becomes a hold
 * site. Pure, so tests/ws_43 runs it on a host against a made-up stack.
 *
 * Why the stack. Those screens set their camera through the same camera
 * class as gameplay, so SetCamera alone cannot tell them apart; the code
 * that asked is further up. The recompiled code pushes the real return
 * address for every call, so a stack word that is a return address sits
 * right after a call instruction in the game's code. Words from calls that
 * already returned are still on the stack too, and one of those would make
 * a race look like a menu. So a deeper word only counts if its call went
 * into the function holding the frame above it: for a direct call, its
 * target starts at or before the shallower return address and within
 * WSC_FUNC_MAX of it. An indirect call's target cannot be read from the
 * code, so it is let through.
 */
#ifndef JSRF_WS_CALLERS_H
#define JSRF_WS_CALLERS_H

#include <stdint.h>

/* The longest a function is taken to be, for the direct-call link test. */
#define WSC_FUNC_MAX 0x10000u

/* Reads n bytes of guest memory at va into out: 1, or 0 where unmapped. */
typedef int (*wsc_read_fn)(void *ctx, uint32_t va, void *out, uint32_t n);

enum { WSC_CALL_NONE, WSC_CALL_DIRECT, WSC_CALL_INDIRECT };

/* Is there a call instruction ending exactly at ret? b holds the 7 bytes
 * before it: b[0] is the byte at ret - 7, b[6] the byte at ret - 1. Returns
 * WSC_CALL_DIRECT with *target set for E8 rel32, WSC_CALL_INDIRECT for FF /2
 * in its register and memory forms, WSC_CALL_NONE otherwise. Each form is
 * tested at the one length it has, so an FF that only happens to sit in the
 * window does not count. */
static inline int wsc_call_before(const uint8_t b[7], uint32_t ret, uint32_t *target)
{
    uint8_t m;
    if (b[2] == 0xE8u) {                                /* E8 rel32: 5 bytes */
        uint32_t rel = (uint32_t)b[3] | (uint32_t)b[4] << 8 | (uint32_t)b[5] << 16
                     | (uint32_t)b[6] << 24;
        *target = ret + rel;
        return WSC_CALL_DIRECT;
    }
    /* FF /2: the ModRM byte's reg field is 2. mod 00 with rm 4 adds a SIB
     * byte (and a disp32 when its base is 5); rm 5 is a bare disp32. */
    m = b[6];                                           /* 2 bytes: reg, [reg] */
    if (b[5] == 0xFFu && (m & 0x38u) == 0x10u
        && ((m & 0xC0u) == 0xC0u || ((m & 0xC0u) == 0x00u && (m & 7u) != 4u && (m & 7u) != 5u)))
        return WSC_CALL_INDIRECT;
    m = b[5];                                           /* 3 bytes: [reg+d8], [sib] */
    if (b[4] == 0xFFu && (m & 0x38u) == 0x10u
        && (((m & 0xC0u) == 0x40u && (m & 7u) != 4u)
            || ((m & 0xC0u) == 0x00u && (m & 7u) == 4u && (b[6] & 7u) != 5u)))
        return WSC_CALL_INDIRECT;
    if (b[3] == 0xFFu && b[4] == 0x54u)                 /* 4 bytes: [sib+d8] */
        return WSC_CALL_INDIRECT;
    m = b[2];                                           /* 6 bytes: [d32], [reg+d32] */
    if (b[1] == 0xFFu && (m & 0x38u) == 0x10u
        && (((m & 0xC0u) == 0x00u && (m & 7u) == 5u) || ((m & 0xC0u) == 0x80u && (m & 7u) != 4u)))
        return WSC_CALL_INDIRECT;
    if (b[0] == 0xFFu                                   /* 7 bytes: [sib+d32], [d32 sib] */
        && (b[1] == 0x94u || (b[1] == 0x14u && (b[2] & 7u) == 5u)))
        return WSC_CALL_INDIRECT;
    return WSC_CALL_NONE;
}

/* Return addresses on the guest stack from esp up, nearest first: words in
 * [code_lo, code_hi) right after a call instruction, each deeper one linked
 * to the one above it (see the header). Scans `words` stack words and fills
 * at most max; returns how many it found. */
static inline int wsc_chain(wsc_read_fn read, void *ctx, uint32_t esp, uint32_t code_lo,
                            uint32_t code_hi, uint32_t words, uint32_t *out, int max)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < words && n < max; i++) {
        uint32_t w, target = 0;
        uint8_t b[7];
        int kind;
        if (!read(ctx, esp + i * 4u, &w, 4))
            break;
        if (w < code_lo || w >= code_hi || w - code_lo < 7u)
            continue;
        if (!read(ctx, w - 7u, b, 7))
            continue;
        kind = wsc_call_before(b, w, &target);
        if (kind == WSC_CALL_NONE)
            continue;
        if (n > 0 && kind == WSC_CALL_DIRECT
            && !(target <= out[n - 1] && out[n - 1] - target < WSC_FUNC_MAX))
            continue;                   /* the call went elsewhere: a stale word */
        out[n++] = w;
    }
    return n;
}

/* A chain's identity for the census: its first n addresses folded. */
static inline uint32_t wsc_chain_hash(const uint32_t *chain, int n)
{
    uint32_t h = 0x811C9DC5u;
    int i;
    for (i = 0; i < n; i++)
        h = (h ^ chain[i]) * 0x01000193u;
    return h ^ (uint32_t)n;
}

#endif
