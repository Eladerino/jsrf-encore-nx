/* tests/grfi_spots -- host tests for port/grfi_spots.h, the pure
 * half of RANDOM GRAFFITI Phase 2: a sprayed spot keeps its design.
 *
 * Everything here is synthetic. Covers the record table (set,
 * get, end, drop by design, the range guards), the capture
 * arithmetic (a part turning to the player's is a spray; a part
 * leaving the player's is a cover; the shared-spot draw rule),
 * the residency plan (recorded designs that differ from the
 * current pick take the extra set's rows in order; the current
 * pick itself needs no row; a fifth design of a size gets none),
 * and -- the lane's gate for save-adjacent writes -- the kept
 * file against dummy data: a dummy populated save folder, the
 * table written to a real file there and read back whole, then
 * the corrupt, truncated, and wrong-fingerprint cases, each of
 * which must read as an empty table and nothing worse.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "grfi_spots.h"

static int failures;
#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        failures++; \
    } \
} while (0)

static grfi_pick pick(int value, int custom)
{
    grfi_pick p;
    p.value = value;
    p.custom = custom;
    return p;
}

/* ---- the record table ------------------------------------------ */

static void test_table(void)
{
    static grfi_spots_table t;
    grfi_spot_tag g;

    grfi_spots_clear(&t);
    CHECK(grfi_spots_count(&t, 0) == 0);
    CHECK(!grfi_spots_get(&t, 3, 12, &g));

    CHECK(grfi_spots_set(&t, 3, 12, 2, 4, pick(9, 0)));
    CHECK(grfi_spots_get(&t, 3, 12, &g));
    CHECK(g.size == 2 && g.parts == 4 && g.pick.value == 9 && !g.pick.custom);
    CHECK(grfi_spots_count(&t, 3) == 1);
    CHECK(grfi_spots_count(&t, 0) == 1);

    /* A re-spray overwrites: the spot keeps what was sprayed last. */
    CHECK(grfi_spots_set(&t, 3, 12, 2, 4, pick(41, 1)));
    CHECK(grfi_spots_get(&t, 3, 12, &g));
    CHECK(g.pick.value == 41 && g.pick.custom == 1);
    CHECK(grfi_spots_count(&t, 0) == 1);

    /* The same design value, the other kind, is another design. */
    CHECK(grfi_spots_set(&t, 3, 13, 2, 1, pick(41, 0)));
    CHECK(grfi_spots_count(&t, 3) == 2);

    /* Out-of-range keys and sizes write nothing. */
    CHECK(!grfi_spots_set(&t, 0, 1, 0, 1, pick(1, 0)));
    CHECK(!grfi_spots_set(&t, 16, 1, 0, 1, pick(1, 0)));
    CHECK(!grfi_spots_set(&t, 1, 80, 0, 1, pick(1, 0)));
    CHECK(!grfi_spots_set(&t, 1, 1, 5, 1, pick(1, 0)));
    CHECK(!grfi_spots_set(&t, 1, 1, -1, 1, pick(1, 0)));
    CHECK(grfi_spots_count(&t, 0) == 2);

    /* A rival covering the tag ends the record. */
    grfi_spots_end(&t, 3, 12);
    CHECK(!grfi_spots_get(&t, 3, 12, &g));
    CHECK(grfi_spots_count(&t, 0) == 1);

    /* Dropping a design drops every record that names it, and
     * only those. */
    CHECK(grfi_spots_set(&t, 4, 1, 2, 2, pick(41, 0)));
    CHECK(grfi_spots_set(&t, 4, 2, 2, 2, pick(41, 1)));
    CHECK(grfi_spots_drop_pick(&t, pick(41, 0)) == 2);
    CHECK(grfi_spots_count(&t, 0) == 1);
    CHECK(grfi_spots_get(&t, 4, 2, &g) && g.pick.custom == 1);
    CHECK(grfi_spots_drop_pick(&t, pick(41, 0)) == 0);
}

/* ---- the capture arithmetic ------------------------------------- */

/* A design word from per-part values, the descriptor's packing. */
static uint32_t word_of(const int *parts, int n)
{
    uint32_t w = 0;
    int i;
    for (i = 0; i < n; i++) w |= (uint32_t)(parts[i] & 7) << (3 * i);
    return w;
}

