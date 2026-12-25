/* The skater on the DECK HUD's tape label (port/recomp_manual.c,
 * xbox_hud_rider) as pure functions, so they can be checked on a
 * computer (tests/hud_skater).
 *
 * Which skater is playing is the game manager's numbered variable 0x0D,
 * the one the change-skater chain sets (skater_swap.c's VAR_SKATER, read
 * there for its own log line). It is read on the game thread, from the
 * skater's own update, and published with the time it was read, so the
 * overlay never touches the skater object (review 3, row 1093: the old
 * hook's object could be freed under the overlay).
 *
 * The names are port/skater_names.h's table (skater_name(id), keyed on the
 * same number), shared with the flip phone's skater list so there is one
 * list. A player can still rename them with one optional line in
 * options.txt,
 *     RECOMP_DK_HUD_RIDER_NAMES=NAME0|NAME1|...
 * in the same order; a name there wins over the table. SIDE B only for a
 * number the table doesn't have, or when no skater is loaded.
 */
#ifndef JSRF_HUD_SKATER_H
#define JSRF_HUD_SKATER_H

#include <stddef.h>
#include <stdint.h>

/* A skater number is a small whole number; anything else (the variable
 * before a game is loaded, a sentinel) is "no skater". */
#define HUD_SKATER_MAX 64u
#define HUD_SKATER_FRESH 0.5    /* seconds: the update stops while nothing skates */

static inline int hud_skater_valid(uint32_t v) { return v < HUD_SKATER_MAX; }

/* The id'th name of a '|'-separated list into out[0..n), folded to
 * capitals (the kit's lettering is capitals). Returns 1 when there was
 * a name, else leaves out empty and returns 0. */
static inline int hud_skater_name(const char *names, uint32_t id, char *out, size_t n)
{
    const char *p = names;
    size_t k = 0;
    if (!n) return 0;
    out[0] = 0;
    if (!names || !*names || !hud_skater_valid(id)) return 0;
    for (; id && *p; p++)                /* skip to the id'th name */
        if (*p == '|') id--;
    if (id) return 0;
    while (*p == ' ') p++;
    for (; *p && *p != '|' && k + 1 < n; p++)
        out[k++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k > 0;
}

/* What the label gets: while the reading is fresh, the override's name
 * for the published skater if it has one, else the table's (table_name,
 * skater_name(id)), folded to capitals; else "" (SIDE B). */
static inline int hud_skater_label(const char *names, const char *table_name, int have,
                                   uint32_t id, double read_at, double now, char *out, size_t n)
{
    size_t k = 0;
    if (n) out[0] = 0;
    if (!n || !have || now - read_at > HUD_SKATER_FRESH || !hud_skater_valid(id)) return 0;
    if (hud_skater_name(names, id, out, n)) return 1;
    if (!table_name) return 0;
    for (; table_name[k] && k + 1 < n; k++)
        out[k] = (table_name[k] >= 'a' && table_name[k] <= 'z') ? (char)(table_name[k] - 32) : table_name[k];
    out[k] = 0;
    return k > 0;
}

#endif
