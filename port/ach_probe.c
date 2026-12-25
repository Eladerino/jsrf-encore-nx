/* ach_probe.c -- Achievements stage 1 PROBE: the guest-side wiring.
 *
 * Included by recomp_manual.c at its end (the camera_walls_guest.h
 * pattern), so it sees that file's guest registers, g_xbox_mem_offset,
 * xbox_guest_span, MEM32, jsrf_now, s_player_va and the graffiti
 * ledger (grfi_ledger_path / grfi_ledger_read). The pure pieces are
 * ach_probe.h. READ-ONLY: nothing here writes guest memory, and with
 * RECOMP_ACH_PROBE unset (the default) every entry point returns
 * after one flag check.
 *
 * Log lines, all prefixed [ACHP]:
 *   save     every 10 probe ticks: chapter, play frames, the four
 *            flag banks' popcounts, bank 3's 16 words in full, the
 *            three probe ranges' popcounts (tapes / challenges /
 *            tutorials + tutorial unlocks), designs total + per
 *            size group, Test Run stats for all four representations,
 *            the byte at +0x6FF8 (grid_6ff8[0][0][0]'s low byte per
 *            the decomp -- logged as data, never as a tag flag).
 *   swap     on blank<->real transitions of the save block: a blank
 *            block is the swapped Test Run/tutorial block and is
 *            never treated as real data.
 *   player   on change: state, combo, longest grind, wall rides,
 *            longest pole, pipe airs, handplants, skater id. Read
 *            with the probe's own 0x10B8 span check; the HUD's
 *            LK_CHR_NEED (0xFE0) is NOT widened.
 *   spot     from the sub_00106D90 wrap (kind 0): the id the game
 *            published for the finished spot.
 *   spray    from the sub_0008D280 wrap: the player's team/colour
 *            words (+0xC9C/+0xCA0) on change, plus the graffiti
 *            import ledger's slots and whether any ledger slot
 *            equals the team word (a candidate D2 mapping only --
 *            the desk check found no design id crossing this call,
 *            so the match result is logged as unproven either way).
 *   credits  on change of game manager variable 459 (0x1CB).
 */

static int achp_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_ACH_PROBE"); on = e && *e == '1'; }
    return on;
}

static uint32_t achp_rd32(uint32_t va)
{
    return *(const uint32_t *)((const uint8_t *)g_xbox_mem_offset + va);
}

/* The cached player pointer (recomp_manual.c's s_player_va) is
 * written by the camera wrap's re-point (ach_player_set), the
 * stage-load invalidate and the kernel free hook, and read by the
 * tick, this probe and the robo/spray diagnostics. Every access in
 * this wiring goes through these two. Most writers run under the
 * one guest lock, but not all: stage_note's invalidate is called
 * from xbox_file_open_hook inside NtCreateFile, and the dispatcher
 * runs NtCreateFile with the guest lock dropped (review 3), so a
 * clear can land beside the camera wrap's set on the game thread.
 * The atomics keep the value itself untorn and a reader works from
 * the one value it loads here (row 1039); a clear racing a set can
 * still be lost, and the page truth behind the pointer --
 * xbox_guest_readable (xbox_memory_layout.h), which a span check
 * alone cannot give -- is the backstop that keeps even that
 * harmless: a dead page is never read. */
/* The last non-zero player pointer a drop took (ach_runtime.c's
 * load window guards against its return; see ach_load_begin).
 * Declared here because ach_player_clear below is what records it,
 * and ach_runtime.c is included after this file. */
static uint32_t s_ach_dropped_va;

static uint32_t ach_player_get(void)
{
    return __atomic_load_n(&s_player_va, __ATOMIC_ACQUIRE);
}

static void ach_player_clear(void)
{
    uint32_t old = __atomic_exchange_n(&s_player_va, 0, __ATOMIC_ACQ_REL);
    /* Review 3 (e9efe83 #1): remember the last non-zero pointer a
     * drop took. The load window's guard is "who == dropped", and a
     * second ach_load_begin after this clear reads the pointer as
     * 0 -- recording the drop here is what keeps the window from
     * forgetting who it is guarding against. */
    if (old) __atomic_store_n(&s_ach_dropped_va, old, __ATOMIC_RELAXED);
}

/* ---- the save block ------------------------------------------------ */

static int s_achp_blank = -1;   /* -1 unknown, 0 real, 1 swapped-blank */

