/* achievements.h -- the Mixtape achievements: rules and storage.
 *
 * Stage 2 of the achievements build (ACHIEVEMENTS-LIST-AND-BUILD.md,
 * build note steps 2 and 3). Everything here is pure and host-tested
 * (tests/achievements): no engine dependencies. A snapshot of numbers
 * goes in, tracks come out.
 *
 *   - Rules: ach_eval_save credits everything a save can prove;
 *     ach_tick / ach_event_* carry the session feats. A gate flag
 *     (cheats, map jump, content pack, versus) pauses accrual: the
 *     caller computes the gate, the rules honour it.
 *   - Storage: one small text file in the save folder. One line per
 *     track with its stable key, date, progress and its own CRC32
 *     check; a broken or edited line is ignored, the rest stay.
 *     Writes go through safe_write.h (temp file, rename, last good
 *     copy kept as .bak), so a crash between write and rename leaves
 *     a readable file.
 *
 * Track keys never change after release: A1..A10, B1..B10, C1..C10,
 * D1..D10, in the order of ach_track_keys below (index 0 = A1).
 *
 * Numbers the desk verdicts settled (ACH-PROBE-VERDICTS-2026-12-22):
 * designs index = size group * 28 + item over the save's +0xF8 set
 * (5 groups x 28 = 140, 20 owned at the start); challenges counted
 * over bank-3 flags 0xC0..0x100 (65, LIVE-PENDING); tutorials over
 * 0x1A0..0x1AC (13, likely-confirmed). The snapshot carries the
 * counts; this file never touches guest memory.
 */
#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "safe_write.h"   /* the storage writes: temp + rename + .bak */

#define ACH_TRACKS 40
#define ACH_AREAS 14
#define ACH_SKATERS 24
#define ACH_GROUPS 5

static const char *const ach_track_keys[ACH_TRACKS] = {
    "A1", "A2", "A3", "A4", "A5", "A6", "A7", "A8", "A9", "A10",
    "B1", "B2", "B3", "B4", "B5", "B6", "B7", "B8", "B9", "B10",
    "C1", "C2", "C3", "C4", "C5", "C6", "C7", "C8", "C9", "C10",
    "D1", "D2", "D3", "D4", "D5", "D6", "D7", "D8", "D9", "D10"
};

enum {
    ACH_A1, ACH_A2, ACH_A3, ACH_A4, ACH_A5, ACH_A6, ACH_A7, ACH_A8, ACH_A9, ACH_A10,
    ACH_B1, ACH_B2, ACH_B3, ACH_B4, ACH_B5, ACH_B6, ACH_B7, ACH_B8, ACH_B9, ACH_B10,
    ACH_C1, ACH_C2, ACH_C3, ACH_C4, ACH_C5, ACH_C6, ACH_C7, ACH_C8, ACH_C9, ACH_C10,
    ACH_D1, ACH_D2, ACH_D3, ACH_D4, ACH_D5, ACH_D6, ACH_D7, ACH_D8, ACH_D9, ACH_D10
};

/* The number each track wants (the list's own targets). */
static const uint32_t ach_track_target[ACH_TRACKS] = {
    1, 13, 1, 1, 4, 5, 5, 8, 24, 14,
    1, 1, 6, 4, 10, 1, 1, 1, 45, 4,
    4, 1, 1, 30, 28, 140, 5, 13, 5, 65,
    2, 1, 1, 14, 1, 15, 90, 7, 1, 1
};

#define ACH_STARTERS 20u        /* designs owned on a fresh save */
#define ACH_TAPES 13u
#define ACH_TUTORIALS 13u
#define ACH_CHALLENGES 65u

/* ---- the snapshot: numbers in -------------------------------------- */

