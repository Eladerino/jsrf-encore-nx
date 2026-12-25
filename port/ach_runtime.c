/* ach_runtime.c -- the achievements guest runtime (stage 3).
 *
 * Textually included at the end of recomp_manual.c, after
 * ach_probe.c, the same way the probe is. Everything here is inert
 * unless RECOMP_ACHIEVEMENTS=1 is in options.txt (read once, like
 * the probe's switch): no guest writes, no behaviour change.
 *
 * While on it:
 *   - loads the plain-text record (achievements.h storage) from
 *     achievements.txt beside the graffiti import ledger;
 *   - every 10 ticks builds an ach_snapshot from the save block
 *     (the stage-1 probe's offsets and blank-score rule) and runs
 *     ach_eval_save;
 *   - once a second builds an ach_frame from the player object and
 *     runs ach_tick with the cheat/mod gate;
 *   - forwards spot / spray / song / day events into the rules;
 *   - pushes unlocks into the banner queue and writes the record
 *     back while dirty (safe_write's temp + rename + .bak);
 *   - exposes the state, the banner queue and the pause reason to
 *     the menu side through the xbox_ach_* functions below. The
 *     menu composite that draws ach_card's buffers is the next
 *     step; the card module itself is host-verified.
 *
 * Reader gaps, all deliberate and marked in place (the live probe
 * session settles them; nothing is guessed into a credit):
 *   - per-area graffiti counts go through the game's own getters
 *     (func_0003A0A0 / func_0003A130 over the stage table at
 *     data_0021C098) with results sanity-checked; their calling
 *     convention is desk-level only, so A4 rides on them but the
 *     stage-to-district grouping is NOT guessed (A5-A7 wait);
 *   - health (B7), cans (C2's last-can check), boost/speed (B6,
 *     D9), HUD style (D1), custom-track state (D5) and soundtrack
 *     areas (D4) have no proven reader yet and feed neutral values;
 *   - mod-pack detection has no reader yet (gate stays open).
 */
#include <time.h>
#include "../src/platform/encore_env.h" /* item 15: readers go through the overlay (Review 3) */

#define ACHR_TICK_PERIOD 10
#define ACHR_AREA_PERIOD 600
#define ACHR_STAGE_TABLE 0x0021C098u  /* data_0021C098: 14 stage ids */

static int s_achr_on = -1;
static ach_state s_achr_state;
static ach_session s_achr_sess;
static ach_banner_queue s_achr_queue;
static int s_achr_loaded;
static int s_achr_had_unlocked;
static int s_achr_first_eval = 1;
static int s_achr_dirty;
static uint32_t s_achr_tick;
static uint32_t s_achr_secs;
static uint32_t s_achr_last_write;
static int s_achr_map_jumped;
static int s_achr_cheats;
static int s_achr_versus;
static char s_achr_today[11];
static uint32_t s_achr_today_ymd;
static int s_achr_last_area = -1;
static int s_achr_last_skater = -1;
static double s_achr_last_skater_t;
static int s_achr_banner_showing = -3;  /* -3 none, -2 summary, else track */
static int s_achr_summary_count;
static uint32_t s_achr_prev_wallrides, s_achr_prev_pipeairs,
    s_achr_prev_handplants;
static float s_achr_prev_grind;
static int s_achr_areas_done;
static recomp_func_t s_achr_area_done_fn, s_achr_area_total_fn;

static int achr_on(void)
{
    const char *v;
    if (s_achr_on >= 0) return s_achr_on;
    v = encore_env_get("RECOMP_ACHIEVEMENTS");
    s_achr_on = (v && v[0] == '1') ? 1 : 0;
    return s_achr_on;
}

static void achr_path(char *out, size_t cap)
{
    const char *lp = grfi_ledger_path();
    const char *slash = lp ? strrchr(lp, '/') : NULL;
    if (slash && (size_t)(slash - lp) + 18 < cap) {
        memcpy(out, lp, (size_t)(slash - lp) + 1);
        strcpy(out + (slash - lp) + 1, "achievements.txt");
        return;
    }
    snprintf(out, cap, "achievements.txt");
}

