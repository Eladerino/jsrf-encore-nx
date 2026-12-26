/* grfi_live.h -- a graffiti design put on the walls while the game runs.
 *
 * The game draws every tag from two pictures it keeps in memory, 1024 x 1024
 * DXT3 each. The first holds the SS, S, M and L designs, the second the XL
 * ones, for four gangs from the top down; the player's are the top quarter.
 * It makes the pair from the chosen designs as a save or a chapter loads,
 * writes them to its cache drive (Z:) and reads them from there.
 *
 * So a new design needs three things: the choice itself, which the save
 * keeps; its blocks in the picture in memory, which is what the next frame
 * draws; and the same blocks in the file on the cache drive, since the game
 * reads that file again, without making it anew, after a trip to the
 * Garage's Test Runs and lessons.
 *
 * Nothing of the game's is allocated, freed or moved. The design is read and
 * the file written on a thread of their own. */
#ifndef JSRF_GRFI_LIVE_H
#define JSRF_GRFI_LIVE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "phone_tags.h"

#define GRFI_SHEET_BYTES 0x100000u      /* 1024 x 1024 DXT3, one level */
#define GRFI_SHEET_PITCH 0x1000u        /* a row of blocks */

/* Where the player's design of a size is: which picture, the first byte in a
 * row of blocks, the first row, bytes a row, rows. */
typedef struct { int sheet; uint32_t x, y, w, h; } grfi_place;

static inline int grfi_place_of(int size, grfi_place *p)
{
    static const grfi_place at[PH_SIZES] = {
        { 0, 7 * 512,  0, 1 * 512, 32 },    /* SS 128 x 128 */
        { 0, 7 * 512, 32, 1 * 512, 32 },    /* S  128 x 128 */
        { 0, 4 * 512,  0, 3 * 512, 64 },    /* M  384 x 256 */
        { 0, 0,        0, 4 * 512, 64 },    /* L  512 x 256 */
        { 1, 0,        0, 8 * 512, 64 },    /* XL 1024 x 256 */
    };
    if (size < 0 || size >= PH_SIZES) return 0;
    *p = at[size];
    return 1;
}

/* A design's canvas into its place. rows points at the place's first whole
 * row of blocks, in the picture or in a copy of only those rows. */
static inline void grfi_place_put(const grfi_place *p, uint8_t *rows, const uint8_t *canvas)
{
    uint32_t r;
    for (r = 0; r < p->h; r++)
        memcpy(rows + (size_t)r * GRFI_SHEET_PITCH + p->x, canvas + (size_t)r * p->w, p->w);
}

/* A D3D texture's format word, for that picture and nothing else: two sides,
 * DXT3, one level, 1024 by 1024. */
static inline int grfi_sheet_format(uint32_t f)
{
    return (f >> 8 & 0xFFu) == 0x0Eu && (f >> 4 & 0xFu) == 2u && (f >> 16 & 0xFu) == 1u
        && (f >> 20 & 0xFu) == 10u && (f >> 24 & 0xFu) == 10u;
}

/* All on the game's thread; the reader's is its own. One design at a time. */
enum { GRFI_LIVE_IDLE, GRFI_LIVE_BUSY, GRFI_LIVE_READY, GRFI_LIVE_BAD };

/* Starts reading a design. whole: how long the save's file must be, for one
 * of the player's own. 0 when the last one is still being written. */
int grfi_live_ask(const PhoneTagKey *k, uint32_t whole);
int grfi_live_state(void);
/* The design's canvas while READY, and why not when BAD. */
const uint8_t *grfi_live_canvas(void);
const char *grfi_live_why(void);
/* READY: into the file on the cache drive too, then IDLE by itself. */
void grfi_live_keep(void);
/* Forget what was read. */
void grfi_live_drop(void);
/* Wait for the thread: before the game may read its cache drive. */
void grfi_live_settle(void);

#endif
