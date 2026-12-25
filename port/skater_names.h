/* skater_names.h -- the skaters' names, by the game's own numbers.
 *
 * The number is what the game manager keeps in variable 0x0D for player one,
 * what variable 0x1AC names while a change runs, and the bit a skater has in
 * the save's word of unlocked skaters (0x001EFFB0 + 0x14). The order is not
 * the change page's, which goes by a table of its own. */
#ifndef JSRF_SKATER_NAMES_H
#define JSRF_SKATER_NAMES_H

#define SKATERS 24

static inline const char *skater_name(int id)
{
    static const char *const name[SKATERS] = {
        "Beat", "Corn", "Gum", "Combo", "Rhyth", "Soda", "Yoyo", "NT-3000", "Garam", "Boogie", "Cube", "Love Shockers",
        "Poison Jam", "Noise Tank", "Immortals", "Doom Riders", "Rapid 99", "Potts", "Gouji", "Roboy", "Clutch", "Jazz",
        "A.KU.MU", "Zero Beat"
    };
    return id >= 0 && id < SKATERS ? name[id] : "";
}

#endif