static void achr_load(void)
{
    char path[1024];
    int i;
    if (s_achr_loaded) return;
    s_achr_loaded = 1;
    ach_state_init(&s_achr_state);
    ach_session_init(&s_achr_sess);
    ach_banner_init(&s_achr_queue);
    achr_path(path, sizeof path);
    ach_load_file(&s_achr_state, path);
    for (i = 0; i < ACH_TRACKS; i++)
        s_achr_had_unlocked += s_achr_state.unlocked[i] ? 1 : 0;
    {
        time_t t = time(NULL);
        struct tm *lt = localtime(&t);
        if (lt) {
            snprintf(s_achr_today, sizeof s_achr_today, "%04d-%02d-%02d",
                     lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday);
            s_achr_today_ymd = (uint32_t)(lt->tm_year + 1900) * 10000u +
                               (uint32_t)(lt->tm_mon + 1) * 100u +
                               (uint32_t)lt->tm_mday;
        }
    }
    ach_event_day(&s_achr_state, s_achr_today_ymd, 0, s_achr_today);
}

/* The cheat/mod gate (build note section 7): cheats used at any
 * point in the sitting, or a versus sitting, pause session feats.
 * The map jump is its own latch inside the snapshot. Mod-pack
 * detection has no reader yet. */
static int achr_gated(void)
{
    if (s_cheat_no_damage || s_cheat_stage_unlock ||
        s_cheat_btn_health || s_cheat_btn_cans)
        s_achr_cheats = 1;
    return s_achr_cheats || s_achr_versus;
}

const char *xbox_ach_paused_reason(void)
{
    if (!achr_on()) return NULL;
    if (s_achr_cheats) return "Cheats pause the run";
    if (s_achr_versus) return "Versus pauses the run";
    return NULL;
}

void ach_on_map_jump(void)
{
    if (achr_on()) s_achr_map_jumped = 1;
}

/* A stage load tears the old stage's guest pages down, and the
 * player object lives in them: the cached player pointer must die
 * with the stage. recomp_manual.c's stage_note calls this the
 * moment a stage file opens (the same point that leaves the Deck
 * strip's area), and the camera wrap re-points it, through
 * ach_player_set below, when play resumes in the new stage.
 * Until then the 1 Hz frame below
 * and the probe's reads see no player: xbox_guest_span is a range
 * check only and cannot prove the pages are still backed, which is
 * how the tick faulted on a torn-down player (row 1014). Ungated
 * on purpose: the pointer is stale whoever reads it, the probe
 * included, so this does not wait on either feature's switch. */
void ach_player_invalidate(void)
{
    ach_player_clear();
}

/* Row 1026 check 1, reworked by row 1039 (b): the clear above is
 * not enough on its own. The camera wrap runs on its own calls, and
 * during Now Loading it can still be looking at the old stage's
 * camera object, whose character is the player the load is tearing
 * down: left alone it would store that player straight back into
 * s_player_va after stage_note dropped it, or after the free hook
 * dropped it when the pages went.
 *
 * So a mission load (recomp_manual.c's mission_hook, the .bin/.dat
 * load point) opens a window, and the camera wrap's re-point goes
 * through ach_player_set. The first version closed the window at
 * the next flow step -- but the flow step runs every frame, Now
 * Loading included, so the window covered about a frame and neither
 * the teardown nor the loading screens. Now the window closes only
 * when a NEW player is seen: a store of the address dropped at load
 * begin is refused while its pages are still unreadable (that is
 * the stale camera, pointing at the torn-down player), and any
 * other store -- a different address, or the same address after its
 * pages were committed again, which is a new player standing where
 * the old one was -- is accepted and closes the window. A stage
 * with no player yet simply leaves the window open and the pointer
 * at zero. The bitmap (xbox_guest_readable) is the backstop either
 * way: every reader checks it, so even a store that slips through
 * cannot be read on a dead page. */
static int s_ach_loading;
/* s_ach_dropped_va is declared in ach_probe.c, above
 * ach_player_clear: every drop records it there. */