static void achp_save_read(void)
{
    const uint32_t base = ACHP_SAVE_VA;
    achp_save_view v;
    unsigned b, i;
    int blank;
    if (!xbox_guest_span(base, ACHP_SAVE_SPAN)) {
        static int said;
        if (!said) { said = 1; fprintf(stderr, "[ACHP] save block %08X not in guest span; save reads off\n", base); }
        return;
    }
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
        unsigned v5, b5;
        int32_t mx;
        for (i = 0; i < ACHP_TR_COUNT; i++) {
            uint32_t at = base + ACHP_OFF_TESTRUN + ACHP_TR_ENTRY_SIZE * i;
            e[i].value = (int32_t)achp_rd32(at);
            {
                const uint8_t *p = (const uint8_t *)g_xbox_mem_offset + at + 4u;
                e[i].bytes[0] = p[0]; e[i].bytes[1] = p[1]; e[i].bytes[2] = p[2];
            }
        }
        achp_tr_stats(e, ACHP_TR_COUNT, &v5, &b5, &mx);
        v.tr_value5 = v5; v.tr_byte5 = b5; v.tr_max = mx;
    }
    blank = achp_save_blank(&v);
    if (s_achp_blank >= 0 && blank != s_achp_blank)
        fprintf(stderr, "[ACHP] swap: save block %s (t=%.2f)\n",
                blank ? "REAL -> BLANK (swapped block: Test Run/tutorial; not data)"
                      : "BLANK -> REAL (swapped block restored)",
                jsrf_now());
    s_achp_blank = blank;
    if (blank) {
        fprintf(stderr, "[ACHP] save: SWAPPED-BLANK block; fields not treated as data (t=%.2f)\n",
                jsrf_now());
        return;
    }
    {
        const uint32_t *b3 = v.bank_words[3];
        unsigned gv5, gg5, gh5;
        int32_t gmx, ggmx, ghmx;
        achp_grid_stats((const int32_t *)((const uint8_t *)g_xbox_mem_offset + base + ACHP_OFF_TR_VALUES),
                        ACHP_TR_COUNT, &gv5, &gmx);
        achp_grid_stats((const int32_t *)((const uint8_t *)g_xbox_mem_offset + base + ACHP_OFF_TR_GRID_LO),
                        40u, &gg5, &ggmx);
        achp_grid_stats((const int32_t *)((const uint8_t *)g_xbox_mem_offset + base + ACHP_OFF_TR_GRID_HI),
                        40u, &gh5, &ghmx);
        fprintf(stderr,
                "[ACHP] save t=%.2f chapter %u playframes %u banks pc %u/%u/%u/%u "
                "tapes %u/%u chal %u/%u tut %u/%u tutunlock %u/%u designs %u/140 groups %u %u %u %u %u "
                "testrun value5 %u byte5 %u max %d | values6a58 five %u max %d | grid6f58 five %u max %d "
                "| grid6ff8 five %u max %d byte6FF8 %u\n",
                jsrf_now(), v.chapter, v.play_frames,
                achp_bank_popcount(v.bank_words[0]), achp_bank_popcount(v.bank_words[1]),
                achp_bank_popcount(v.bank_words[2]), achp_bank_popcount(v.bank_words[3]),
                achp_range_popcount(b3, ACHP_TAPES_FIRST, ACHP_TAPES_COUNT), ACHP_TAPES_COUNT,
                achp_range_popcount(b3, ACHP_CHAL_FIRST, ACHP_CHAL_COUNT), ACHP_CHAL_COUNT,
                achp_range_popcount(b3, ACHP_TUT_FIRST, ACHP_TUT_COUNT), ACHP_TUT_COUNT,
                achp_range_popcount(b3, ACHP_TUT_UNLOCK, ACHP_TUT_COUNT), ACHP_TUT_COUNT,
                achp_designs_total(v.design_words),
                achp_designs_group(v.design_words, 0), achp_designs_group(v.design_words, 1),
                achp_designs_group(v.design_words, 2), achp_designs_group(v.design_words, 3),
                achp_designs_group(v.design_words, 4),
                v.tr_value5, v.tr_byte5, v.tr_max, gv5, gmx, gg5, ggmx, gh5, ghmx,
                ((const uint8_t *)g_xbox_mem_offset)[base + ACHP_OFF_TR_GRID_HI]);
        fprintf(stderr, "[ACHP] bank3 words:");
        for (i = 0; i < 16u; i++) fprintf(stderr, " %08X", b3[i]);
        fprintf(stderr, "\n");
        fflush(stderr);
    }
}

/* ---- the player object ---------------------------------------------- */