typedef struct {
    int save_loaded;        /* a save was loaded successfully */
    int swapped;            /* the save block is the swapped (Test
                             * Run / tutorial) block: credit nothing */
    int map_jumped;         /* this save was made after a map jump:
                             * story tracks (A1, A3, D10) never credit */
    uint32_t chapter;       /* save chapter (A1: past the first) */
    int ending;             /* the save's lasting ending mark (A3) */
    uint32_t tapes;         /* bank-3 flags 0..12 */
    uint32_t challenges;    /* bank-3 flags 0xC0..0x100 */
    uint32_t chal_by_area[ACH_AREAS];   /* per area, 0..5 (C9) */
    uint32_t tutorials;     /* bank-3 flags 0x1A0..0x1AC */
    uint32_t designs_total; /* popcount of the +0xF8 set */
    uint32_t designs_group[ACH_GROUPS];
    uint32_t tr_kinds_jet;  /* of the 4 Test Run kinds, how many hold
                             * a JET rank anywhere (B10) */
    uint32_t areas_done;    /* areas with every spot finished (A4) */
    uint32_t district_done[3];  /* Shibuya (of 4), Kogane (of 5),
                                 * Benten (of 5): A5, A6, A7 */
    uint32_t soundtrack_areas;  /* areas with a chosen soundtrack (D4) */
} ach_snapshot;

/* ---- persistent state (what the storage file holds) ----------------- */

typedef struct {
    uint8_t unlocked[ACH_TRACKS];
    char date[ACH_TRACKS][11];      /* "YYYY-MM-DD" or "" */
    uint32_t progress[ACH_TRACKS];  /* best/accumulated, per track */
    /* accumulators that outlive a sitting */
    uint32_t skater_spot_mask;      /* A8: skaters with a spot finish */
    uint32_t skater_secs[ACH_SKATERS];  /* A9: seconds per skater */
    uint64_t songs_mask;            /* D6: distinct songs heard (ids < 64) */
    uint32_t days_seen[16];         /* D8: yyyymmdd stamps, unique */
    uint32_t days_count;
    uint32_t hud_secs[2];           /* D1: 0 Deck, 1 Classic */
    uint32_t custom_best_secs;      /* D5: longest own-track stretch */
    uint32_t post_end_secs;         /* D10: skating after the ending */
} ach_state;

static void ach_state_init(ach_state *st) { memset(st, 0, sizeof *st); }

static inline unsigned ach_pop32(uint32_t w)
{
    w -= (w >> 1) & 0x55555555u;
    w = (w & 0x33333333u) + ((w >> 2) & 0x33333333u);
    w = (w + (w >> 4)) & 0x0F0F0F0Fu;
    return (w * 0x01010101u) >> 24;
}

/* ---- the session (one sitting; never stored) ------------------------ */

typedef struct {
    uint32_t areas_mask;        /* A10 */
    uint32_t play_secs;         /* D7 */
    /* move feats, fed by ach_tick from the reader's counter deltas */
    uint32_t best_grind_secs;   /* B1 */
    uint32_t best_pole_secs;    /* B2 */
    uint32_t combo_secs;        /* current combo's age (B9) */
    uint32_t combo_wallrides;   /* wall rides in the current combo (B3) */
    uint32_t combo_variety;     /* bitmask in the current combo (B4):
                                 * 1 grind, 2 wall ride, 4 handplant, 8 air */
    uint32_t pipe_streak;       /* B5: pipe airs since leaving the pipe */
    uint32_t boost_chain;       /* B6: boosts chained within 2 s */
    int splice_armed;           /* B7: health dropped below a tenth */
    /* paint feats */
    uint32_t spot_times[8];     /* C1: recent spot finishes (ring) */
    uint32_t spot_head;
    uint32_t area_start_done, area_start_total;  /* C3/D3: this visit */
    int area_health_lost;
    int area_all_imported;      /* D3: every spot this visit imported */
    int area_imported_any;
    uint32_t custom_secs;       /* D5: current own-track stretch */
    uint32_t topspeed_secs;     /* D9: held top speed, no boost */
} ach_session;