/* Review 3 (e9efe83 #2), the window's real end. The page check alone
 * did little in the common timing: at a map jump the camera re-stores
 * the old player one frame after load begin, while its pages are still
 * mapped, so the store was accepted and closed the window (Brandon's
 * 0.2.34 log: "load begin ... 023DEA10" then "load end: new player
 * 023DEA10" one frame later, every jump). Now the dropped address is
 * refused for as long as the window is open, whatever the bitmap says,
 * and the flow step closes the window once the game has left play for
 * the load and come back to it (ach_load_flow_step). A different
 * address still closes it at once, as before. If the flow never leaves
 * play, the window closes after ACH_LOAD_PLAY_GRACE_S of play with a
 * line saying so, so achievements never stop silently. */
#define ACH_LOAD_PLAY_GRACE_S 10.0
static int s_ach_left_play;     /* the flow left play since load begin */
static double s_ach_play_from;  /* when this window's play run started; 0 = none */

void ach_load_begin(void)
{
    uint32_t dropped = ach_player_get();
    /* Review 3 (e9efe83 #1): never overwrite the remembered dropped
     * player with 0. mission_hook calls this for both halves of a
     * mission load (.bin, then .dat), and stage_note's invalidate
     * or the free hook can clear the pointer between the two calls;
     * the second call then read 0, the window forgot who it was
     * guarding against, and the stale camera's store of the old
     * player was accepted and closed it. Every drop records the
     * last non-zero pointer (ach_player_clear), so a live pointer
     * is all that updates it here. */
    if (dropped)
        __atomic_store_n(&s_ach_dropped_va, dropped, __ATOMIC_RELAXED);
    else
        dropped = __atomic_load_n(&s_ach_dropped_va, __ATOMIC_RELAXED);
    __atomic_store_n(&s_ach_left_play, 0, __ATOMIC_RELAXED);
    if (!__atomic_exchange_n(&s_ach_loading, 1, __ATOMIC_ACQ_REL))
        fprintf(stderr, "[ACH] load begin: player %08X dropped, game frame %u\n",
                dropped, s_game_frames);
}

/* Called every flow step with the flow's state (+0x5C) and the pad
 * clock. Play is state 15 or 31, the gate the music consumers use. */
void ach_load_flow_step(uint32_t state, double now)
{
    int play = state == 15u || state == 31u;
    if (!__atomic_load_n(&s_ach_loading, __ATOMIC_ACQUIRE)) return;
    if (!play) {
        __atomic_store_n(&s_ach_left_play, 1, __ATOMIC_RELAXED);
        s_ach_play_from = 0;
        return;
    }
    if (s_ach_play_from == 0) s_ach_play_from = now > 0 ? now : 1e-9;
    if (__atomic_load_n(&s_ach_left_play, __ATOMIC_RELAXED)) {
        if (__atomic_exchange_n(&s_ach_loading, 0, __ATOMIC_ACQ_REL))
            fprintf(stderr, "[ACH] load end: back in play (state %u), player %08X, game frame %u\n",
                    state, ach_player_get(), s_game_frames);
        s_ach_play_from = 0;
    } else if (now - s_ach_play_from >= ACH_LOAD_PLAY_GRACE_S) {
        if (__atomic_exchange_n(&s_ach_loading, 0, __ATOMIC_ACQ_REL))
            fprintf(stderr, "[ACH] load end: %.0f s of play and the flow never left it; window closed, player %08X, game frame %u\n",
                    ACH_LOAD_PLAY_GRACE_S, ach_player_get(), s_game_frames);
        s_ach_play_from = 0;
    }
}

int ach_load_in_progress(void)
{
    return __atomic_load_n(&s_ach_loading, __ATOMIC_ACQUIRE);
}

void ach_player_set(uint32_t who)
{
    if (__atomic_load_n(&s_ach_loading, __ATOMIC_ACQUIRE)) {
        uint32_t dropped =
            __atomic_load_n(&s_ach_dropped_va, __ATOMIC_RELAXED);
        if (who && who == dropped)
            return;   /* the stale camera, or a new player at the old
                       * address that the flow's return to play lets in */
        if (who) {
            __atomic_store_n(&s_ach_loading, 0, __ATOMIC_RELEASE);
            fprintf(stderr, "[ACH] load end: new player %08X, game frame %u\n",
                    who, s_game_frames);
        }
    }
    __atomic_store_n(&s_player_va, who, __ATOMIC_RELEASE);
}