static void achp_player_read(void)
{
    static uint32_t last[8];
    static int have;
    static uint32_t last_va;
    uint32_t va = ach_player_get(), cur[8];
    static const uint32_t off[8] = {
        ACHP_P_STATE, ACHP_P_COMBO, ACHP_P_GRIND, ACHP_P_WALLRIDES,
        ACHP_P_POLE, ACHP_P_PIPEAIRS, ACHP_P_HANDPLANTS, ACHP_P_SKATER
    };
    int i, changed = 0;
    if (!va || !xbox_guest_readable(va, ACHP_PLAYER_SPAN)) return;
    for (i = 0; i < 8; i++) cur[i] = achp_rd32(va + off[i]);
    if (have && va == last_va)
        for (i = 0; i < 8; i++) if (cur[i] != last[i]) changed = 1;
    if (!have || va != last_va || changed) {
        fprintf(stderr,
                "[ACHP] player %08X state %u combo %u grind %u wallrides %u pole %u "
                "pipeairs %u handplants %u skater %u (t=%.2f)\n",
                va, cur[0], cur[1], cur[2], cur[3], cur[4], cur[5], cur[6], cur[7],
                jsrf_now());
        fflush(stderr);
    }
    memcpy(last, cur, sizeof last);
    have = 1;
    last_va = va;
}

/* ---- the credits mark ------------------------------------------------ */

static void achp_credits_read(void)
{
    static int32_t last = -2;
    uint32_t gm;
    int32_t val;
    if (!xbox_guest_span(ACHP_GM_PTR, 4u)) return;
    gm = achp_rd32(ACHP_GM_PTR);
    if (!gm || !xbox_guest_span(gm, ACHP_GM_VARS + 4u * (ACHP_GM_CREDITS + 1u))) return;
    val = (int32_t)achp_rd32(gm + ACHP_GM_VARS + 4u * ACHP_GM_CREDITS);
    if (val != last) {
        fprintf(stderr, "[ACHP] credits gmvar459 %d -> %d (t=%.2f)\n",
                (int)last, (int)val, jsrf_now());
        fflush(stderr);
        last = val;
    }
}

/* ---- entry points called from recomp_manual.c ------------------------ */

static unsigned s_achp_tick;

static void ach_probe_tick(void)
{
    if (!achp_on()) return;
    s_achp_tick++;
    achp_player_read();
    achp_credits_read();
    if (s_achp_tick % 10u == 0) achp_save_read();
}

static void ach_probe_spot(uint32_t id)
{
    if (!achp_on()) return;
    /* s_player_va is zeroed when a stage load begins (row 1014), so
     * after a teardown this reads the no-skater sentinel, never the
     * torn-down player's pages, on the same guard as the tick: one
     * atomic load, and the pages must be readable, not just in
     * range (row 1039). */
    {
        uint32_t va = ach_player_get();
        fprintf(stderr, "[ACHP] spot done: id %08X (owner range 115E..1162 is the popup set) skater %u (t=%.2f)\n",
                id,
                (va && xbox_guest_readable(va, ACHP_PLAYER_SPAN))
                    ? achp_rd32(va + ACHP_P_SKATER) : 0xFFFFFFFFu,
                jsrf_now());
    }
    fflush(stderr);
}

/* The most recent spray's ledger-match result, for the stage 3
 * runtime's D2 feed (same candidate mapping, same caveat). */
int g_achp_last_imported;

/* Called by the sub_0008D280 wrap after the generated body ran, with
 * the player object the call ran on. Logs the spray team/colour words
 * on change and the import ledger's view of them. */
static void ach_probe_spray(uint32_t player)
{
    static uint32_t last_team, last_colour, last_va;
    static int have;
    uint32_t team, colour;
    if (!achp_on()) return;
    if (!player || !xbox_guest_readable(player, ACHP_PLAYER_SPAN)) return;
    team = achp_rd32(player + ACHP_P_TEAM);
    colour = achp_rd32(player + ACHP_P_COLOUR);
    if (have && player == last_va && team == last_team && colour == last_colour) return;
    have = 1; last_va = player; last_team = team; last_colour = colour;
    {
        static grfi_ledger_entry entries[GRFI_SLOTS];
        int n = grfi_ledger_read(grfi_ledger_path(), entries, GRFI_SLOTS), i, match = 0;
        fprintf(stderr, "[ACHP] spray: player %08X team/c9c %u colour/ca0 %u ledger entries %d slots:",
                player, team, colour, n);
        for (i = 0; i < n; i++) {
            fprintf(stderr, " %d", entries[i].slot);
            if ((uint32_t)entries[i].slot == team) match = 1;
        }
        g_achp_last_imported = match;
        fprintf(stderr, " slot==team match %d (candidate mapping only, unproven) (t=%.2f)\n",
                match, jsrf_now());
        fflush(stderr);
    }
}