static void test_events(void)
{
    int sprayed = -1, covered = -1;
    static const int none4[4] = { 7, 7, 7, 7 };
    static const int one[4]  = { 0, 7, 7, 7 };
    static const int rival[4] = { 2, 7, 7, 7 };
    static const int full[4] = { 0, 0, 0, 0 };

    /* A fresh spray: parts turn to the player's. */
    CHECK(grfi_spots_events(word_of(none4, 4), word_of(one, 4), 4,
                            &sprayed, &covered));
    CHECK(sprayed == 1 && covered == 0);

    /* Covering a rival's tag is a spray too. */
    CHECK(grfi_spots_events(word_of(rival, 4), word_of(one, 4), 4,
                            &sprayed, &covered));
    CHECK(sprayed == 1 && covered == 0);

    /* A rival covering the player's tag: no spray, a cover. */
    CHECK(grfi_spots_events(word_of(one, 4), word_of(rival, 4), 4,
                            &sprayed, &covered));
    CHECK(sprayed == 0 && covered == 1);

    /* Nothing changing is nothing. */
    CHECK(!grfi_spots_events(word_of(full, 4), word_of(full, 4), 4,
                             &sprayed, &covered));
    CHECK(sprayed == 0 && covered == 0);

    /* A spot sprayed and covered in one update (a part each way)
     * reports both; the wiring records the spray, which is the
     * newer truth. */
    { static const int mix_was[2] = { 0, 7 }, mix_now[2] = { 3, 0 };
      CHECK(grfi_spots_events(word_of(mix_was, 2), word_of(mix_now, 2), 2,
                              &sprayed, &covered));
      CHECK(sprayed == 1 && covered == 1); }

    /* Parts past the count are not read: a word whose high parts
     * differ is no event for a two-part spot. */
    { static const int hi_was[4] = { 7, 7, 0, 7 }, hi_now[4] = { 7, 7, 7, 7 };
      CHECK(!grfi_spots_events(word_of(hi_was, 4), word_of(hi_now, 4), 2,
                               &sprayed, &covered)); }
}

static void test_drawable(void)
{
    static const int mine[3] = { 0, 0, 7 };
    static const int none3[3] = { 7, 7, 7 };
    static const int shared[3] = { 0, 2, 7 };
    static const int under_mine[3] = { 7, 0, 7 };

    /* All the player's, nothing underneath: the extra set's case. */
    CHECK(grfi_spots_drawable(word_of(mine, 3), word_of(none3, 3), 3));
    /* A rival's part on the spot: stock, whole. */
    CHECK(!grfi_spots_drawable(word_of(shared, 3), word_of(none3, 3), 3));
    /* Something underneath a part (a cover in flight): stock. */
    CHECK(!grfi_spots_drawable(word_of(mine, 3), word_of(under_mine, 3), 3));
    /* An unsprayed spot is not drawn from the extra set either:
     * it has no recorded design to show, and the rule needs at
     * least the parts it was given -- an all-7 word passes the
     * part test, so the wiring's place lookup is what keeps it
     * stock; here the empty-parts guard is the one that bites. */
    CHECK(!grfi_spots_drawable(word_of(none3, 3), word_of(none3, 3), 0));
}

/* ---- the residency plan ------------------------------------------ */

