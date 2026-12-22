/* npw_watch.h -- the W2 now-playing watch: two pure state machines.
 *
 * The rule these implement is settled in
 * DECOMP-ORACLE-FIRST-SONG-2026-12-20.md (the row 422 terms, the
 * id-0 settlement and the "W2 completion-condition" section). In
 * short:
 *
 *  - Object 5 (the sound manager) keeps its current track at +0x9C.
 *    Every start path that records a current track writes that one
 *    field: func_00117350's direct store, func_00116F50, and
 *    func_001166E0(0) copying +0xB8 -> +0x9C at cross-fade
 *    completion. Watching the field catches all three without
 *    hooking a guest function. The queued id at +0xB8 is NEVER
 *    published: a queue can stall forever (no timeout in the game)
 *    or be silently replaced by a later fade-over, so it is not
 *    news until the commit copies it to +0x9C.
 *  - Ids 10-19 never reach +0x9C: func_00117350 routes them to
 *    func_00117060, which starts the file by name and writes
 *    neither field. The leg below observes that function's calls
 *    instead. (func_00117060's decomp unit is nonmatching, fuzzy
 *    95.6 -- the one source for this family that is not
 *    byte-matched -- so the leg is defensive: it publishes only
 *    when the call's shape is exactly the one the matched router
 *    produces, and goes permanently inert on any other shape.)
 *
 * Both machines publish only through the caller's callback, which
 * in the game is xbox_now_playing_notify_id: the k_np_ids allowlist
 * and the publish dedup apply there, exactly as for the existing
 * triggers. This header is the host-testable seam
 * (tests/npw_watch); the guest-thread wiring lives in
 * recomp_manual.c.
 */
#ifndef NPW_WATCH_H
#define NPW_WATCH_H

#include <stdint.h>

typedef void (*npw_publish_fn)(uint32_t id, void *ctx);

/* ---- the +0x9C watch ------------------------------------------------
 *
 * Feed one call per frame with the object 5 VA the caller located
 * (already span-checked; a failed locate simply does not call) and
 * the raw +0x9C value.
 *
 *  - The first frame on a new pointer takes the baseline: whatever
 *    +0x9C then holds becomes the settled value and is NOT
 *    published. No publish is ever manufactured out of the initial
 *    state -- the player constructor leaves -1 there, so id 0
 *    publishes only after a real write transitions the field to 0.
 *  - A challenger id must hold for 2 consecutive frames before it
 *    settles; only then is it published (once). A one-frame blip
 *    settles nothing.
 *  - -1 settles like any other value but is never published: it is
 *    the game's "no track current" sentinel. A later repeat of an
 *    id after a -1 gap is a genuine restart and publishes again at
 *    this seam; the 20 s same-name dedup in the publish sink
 *    decides whether it reprints.
 */
typedef struct {
    uint32_t obj;          /* object 5 VA the watch is armed on */
    int32_t  stable;       /* the id the watch last settled on */
    int32_t  cand;         /* a challenger id being debounced */
    unsigned cand_frames;  /* consecutive frames cand has held */
    int      armed;        /* a baseline has been taken */
} NpwWatch;

static inline void npw_watch_init(NpwWatch *w)
{
    w->obj = 0;
    w->stable = -1;
    w->cand = -1;
    w->cand_frames = 0;
    w->armed = 0;
}

/* Returns 1 when a publish was issued this frame. */
static inline int npw_watch_frame(NpwWatch *w, uint32_t obj, int32_t id9c,
                                  npw_publish_fn publish, void *ctx)
{
    if (!w->armed || obj != w->obj) {
        /* Locate, or the pointer moved: re-arm on the new object
         * and take its current value as the baseline. */
        w->obj = obj;
        w->stable = id9c;
        w->cand = id9c;
        w->cand_frames = 0;
        w->armed = 1;
        return 0;
    }
    if (id9c == w->stable) {
        w->cand = id9c;
        w->cand_frames = 0;
        return 0;
    }
    if (id9c == w->cand) {
        w->cand_frames++;
        if (w->cand_frames >= 2) {
            w->stable = w->cand;
            w->cand_frames = 0;
            if (w->stable >= 0 && publish) {
                publish((uint32_t)w->stable, ctx);
                return 1;
            }
        }
        return 0;
    }
    w->cand = id9c;
    w->cand_frames = 1;
    return 0;
}

/* ---- the 10-19 leg --------------------------------------------------
 *
 * func_00117060(id, frames) is called from exactly one site in the
 * matched set: func_00117350 at 0x0011737C, returning to 0x00117387,
 * and only after the router's signed range check has passed
 * (10 <= id <= 19). The leg trusts a call only when both halves of
 * that shape are present. Anything else -- a different return
 * address, an out-of-range id -- means the seam is not what the
 * decomp says it is: the leg disables itself and the caller logs
 * once, rather than publishing a garbage id.
 */
#define NPW_LEG_RETADDR 0x00117387u

typedef struct {
    int disabled;          /* a bad shape was seen; never publish again */
} NpwLeg;

static inline void npw_leg_init(NpwLeg *l)
{
    l->disabled = 0;
}

static inline int npw_leg_shape_ok(uint32_t retaddr, uint32_t track)
{
    return retaddr == NPW_LEG_RETADDR && track >= 10u && track <= 19u;
}

/* Call after the wrapped function returns, with the argument values
 * read at its entry. Returns 1 when a publish was issued, 0 when
 * nothing was published (including every call after the leg has
 * disabled itself), and -1 exactly once: the call whose shape was
 * wrong, which disables the leg. */
static inline int npw_leg_after(NpwLeg *l, uint32_t retaddr, uint32_t track,
                                npw_publish_fn publish, void *ctx)
{
    if (l->disabled) return 0;
    if (!npw_leg_shape_ok(retaddr, track)) {
        l->disabled = 1;
        return -1;
    }
    if (publish) publish(track, ctx);
    return 1;
}

#endif /* NPW_WATCH_H */