static void ach_session_init(ach_session *ss) { memset(ss, 0, sizeof *ss); }

/* ---- crediting ------------------------------------------------------- */

/* Credit one track: 1 when it is newly unlocked. Progress is kept at
 * its best either way. */
static int ach_credit(ach_state *st, int track, uint32_t progress,
                      const char *date)
{
    if (track < 0 || track >= ACH_TRACKS) return 0;
    if (progress > st->progress[track]) st->progress[track] = progress;
    if (st->unlocked[track]) return 0;
    if (progress < ach_track_target[track]) return 0;
    st->unlocked[track] = 1;
    if (date) {
        size_t n = strlen(date);
        if (n > 10) n = 10;
        memcpy(st->date[track], date, n);
        st->date[track][n] = 0;
    }
    return 1;
}

static uint64_t ach_bit(int track) { return 1ull << track; }

/* Everything a save can prove, credited at once. Returns the bitmask
 * of newly unlocked tracks. A swapped block credits nothing and
 * clears nothing; a map-jumped save never credits the story tracks. */
static uint64_t ach_eval_save(ach_state *st, const ach_snapshot *sn,
                              const char *date)
{
    uint64_t nu = 0;
    int t;
    if (!sn->save_loaded || sn->swapped) return 0;
    if (!sn->map_jumped) {
        if (sn->chapter > 1 && ach_credit(st, ACH_A1, 1, date)) nu |= ach_bit(ACH_A1);
        if (sn->ending && ach_credit(st, ACH_A3, 1, date)) nu |= ach_bit(ACH_A3);
        if (sn->ending && st->post_end_secs >= 3600 &&
            ach_credit(st, ACH_D10, 1, date)) nu |= ach_bit(ACH_D10);
    }
    if (ach_credit(st, ACH_A2, sn->tutorials, date)) nu |= ach_bit(ACH_A2);
    if (ach_credit(st, ACH_A4, sn->areas_done ? 1 : 0, date)) nu |= ach_bit(ACH_A4);
    if (ach_credit(st, ACH_A5, sn->district_done[0], date)) nu |= ach_bit(ACH_A5);
    if (ach_credit(st, ACH_A6, sn->district_done[1], date)) nu |= ach_bit(ACH_A6);
    if (ach_credit(st, ACH_A7, sn->district_done[2], date)) nu |= ach_bit(ACH_A7);
    if (ach_credit(st, ACH_B10, sn->tr_kinds_jet, date)) nu |= ach_bit(ACH_B10);
    if (ach_credit(st, ACH_C4,
                   sn->designs_total > ACH_STARTERS
                       ? sn->designs_total - ACH_STARTERS : 0, date))
        nu |= ach_bit(ACH_C4);
    {
        uint32_t best = 0;
        for (t = 0; t < (int)ACH_GROUPS; t++)
            if (sn->designs_group[t] > best) best = sn->designs_group[t];
        if (ach_credit(st, ACH_C5, best, date)) nu |= ach_bit(ACH_C5);
    }
    if (ach_credit(st, ACH_C6, sn->designs_total, date)) nu |= ach_bit(ACH_C6);
    if (ach_credit(st, ACH_C7, sn->tapes, date)) nu |= ach_bit(ACH_C7);
    if (ach_credit(st, ACH_C8, sn->tapes, date)) nu |= ach_bit(ACH_C8);
    {
        uint32_t best = 0;
        for (t = 0; t < ACH_AREAS; t++)
            if (sn->chal_by_area[t] > best) best = sn->chal_by_area[t];
        if (ach_credit(st, ACH_C9, best, date)) nu |= ach_bit(ACH_C9);
    }
    if (ach_credit(st, ACH_C10, sn->challenges, date)) nu |= ach_bit(ACH_C10);
    if (ach_credit(st, ACH_D4, sn->soundtrack_areas, date)) nu |= ach_bit(ACH_D4);
    return nu;
}

