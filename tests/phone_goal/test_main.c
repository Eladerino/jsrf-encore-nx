/* The mission's line for the Encore phone (port/phone_goal.h), over a small
 * made-up memory laid out the way the game's is. */
#include "phone_goal.h"
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static struct { uint32_t va, v; int used; } w[16];
static char text[600];
static unsigned text_n;
enum { GAME = 0x100000, RUN = 0x200000, CMD = 0x300000, TEXT = 0x400000 };
static int rd32(void *c, uint32_t va, uint32_t *o)
{ int i; (void)c; for (i = 0; i < 16; i++) if (w[i].used && w[i].va == va) { *o = w[i].v; return 1; } return 0; }
static int rd8(void *c, uint32_t va, uint8_t *o)
{ (void)c; if (va < TEXT || va >= TEXT + text_n) return 0; *o = (uint8_t)text[va - TEXT]; return 1; }
static const PhoneGoalMem mem = { rd32, rd8, 0 };
static void put(uint32_t va, uint32_t v)
{ int i; for (i = 0; i < 16; i++) if (!w[i].used || w[i].va == va) { w[i].va = va; w[i].v = v; w[i].used = 1; return; } }
static void drop(uint32_t va) { int i; for (i = 0; i < 16; i++) if (w[i].va == va) w[i].va = 1; }
static void set(const char *t)
{
    memset(w, 0, sizeof w);
    put(PHONE_GOAL_GAME, GAME); put(GAME + 0x98 + 36, RUN); put(RUN + 0x280, 1); put(RUN + 0x290, CMD);
    put(PHONE_GOAL_LANG, 1); put(CMD + 0x14 + 4, TEXT);
    text_n = (unsigned)strlen(t) + 1; memcpy(text, t, text_n);
}
static char out[64];
static int go(void) { memset(out, 'x', sizeof out); return phone_goal_read(&mem, out, 40); }
static int none(void) { return !go() && !out[0]; }

int main(void)
{
    static const uint32_t steps[] = { PHONE_GOAL_GAME, GAME + 0x98 + 36, RUN + 0x280, RUN + 0x290, PHONE_GOAL_LANG, CMD + 0x14 + 4 };
    unsigned i;
    set("Tag 5 spots"); CHECK(go() && !strcmp(out, "Tag 5 spots"));
    set("  Tag\n5\r\n  spots \n"); CHECK(go() && !strcmp(out, "Tag 5 spots"));
    for (i = 0; i < 6; i++) {
        set("Tag 5 spots"); drop(steps[i]); CHECK(none());              /* can't be read */
        if (i != 4) { set("Tag 5 spots"); put(steps[i], 0); CHECK(none()); }    /* not there */
    }
    set("Tag 5 spots"); put(PHONE_GOAL_LANG, 5); CHECK(none());
    set("Tag 5 spots"); put(PHONE_GOAL_LANG, 0); CHECK(none());         /* no line in that one */
    set("Taggu\x83\x5e"); CHECK(none());
    set("bell\x07"); CHECK(none());
    set(""); CHECK(none());
    set(" \n "); CHECK(none());
    set("Tag 5 spots"); text_n--; CHECK(none());                        /* runs off the memory */
    memset(text, 'a', sizeof text); set(""); memset(text, 'a', sizeof text); text_n = sizeof text; CHECK(none());   /* no end */
    set("Find Combo by the bus station and then beat him"); CHECK(go() && !strcmp(out, "Find Combo by the bus station and then"));
    set("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"); CHECK(go() && strlen(out) == 39);
    CHECK(out[40] == 'x');
    set("abc"); memset(out, 'x', sizeof out); CHECK(!phone_goal_read(&mem, out, 0) && out[0] == 'x');
    CHECK(!phone_goal_read(&mem, out, 1) && !out[0]);
    printf("phone_goal: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
