/* The game's draw-order sort (sub_000131A0), done once on the host.
 *
 * sub_000131A0 sorts the game manager's list of nodes to draw by their
 * 32-bit sort key: four passes of sub_00012A20, one per byte of the key,
 * lowest byte first. Each pass deals the list into 256 chains by that
 * byte, keeping the list's order inside a chain, then joins the chains
 * back from chain 255 down to chain 0. Four stable passes like that leave
 * the list in descending key order, nodes with equal keys in the order
 * they came in. (The layout below is from the two decompilations of this
 * disc, jsrf-decomp and Jet2Decomp; the code is ours.)
 *
 * Done in the guest, that is four walks of a linked list through guest
 * memory and a pointer store per node per pass. Here the list is walked
 * once into a host array, sorted there, and written back once. Everything
 * the game's four passes leave behind is left the same way, because the
 * game may read any of it later:
 *   - each node's next pointer, the list head and the tail pointer;
 *   - the 256 chain heads and 256 chain tails as the last pass (the top
 *     byte) leaves them: a chain's head is its first node, its tail the
 *     address of its last node's next field, and an empty chain's tail is
 *     the address of its own head slot.
 *
 * Nothing is written until the whole list has been read and checked: a
 * node outside guest memory, a misaligned one, or a list longer than
 * DRAW_SORT_MAX (a cycle, or memory the game did not mean as a list)
 * returns 0 so the caller runs the game's own code instead.
 *
 * Pure: it takes guest memory as a byte pointer and a span check, so the
 * host test (tests/draw_sort) can run it against a model of the passes. */
#ifndef JSRF_DRAW_SORT_H
#define JSRF_DRAW_SORT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The game manager (data_0022FCE0) and the node, as the passes use them. */
#define DRAW_SORT_HEAD   0x7FACu   /* first node of the list, 0 for none */
#define DRAW_SORT_TAILP  0x7FB0u   /* address of the last node's next (or of the head) */
#define DRAW_SORT_ROOTS  0x7FB4u   /* 256 chain heads */
#define DRAW_SORT_TAILS  0x83B4u   /* 256 chain tails (addresses of next fields) */
#define DRAW_SORT_END    0x87B4u   /* just past the chain tails */
#define DRAW_SORT_KEY    0x14u     /* node: the 32-bit sort key */
#define DRAW_SORT_NEXT   0x40u     /* node: the next node in the list */
#define DRAW_SORT_MAX    65536u

typedef int (*draw_sort_span_fn)(uint32_t addr, uint32_t len);

static inline uint32_t ds_rd(const uint8_t *m, uint32_t a)
{ uint32_t v; memcpy(&v, m + a, 4); return v; }
static inline void ds_wr(uint8_t *m, uint32_t a, uint32_t v)
{ memcpy(m + a, &v, 4); }

/* Sorts the list of the game manager at gm in guest memory m. 1 when it
 * did the whole job, 0 when nothing was touched and the game's own code
 * should run. */
static inline int draw_sort_run(uint8_t *m, uint32_t gm, draw_sort_span_fn span)
{
    static uint32_t *nodes, *keys, *tmp, cap;
    static uint32_t count_[256];
    uint32_t n = 0, p, i, pass, b;
    if (!span(gm, DRAW_SORT_END)) return 0;
    /* Read and check the whole list first. */
    for (p = ds_rd(m, gm + DRAW_SORT_HEAD); p; p = ds_rd(m, p + DRAW_SORT_NEXT)) {
        if (n >= DRAW_SORT_MAX || (p & 3u) || !span(p, DRAW_SORT_NEXT + 4u)) return 0;
        if (n == cap) {
            uint32_t nc = cap ? cap * 2u : 1024u;
            uint32_t *a = (uint32_t *)realloc(nodes, nc * sizeof *a);
            if (!a) return 0;
            nodes = a;
            a = (uint32_t *)realloc(keys, nc * sizeof *a);
            if (!a) return 0;
            keys = a;
            a = (uint32_t *)realloc(tmp, nc * 2u * sizeof *a);
            if (!a) return 0;
            tmp = a;
            cap = nc;
        }
        nodes[n] = p;
        keys[n] = ds_rd(m, p + DRAW_SORT_KEY);
        n++;
    }
    /* Descending by key, stable: the same four byte passes, on the host
     * array, each a counting sort that places high bytes first. A list of
     * none or one is already in order (and with none, nothing has been
     * allocated yet, so the copies below would be handed a null pointer). */
    for (pass = 0; n > 1 && pass < 4; pass++) {
        uint32_t shift = pass * 8u, at = 0, *on = tmp, *ok = tmp + cap;
        memset(count_, 0, sizeof count_);
        for (i = 0; i < n; i++) count_[(keys[i] >> shift) & 0xFFu]++;
        for (b = 256; b-- > 0;) { uint32_t c = count_[b]; count_[b] = at; at += c; }
        for (i = 0; i < n; i++) {
            uint32_t d = count_[(keys[i] >> shift) & 0xFFu]++;
            on[d] = nodes[i];
            ok[d] = keys[i];
        }
        memcpy(nodes, on, n * sizeof *nodes);
        memcpy(keys, ok, n * sizeof *keys);
    }
    /* Write it all back. The list in its new order, ending in 0. */
    ds_wr(m, gm + DRAW_SORT_HEAD, n ? nodes[0] : 0u);
    for (i = 0; i < n; i++)
        ds_wr(m, nodes[i] + DRAW_SORT_NEXT, i + 1u < n ? nodes[i + 1u] : 0u);
    ds_wr(m, gm + DRAW_SORT_TAILP, n ? nodes[n - 1u] + DRAW_SORT_NEXT : gm + DRAW_SORT_HEAD);
    /* The chains as the top-byte pass leaves them. */
    for (b = 0; b < 256; b++) {
        ds_wr(m, gm + DRAW_SORT_ROOTS + b * 4u, 0u);
        ds_wr(m, gm + DRAW_SORT_TAILS + b * 4u, gm + DRAW_SORT_ROOTS + b * 4u);
    }
    for (i = 0; i < n; i++) {
        b = keys[i] >> 24;
        if (!ds_rd(m, gm + DRAW_SORT_ROOTS + b * 4u))
            ds_wr(m, gm + DRAW_SORT_ROOTS + b * 4u, nodes[i]);
        ds_wr(m, gm + DRAW_SORT_TAILS + b * 4u, nodes[i] + DRAW_SORT_NEXT);
    }
    return 1;
}

#endif