/* ---- session accrual --------------------------------------------------
 * gated != 0 pauses everything below (session cheats, a map jump not
 * yet saved over, a stage/skater pack, versus). The caller owns the
 * gate and its reason; the page shows the reason, never silently. */

typedef struct {
    int skater;             /* current skater id, or -1 */
    int area;               /* current area index, or -1 */
    int hud_style;          /* 0 Deck, 1 Classic, -1 neither */
    int custom_track;       /* an own track file is playing */
    int ending;             /* the story is finished (for D10) */
    uint32_t grind_secs;    /* longest grind so far this combo/run */
    uint32_t pole_secs;     /* longest pole ride so far */
    int combo_on;
    uint32_t wallrides_delta, variety_bits;  /* since the last tick */
    int pipe_air, left_pipe;
    int boost_started;      /* a boost began this tick */
    uint32_t since_boost_end;   /* seconds since the last boost ended */
    int health_tenths;      /* 0..10 of max, -1 unknown */
    int went_down;
    int top_speed, boosting;
} ach_frame;

static uint64_t ach_tick(ach_state *st, ach_session *ss,
                         const ach_frame *fr, uint32_t dt_secs,
                         int gated, const char *date)
{
    uint64_t nu = 0;
    if (gated || dt_secs == 0) return 0;
    /* time-based accrual */
    ss->play_secs += dt_secs;
    if (fr->area >= 0 && fr->area < ACH_AREAS)
        ss->areas_mask |= 1u << fr->area;
    if (ach_credit(st, ACH_A10, ach_pop32(ss->areas_mask), date))
        nu |= ach_bit(ACH_A10);
    if (ach_credit(st, ACH_D7, ss->play_secs / 60, date)) nu |= ach_bit(ACH_D7);
    if (fr->skater >= 0 && fr->skater < ACH_SKATERS) {
        st->skater_secs[fr->skater] += dt_secs;
        {
            uint32_t done = 0;
            int i;
            for (i = 0; i < ACH_SKATERS; i++)
                if (st->skater_secs[i] >= 120) done++;
            if (ach_credit(st, ACH_A9, done, date)) nu |= ach_bit(ACH_A9);
        }
    }
    if (fr->hud_style == 0 || fr->hud_style == 1) {
        st->hud_secs[fr->hud_style] += dt_secs;
        if (st->hud_secs[0] >= 900 && st->hud_secs[1] >= 900 &&
            ach_credit(st, ACH_D1, 2, date))
            nu |= ach_bit(ACH_D1);
        else if (!st->unlocked[ACH_D1])
            st->progress[ACH_D1] =
                (st->hud_secs[0] >= 900) + (st->hud_secs[1] >= 900);
    }
    if (fr->custom_track) {
        ss->custom_secs += dt_secs;
        if (ss->custom_secs > st->custom_best_secs)
            st->custom_best_secs = ss->custom_secs;
        if (ach_credit(st, ACH_D5, st->custom_best_secs >= 180 ? 1 : 0, date))
            nu |= ach_bit(ACH_D5);
        else if (!st->unlocked[ACH_D5])
            st->progress[ACH_D5] = st->custom_best_secs >= 180 ? 1 : 0;
    } else ss->custom_secs = 0;
    if (fr->ending) {
        st->post_end_secs += dt_secs;
        if (st->unlocked[ACH_A3] && st->post_end_secs >= 3600 &&
            ach_credit(st, ACH_D10, 1, date))
            nu |= ach_bit(ACH_D10);
    }
    /* move feats */
    if (fr->grind_secs > ss->best_grind_secs) ss->best_grind_secs = fr->grind_secs;
    if (ach_credit(st, ACH_B1, ss->best_grind_secs >= 12 ? 1 : 0, date))
        nu |= ach_bit(ACH_B1);
    if (fr->pole_secs > ss->best_pole_secs) ss->best_pole_secs = fr->pole_secs;
    if (ach_credit(st, ACH_B2, ss->best_pole_secs >= 3 ? 1 : 0, date))
        nu |= ach_bit(ACH_B2);
    if (fr->combo_on) {
        ss->combo_secs += dt_secs;
        ss->combo_wallrides += fr->wallrides_delta;
        ss->combo_variety |= fr->variety_bits;
        if (ach_credit(st, ACH_B3, ss->combo_wallrides, date)) nu |= ach_bit(ACH_B3);
        if (ach_credit(st, ACH_B4, ach_pop32(ss->combo_variety & 0xF), date))
            nu |= ach_bit(ACH_B4);
        if (ach_credit(st, ACH_B9, ss->combo_secs, date)) nu |= ach_bit(ACH_B9);
    } else {
        ss->combo_secs = 0;
        ss->combo_wallrides = 0;
        ss->combo_variety = 0;
    }
    if (fr->left_pipe) ss->pipe_streak = 0;
    if (fr->pipe_air) {
        ss->pipe_streak++;
        if (ach_credit(st, ACH_B5, ss->pipe_streak, date)) nu |= ach_bit(ACH_B5);
    }
    if (fr->boost_started) {
        ss->boost_chain = (fr->since_boost_end <= 2) ? ss->boost_chain + 1 : 1;
        if (ach_credit(st, ACH_B6, ss->boost_chain >= 3 ? 1 : 0, date))
            nu |= ach_bit(ACH_B6);
        else if (!st->unlocked[ACH_B6])
            st->progress[ACH_B6] = ss->boost_chain >= 3 ? 1 : 0;
    }
    if (fr->health_tenths >= 0) {
        if (fr->health_tenths < 1) ss->splice_armed = 1;
        if (fr->went_down) ss->splice_armed = 0;
        if (ss->splice_armed && fr->health_tenths >= 10) {
            ss->splice_armed = 0;
            if (ach_credit(st, ACH_B7, 1, date)) nu |= ach_bit(ACH_B7);
        }
    }
    if (fr->top_speed && !fr->boosting) {
        ss->topspeed_secs += dt_secs;
        if (ach_credit(st, ACH_D9, ss->topspeed_secs >= 5 ? 1 : 0, date))
            nu |= ach_bit(ACH_D9);
        else if (!st->unlocked[ACH_D9])
            st->progress[ACH_D9] = ss->topspeed_secs >= 5 ? 1 : 0;
    } else ss->topspeed_secs = 0;
    return nu;
}