/* Row 1026 check 2, belt and braces, reworked by row 1039 (a): a
 * stage can also lose its player without a mission load (a map
 * jump, a garage exit, a retry), and then nothing calls
 * ach_player_invalidate. The kernel paths that take a guest page's
 * access away (NtFreeVirtualMemory's decommit and release,
 * MmFreeContiguousMemory, and MmSetAddressProtect to PAGE_NOACCESS
 * or a guard page, in src/kernel) call this with the range they are
 * unmapping or protecting; when it overlaps the player object --
 * the WHOLE object, [va, va + ACHP_PLAYER_SPAN): the tick reads to
 * +0x10B8 and the read that crashed sits at +0x1060, so watching
 * only the first page left the second page's free invisible -- the
 * pointer dies with the mapping instead of pointing into it.
 *
 * A zero size is an empty range and drops nothing: a decommit with
 * *RegionSize 0 unmaps nothing either (the POSIX shim's
 * protect_within_host_pages skips it, and the Windows in-view path
 * protects no page for it), so there is nothing to drop for; every
 * path that does unmap passes a real size.
 *
 * A spurious drop costs nothing -- the camera wrap re-points on its
 * next call -- while a missed one is the row 1014 fault, so the
 * hook errs on the side of dropping. The frees that change no
 * protection (ExFreePool, MmFreeSystemMemory and the other
 * xbox_HeapFree callers) are deliberately not hooked: their blocks
 * stay readable in the bitmap, and a block reused under the pointer
 * is the game's own live object by then, which the camera wrap
 * re-points away from on its next call; a spurious credit is the
 * worst they can feed the tick. */
void ach_player_free_hook(uint32_t base, uint32_t size)
{
    uint32_t va = ach_player_get();
    uint64_t lo = base, hi = lo + size;
    if (!va || !size) return;
    if (lo < (uint64_t)va + ACHP_PLAYER_SPAN && (uint64_t)va < hi) {
        ach_player_clear();
        fprintf(stderr, "[ACH] player %08X dropped: free of %08X + %X overlaps it, game frame %u\n",
                va, base, size, s_game_frames);
    }
}

static int achr_gmvar459(void)
{
    uint32_t gm;
    if (!xbox_guest_span(ACHP_GM_PTR, 4u)) return 0;
    gm = achp_rd32(ACHP_GM_PTR);
    if (!gm || !xbox_guest_span(gm, ACHP_GM_VARS + 4u * (ACHP_GM_CREDITS + 1u)))
        return 0;
    return (int32_t)achp_rd32(gm + ACHP_GM_VARS + 4u * ACHP_GM_CREDITS) != 0;
}

/* A guest getter call in the shape of hud_tags_getter_call, with
 * the save/flag object as the method's object (the func_0003Axxx
 * family are its methods at desk level). Results are the caller's
 * to sanity-check; a failed lookup reads as no data. */
static int32_t achr_save_getter(recomp_func_t *slot, uint32_t fnaddr,
                                uint32_t arg)
{
    uint32_t sv[8];
    int top = g_fp_top;
    int32_t r;
    if (!*slot) *slot = recomp_lookup(fnaddr);
    if (!*slot) return -1;
    sv[0] = g_eax; sv[1] = g_ecx; sv[2] = g_edx; sv[3] = g_ebx;
    sv[4] = g_esp; sv[5] = g_ebp; sv[6] = g_esi; sv[7] = g_edi;
    g_esp -= 4; MEMW32(g_esp, arg);
    g_esp -= 4; MEMW32(g_esp, fnaddr);
    g_ecx = ACHP_SAVE_VA;
    (*slot)();
    r = (int32_t)g_eax;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3];
    g_esp = sv[4]; g_ebp = sv[5]; g_esi = sv[6]; g_edi = sv[7];
    g_fp_top = top;
    return r;
}

/* Per-area graffiti counts (A4). District counts stay zero: the
 * stage table's district grouping is not desk-proven. */
