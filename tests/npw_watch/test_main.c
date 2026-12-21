/* Run with: python tests/npw_watch/run.py
 *
 * W2's host tests (the row 422 test list, at the seams that are
 * host-compilable). The watch and leg state machines are pure
 * (port/npw_watch.h) and are driven here frame by frame; the leg's
 * publish path is then driven through the REAL
 * xbox_now_playing_notify_id from the kernel file layer, with only
 * the banner publish stubbed and counted, so the k_np_ids gate the
 * leg publishes through is the shipped one.
 *
 * Not covered here, stated plainly: the guest-thread wiring in
 * recomp_manual.c (the per-frame call beside bgm_watch and the
 * sub_00117060 wrapper) is not host-compilable; its placement is
 * covered by the Switch build and the W4 runs. The 20 s same-name
 * dedup lives in recomp_now_playing_publish, the publish sink every
 * trigger shares; W2 does not change it and it is not re-tested
 * here.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "kernel/kernel.h"
#include "npw_watch.h"

void xbox_log(int level, const char *subsystem, const char *fmt, ...)
{ (void)level; (void)subsystem; (void)fmt; }
const char *xbox_LookupSymbolicLink(const char *link) { (void)link; return NULL; }

static int s_publish_count;
static char s_last[512];
void recomp_now_playing_publish(const char *artist, const char *title)
{
    s_publish_count++;
    snprintf(s_last, sizeof s_last, "%s|%s",
             artist ? artist : "", title ? title : "");
}
void xbox_now_playing_notify_id(uint32_t id);

/* ---- a recording callback for the pure machines ------------------- */
static uint32_t s_rec[64];
static int s_rec_n;
static void rec_publish(uint32_t id, void *ctx)
{
    (void)ctx;
    assert(s_rec_n < 64);
    s_rec[s_rec_n++] = id;
}
static void rec_reset(void) { s_rec_n = 0; }

static void feed(NpwWatch *w, uint32_t obj, int32_t id, int frames)
{
    int i;
    for (i = 0; i < frames; i++) npw_watch_frame(w, obj, id, rec_publish, NULL);
}

static void test_watch(void)
{
    NpwWatch w;
    const uint32_t A = 0x010E9A20u, B = 0x010E9B00u;

    /* The baseline never manufactures a publish, even when the
     * field already holds a valid id at locate time. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, 0, 6);
    assert(s_rec_n == 0);

    /* The first-song shape (the W1 live run): baseline -1, the
     * title track lands, then the title-confirm track. Each
     * publishes exactly once. Id 0 publishes because a real write
     * transitioned the field to it. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, -1, 3);
    feed(&w, A, 0, 2);
    assert(s_rec_n == 1 && s_rec[0] == 0);
    feed(&w, A, 0, 5);
    assert(s_rec_n == 1);
    feed(&w, A, 30, 2);
    assert(s_rec_n == 2 && s_rec[1] == 30);
    feed(&w, A, 30, 5);
    assert(s_rec_n == 2);

    /* Debounce: a one-frame blip settles nothing. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, -1, 2);
    feed(&w, A, 5, 1);
    feed(&w, A, -1, 2);
    feed(&w, A, 7, 1);
    feed(&w, A, 9, 1);
    feed(&w, A, 7, 1);
    assert(s_rec_n == 0);
    feed(&w, A, 5, 2);
    assert(s_rec_n == 1 && s_rec[0] == 5);

    /* -1 is never published; a repeat after a -1 gap is a genuine
     * restart and publishes at this seam again. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, -1, 2);
    feed(&w, A, 30, 2);
    feed(&w, A, -1, 4);
    assert(s_rec_n == 1 && s_rec[0] == 30);
    feed(&w, A, 30, 2);
    assert(s_rec_n == 2 && s_rec[1] == 30);

    /* Re-arm on pointer change: the new object's current value is
     * its baseline, even when it differs from the old object's. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, 30, 1);          /* baseline on A */
    feed(&w, A, 5, 2);
    assert(s_rec_n == 1 && s_rec[0] == 5);
    feed(&w, B, 5, 3);           /* baseline on B: no publish */
    assert(s_rec_n == 1);
    feed(&w, B, 9, 2);
    assert(s_rec_n == 2 && s_rec[1] == 9);

    /* The stalled cross-fade (the W1 live run's bgm (8, 2)): the
     * queued id sat on +0xB8 for ~200 s and never committed. The
     * watch has no +0xB8 input at all: with +0x9C pinned, nothing
     * publishes, however long the queue sits there. */
    npw_watch_init(&w); rec_reset();
    feed(&w, A, -1, 2);
    feed(&w, A, 0, 2);
    assert(s_rec_n == 1 && s_rec[0] == 0);
    feed(&w, A, 0, 12000);       /* ~200 s of frames, queue uncommitted */
    assert(s_rec_n == 1);
}

