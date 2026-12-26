/* grfi_spots.h -- RANDOM GRAFFITI, Phase 2: a sprayed spot keeps
 * its design.
 *
 * The feature is spriteice's (JSRF-PC): more than one design of a
 * size live in one level at once. Encore's is a re-implementation
 * in its own code and idioms, and the introducing change carries
 * the credit: design by spriteice/JSRF-PC. The design record is
 * RANDOM-GRAFFITI-SPEC-2026-12-26.md in the lane record; this is
 * its Phase 2 (section 2) under the model its owner settled when
 * Phase 1 landed (Dec 26): a sprayed spot KEEPS the design it was
 * sprayed with, permanently -- nothing ever re-skins a finished
 * spot -- and the per-size pick current at the moment of a spray
 * (the garage pick, a shuffle's area pick, a CHANGE GRAFFITI pick:
 * however it got there) is the design that spray records. Spray
 * two spots of a size at different times under different picks and
 * the level holds both designs at once. That is the whole ask.
 *
 * So there is no deal at area load and no reshuffle of finished
 * work, ever. What lives here is the bookkeeping that model needs:
 *
 *   - the record table: (stage, spot) -> the design identity the
 *     spot was sprayed with, the (value, custom) pair of
 *     grfi_change.h, written when a spray lands and dropped when
 *     the tag stops being the player's (a rival covers it, its
 *     design is removed);
 *   - the capture arithmetic: which parts of a spot's descriptor
 *     changed hands in an update, read off the two design words
 *     (3 bits a part, 7 for none, 0 for the player's);
 *   - the residency plan: for one stage, which recorded designs
 *     the level's extra sheet set must hold -- the current pick of
 *     a size lives in the game's own sheet, so the extra set holds
 *     the recorded designs that differ from it, up to its four
 *     rows a size, first sprayed first served; a spot whose design
 *     has no row draws the game's sheet, as stock;
 *   - the kept file: the table on disk, one atomic file of
 *     Encore's own beside the game's saves (ENCORE_KEPT_TAGS),
 *     carrying a fingerprint of the save it belongs to. A file
 *     that is corrupt, truncated, or another save's reads as an
 *     empty table, never as a partial one.
 *
 * The wiring in recomp_manual.c does the rest: the extra sheet
 * set itself (one pair, held under Encore's own texture ids, its
 * designs composed from the game's own reader), the spot draw's
 * substitution, and the file's reading and writing. The pure half
 * is host-tested (tests/grfi_spots), the file against dummy data
 * included -- the lane's gate for save-adjacent writes -- before
 * any device build carries it.
 */
#ifndef JSRF_GRFI_SPOTS_H
#define JSRF_GRFI_SPOTS_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "grfi_change.h"    /* grfi_pick, GRFI_CHANGE_CLASSES */

/* A spot's key, the one the game's own save keeps a spot's tags
 * under: the save's stage number, 1 to 15, and the spot's number
 * on its stage, under 80. */
#define GRFI_SPOTS_STAGES   16
#define GRFI_SPOTS_PER      80

/* The extra set's rows a size: four. With the current pick in the
 * game's own sheet, a level can show five designs of a size at
 * once -- the spec's v1 count. */
#define GRFI_SPOTS_ROWS     4

/* One kept tag. size is the size class (0 SS to 4 XL); parts is
 * the spot's part count when it was recorded, kept so a record
 * can be told stale if the spot under the key is ever a different
 * one. pick is the design identity sprayed there. */
typedef struct {
    int present;
    int size;
    int parts;
    grfi_pick pick;
} grfi_spot_tag;

typedef struct {
    grfi_spot_tag at[GRFI_SPOTS_STAGES][GRFI_SPOTS_PER];
} grfi_spots_table;

static int grfi_spots_key_ok(int stage, int spot)
{
    return stage >= 1 && stage < GRFI_SPOTS_STAGES &&
           spot >= 0 && spot < GRFI_SPOTS_PER;
}

