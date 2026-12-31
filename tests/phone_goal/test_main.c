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
    set("$x168$y20Tag $c25$c0 spots$nby $aday"); CHECK(go() && !strcmp(out, "Tag 5 spots by day"));
    set("$x168"); CHECK(none());
    set("Tag $$5"); CHECK(go() && !strcmp(out, "Tag 5"));
    /* a call's box: its own flag, and only that */
    set("Tag"); CHECK(!phone_goal_call(&mem)); put(RUN + 0x264, 1); CHECK(phone_goal_call(&mem)); put(RUN + 0x264, 0); CHECK(!phone_goal_call(&mem));
    /* kept up: until the next line, another mission, another stage */
    {
        MissionLine k = { "", 0, 0, "", 0 };
        char big[300];
        CHECK(!mission_line_step(&k, "", 101, 3) && !k.line[0]);
        CHECK(mission_line_step(&k, "Tag 5 spots", 101, 3) && !strcmp(k.line, "Tag 5 spots"));
        CHECK(!mission_line_step(&k, "Tag 5 spots", 101, 3));
        CHECK(!mission_line_step(&k, "", 101, 3) && !strcmp(k.line, "Tag 5 spots"));
        CHECK(mission_line_step(&k, "Go back", 101, 3) && !strcmp(k.line, "Go back"));
        CHECK(mission_line_step(&k, "", 102, 3) && !k.line[0]);
        CHECK(mission_line_step(&k, "One", 102, 3)); CHECK(mission_line_step(&k, "", 102, 4) && !k.line[0]);
        CHECK(!mission_line_step(&k, "", 102, 4));
        memset(big, 'a', sizeof big - 1); big[sizeof big - 1] = 0;
        CHECK(mission_line_step(&k, big, 102, 4) && strlen(k.line) == sizeof k.line - 1);
    }
    /* the banner's count: once a line, once an entry. The line taken down and
     * put back as dialogue starts and stops, with or without the mission's
     * number moving, is the same line; another area is a new start. */
    {
        MissionLine k = { "", 0, 0, "", 0 };
        unsigned n;
        mission_line_step(&k, "", 201, 7); CHECK(k.serial == 0);
        mission_line_step(&k, "Find the gate", 201, 7); n = k.serial; CHECK(n != 0);
        mission_line_step(&k, "", 201, 7); mission_line_step(&k, "Find the gate", 201, 7); CHECK(k.serial == n);
        mission_line_step(&k, "", 202, 7); CHECK(!k.line[0]);
        mission_line_step(&k, "Find the gate", 202, 7); CHECK(k.serial == n && !strcmp(k.line, "Find the gate"));
        mission_line_step(&k, "Open it", 202, 7); CHECK(k.serial == n + 1);
        mission_line_step(&k, "Open it", 202, 8); CHECK(k.serial == n + 2);
        mission_line_step(&k, "", 202, 9); mission_line_step(&k, "Open it", 202, 9); CHECK(k.serial == n + 3);
        k.serial = ~0u; mission_line_step(&k, "Last", 202, 9); CHECK(k.serial == 1);
    }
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
