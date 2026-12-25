/* phone_tags.h -- the graffiti designs' pictures for the phone's GRAFFITI.
 *
 * A stock design is Media\Mark\TEX\grf_<size>_<number>.prs on the disc, its
 * canvas and nothing else; one of the player's own is the same kind of
 * canvas inside its save. They are read one at a time, on a thread of their
 * own, only when the phone shows them, and the last few are kept. Nothing is
 * written, and the game is not asked for anything. */
#ifndef JSRF_PHONE_TAGS_H
#define JSRF_PHONE_TAGS_H

#include <stddef.h>
#include <stdint.h>
#include "dk_phone_tag.h"

typedef struct {
    int size, value, custom;            /* as CHANGE GRAFFITI has them: size * 28 + item, or a save's slot */
    char folder[24];                    /* custom: the save's */
    uint32_t at;                        /* custom: where in the save its canvas starts */
} PhoneTagKey;

/* All on the overlay's thread. A picture stays good until eight others have
 * been asked for; one that can't be read is PH_TAG_NONE from then on. */
const PhTag *phone_tags_get(const PhoneTagKey *k, int *state);
void phone_tags_again(void);            /* the player's own may have changed: read them afresh */

/* recomp_manual.c: up to len bytes of a file from a place in it, on the heap. */
uint8_t *phone_file_part(const char *guest_path, size_t at, size_t len, size_t *n);

#endif