static void test_plan(void)
{
    static grfi_spots_table t;
    grfi_pick current[GRFI_CHANGE_CLASSES];
    grfi_spot_fill fills[GRFI_CHANGE_CLASSES * GRFI_SPOTS_ROWS];
    int i, n;

    for (i = 0; i < GRFI_CHANGE_CLASSES; i++) current[i] = pick(100 + i, 0);
    grfi_spots_clear(&t);

    /* Stage 5: spot 3 sprayed with the current M pick (no row
     * needed), spot 4 with an older M design, spot 5 with the
     * same older design (one fill between them), spot 6 with a
     * saved M design, spot 7 an S spot sprayed with a saved
     * design while S's current pick is stock. */
    CHECK(grfi_spots_set(&t, 5, 3, 2, 1, pick(102, 0)));
    CHECK(grfi_spots_set(&t, 5, 4, 2, 1, pick(55, 0)));
    CHECK(grfi_spots_set(&t, 5, 5, 2, 1, pick(55, 0)));
    CHECK(grfi_spots_set(&t, 5, 6, 2, 1, pick(9, 1)));
    CHECK(grfi_spots_set(&t, 5, 7, 1, 1, pick(9, 1)));

    n = grfi_spots_fills(&t, 5, current, fills, GRFI_CHANGE_CLASSES * GRFI_SPOTS_ROWS);
    CHECK(n == 3);
    /* In spot order: M's 55 takes row 0, M's saved 9 row 1, and
     * the S saved design its own size's row 0 -- the same design
     * identity in two sizes is two fills, as it should be: the
     * pair (value, custom) only names a design within its size. */
    CHECK(fills[0].size == 2 && fills[0].row == 0 && fills[0].pick.value == 55);
    CHECK(fills[1].size == 2 && fills[1].row == 1 && fills[1].pick.value == 9 &&
          fills[1].pick.custom == 1);
    CHECK(fills[2].size == 1 && fills[2].row == 0 && fills[2].pick.value == 9);

    CHECK(grfi_spots_place(&t, 5, 3, current, fills, n) == -1);  /* the current pick */
    CHECK(grfi_spots_place(&t, 5, 4, current, fills, n) == 0);
    CHECK(grfi_spots_place(&t, 5, 5, current, fills, n) == 0);   /* shares spot 4's row */
    CHECK(grfi_spots_place(&t, 5, 6, current, fills, n) == 1);
    CHECK(grfi_spots_place(&t, 5, 7, current, fills, n) == 0);
    CHECK(grfi_spots_place(&t, 5, 8, current, fills, n) == -1);  /* no record */
    CHECK(grfi_spots_place(&t, 6, 4, current, fills, n) == -1);  /* another stage */

    /* The pick moves (a CHANGE GRAFFITI pick, a shuffle): what
     * was the current pick now needs a row, and what a spot was
     * sprayed with when it WAS the pick is seated like any other
     * recorded design. Nothing re-skins: the records never moved,
     * only the plan did. */
    current[2] = pick(77, 0);
    n = grfi_spots_fills(&t, 5, current, fills, GRFI_CHANGE_CLASSES * GRFI_SPOTS_ROWS);
    CHECK(n == 4);
    CHECK(grfi_spots_place(&t, 5, 3, current, fills, n) == 0);
    CHECK(grfi_spots_place(&t, 5, 4, current, fills, n) == 1);

    /* Five recorded designs of one size, none the current pick:
     * four rows, and the fifth spot falls back to the game's own
     * sheet -- degraded, never wrong. */
    grfi_spots_clear(&t);
    for (i = 0; i < 5; i++)
        CHECK(grfi_spots_set(&t, 2, 10 + i, 3, 1, pick(200 + i, 0)));
    current[3] = pick(999, 0);
    n = grfi_spots_fills(&t, 2, current, fills, GRFI_CHANGE_CLASSES * GRFI_SPOTS_ROWS);
    CHECK(n == 4);
    CHECK(grfi_spots_place(&t, 2, 13, current, fills, n) == 3);
    CHECK(grfi_spots_place(&t, 2, 14, current, fills, n) == -1);
}

/* ---- the kept file, on dummy data ---------------------------------
 * The lane's gate: the whole persistence path runs here, against
 * a dummy save folder and a dummy save, before any device build
 * carries it. The dummy save is bytes in a file named like the
 * game's; the kept file is written beside it by the same
 * write-temp-then-rename shape the wiring uses, and read back. */

static uint8_t s_filebuf[GRFI_SPOTS_FILE_MAX];

/* A dummy save: 0x2000 bytes, a stamped head. */
static size_t dummy_save(uint8_t *buf, uint32_t seed)
{
    size_t i;
    for (i = 0; i < 0x2000; i++) buf[i] = (uint8_t)(seed + i * 7u);
    memcpy(buf, "JSRFDATA", 8);
    return 0x2000;
}

static int write_file(const char *path, const uint8_t *buf, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    if (len && fwrite(buf, 1, len, f) != len) { fclose(f); return 0; }
    if (fclose(f) != 0) return 0;
    return 1;
}

static size_t read_file(const char *path, uint8_t *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return 0;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

/* The wiring's write shape: temp file, then rename over. */
static int write_atomic(const char *path, const uint8_t *buf, size_t len)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!write_file(tmp, buf, len)) { remove(tmp); return 0; }
    if (rename(tmp, path) != 0) { remove(tmp); return 0; }
    return 1;
}

