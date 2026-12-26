/* The songs heard lately (port/music_back.h), without the game. */
#include "music_back.h"
#include <stdio.h>
#include <stdlib.h>

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static struct music_back h;
static double t;
static struct music_song song(uint32_t id, int mix, const char *leaf)
{
    struct music_song s;
    memset(&s, 0, sizeof s);
    s.id = id; s.mix = mix;
    snprintf(s.leaf, sizeof s.leaf, "%s", leaf);
    return s;
}
static void hear(uint32_t id, int mix, const char *leaf, int frames)
{
    const struct music_song s = song(id, mix, leaf);
    while (frames-- > 0) music_back_hear(&h, &s, t += 1 / 60.);
}
static void fresh(void) { memset(&h, 0, sizeof h); h.next.id = MUSIC_BACK_NONE; t = 100; }

int main(void)
{
    const struct music_song *s;
    int i;
    /* nothing yet; one song: Down starts it again, and so does another */
    fresh(); CHECK(!music_back_take(&h, 0, MUSIC_BACK_NONE) && !music_back_take(&h, 1, MUSIC_BACK_NONE));
    hear(0x3C, 0, "", 100); CHECK(h.n == 1);
    s = music_back_take(&h, 0, 0x3C); CHECK(s && s->id == 0x3C);
    s = music_back_take(&h, 1, 0x3C); CHECK(s && s->id == 0x3C && h.n == 1);
    /* back through them, and the one gone back to is no new song */
    hear(0x26, 0, "", 5); hear(0x21, 0, "", 5); CHECK(h.n == 3);
    s = music_back_take(&h, 0, 0x21); CHECK(s && s->id == 0x21 && h.n == 3);
    s = music_back_take(&h, 1, 0x21); CHECK(s && s->id == 0x26); hear(0x26, 0, "", 60); CHECK(h.n == 2);
    s = music_back_take(&h, 1, 0x26); CHECK(s && s->id == 0x3C); hear(0x3C, 0, "", 60); CHECK(h.n == 1);
    /* a song for a single frame, jingles, the DJ and silence are not listed */
    fresh(); hear(0x26, 0, "", 5); hear(0x21, 0, "", 1); hear(0x26, 0, "", 5); hear(0x14, 0, "", 90); hear(0x0A, 0, "", 90); hear(0x19, 0, "", 90);
    hear(0x1B, 0, "", 90); hear(MUSIC_BACK_NONE, 0, "", 90); CHECK(h.n == 1);
    CHECK(!music_back_take(&h, 0, 0x14));                       /* the DJ is talking */
    s = music_back_take(&h, 0, MUSIC_BACK_NONE); CHECK(s && s->id == 0x26);     /* quiet: the last one heard */
    /* the player's own, all under one id, and the game's set under it too */
    fresh(); hear(0x3C, 0, "", 5); hear(0x3C, 0, "a.adx", 5); hear(0x3C, 0, "b.adx", 5); CHECK(h.n == 3);
    s = music_back_take(&h, 0, 0x3C); CHECK(s && !strcmp(s->leaf, "b.adx"));
    s = music_back_take(&h, 1, 0x3C); CHECK(s && !strcmp(s->leaf, "a.adx"));
    s = music_back_take(&h, 1, 0x3C); CHECK(s && !s->leaf[0] && !s->mix);
    /* a mix in an area's set keeps which, whatever its row says after */
    fresh(); hear(0x40, 5, "", 5); hear(0x40, 7, "", 5); hear(0x40, -1, "", 5); CHECK(h.n == 1 && h.song[0].mix == 5);
    hear(0x40, 0, "", 5); CHECK(h.n == 2);                      /* the set itself is another */
    s = music_back_take(&h, 1, 0x40); CHECK(s && s->mix == 5);
    /* the area's own, there for a moment before its assigned song */
    fresh(); hear(0x26, 0, "", 300); { const double in = t; hear(0x43, 0, "", 3); CHECK(h.n == 2); music_back_forget(&h, 0x43, in); CHECK(h.n == 1); }
    { const double in = t; hear(0x26, 0, "", 9); music_back_forget(&h, 0x26, in); CHECK(h.n == 1); }    /* it was on from before */
    /* a long night */
    fresh(); for (i = 0; i < 500; i++) hear(0x20 + (uint32_t)(i % 27), 0, "", 3);
    CHECK(h.n == MUSIC_BACK_MAX && h.song[h.n - 1].id == 0x20 + 499 % 27 && h.song[0].id == 0x20 + 484 % 27);
    for (i = 498; i >= 484; i--) { s = music_back_take(&h, 1, 0x20); CHECK(s && s->id == 0x20 + (uint32_t)(i % 27)); }
    s = music_back_take(&h, 1, 0x20); CHECK(s && h.n == 1);
    /* the picks' own check */
    CHECK(music_pick_plays(0x26, 0x26, 0, 0, 0) && !music_pick_plays(0x26, 0x21, 0, 0x26, 0) && music_pick_plays(0x26, 0x21, 0, 0x26, 1));
    CHECK(!music_pick_plays(0, 0x3A, 0, 0, 0));                 /* TITLE, after THAT'S: the queue's 0 is no song */
    CHECK(!music_pick_plays(0x3C, 0x3C, 1, 0, 0));              /* SET 01A, with a custom track under its id */
    printf("music_back: %s\n", fails ? "FAILED" : "pass");
    return fails != 0;
}
