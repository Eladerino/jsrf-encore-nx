/* The guest-buffer contract, driven against the logic that ships:
 * grfi_buffers_acquire / grfi_buffers_release in
 * port/graffiti_import.h, with a mock allocator standing in for the
 * game's operator new/delete.
 *
 * Written first against the owner's phone log (Handoffs rows
 * 662/663/672) before the tree was restored, then adapted to the
 * source read: the staging size is the computed need (the largest
 * block in the game's writer table, 0x80000 for M's b block), not
 * the container's byte count. The bug it guards: the 0.2.17/0.2.18
 * wiring asked the guest heap for 17,710,384 bytes -- a heap
 * address, not a size -- kept the block, and the graffiti section
 * later died unable to find 7,855,104 bytes for tex_eng.dat.
 *
 * The mock hands out addresses from 0x010E3D30 up (the phone log's
 * own range), so a pointer landing in a size argument is caught
 * twice: the request would exceed the cap, and it would equal an
 * address the allocator returned.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "graffiti_import.h"

/* ── The mock allocator ──────────────────────────────────────────── */

#define MOCK_MAX 8

struct mock {
    uint32_t next_addr;                 /* hands out 0x010E3D30, ... */
    int      fail_on;                   /* 1-based call to fail, 0 = never */
    int      ncalls;
    uint32_t req[MOCK_MAX];             /* every requested size, in order */
    int      nreq;
    uint32_t live_ptr[MOCK_MAX];
    uint32_t live_size[MOCK_MAX];
    int      nlive;
    uint32_t live_bytes;
    int      nrelease;
    int      double_release;
    char     log[8192];                 /* every [GRFI] line, in order */
};

static uint32_t mock_alloc(void *ctx, uint32_t size)
{
    struct mock *m = (struct mock *)ctx;
    uint32_t addr;
    m->ncalls++;
    if (m->nreq < MOCK_MAX) m->req[m->nreq++] = size;
    if (m->fail_on && m->ncalls == m->fail_on) return 0;
    addr = m->next_addr;
    m->next_addr += 0x1000u + ((size + 0xFFFu) & ~0xFFFu);
    assert(m->nlive < MOCK_MAX);
    m->live_ptr[m->nlive] = addr;
    m->live_size[m->nlive] = size;
    m->nlive++;
    m->live_bytes += size;
    return addr;
}

static void mock_release(void *ctx, uint32_t ptr)
{
    struct mock *m = (struct mock *)ctx;
    int i;
    m->nrelease++;
    for (i = 0; i < m->nlive; i++) {
        if (m->live_ptr[i] == ptr) {
            m->live_bytes -= m->live_size[i];
            m->nlive--;
            m->live_ptr[i] = m->live_ptr[m->nlive];
            m->live_size[i] = m->live_size[m->nlive];
            return;
        }
    }
    m->double_release = 1;              /* freed something not live */
}

static void mock_log(void *ctx, const char *line)
{
    struct mock *m = (struct mock *)ctx;
    strncat(m->log, line, sizeof m->log - strlen(m->log) - 2);
    strncat(m->log, "\n", sizeof m->log - strlen(m->log) - 1);
}

static void mock_init(struct mock *m, int fail_on)
{
    memset(m, 0, sizeof *m);
    m->next_addr = 0x010E3D30u;         /* the phone log's own address */
    m->fail_on = fail_on;
}

static struct grfi_alloc_ops mock_ops(struct mock *m)
{
    struct grfi_alloc_ops ops;
    ops.alloc = mock_alloc;
    ops.release = mock_release;
    ops.log = mock_log;
    ops.ctx = m;
    return ops;
}

static int log_names_size(const struct mock *m, uint32_t size)
{
    char needle[32];
    snprintf(needle, sizeof needle, "%u", size);
    return strstr(m->log, needle) != NULL;
}

/* ── The checks ──────────────────────────────────────────────────── */

static int s_checks, s_failed;

static void check(int ok, const char *what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

/* The real need: the largest block in the game's writer table
 * (M's b block, 524,288 bytes, verified against the XBE). The
 * happy path must request exactly the scratch and that size, in
 * that order, and release back to zero. */
#define NEED 524288u

static void case_happy(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, NEED, &b) == 1, "happy: acquire ok");
    check(m.nreq == 2, "happy: two requests");
    check(m.req[0] == GRFI_SCRATCH_BYTES, "happy: scratch size requested");
    check(m.req[1] == NEED, "happy: staging size is the computed need");
    check(m.live_bytes == GRFI_SCRATCH_BYTES + NEED, "happy: both live");
    check(log_names_size(&m, GRFI_SCRATCH_BYTES), "happy: scratch size logged");
    check(log_names_size(&m, NEED), "happy: staging size logged");
    grfi_buffers_release(&ops, &b);
    check(m.live_bytes == 0, "happy: release leaves no live bytes");
    check(m.nrelease == 2 && !m.double_release, "happy: each freed once");
}