/* A graffiti spot was finished. now_secs is the session clock. */
static uint64_t ach_event_spot(ach_state *st, ach_session *ss, int skater,
                               int cans_left, int imported, uint32_t now_secs,
                               int gated, const char *date)
{
    uint64_t nu = 0;
    if (gated) return 0;
    if (skater >= 0 && skater < ACH_SKATERS) {
        st->skater_spot_mask |= 1u << skater;
        if (ach_credit(st, ACH_A8, ach_pop32(st->skater_spot_mask), date))
            nu |= ach_bit(ACH_A8);
    }
    ss->spot_times[ss->spot_head++ & 7u] = now_secs;
    {
        uint32_t in_minute = 0;
        int i;
        for (i = 0; i < 8; i++)
            if (ss->spot_times[i] && now_secs - ss->spot_times[i] < 60) in_minute++;
        if (ach_credit(st, ACH_C1, in_minute, date)) nu |= ach_bit(ACH_C1);
    }
    if (cans_left == 0 && ach_credit(st, ACH_C2, 1, date)) nu |= ach_bit(ACH_C2);
    if (imported && ach_credit(st, ACH_D2, 1, date)) nu |= ach_bit(ACH_D2);
    if (!imported) ss->area_all_imported = 0;
    ss->area_imported_any = 1;
    return nu;
}