static void grfi_spots_clear(grfi_spots_table *t)
{
    if (t) memset(t, 0, sizeof *t);
}

/* Record what a spot was sprayed with. Out-of-range keys and
 * sizes are refused, so a bad sighting can never write a record
 * the file would carry. */
static int grfi_spots_set(grfi_spots_table *t, int stage, int spot,
                          int size, int parts, grfi_pick pick)
{
    grfi_spot_tag *g;
    if (!t || !grfi_spots_key_ok(stage, spot) ||
        size < 0 || size >= GRFI_CHANGE_CLASSES)
        return 0;
    g = &t->at[stage][spot];
    g->present = 1;
    g->size = size;
    g->parts = parts;
    g->pick = pick;
    return 1;
}

static int grfi_spots_get(const grfi_spots_table *t, int stage,
                          int spot, grfi_spot_tag *out)
{
    if (!t || !out || !grfi_spots_key_ok(stage, spot)) return 0;
    if (!t->at[stage][spot].present) return 0;
    *out = t->at[stage][spot];
    return 1;
}

/* The tag under a key stops being the player's (covered by a
 * rival, its design removed): the record ends. */
static void grfi_spots_end(grfi_spots_table *t, int stage, int spot)
{
    if (!t || !grfi_spots_key_ok(stage, spot)) return;
    t->at[stage][spot].present = 0;
}

/* Drop every record naming a design (REMOVE IMPORTED TAG's path,
 * and the step's pruning of designs that no longer exist).
 * Returns how many records went. */
static int grfi_spots_drop_pick(grfi_spots_table *t, grfi_pick pick)
{
    int stage, spot, n = 0;
    if (!t) return 0;
    for (stage = 1; stage < GRFI_SPOTS_STAGES; stage++)
        for (spot = 0; spot < GRFI_SPOTS_PER; spot++) {
            grfi_spot_tag *g = &t->at[stage][spot];
            if (g->present && g->pick.value == pick.value &&
                g->pick.custom == pick.custom) {
                g->present = 0;
                n++;
            }
        }
    return n;
}

static int grfi_spots_count(const grfi_spots_table *t, int stage)
{
    int spot, n = 0;
    if (!t) return 0;
    if (stage >= 1 && stage < GRFI_SPOTS_STAGES) {
        for (spot = 0; spot < GRFI_SPOTS_PER; spot++)
            n += t->at[stage][spot].present != 0;
        return n;
    }
    for (stage = 1; stage < GRFI_SPOTS_STAGES; stage++)
        for (spot = 0; spot < GRFI_SPOTS_PER; spot++)
            n += t->at[stage][spot].present != 0;
    return n;
}

/* ---- the capture arithmetic ------------------------------------
 * A spot descriptor's design words hold 3 bits a part: the design
 * sprayed there (0 the player's, 1 to 3 the other taggers', 7
 * none), one word for what is there, one for what is being
 * replaced. A spray the player lands turns a part to 0 from
 * something else; the player's tag is lost where a part leaves 0
 * for anything else. */
static uint32_t grfi_spots_part(uint32_t word, int part)
{
    return (word >> (3 * part)) & 7u;
}

/* 1 when the update between the two readings sprayed any part of
 * the spot for the player, or covered any part of the player's. */
static int grfi_spots_events(uint32_t was, uint32_t now, int parts,
                             int *sprayed, int *covered)
{
    int i, s = 0, c = 0;
    if (parts > 10) parts = 10;     /* a design word holds ten parts */
    for (i = 0; i < parts; i++) {
        uint32_t a = grfi_spots_part(was, i), b = grfi_spots_part(now, i);
        if (b == 0 && a != 0) s = 1;
        if (a == 0 && b != 0) c = 1;
    }
    if (sprayed) *sprayed = s;
    if (covered) *covered = c;
    return s || c;
}