/* Standing state: a second acquire at the same need asks for
 * nothing new (the wiring reuses its buffers every run). */
static void case_reuse(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, NEED, &b) == 1, "reuse: first ok");
    check(grfi_buffers_acquire(&ops, NEED, &b) == 1, "reuse: second ok");
    check(m.ncalls == 2, "reuse: no new requests");
    check(m.live_bytes == GRFI_SCRATCH_BYTES + NEED, "reuse: still both live");
    grfi_buffers_release(&ops, &b);
    check(m.live_bytes == 0 && m.nrelease == 2, "reuse: released clean");
}

/* Growth: a larger need replaces the staging block; the old one is
 * freed exactly once, after the new one succeeds. */
static void case_growth(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, 131072u, &b) == 1, "growth: small ok");
    check(grfi_buffers_acquire(&ops, NEED, &b) == 1, "growth: large ok");
    check(m.nreq == 3 && m.req[2] == NEED, "growth: new size requested");
    check(m.nrelease == 1 && !m.double_release, "growth: old staging freed once");
    check(m.live_bytes == GRFI_SCRATCH_BYTES + NEED, "growth: live is the new pair");
    grfi_buffers_release(&ops, &b);
    check(m.live_bytes == 0, "growth: released clean");
}

/* The leak's shape: the scratch is live, the staging request
 * fails. The scratch taken by this call must be freed -- live
 * bytes back where they were. */
static void case_second_fails(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 2); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, NEED, &b) == 0, "second: acquire fails");
    check(m.nreq == 2 && m.req[1] == NEED, "second: staging was requested");
    check(m.live_bytes == 0, "second: live bytes unchanged");
    check(m.nrelease == 1 && !m.double_release, "second: first freed once");
    check(b.scratch == 0 && b.staging == 0, "second: state cleared");
    check(log_names_size(&m, NEED), "second: failed size logged");
}

/* The first request failing leaves nothing to free. */
static void case_first_fails(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 1); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, NEED, &b) == 0, "first: acquire fails");
    check(m.nreq == 1, "first: staging never requested");
    check(m.live_bytes == 0 && m.nrelease == 0, "first: nothing live, nothing freed");
}

/* The phone bug itself, as a regression case: the value that was
 * passed as a size (17,710,384) must be refused before the
 * allocator is ever called, with the refusal logged. */
static void case_pointer_refused(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, 17710384u, &b) == 0, "pointer: refused");
    check(m.ncalls == 0, "pointer: allocator never called");
    check(m.live_bytes == 0, "pointer: nothing live");
    check(log_names_size(&m, 17710384u), "pointer: refusal names the size");
}

/* The cap's edge: exactly the cap is a legal (if unlikely)
 * request; one byte over is refused with no allocator call. Zero
 * is refused. */
static void case_cap_edge(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, GRFI_ALLOC_CAP, &b) == 1, "cap: at cap ok");
    check(m.req[1] == GRFI_ALLOC_CAP, "cap: requested size equals computed");
    grfi_buffers_release(&ops, &b);
    check(m.live_bytes == 0, "cap: released clean");

    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, GRFI_ALLOC_CAP + 1u, &b) == 0, "cap: over refused");
    check(m.ncalls == 0, "cap: over never reaches the allocator");

    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, 0u, &b) == 0, "cap: zero refused");
    check(m.ncalls == 0, "cap: zero never reaches the allocator");
}

/* No request may ever equal an address the allocator handed out:
 * that equality is the pointer-in-the-size-argument bug, stated as
 * an invariant over the happy path's own run. */
static void case_no_request_is_a_pointer(void)
{
    struct mock m; struct grfi_alloc_ops ops; struct grfi_buffers b;
    uint32_t handed[2];
    int i, j, ok = 1;
    mock_init(&m, 0); ops = mock_ops(&m); memset(&b, 0, sizeof b);
    check(grfi_buffers_acquire(&ops, NEED, &b) == 1, "poison: acquire ok");
    handed[0] = b.scratch; handed[1] = b.staging;
    for (i = 0; i < m.nreq; i++)
        for (j = 0; j < 2; j++)
            if (m.req[i] == handed[j]) ok = 0;
    check(ok, "poison: no request equals a returned address");
    check(m.req[0] <= GRFI_ALLOC_CAP && m.req[1] <= GRFI_ALLOC_CAP,
          "poison: every request within the cap");
    grfi_buffers_release(&ops, &b);
    check(m.live_bytes == 0, "poison: released clean");
}

int main(void)
{
    case_happy();
    case_reuse();
    case_growth();
    case_second_fails();
    case_first_fails();
    case_pointer_refused();
    case_cap_edge();
    case_no_request_is_a_pointer();
    printf("alloc_contract: %d/%d checks passed\n",
           s_checks - s_failed, s_checks);
    return s_failed ? 1 : 0;
}