static void achr_read_areas(ach_snapshot *snap)
{
    int i, done_areas = 0;
    for (i = 0; i < ACH_AREAS; i++) {
        uint32_t sid = achp_rd32(ACHR_STAGE_TABLE + 4u * (uint32_t)i);
        int32_t total, done;
        if (!sid || sid > 256) continue;
        total = achr_save_getter(&s_achr_area_total_fn, 0x0003A130u, sid);
        done = achr_save_getter(&s_achr_area_done_fn, 0x0003A0A0u, sid);
        if (total <= 0 || total > 64 || done < 0 || done > total) continue;
        if (done >= total) done_areas++;
    }
    s_achr_areas_done = done_areas;
    snap->areas_done = (uint32_t)done_areas;
}

static void achr_snapshot(ach_snapshot *snap)
{
    const uint32_t base = ACHP_SAVE_VA;
    achp_save_view v;
    unsigned b, i;
    memset(snap, 0, sizeof *snap);
    if (!xbox_guest_span(base, ACHP_SAVE_SPAN)) return;
    memset(&v, 0, sizeof v);
    v.chapter = achp_rd32(base + ACHP_OFF_CHAPTER);
    v.play_frames = achp_rd32(base + ACHP_OFF_PLAYFRAMES);
    {
        static const uint32_t bank_off[4] = {
            ACHP_OFF_BANK0, ACHP_OFF_BANK1, ACHP_OFF_BANK2, ACHP_OFF_BANK3
        };
        for (b = 0; b < 4u; b++)
            for (i = 0; i < 16u; i++)
                v.bank_words[b][i] = achp_rd32(base + bank_off[b] + 4u * i);
    }
    for (i = 0; i < 8u; i++)
        v.design_words[i] = achp_rd32(base + ACHP_OFF_DESIGNS + 4u * i);
    {
        static achp_tr_entry e[ACHP_TR_COUNT];
        unsigned kinds_with_jet = 0;
        int seen_kind[ACHP_TR_KINDS] = {0, 0, 0, 0};
        for (i = 0; i < ACHP_TR_COUNT; i++) {
            uint32_t at = base + ACHP_OFF_TESTRUN + ACHP_TR_ENTRY_SIZE * i;
            const uint8_t *p;
            e[i].value = (int32_t)achp_rd32(at);
            p = (const uint8_t *)g_xbox_mem_offset + at + 4u;
            e[i].bytes[0] = p[0]; e[i].bytes[1] = p[1]; e[i].bytes[2] = p[2];
            if (e[i].value == 5 || e[i].bytes[0] == 5 ||
                e[i].bytes[1] == 5 || e[i].bytes[2] == 5)
                seen_kind[(i / ACHP_TR_SLOTS) % ACHP_TR_KINDS] = 1;
        }
        for (i = 0; i < ACHP_TR_KINDS; i++) kinds_with_jet += seen_kind[i] ? 1 : 0;
        snap->tr_kinds_jet = kinds_with_jet;
    }
    snap->save_loaded = 1;
    snap->swapped = achp_save_blank(&v) != 0;
    snap->map_jumped = s_achr_map_jumped;
    snap->chapter = v.chapter;
    snap->ending = achr_gmvar459();
    {
        const uint32_t *b3 = v.bank_words[3];
        snap->tapes = achp_range_popcount(b3, ACHP_TAPES_FIRST, ACHP_TAPES_COUNT);
        snap->challenges = achp_range_popcount(b3, ACHP_CHAL_FIRST, ACHP_CHAL_COUNT);
        for (i = 0; i < ACH_AREAS; i++)
            snap->chal_by_area[i] =
                achp_range_popcount(b3, ACHP_CHAL_FIRST + 5u * i, 5u);
        snap->tutorials = achp_range_popcount(b3, ACHP_TUT_FIRST, ACHP_TUT_COUNT);
    }
    snap->designs_total = achp_designs_total(v.design_words);
    for (i = 0; i < ACH_GROUPS; i++)
        snap->designs_group[i] = achp_designs_group(v.design_words, i);
    if ((s_achr_tick % ACHR_AREA_PERIOD) == 0 && !snap->swapped)
        achr_read_areas(snap);
    else
        snap->areas_done = (uint32_t)s_achr_areas_done;
}