static void test_leg_pure(void)
{
    NpwLeg l;

    /* Well-shaped calls publish through the callback. */
    npw_leg_init(&l); rec_reset();
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 15, rec_publish, NULL) == 1);
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 10, rec_publish, NULL) == 1);
    assert(s_rec_n == 2 && s_rec[0] == 15 && s_rec[1] == 10);

    /* A wrong return address: no publish, the leg disables itself,
     * and later well-shaped calls stay inert. */
    npw_leg_init(&l); rec_reset();
    assert(npw_leg_after(&l, 0x00117387u + 4, 10, rec_publish, NULL) == -1);
    assert(s_rec_n == 0);
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 10, rec_publish, NULL) == 0);
    assert(s_rec_n == 0);

    /* An out-of-range id is a bad shape too. */
    npw_leg_init(&l); rec_reset();
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 25, rec_publish, NULL) == -1);
    assert(s_rec_n == 0);
    npw_leg_init(&l); rec_reset();
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 9, rec_publish, NULL) == -1);
    assert(s_rec_n == 0);
}

/* ---- the leg through the real notify_id gate ---------------------- */
static void notify_cb(uint32_t id, void *ctx)
{
    (void)ctx;
    xbox_now_playing_notify_id(id);
}

static void test_leg_kernel(void)
{
    NpwLeg l;
    char root[512], game[512], save[512];
    const char *tmp = getenv("NPW_TEST_ROOT");
    assert(tmp && *tmp);
    snprintf(root, sizeof root, "%s", tmp);
    snprintf(game, sizeof game, "%s/game", root);
    snprintf(save, sizeof save, "%s/save", root);
    mkdir(game, 0755);
    mkdir(save, 0755);
    xbox_path_init(game, save);

    /* The game's own table resolves exactly two ids in the routed
     * range: 10 (clear.adx) and 11 (g_over.adx). Through the real
     * gate, a leg start of either publishes its name. */
    npw_leg_init(&l);
    s_publish_count = 0; s_last[0] = 0;
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 10, notify_cb, NULL) == 1);
    assert(s_publish_count == 1);
    assert(!strcmp(s_last, "Jet Set Radio Future|Mission Clear"));
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 11, notify_cb, NULL) == 1);
    assert(s_publish_count == 2);
    assert(!strcmp(s_last, "Jet Set Radio Future|Game Over"));

    /* Ids 12-19 pass the leg's shape check (the router does send
     * them here) but the game starts no file for them -- its table
     * has no entry -- and the gate publishes nothing for them. */
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 15, notify_cb, NULL) == 1);
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 12, notify_cb, NULL) == 1);
    assert(npw_leg_after(&l, NPW_LEG_RETADDR, 19, notify_cb, NULL) == 1);
    assert(s_publish_count == 2);

    /* And ids the watch can meet on +0x9C that are not in the table
     * publish nothing through the same gate. */
    xbox_now_playing_notify_id(1);
    xbox_now_playing_notify_id(0x63);
    assert(s_publish_count == 2);
}

int main(void)
{
    test_watch();
    test_leg_pure();
    test_leg_kernel();
    printf("npw watch: all checks passed\n");
    return 0;
}