/* Whether a spot showing the given design words may draw from the
 * extra set: every part the player's (or still unsprayed), and
 * nothing underneath any part. A spot with a rival's tag under
 * the player's -- or any part mid-cover -- draws the game's own
 * sheet whole, so no layer of it can wear the wrong design. (The
 * spec's two-pass treatment of shared spots is the refinement
 * this stands in for; v1 takes the safe side of it.) */
static int grfi_spots_drawable(uint32_t designs, uint32_t under,
                               int parts)
{
    int i;
    if (parts > 10) parts = 10;
    if (parts <= 0) return 0;
    for (i = 0; i < parts; i++) {
        uint32_t d = grfi_spots_part(designs, i);
        if (d != 0 && d != 7) return 0;
        if (grfi_spots_part(under, i) != 7) return 0;
    }
    return 1;
}

/* ---- the residency plan -----------------------------------------
 * One fill the extra set needs: a design of a size, in a row.
 * The plan walks a stage's records in spot order; a size's
 * recorded designs that differ from the size's current pick take
 * the size's rows in the order they are first met. A design past
 * the fourth row gets no fill, and its spots draw stock. */
typedef struct {
    int size;
    int row;
    grfi_pick pick;
} grfi_spot_fill;

static int grfi_spots_fills(const grfi_spots_table *t, int stage,
                            const grfi_pick current[GRFI_CHANGE_CLASSES],
                            grfi_spot_fill *out, int max)
{
    int spot, n = 0;
    if (!t || !current || !out || max <= 0 ||
        stage < 1 || stage >= GRFI_SPOTS_STAGES)
        return 0;
    for (spot = 0; spot < GRFI_SPOTS_PER; spot++) {
        const grfi_spot_tag *g = &t->at[stage][spot];
        int i, seen = 0, rows = 0;
        if (!g->present) continue;
        if (g->pick.value == current[g->size].value &&
            g->pick.custom == current[g->size].custom)
            continue;               /* the game's own sheet holds it */
        for (i = 0; i < n; i++)
            if (out[i].size == g->size &&
                out[i].pick.value == g->pick.value &&
                out[i].pick.custom == g->pick.custom) {
                seen = 1;
                break;
            }
        if (seen) continue;
        for (i = 0; i < n; i++) rows += out[i].size == g->size;
        if (rows >= GRFI_SPOTS_ROWS) continue;
        if (n < max) {
            out[n].size = g->size;
            out[n].row = rows;
            out[n].pick = g->pick;
            n++;
        }
    }
    return n;
}

/* The row a spot's recorded design sits in, or -1 when the spot
 * draws the game's own sheet: no record, a record the current
 * pick already shows, or a design the plan could not seat. */
static int grfi_spots_place(const grfi_spots_table *t, int stage,
                            int spot,
                            const grfi_pick current[GRFI_CHANGE_CLASSES],
                            const grfi_spot_fill *fills, int nfill)
{
    const grfi_spot_tag *g;
    int i;
    if (!t || !current || !grfi_spots_key_ok(stage, spot)) return -1;
    g = &t->at[stage][spot];
    if (!g->present) return -1;
    if (g->pick.value == current[g->size].value &&
        g->pick.custom == current[g->size].custom)
        return -1;
    for (i = 0; i < nfill; i++)
        if (fills[i].size == g->size &&
            fills[i].pick.value == g->pick.value &&
            fills[i].pick.custom == g->pick.custom)
            return fills[i].row;
    return -1;
}

/* ---- the kept file ----------------------------------------------
 * Bytes, little-endian, no struct punning:
 *   'G' 'S' 'P' 'T', u16 version (1), u16 count,
 *   u32 save fingerprint,
 *   count records of 8: u8 stage, u8 spot, u8 size, u8 custom,
 *                       u16 value, u8 parts, u8 zero,
 *   u32 checksum: FNV-1a over every byte before it.
 * The fingerprint is the stamp of the save the table belongs to:
 * FNV-1a over the save's size and its head bytes, computed by the
 * wiring from the game's own save file. A load whose fingerprint
 * differs, or whose bytes fail any check, yields an empty table:
 * the table is ignored for that load and overwritten at the next
 * record, exactly as the spec settles it. A record whose key or
 * size is out of range is dropped alone; the rest stand. */
