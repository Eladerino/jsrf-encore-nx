/* tests/draw_sort: port/draw_sort.h against a model of the game's own
 * four passes (sub_000131A0 calling sub_00012A20 with shifts 0, 8, 16
 * and 24), on the same guest memory image. The model follows the game's
 * steps one by one: every chain emptied, the list dealt into chains by
 * one byte of the key with each node's next cleared as it is appended,
 * then the chains joined from 255 down to 0. After both, the two memory
 * images must be equal byte for byte: nodes' next fields, the list head,
 * the tail pointer and all 512 chain words.
 *
 * Cases: random lists of many sizes, keys spread over all four bytes,
 * keys with many repeats (ties), keys equal in the top byte only, an
 * empty list, one node; and the refusals (a node outside memory, a
 * misaligned node, a cycle) leave memory untouched. */
#include "draw_sort.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MEM_SIZE (8u << 20)
#define GM 0x00100000u
#define NODE_BASE 0x00200000u
#define NODE_SIZE 0x50u

static uint8_t *g_mem;

static int span_ok(uint32_t a, uint32_t len)
{ return a >= 0x1000u && (uint64_t)a + len <= MEM_SIZE; }

static void fail(const char *what)
{ printf("FAIL %s\n", what); exit(1); }

/* The game's pass, step by step. */
static void model_pass(uint8_t *m, uint32_t gm, uint32_t shift)
{
    uint32_t i, e;
    for (i = 0; i < 256; i++) {
        ds_wr(m, gm + DRAW_SORT_ROOTS + i * 4u, 0u);
        ds_wr(m, gm + DRAW_SORT_TAILS + i * 4u, gm + DRAW_SORT_ROOTS + i * 4u);
    }
    e = ds_rd(m, gm + DRAW_SORT_HEAD);
    while (e) {
        uint32_t idx = (ds_rd(m, e + DRAW_SORT_KEY) >> shift) & 0xFFu;
        uint32_t tail = ds_rd(m, gm + DRAW_SORT_TAILS + idx * 4u);
        uint32_t link = e + DRAW_SORT_NEXT;
        ds_wr(m, tail, e);
        e = ds_rd(m, link);
        ds_wr(m, link, 0u);
        ds_wr(m, gm + DRAW_SORT_TAILS + idx * 4u, link);
    }
    ds_wr(m, gm + DRAW_SORT_HEAD, 0u);
    ds_wr(m, gm + DRAW_SORT_TAILP, gm + DRAW_SORT_HEAD);
    for (i = 256; i-- > 0;) {
        uint32_t root = ds_rd(m, gm + DRAW_SORT_ROOTS + i * 4u);
        if (root) {
            ds_wr(m, ds_rd(m, gm + DRAW_SORT_TAILP), root);
            ds_wr(m, gm + DRAW_SORT_TAILP, ds_rd(m, gm + DRAW_SORT_TAILS + i * 4u));
        }
    }
}

static void model_sort(uint8_t *m, uint32_t gm)
{
    model_pass(m, gm, 0);
    model_pass(m, gm, 8);
    model_pass(m, gm, 16);
    model_pass(m, gm, 24);
}

static uint32_t rnd_state = 12345u;
static uint32_t rnd(void)
{ rnd_state = rnd_state * 1664525u + 1013904223u; return rnd_state; }

/* A list of n nodes in a shuffled order of slots, keys by kind:
 * 0 any 32 bits, 1 a handful of values (ties), 2 the same top byte. */
static void build(uint8_t *m, uint32_t n, int kind)
{
    static uint32_t slot[4096];
    uint32_t i, prev = GM + DRAW_SORT_HEAD;
    memset(m + GM, 0xCD, DRAW_SORT_END);   /* the chains hold stale words */
    for (i = 0; i < n; i++) slot[i] = i;
    for (i = n; i > 1; i--) { uint32_t j = rnd() % i, t = slot[i - 1]; slot[i - 1] = slot[j]; slot[j] = t; }
    ds_wr(m, GM + DRAW_SORT_HEAD, 0u);
    for (i = 0; i < n; i++) {
        uint32_t node = NODE_BASE + slot[i] * NODE_SIZE, key;
        memset(m + node, (int)(i & 0xFFu), NODE_SIZE);
        key = kind == 0 ? rnd() : kind == 1 ? (rnd() % 5u) * 0x01010101u : 0x3F000000u | (rnd() & 0xFFFFFFu);
        ds_wr(m, node + DRAW_SORT_KEY, key);
        ds_wr(m, prev, node);
        prev = node + DRAW_SORT_NEXT;
    }
    ds_wr(m, prev, 0u);
    ds_wr(m, GM + DRAW_SORT_TAILP, prev);
}

static int same_after(uint32_t n, int kind)
{
    uint8_t *a = g_mem, *b = (uint8_t *)malloc(MEM_SIZE);
    int ok;
    build(a, n, kind);
    memcpy(b, a, MEM_SIZE);
    model_sort(b, GM);
    if (!draw_sort_run(a, GM, span_ok)) { free(b); return 0; }
    ok = !memcmp(a, b, MEM_SIZE);
    free(b);
    return ok;
}

int main(void)
{
    static const uint32_t sizes[] = { 0, 1, 2, 3, 7, 64, 255, 256, 257, 1000, 4096 };
    uint32_t s, r, cases = 0;
    int kind;
    uint8_t *copy;
    g_mem = (uint8_t *)calloc(1, MEM_SIZE);
    copy = (uint8_t *)malloc(MEM_SIZE);
    if (!g_mem || !copy) fail("no memory");
    for (kind = 0; kind < 3; kind++)
        for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++)
            for (r = 0; r < 4; r++) {
                if (!same_after(sizes[s], kind)) {
                    printf("FAIL size %u kind %d round %u\n", sizes[s], kind, r);
                    return 1;
                }
                cases++;
            }
    printf("matches: %u lists byte for byte with the game's four passes\n", cases);

    /* Refusals touch nothing. */
    build(g_mem, 50, 0);
    ds_wr(g_mem, NODE_BASE + 3u * NODE_SIZE + DRAW_SORT_NEXT, MEM_SIZE + 64u);
    memcpy(copy, g_mem, MEM_SIZE);
    if (draw_sort_run(g_mem, GM, span_ok) || memcmp(copy, g_mem, MEM_SIZE)) fail("node outside memory");
    build(g_mem, 50, 0);
    ds_wr(g_mem, NODE_BASE + 5u * NODE_SIZE + DRAW_SORT_NEXT, NODE_BASE + 2u);
    memcpy(copy, g_mem, MEM_SIZE);
    if (draw_sort_run(g_mem, GM, span_ok) || memcmp(copy, g_mem, MEM_SIZE)) fail("misaligned node");
    build(g_mem, 50, 0);
    ds_wr(g_mem, NODE_BASE + 7u * NODE_SIZE + DRAW_SORT_NEXT, NODE_BASE + 7u * NODE_SIZE);
    memcpy(copy, g_mem, MEM_SIZE);
    if (draw_sort_run(g_mem, GM, span_ok) || memcmp(copy, g_mem, MEM_SIZE)) fail("cycle");
    if (draw_sort_run(g_mem, MEM_SIZE - 16u, span_ok)) fail("manager outside memory");
    printf("refusals: outside memory, misaligned, a cycle and a bad manager leave memory untouched\n");
    free(copy);
    free(g_mem);
    printf("draw_sort: all cases pass\n");
    return 0;
}
