/* Host tests for port/achievements.h (stage 2): the build note's
 * host test list -- thresholds, counter resets, swapped save, fresh
 * save, file damage, crash, map jump, pauses, versus, banner queue --
 * plus a storage round trip. */
#include <stdio.h>
#include <string.h>
#include "achievements.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static const char *D = "2026-12-22";

static ach_snapshot fresh_save(void)
{
    ach_snapshot sn;
    memset(&sn, 0, sizeof sn);
    sn.save_loaded = 1;
    sn.chapter = 1;
    sn.designs_total = ACH_STARTERS;
    sn.designs_group[0] = 5; sn.designs_group[1] = 5;
    sn.designs_group[2] = 5; sn.designs_group[3] = 5;
    return sn;
}

static ach_frame frame0(void)
{
    ach_frame fr;
    memset(&fr, 0, sizeof fr);
    fr.skater = -1; fr.area = -1; fr.hud_style = -1; fr.health_tenths = -1;
    return fr;
}

int main(void)
{
    /* fresh save credits nothing */
    {
        ach_state st; ach_snapshot sn = fresh_save();
        ach_state_init(&st);
        CHECK(ach_eval_save(&st, &sn, D) == 0);
    }
    /* thresholds: one below, at, one over */
    {
        ach_state st; ach_snapshot sn = fresh_save();
        ach_state_init(&st);
        sn.tapes = 4; ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_C7]);
        sn.tapes = 5; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C7] && !st.unlocked[ACH_C8]);
        sn.tapes = 13; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C8]);
        sn.tutorials = 12; ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_A2]);
        sn.tutorials = 13; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_A2]);
        sn.designs_total = 49; ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_C4]);
        sn.designs_total = 50; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C4] && !st.unlocked[ACH_C6]);
        sn.designs_total = 140; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C6]);
        sn.designs_group[2] = 28; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C5]);
        sn.tr_kinds_jet = 3; ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_B10]);
        sn.tr_kinds_jet = 4; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_B10]);
        sn.challenges = 64; ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_C10]);
        sn.challenges = 65; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C10]);
        sn.chal_by_area[3] = 5; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C9]);
        sn.chapter = 2; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_A1]);
    }
    /* swapped save: credits nothing, clears nothing */
    {
        ach_state st; ach_snapshot sn = fresh_save();
        ach_state_init(&st);
        sn.tapes = 13; ach_eval_save(&st, &sn, D);
        CHECK(st.unlocked[ACH_C8]);
        sn.swapped = 1; sn.tapes = 0; sn.designs_total = 0; sn.chapter = 0;
        CHECK(ach_eval_save(&st, &sn, D) == 0);
        CHECK(st.unlocked[ACH_C8] && st.progress[ACH_C8] == 13);
    }
    /* map jump: story tracks never credit, the rest still do */
    {
        ach_state st; ach_snapshot sn = fresh_save();
        ach_state_init(&st);
        sn.map_jumped = 1; sn.chapter = 9; sn.ending = 1; sn.tapes = 13;
        ach_eval_save(&st, &sn, D);
        CHECK(!st.unlocked[ACH_A1] && !st.unlocked[ACH_A3] && !st.unlocked[ACH_D10]);
        CHECK(st.unlocked[ACH_C8]);
    }
    /* counter reset mid-run: a dropped combo credits nothing extra
     * and loses nothing already banked */
    {
        ach_state st; ach_session ss; ach_frame fr = frame0();
        ach_state_init(&st); ach_session_init(&ss);
        fr.combo_on = 1; fr.wallrides_delta = 4;
        ach_tick(&st, &ss, &fr, 20, 0, D);
        fr.wallrides_delta = 0;
        ach_tick(&st, &ss, &fr, 20, 0, D);
        CHECK(!st.unlocked[ACH_B9]);
        fr.combo_on = 0;
        ach_tick(&st, &ss, &fr, 1, 0, D);   /* combo ends at 40 s */
        CHECK(ss.combo_secs == 0);
        fr.combo_on = 1;
        ach_tick(&st, &ss, &fr, 45, 0, D);
        CHECK(st.unlocked[ACH_B9]);
        CHECK(st.unlocked[ACH_B3] == 0);    /* wall rides were per-combo */
    }
    /* pauses: gated ticks and events accrue nothing; resume works */
    {
        ach_state st; ach_session ss; ach_frame fr = frame0();
        ach_state_init(&st); ach_session_init(&ss);
        fr.skater = 0; fr.area = 0;
        ach_tick(&st, &ss, &fr, 600, 1, D);
        CHECK(ss.play_secs == 0 && st.skater_secs[0] == 0);
        ach_event_spot(&st, &ss, 0, 0, 1, 10, 1, D);
        CHECK(!st.unlocked[ACH_C2] && !st.unlocked[ACH_D2]);
        ach_tick(&st, &ss, &fr, 600, 0, D);
        CHECK(ss.play_secs == 600);
        ach_event_spot(&st, &ss, 0, 0, 1, 10, 0, D);
        CHECK(st.unlocked[ACH_C2] && st.unlocked[ACH_D2]);
    }
    /* C1: four spots inside a minute; C3/D3 visit rules */
    {
        ach_state st; ach_session ss;
        ach_state_init(&st); ach_session_init(&ss);
        ach_event_spot(&st, &ss, 1, 3, 0, 100, 0, D);
        ach_event_spot(&st, &ss, 1, 3, 0, 115, 0, D);
        ach_event_spot(&st, &ss, 1, 3, 0, 130, 0, D);
        CHECK(!st.unlocked[ACH_C1]);
        ach_event_spot(&st, &ss, 1, 3, 0, 145, 0, D);
        CHECK(st.unlocked[ACH_C1]);
        ach_visit_begin(&ss, 2, 6);         /* from a third done */
        ss.area_health_lost = 0;
        ach_event_spot(&st, &ss, 1, 3, 1, 200, 0, D);
        ach_event_area_finished(&st, &ss, 0, D);
        CHECK(st.unlocked[ACH_C3] && st.unlocked[ACH_D3]);
    }
    /* A8: eight different skaters */
    {
        ach_state st; ach_session ss;
        int i;
        ach_state_init(&st); ach_session_init(&ss);
        for (i = 0; i < 7; i++) ach_event_spot(&st, &ss, i, 3, 0, 1000 + i, 0, D);
        CHECK(!st.unlocked[ACH_A8]);
        ach_event_spot(&st, &ss, 7, 3, 0, 1010, 0, D);
        CHECK(st.unlocked[ACH_A8]);
    }
    /* D6 songs, D8 days, B8 race */
    {
        ach_state st; ach_session ss;
        int i;
        ach_state_init(&st); ach_session_init(&ss);
        for (i = 0; i < 14; i++) ach_event_song(&st, i, 0, D);
        CHECK(!st.unlocked[ACH_D6]);
        ach_event_song(&st, 14, 0, D);
        CHECK(st.unlocked[ACH_D6]);
        for (i = 0; i < 6; i++) ach_event_day(&st, 20261201 + i, 0, D);
        ach_event_day(&st, 20261201, 0, D);   /* same day again: no credit */
        CHECK(!st.unlocked[ACH_D8]);
        ach_event_day(&st, 20261207, 0, D);
        CHECK(st.unlocked[ACH_D8]);
        CHECK(ach_event_race(&st, 1, 2, 0, D) == 0);
        CHECK(ach_event_race(&st, 1, 3, 0, D) != 0 && st.unlocked[ACH_B8]);
    }
    /* banner queue: order kept; 15 collapse into one summary */
    {
        ach_banner_queue q;
        ach_banner_init(&q);
        ach_banner_push(&q, ach_bit(ACH_A1) | ach_bit(ACH_C7) | ach_bit(ACH_B3));
        CHECK(ach_banner_next(&q) == ACH_A1);
        CHECK(ach_banner_next(&q) == ACH_B3);
        CHECK(ach_banner_next(&q) == ACH_C7);
        CHECK(ach_banner_next(&q) == -1);
        ach_banner_init(&q);
        ach_banner_push(&q, 0xFFFFull);       /* 16 at once */
        CHECK(q.summary == 16);
        CHECK(ach_banner_next(&q) == -2);
        CHECK(ach_banner_next(&q) == -1);
    }
    /* storage: round trip, damage, cut-off, missing */
    {
        ach_state st, back;
        char buf[16384];
        size_t n;
        ach_state_init(&st);
        {
            ach_snapshot sn = fresh_save();
            sn.tapes = 13; sn.designs_total = 140; sn.chapter = 3; sn.ending = 1;
            ach_eval_save(&st, &sn, D);
        }
        st.skater_secs[4] = 300;
        st.songs_mask = 0x1234;
        n = ach_serialize(&st, buf, sizeof buf);
        CHECK(n > 0);
        CHECK(ach_parse(&back, buf) >= 3);
        CHECK(back.unlocked[ACH_C8] && back.unlocked[ACH_C6] && back.unlocked[ACH_A3]);
        CHECK(strcmp(back.date[ACH_C8], D) == 0);
        CHECK(back.skater_secs[4] == 300 && back.songs_mask == 0x1234);
        /* one edited line is ignored, the rest stay */
        {
            char dmg[16384];
            char *hit;
            memcpy(dmg, buf, n + 1);
            hit = strstr(dmg, "C8");
            CHECK(hit != NULL);
            hit[1] = '9';                     /* corrupt the C8 line's body */
            ach_parse(&back, dmg);
            CHECK(!back.unlocked[ACH_C8]);
            CHECK(back.unlocked[ACH_C6]);
        }
        /* a cut-off file still yields the intact lines */
        {
            char cut[16384];
            memcpy(cut, buf, n / 2);
            cut[n / 2] = 0;
            ach_parse(&back, cut);
            CHECK(back.unlocked[ACH_A1]);     /* early lines survive */
        }
        /* an empty file is a fresh state, not a crash */
        CHECK(ach_parse(&back, "") == 0);
        CHECK(!back.unlocked[ACH_C8]);
    }
    /* file IO: save, load, torn main falls back to the last good copy */
    {
        ach_state st, back;
        const char *path = "ach_test_state.txt";
        char bak[512];
        ach_state_init(&st);
        st.unlocked[ACH_A1] = 1; st.progress[ACH_A1] = 1;
        memcpy(st.date[ACH_A1], D, 11);
        CHECK(ach_save_file(&st, path) == 1);
        st.unlocked[ACH_C8] = 1; st.progress[ACH_C8] = 13;
        memcpy(st.date[ACH_C8], D, 11);
        CHECK(ach_save_file(&st, path) == 1);   /* .bak now holds A1 only */
        snprintf(bak, sizeof bak, "%s.bak", path);
        CHECK(ach_load_file(&back, path) == 1 && back.unlocked[ACH_C8]);
        remove(path);                            /* main lost: .bak reads */
        CHECK(ach_load_file(&back, path) == 1);
        CHECK(back.unlocked[ACH_A1] && !back.unlocked[ACH_C8]);
        remove(bak);
        CHECK(ach_load_file(&back, path) == 0);  /* nothing anywhere */
        CHECK(!back.unlocked[ACH_A1]);
    }
    if (fails) { fprintf(stderr, "achievements: %d failures\n", fails); return 1; }
    printf("achievements: all checks passed\n");
    return 0;
}