#define GRFI_SPOTS_FILE_VERSION 1
#define GRFI_SPOTS_FILE_MAX (16 + GRFI_SPOTS_STAGES * GRFI_SPOTS_PER * 8 + 4)

static uint32_t grfi_spots_fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t grfi_spots_fingerprint(const uint8_t *head, size_t head_len,
                                       uint32_t save_size)
{
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i < 4; i++) {
        h ^= (save_size >> (8 * i)) & 0xFFu;
        h *= 16777619u;
    }
    if (head)
        for (i = 0; (size_t)i < head_len; i++) {
            h ^= head[i];
            h *= 16777619u;
        }
    return h;
}

static void grfi_spots_put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void grfi_spots_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t grfi_spots_get16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t grfi_spots_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Serialise the table under a fingerprint. Returns the byte
 * count, or 0 when the buffer cannot hold it. */
static size_t grfi_spots_write(const grfi_spots_table *t,
                               uint32_t fingerprint,
                               uint8_t *out, size_t cap)
{
    int stage, spot, count = grfi_spots_count(t, 0);
    size_t at = 12;
    if (!t || !out || cap < 12 + (size_t)count * 8 + 4) return 0;
    out[0] = 'G'; out[1] = 'S'; out[2] = 'P'; out[3] = 'T';
    grfi_spots_put16(out + 4, GRFI_SPOTS_FILE_VERSION);
    grfi_spots_put16(out + 6, (uint32_t)count);
    grfi_spots_put32(out + 8, fingerprint);
    for (stage = 1; stage < GRFI_SPOTS_STAGES; stage++)
        for (spot = 0; spot < GRFI_SPOTS_PER; spot++) {
            const grfi_spot_tag *g = &t->at[stage][spot];
            if (!g->present) continue;
            out[at + 0] = (uint8_t)stage;
            out[at + 1] = (uint8_t)spot;
            out[at + 2] = (uint8_t)g->size;
            out[at + 3] = (uint8_t)(g->pick.custom != 0);
            grfi_spots_put16(out + at + 4, (uint32_t)g->pick.value);
            out[at + 6] = (uint8_t)g->parts;
            out[at + 7] = 0;
            at += 8;
        }
    grfi_spots_put32(out + at, grfi_spots_fnv(out, at));
    return at + 4;
}

/* Parse a file's bytes into the table (cleared first). Returns 1
 * when the file was the table's own and its records stand, 0
 * when it read as empty -- wrong fingerprint, bad magic or
 * version, a short or long buffer, a failed checksum. */
static int grfi_spots_read(grfi_spots_table *t, const uint8_t *buf,
                           size_t len, uint32_t fingerprint)
{
    uint32_t count, i;
    grfi_spots_clear(t);
    if (!t || !buf || len < 16) return 0;
    if (buf[0] != 'G' || buf[1] != 'S' || buf[2] != 'P' || buf[3] != 'T')
        return 0;
    if (grfi_spots_get16(buf + 4) != GRFI_SPOTS_FILE_VERSION) return 0;
    count = grfi_spots_get16(buf + 6);
    if (len != 12 + (size_t)count * 8 + 4) return 0;
    if (grfi_spots_get32(buf + 8) != fingerprint) return 0;
    if (grfi_spots_get32(buf + len - 4) != grfi_spots_fnv(buf, len - 4))
        return 0;
    for (i = 0; i < count; i++) {
        const uint8_t *r = buf + 12 + (size_t)i * 8;
        grfi_pick pick;
        pick.value = (int)grfi_spots_get16(r + 4);
        pick.custom = r[3] != 0;
        grfi_spots_set(t, r[0], r[1], r[2], r[6], pick);
    }
    return 1;
}

#endif /* JSRF_GRFI_SPOTS_H */