/* The current area as an index 0..13: s_hud_area_stage carries the
 * area_stage_step stage value; accept it as an index when small,
 * else match it against the stage table. */
static int achr_area_index(void)
{
    int st = __atomic_load_n(&s_hud_area_stage, __ATOMIC_ACQUIRE);
    int i;
    if (st >= 0 && st < ACH_AREAS) return st;
    if (st > 0)
        for (i = 0; i < ACH_AREAS; i++)
            if ((int)achp_rd32(ACHR_STAGE_TABLE + 4u * (uint32_t)i) == st)
                return i;
    return -1;
}

static void achr_frame(ach_frame *f)
{
    uint32_t va = ach_player_get();
    memset(f, 0, sizeof *f);
    f->skater = -1;
    f->area = achr_area_index();
    f->hud_style = -1;      /* no proven reader yet (D1) */
    f->health_tenths = -1;  /* no proven reader yet (B7) */
    f->ending = achr_gmvar459();
    if (!va || !xbox_guest_readable(va, ACHP_PLAYER_SPAN)) return;
    f->skater = (int)achp_rd32(va + ACHP_P_SKATER);
    {
        uint32_t g, p;
        float gf, pf;
        g = achp_rd32(va + ACHP_P_GRIND);
        p = achp_rd32(va + ACHP_P_POLE);
        memcpy(&gf, &g, 4);
        memcpy(&pf, &p, 4);
        /* the counters read as float seconds (desk level); a value
         * outside a sane band reads as no data */
        f->grind_secs = (gf >= 0.0f && gf < 3600.0f) ? (uint32_t)gf : 0;
        f->pole_secs = (pf >= 0.0f && pf < 3600.0f) ? (uint32_t)pf : 0;
        if (gf > s_achr_prev_grind) f->variety_bits |= 1u;
        s_achr_prev_grind = gf;
    }
    f->combo_on = achp_rd32(va + ACHP_P_COMBO) != 0;
    {
        uint32_t wr = achp_rd32(va + ACHP_P_WALLRIDES);
        uint32_t pa = achp_rd32(va + ACHP_P_PIPEAIRS);
        uint32_t hp = achp_rd32(va + ACHP_P_HANDPLANTS);
        f->wallrides_delta = achp_counter_delta(s_achr_prev_wallrides, wr);
        if (f->wallrides_delta) f->variety_bits |= 2u;
        if (achp_counter_delta(s_achr_prev_handplants, hp)) f->variety_bits |= 4u;
        f->pipe_air = achp_counter_delta(s_achr_prev_pipeairs, pa) != 0;
        if (f->pipe_air) f->variety_bits |= 8u;
        s_achr_prev_wallrides = wr;
        s_achr_prev_pipeairs = pa;
        s_achr_prev_handplants = hp;
    }
    /* versus latch: two different skaters live within half a
     * second of each other reads as a second player present */
    {
        double now = jsrf_now();
        if (f->skater >= 0 && s_achr_last_skater >= 0 &&
            f->skater != s_achr_last_skater &&
            now - s_achr_last_skater_t < 0.5)
            s_achr_versus = 1;
        if (f->skater >= 0 && f->skater != s_achr_last_skater) {
            s_achr_last_skater = f->skater;
            s_achr_last_skater_t = now;
        }
    }
    /* a new area starts a C3/D3 visit with the game's own
     * current-area counts */
    if (f->area >= 0 && f->area != s_achr_last_area) {
        int32_t total = 0, done = 0;
        if (s_tags_total_fn)
            total = hud_tags_getter_call(s_tags_total_fn, HUD_TAGS_TOTAL_FN, 0, 0);
        if (s_tags_done_fn)
            done = hud_tags_getter_call(s_tags_done_fn, HUD_TAGS_DONE_FN, 0, 0);
        if (total > 0 && done >= 0 && done <= total)
            ach_visit_begin(&s_achr_sess, (uint32_t)done, (uint32_t)total);
        s_achr_last_area = f->area;
    }
}

