/* Run with: python tests/draw_distance/run.py
 *
 * The wrapper sub_0006A970 as port/recomp_manual.c has it (run.py takes
 * that section of the file as it is), around a stand-in for the game's
 * pick that bumps a counter in its object every call and flips a zone byte
 * now and then. Every case compares all of guest memory with the same
 * picks made by the stand-in alone, so anything the wrapper changes beyond
 * the item fade shows. run.py runs it as "quiet" (a player's run), "env"
 * (JSRF_DRAW_DISTANCE=2 at start) and "log" (JSRF_DRAWDIST_LOG=1).
 */
#define SCENERY 0x0020C6C0u
#define FADE    0x001CA6B8u

static int fails;
static void check(int ok, const char *what)
{
    if (!ok) fails++;
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
}

static int g_zone, g_calls;
void sub_0006A970_gen(void)
{
    uint8_t *o = g_ram + g_ecx;
    g_calls++;
    o[0x10]++;
    o[0x40] = (uint8_t)g_zone;
    g_esp += 8u;                        /* ret 4: its return address and its argument */
}

static uint8_t g_twin[GUEST_RAM];       /* the same picks, by the stand-in alone */

static void boot(float end)
{
    float f[3] = { 0.02f, 450.0f, end };
    memset(g_ram, 0, sizeof g_ram);
    memcpy(g_ram + FADE, f, sizeof f);
    memcpy(g_twin, g_ram, sizeof g_twin);
}

/* One pick by the wrapper, then the same pick's effect on the twin: the
 * stand-in's two writes, and the stack words this test wrote for the call. */
static void pick(uint32_t self, uint32_t ra)
{
    uint32_t sp = 0x00100000u;
    MEM32(sp) = ra;
    MEM32(sp + 4u) = 0x00180000u;
    g_ecx = self;
    g_esp = sp;
    sub_0006A970();
    if (g_esp != sp + 8u) check(0, "the stack as the game's pick leaves it");
    g_twin[self + 0x10u]++;
    g_twin[self + 0x40u] = (uint8_t)g_zone;
    memcpy(g_twin + sp, g_ram + sp, 8);
    g_flips++;
}

static int fade_is(float scale, float start, float end)
{
    float f[3] = { scale, start, end };
    return !memcmp(g_ram + FADE, f, sizeof f);
}

/* All of guest memory but the fade equals the stand-in's own run. */
static int same_but_fade(void)
{
    return !memcmp(g_ram, g_twin, FADE)
        && !memcmp(g_ram + FADE + 12u, g_twin + FADE + 12u, GUEST_RAM - FADE - 12u);
}

static int same_all(void) { return !memcmp(g_ram, g_twin, GUEST_RAM); }

static void quiet(void)
{
    int i;
    boot(500.0f);
    for (i = 0; i < 50; i++) { g_zone = i / 10; pick(SCENERY, 0x6B000u); }
    check(same_all(), "ORIGINAL: memory exactly as the game's picks leave it");
    check(g_calls == 50, "the game's pick ran each time");

    xbox_set_draw_distance(1);
    pick(SCENERY, 0x6B000u);
    check(fade_is(0.01f, 900.0f, 1000.0f), "NEARBY: items from twice as far, from the next pick");
    check(same_but_fade(), "NEARBY: nothing else touched");
    xbox_set_draw_distance(2);
    pick(SCENERY, 0x6B000u);
    check(fade_is(1.0f / 150.0f, 1350.0f, 1500.0f), "FAR: three times as far");
    check(same_but_fade(), "FAR: nothing else touched");
    xbox_set_draw_distance(0);
    pick(SCENERY, 0x6B000u);
    check(same_all(), "back to ORIGINAL: the game's own bits again");
    pick(SCENERY, 0x6B000u);
    check(same_all(), "and it stays so");
    check(xbox_draw_distance() == 0, "the menu's setting reads back");

    /* A disc whose floats are not the game's: never written. */
    boot(501.0f);
    xbox_set_draw_distance(1);
    pick(SCENERY, 0x6B000u);
    check(same_all(), "floats it does not know: left alone");
    xbox_set_draw_distance(0);
    pick(SCENERY, 0x6B000u);
    check(same_all(), "and not written going back either");
}

static void env_start(void)
{
    boot(500.0f);
    check(xbox_draw_distance() == 2, "JSRF_DRAW_DISTANCE=2 at start is FAR");
    pick(SCENERY, 0x6B000u);
    check(fade_is(1.0f / 150.0f, 1350.0f, 1500.0f), "FAR from the first pick");
    check(same_but_fade(), "nothing else touched");
}

static void logged(void)
{
    int i;
    boot(500.0f);
    for (i = 0; i < 320; i++) {
        g_zone = i / 40;
        pick(SCENERY, i % 4 ? 0x6B010u : 0x7C020u);
        if (i == 100) pick(0x00150000u, 0x6B010u);
        if (i == 200) g_stage = 13;
    }
    check(same_all(), "logging only reads: memory exactly as the game's picks leave it");
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "quiet";
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)g_ram;
    if (!strcmp(mode, "env")) env_start();
    else if (!strcmp(mode, "log")) logged();
    else quiet();
    printf("draw_distance wrapper (%s): %s\n", mode, fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