/* An area visit ended (or its last spot fell): C3 / D3 judge the
 * visit the caller recorded with ach_visit_begin. */
static void ach_visit_begin(ach_session *ss, uint32_t done, uint32_t total)
{
    ss->area_start_done = done;
    ss->area_start_total = total;
    ss->area_health_lost = 0;
    ss->area_all_imported = 1;
    ss->area_imported_any = 0;
}

static uint64_t ach_event_area_finished(ach_state *st, ach_session *ss,
                                        int gated, const char *date)
{
    uint64_t nu = 0;
    int from_half;
    if (gated) return 0;
    from_half = ss->area_start_total > 0 &&
                ss->area_start_done * 2 <= ss->area_start_total;
    if (from_half && !ss->area_health_lost &&
        ach_credit(st, ACH_C3, 1, date))
        nu |= ach_bit(ACH_C3);
    if (from_half && ss->area_imported_any && ss->area_all_imported &&
        ach_credit(st, ACH_D3, 1, date))
        nu |= ach_bit(ACH_D3);
    return nu;
}

/* A race finished: B8 wants a win from third or lower on the last lap. */
static uint64_t ach_event_race(ach_state *st, int place, int last_lap_place,
                               int gated, const char *date)
{
    if (gated) return 0;
    if (place == 1 && last_lap_place >= 3 && ach_credit(st, ACH_B8, 1, date))
        return ach_bit(ACH_B8);
    return 0;
}

static uint64_t ach_event_song(ach_state *st, int song_id, int gated,
                               const char *date)
{
    if (gated || song_id < 0 || song_id >= 64) return 0;
    st->songs_mask |= 1ull << song_id;
    if (ach_credit(st, ACH_D6, ach_pop32((uint32_t)st->songs_mask) +
                                ach_pop32((uint32_t)(st->songs_mask >> 32)),
                   date))
        return ach_bit(ACH_D6);
    return 0;
}

static uint64_t ach_event_day(ach_state *st, uint32_t yyyymmdd, int gated,
                              const char *date)
{
    uint32_t i;
    if (gated || yyyymmdd == 0) return 0;
    for (i = 0; i < st->days_count; i++)
        if (st->days_seen[i] == yyyymmdd) return 0;
    if (st->days_count < 16) st->days_seen[st->days_count++] = yyyymmdd;
    if (ach_credit(st, ACH_D8, st->days_count, date)) return ach_bit(ACH_D8);
    return 0;
}

/* ---- the banner queue --------------------------------------------------
 * Unlock order is kept. 15 or more waiting collapse into one summary
 * entry (the old-save credit case). The caller decides when a banner
 * may show (never over a talk box, cutscene, menu or the soul popup);
 * the queue only holds them. */

#define ACH_BANNER_CAP 64
typedef struct {
    int items[ACH_BANNER_CAP];
    int head, count;
    int summary;    /* >0: a collapsed run of this many tracks */
} ach_banner_queue;

static void ach_banner_init(ach_banner_queue *q) { memset(q, 0, sizeof *q); }

static void ach_banner_push(ach_banner_queue *q, uint64_t newly)
{
    int t;
    for (t = 0; t < ACH_TRACKS; t++) {
        if (!(newly & ach_bit(t))) continue;
        if (q->count < ACH_BANNER_CAP) {
            q->items[(q->head + q->count) % ACH_BANNER_CAP] = t;
            q->count++;
        }
    }
    if (q->count >= 15) {
        q->summary = q->count;
        q->count = 0;
        q->head = 0;
    }
}

/* Next banner: a track index, -2 for the summary, -1 when empty. */
static int ach_banner_next(ach_banner_queue *q)
{
    int v;
    if (q->summary) { v = -2; q->summary = 0; return v; }
    if (!q->count) return -1;
    v = q->items[q->head];
    q->head = (q->head + 1) % ACH_BANNER_CAP;
    q->count--;
    return v;
}