static void achr_push(uint64_t newly)
{
    if (!newly) return;
    ach_banner_push(&s_achr_queue, newly);
    s_achr_dirty = 1;
}

void ach_runtime_tick(void)
{
    if (!achr_on()) return;
    achr_load();
    s_achr_tick++;
    if ((s_achr_tick % ACHR_TICK_PERIOD) == 0) {
        ach_snapshot snap;
        uint64_t newly;
        achr_snapshot(&snap);
        newly = ach_eval_save(&s_achr_state, &snap, s_achr_today);
        if (s_achr_first_eval) {
            s_achr_first_eval = 0;
            if (!s_achr_had_unlocked && newly) {
                /* an old save meeting the record for the first
                 * time: one summary banner, not a queue of them */
                int n = 0, i;
                for (i = 0; i < ACH_TRACKS; i++)
                    n += (newly & ach_bit(i)) ? 1 : 0;
                ach_banner_init(&s_achr_queue);
                s_achr_queue.summary = n;
                s_achr_dirty = 1;
                newly = 0;
            }
        }
        achr_push(newly);
    }
    if ((s_achr_tick % 60u) == 0) {
        ach_frame f;
        s_achr_secs++;
        achr_frame(&f);
        achr_push(ach_tick(&s_achr_state, &s_achr_sess, &f, 1,
                           achr_gated(), s_achr_today));
    }
    if (s_achr_dirty && s_achr_tick - s_achr_last_write > 1800) {
        char path[1024];
        achr_path(path, sizeof path);
        if (ach_save_file(&s_achr_state, path)) {
            s_achr_dirty = 0;
            s_achr_last_write = s_achr_tick;
        }
    }
}

void ach_runtime_spot(int id)
{
    uint64_t newly;
    (void)id;
    if (!achr_on()) return;
    achr_load();
    newly = ach_event_spot(&s_achr_state, &s_achr_sess,
                           s_achr_last_skater, -1, g_achp_last_imported,
                           s_achr_secs, achr_gated(), s_achr_today);
    /* the spot may have finished the area: judge the visit */
    {
        int32_t total = 0, done = 0;
        if (s_tags_total_fn)
            total = hud_tags_getter_call(s_tags_total_fn, HUD_TAGS_TOTAL_FN, 0, 0);
        if (s_tags_done_fn)
            done = hud_tags_getter_call(s_tags_done_fn, HUD_TAGS_DONE_FN, 0, 0);
        if (total > 0 && done >= total)
            newly |= ach_event_area_finished(&s_achr_state, &s_achr_sess,
                                             achr_gated(), s_achr_today);
    }
    achr_push(newly);
}

void ach_runtime_song(int id)
{
    if (!achr_on()) return;
    achr_load();
    achr_push(ach_event_song(&s_achr_state, id, achr_gated(), s_achr_today));
}

/* ---- menu-side reads ------------------------------------------------ */

const ach_state *xbox_ach_get_state(void)
{
    return achr_on() ? &s_achr_state : NULL;
}

/* The banner on screen: returns 1 and fills *track (a track index,
 * or -2 for the old-save summary, with *summary_count then set)
 * while one is showing or waiting. The menu side calls
 * xbox_ach_banner_done() when it leaves the screen; slide/reel
 * animation belongs to the menu side (ach_card draws at x=28). */
int xbox_ach_banner(int *track, int *summary_count)
{
    int t;
    if (!achr_on()) return 0;
    if (s_achr_banner_showing != -3) {
        if (track) *track = s_achr_banner_showing;
        if (summary_count) *summary_count = s_achr_summary_count;
        return 1;
    }
    if (s_achr_queue.summary > 0) s_achr_summary_count = s_achr_queue.summary;
    t = ach_banner_next(&s_achr_queue);
    if (t == -1) return 0;
    s_achr_banner_showing = t;
    if (track) *track = t;
    if (summary_count) *summary_count = s_achr_summary_count;
    return 1;
}

void xbox_ach_banner_done(void)
{
    s_achr_banner_showing = -3;
    s_achr_summary_count = 0;
}