static void test_file(void)
{
    static grfi_spots_table t, back;
    static uint8_t save[0x2000], bytes[GRFI_SPOTS_FILE_MAX];
    char dir[] = "/tmp/grfi-spots-dummy-XXXXXX";
    char kept[512], savp[512];
    uint32_t fp;
    size_t sn, len;
    grfi_spot_tag g;

    CHECK(mkdtemp(dir) != NULL);
    snprintf(kept, sizeof kept, "%s/ENCORE_KEPT_TAGS", dir);
    snprintf(savp, sizeof savp, "%s/JSRFDATA.SAV", dir);

    sn = dummy_save(save, 3);
    CHECK(write_file(savp, save, sn));
    fp = grfi_spots_fingerprint(save, 256, (uint32_t)sn);

    grfi_spots_clear(&t);
    CHECK(grfi_spots_set(&t, 1, 0, 0, 2, pick(4, 0)));
    CHECK(grfi_spots_set(&t, 1, 79, 4, 6, pick(279, 1)));
    CHECK(grfi_spots_set(&t, 15, 40, 2, 3, pick(0, 0)));
    CHECK(grfi_spots_set(&t, 7, 33, 1, 1, pick(65, 0)));

    len = grfi_spots_write(&t, fp, bytes, sizeof bytes);
    CHECK(len == 12 + 4 * 8 + 4);
    CHECK(write_atomic(kept, bytes, len));

    /* Round-trip: the file on disk parses back to the same table. */
    len = read_file(kept, s_filebuf, sizeof s_filebuf);
    CHECK(len == 12 + 4 * 8 + 4);
    CHECK(grfi_spots_read(&back, s_filebuf, len, fp));
    CHECK(grfi_spots_count(&back, 0) == 4);
    CHECK(grfi_spots_get(&back, 1, 79, &g) && g.size == 4 && g.parts == 6 &&
          g.pick.value == 279 && g.pick.custom == 1);
    CHECK(grfi_spots_get(&back, 15, 40, &g) && g.pick.value == 0);

    /* A different save (another seed, another size): the
     * fingerprint differs and the table reads as empty. */
    { static uint8_t save2[0x2000];
      size_t sn2 = dummy_save(save2, 9);
      uint32_t fp2 = grfi_spots_fingerprint(save2, 256, (uint32_t)sn2);
      CHECK(fp2 != fp);
      CHECK(!grfi_spots_read(&back, s_filebuf, len, fp2));
      CHECK(grfi_spots_count(&back, 0) == 0); }

    /* Corruption: one flipped byte anywhere -- in a record, in
     * the header, in the checksum itself -- reads as empty. */
    { size_t at;
      for (at = 0; at < len; at += 7) {
          static uint8_t bad[GRFI_SPOTS_FILE_MAX];
          memcpy(bad, s_filebuf, len);
          bad[at] ^= 0x40;
          CHECK(!grfi_spots_read(&back, bad, len, fp));
          CHECK(grfi_spots_count(&back, 0) == 0);
      } }

    /* Truncation and extension both read as empty. */
    CHECK(!grfi_spots_read(&back, s_filebuf, len - 1, fp));
    CHECK(!grfi_spots_read(&back, s_filebuf, len / 2, fp));
    CHECK(!grfi_spots_read(&back, s_filebuf, 0, fp));
    { static uint8_t big[GRFI_SPOTS_FILE_MAX];
      memcpy(big, s_filebuf, len);
      big[len] = 0;
      CHECK(!grfi_spots_read(&back, big, len + 1, fp)); }

    /* A record with an out-of-range key inside an otherwise
     * sound file is dropped alone; the rest stand. (Written by
     * hand so the checksum is the file's own.) */
    { static uint8_t hand[12 + 2 * 8 + 4];
      memcpy(hand, "GSPT", 4);
      grfi_spots_put16(hand + 4, GRFI_SPOTS_FILE_VERSION);
      grfi_spots_put16(hand + 6, 2);
      grfi_spots_put32(hand + 8, fp);
      hand[12] = 99; hand[13] = 3; hand[14] = 1; hand[15] = 0;   /* stage 99: no such stage */
      grfi_spots_put16(hand + 16, 12);
      hand[18] = 1; hand[19] = 0;
      hand[20] = 6; hand[21] = 30; hand[22] = 2; hand[23] = 0;
      grfi_spots_put16(hand + 24, 33);
      hand[26] = 2; hand[27] = 0;
      grfi_spots_put32(hand + 28, grfi_spots_fnv(hand, 28));
      CHECK(grfi_spots_read(&back, hand, sizeof hand, fp));
      CHECK(grfi_spots_count(&back, 0) == 1);
      CHECK(grfi_spots_get(&back, 6, 30, &g) && g.pick.value == 33); }

    /* An empty table round-trips as an empty table. */
    grfi_spots_clear(&t);
    len = grfi_spots_write(&t, fp, bytes, sizeof bytes);
    CHECK(len == 16);
    CHECK(grfi_spots_read(&back, bytes, len, fp));
    CHECK(grfi_spots_count(&back, 0) == 0);

    /* A full table fits the file's bound, and a too-small buffer
     * refuses rather than truncating. */
    { int s2, p2;
      grfi_spots_clear(&t);
      for (s2 = 1; s2 < GRFI_SPOTS_STAGES; s2++)
          for (p2 = 0; p2 < GRFI_SPOTS_PER; p2++)
              grfi_spots_set(&t, s2, p2, p2 % 5, 1, pick(p2, 0));
      len = grfi_spots_write(&t, fp, bytes, sizeof bytes);
      CHECK(len == 12 + (size_t)(15 * 80) * 8 + 4);
      CHECK(grfi_spots_write(&t, fp, bytes, 64) == 0); }

    remove(kept);
    remove(savp);
    rmdir(dir);
}

int main(void)
{
    test_table();
    test_events();
    test_drawable();
    test_plan();
    test_file();
    if (failures) {
        fprintf(stderr, "grfi_spots: %d check(s) failed\n", failures);
        return 1;
    }
    printf("grfi_spots: all checks passed\n");
    return 0;
}