/* ---- storage ------------------------------------------------------------
 * File shape (one line each, every line ends with its CRC32 as 8 hex
 * digits after a space):
 *   JSRF-ACH1 <crc>
 *   T <key> <date|-> <progress> <crc>
 *   P <name> <value> <crc>          (accumulators)
 * A line whose check fails is ignored; the rest stay. */

static uint32_t ach_crc32(const char *s, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        crc ^= (uint8_t)s[i];
        for (k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1));
    }
    return crc ^ 0xFFFFFFFFu;
}

static int ach_line_ok(const char *line)
{
    size_t n = strlen(line);
    char want[9];
    uint32_t got;
    if (n < 10 || line[n - 9] != ' ') return 0;
    snprintf(want, sizeof want, "%08x", ach_crc32(line, n - 9));
    got = (uint32_t)strtoul(line + n - 8, NULL, 16);
    return got == (uint32_t)strtoul(want, NULL, 16) && got == ach_crc32(line, n - 9);
}

static void ach_format_line(char *out, size_t cap, const char *body)
{
    snprintf(out, cap, "%s %08x", body, ach_crc32(body, strlen(body)));
}

/* Serialise the whole state. Returns the byte count, or 0 if the
 * buffer is too small. */
static size_t ach_serialize(const ach_state *st, char *buf, size_t cap)
{
    size_t at = 0;
    int t, i;
    char line[256], body[192];
    ach_format_line(line, sizeof line, "JSRF-ACH1");
    if (at + strlen(line) + 2 > cap) return 0;
    at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
    for (t = 0; t < ACH_TRACKS; t++) {
        if (!st->unlocked[t] && !st->progress[t]) continue;
        snprintf(body, sizeof body, "T %s %s %u", ach_track_keys[t],
                 st->unlocked[t] && st->date[t][0] ? st->date[t] : "-",
                 st->progress[t]);
        ach_format_line(line, sizeof line, body);
        if (at + strlen(line) + 2 > cap) return 0;
        at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
    }
    {
        char names[6][24];
        uint32_t vals[6];
        int n = 0, k;
        snprintf(names[n], 24, "skater_spot_mask"); vals[n++] = st->skater_spot_mask;
        snprintf(names[n], 24, "hud_deck"); vals[n++] = st->hud_secs[0];
        snprintf(names[n], 24, "hud_classic"); vals[n++] = st->hud_secs[1];
        snprintf(names[n], 24, "custom_best"); vals[n++] = st->custom_best_secs;
        snprintf(names[n], 24, "post_end"); vals[n++] = st->post_end_secs;
        snprintf(names[n], 24, "days"); vals[n++] = st->days_count;
        for (k = 0; k < n; k++) {
            snprintf(body, sizeof body, "P %s %u", names[k], vals[k]);
            ach_format_line(line, sizeof line, body);
            if (at + strlen(line) + 2 > cap) return 0;
            at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
        }
        for (i = 0; i < ACH_SKATERS; i++) {
            if (!st->skater_secs[i]) continue;
            snprintf(body, sizeof body, "P skater_secs_%d %u", i, st->skater_secs[i]);
            ach_format_line(line, sizeof line, body);
            if (at + strlen(line) + 2 > cap) return 0;
            at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
        }
        snprintf(body, sizeof body, "P songs_lo %u", (uint32_t)st->songs_mask);
        ach_format_line(line, sizeof line, body);
        if (at + strlen(line) + 2 > cap) return 0;
        at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
        snprintf(body, sizeof body, "P songs_hi %u", (uint32_t)(st->songs_mask >> 32));
        ach_format_line(line, sizeof line, body);
        if (at + strlen(line) + 2 > cap) return 0;
        at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
        for (i = 0; i < (int)st->days_count && i < 16; i++) {
            snprintf(body, sizeof body, "P day_%d %u", i, st->days_seen[i]);
            ach_format_line(line, sizeof line, body);
            if (at + strlen(line) + 2 > cap) return 0;
            at += (size_t)snprintf(buf + at, cap - at, "%s\n", line);
        }
    }
    return at;
}

