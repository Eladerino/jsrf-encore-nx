/* music_back.h -- the songs heard lately, for the flip phone's Down key:
 * the one playing starts over, and the one before it comes back.
 *
 * The game keeps no such list: its sound manager holds the current id and
 * nothing older. So the flow step says each frame what plays, and a song
 * that is still there on the next frame goes on this one. The game's own
 * starts count as much as the player's picks. A custom track is told by its
 * file, since every one of them plays under SET 01A's id, and a set that a
 * DJ mix stood in for keeps which mix, so that both come back as heard.
 *
 * Jingles, endings and the DJ's talk are no songs: they are not listed, and
 * while one plays there is nothing to start over. No game here: the host
 * side (recomp_manual.c) reads and plays; tests/music_back drives this.
 */
#ifndef JSRF_MUSIC_BACK_H
#define JSRF_MUSIC_BACK_H

#include <stdint.h>
#include <string.h>

#define MUSIC_BACK_MAX 16
#define MUSIC_BACK_NONE 0xFFFFFFFFu

struct music_song {
    uint32_t id;            /* the game's own number for it */
    int  mix;               /* the DJ mix that played in its place, 1 to 18; 0: itself; -1: one no longer known */
    char leaf[96];          /* the custom track's file; "" for the game's */
};

struct music_back {
    struct music_song song[MUSIC_BACK_MAX], next;   /* the last is the newest; next: seen for one frame */
    double at[MUSIC_BACK_MAX];                      /* when it began */
    int n;
};

static inline int music_is_song(uint32_t id)
{
    return id == 0 || id == 0x1Au || id == 0x1Eu || id == 0x1Fu || (id >= 0x20u && id <= 0x3Au) || (id >= 0x3Cu && id <= 0x4Bu);
}

/* The mix alone makes no new song: its row may change while one plays. */
static inline int music_same(const struct music_song *a, const struct music_song *b)
{
    return a->id == b->id && !strcmp(a->leaf, b->leaf) && !a->mix == !b->mix;
}

/* What plays now, once a frame. */
static inline void music_back_hear(struct music_back *h, const struct music_song *s, double now)
{
    if (!music_is_song(s->id)) { h->next.id = MUSIC_BACK_NONE; return; }
    if (h->n && music_same(&h->song[h->n - 1], s)) { h->next.id = MUSIC_BACK_NONE; return; }
    if (!music_same(&h->next, s)) { h->next = *s; return; }
    if (h->n == MUSIC_BACK_MAX) {
        memmove(h->song, h->song + 1, sizeof h->song - sizeof h->song[0]);
        memmove(h->at, h->at + 1, sizeof h->at - sizeof h->at[0]);
        h->n--;
    }
    h->song[h->n] = *s;
    h->at[h->n++] = now;
    h->next.id = MUSIC_BACK_NONE;
}

/* The area's own song, heard for the moment before the one picked for the
 * area came on, is not one to go back to. */
static inline void music_back_forget(struct music_back *h, uint32_t id, double since)
{
    if (h->n && h->song[h->n - 1].id == id && h->at[h->n - 1] >= since) h->n--;
}

/* Down: back 0 is the song playing (id: the game's current one, or none
 * when all is quiet, which starts the last one heard); back 1 is the one
 * before it, or the same as 0 when there is none. NULL: no song to start. */
static inline const struct music_song *music_back_take(struct music_back *h, int back, uint32_t id)
{
    if (id != MUSIC_BACK_NONE && !music_is_song(id)) return NULL;
    if (back && h->n > 1) h->n--;
    return h->n ? &h->song[h->n - 1] : NULL;
}

/* A pick the game already plays is let be: PlayBGM would start it over. It
 * does only when the id is the current one and the stream is its own file,
 * not a custom track or a mix under its name; or when it is the one queued
 * to take over (staged: the other channel is waiting with it). The queued
 * id is stale at any other time, and 0, the title's, until the first. */
static inline int music_pick_plays(uint32_t pick, uint32_t current, int replaced, uint32_t queued, int staged)
{
    return (pick == current && !replaced) || (staged && pick == queued);
}

#endif