/* Parse into a fresh state. Bad lines are skipped; a missing header
 * still parses the rest (the .bak fallback in the reader covers a
 * torn file). Returns the number of track lines accepted. */
static int ach_parse(ach_state *st, const char *text)
{
    int accepted = 0;
    const char *p = text;
    ach_state_init(st);
    while (*p) {
        char line[256];
        size_t n = 0;
        while (p[n] && p[n] != '\n' && n < sizeof line - 1) n++;
        memcpy(line, p, n);
        line[n] = 0;
        p += n + (p[n] == '\n' ? 1 : 0);
        if (n && line[n - 1] == '\r') line[--n] = 0;
        if (!ach_line_ok(line)) continue;
        line[strlen(line) - 9] = 0;   /* strip " <crc>" */
        if (line[0] == 'T' && line[1] == ' ') {
            char key[8], date[16];
            unsigned prog;
            int t;
            if (sscanf(line + 2, "%7s %15s %u", key, date, &prog) != 3) continue;
            for (t = 0; t < ACH_TRACKS; t++)
                if (strcmp(key, ach_track_keys[t]) == 0) break;
            if (t == ACH_TRACKS) continue;
            st->progress[t] = prog;
            if (prog >= ach_track_target[t]) {
                st->unlocked[t] = 1;
                if (strcmp(date, "-") != 0) {
                    size_t dn = strlen(date);
                    if (dn > 10) dn = 10;
                    memcpy(st->date[t], date, dn);
                    st->date[t][dn] = 0;
                }
            }
            accepted++;
        } else if (line[0] == 'P' && line[1] == ' ') {
            char name[32];
            unsigned val;
            if (sscanf(line + 2, "%31s %u", name, &val) != 2) continue;
            if (strcmp(name, "skater_spot_mask") == 0) st->skater_spot_mask = val;
            else if (strcmp(name, "hud_deck") == 0) st->hud_secs[0] = val;
            else if (strcmp(name, "hud_classic") == 0) st->hud_secs[1] = val;
            else if (strcmp(name, "custom_best") == 0) st->custom_best_secs = val;
            else if (strcmp(name, "post_end") == 0) st->post_end_secs = val;
            else if (strcmp(name, "days") == 0) st->days_count = val <= 16 ? val : 16;
            else if (strcmp(name, "songs_lo") == 0)
                st->songs_mask = (st->songs_mask & 0xFFFFFFFF00000000ull) | val;
            else if (strcmp(name, "songs_hi") == 0)
                st->songs_mask = (st->songs_mask & 0xFFFFFFFFull) | ((uint64_t)val << 32);
            else if (strncmp(name, "skater_secs_", 12) == 0) {
                int idx = atoi(name + 12);
                if (idx >= 0 && idx < ACH_SKATERS) st->skater_secs[idx] = val;
            } else if (strncmp(name, "day_", 4) == 0) {
                int idx = atoi(name + 4);
                if (idx >= 0 && idx < 16) st->days_seen[idx] = val;
            }
        }
    }
    return accepted;
}

/* Save / load through safe_write.h: the write is temp + rename with
 * the last good copy kept as .bak; the read falls back to the .bak
 * when the main file is lost or torn. */
static int ach_save_file(const ach_state *st, const char *path)
{
    static char buf[16384];
    size_t n = ach_serialize(st, buf, sizeof buf);
    if (!n) return 0;
    return safe_write_bytes(path, buf, n);
}

static int ach_load_file(ach_state *st, const char *path)
{
    FILE *f = safe_fopen_read_text(path);
    static char buf[16384];
    size_t n;
    if (!f) { ach_state_init(st); return 0; }
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return ach_parse(st, buf) >= 0;
}

#endif /* ACHIEVEMENTS_H */
