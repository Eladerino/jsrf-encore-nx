/* tests/voice_fix -- D3's pure routing and joining
 * (port/voice_fix.h), driven without the game.
 *
 * route: id 57 with the fix live is the one call the wrap builds
 *        itself; every other id, and id 57 with the fix off or the
 *        file missing, calls through to the original untouched.
 * join:  the SE directory joined with pv_yoyob.dat, exactly the
 *        original's "%s%s" join, bounded to the buffer.
 * map:   the boot write happens only with the row on and the file
 *        present; the addresses and ids are the plan's.
 */
#include <stdio.h>
#include <string.h>
#include "voice_fix.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { \
    printf("  FAIL: %s (line %d)\n", #cond, __LINE__); fails++; } } while (0)

static void case_route(void)
{
    int id;
    /* The one intercepted call. */
    CHECK(voice_fix_route(57, 1) == 1);
    /* Id 57 with the fix off, or the file missing (never live):
     * calls through like everything else. */
    CHECK(voice_fix_route(57, 0) == 0);
    /* Every other id calls through, live or not -- including the
     * neighbours of 57 and Yoyo's own bank 0x13. */
    for (id = -1; id <= 100; id++) {
        if (id == 57) continue;
        CHECK(voice_fix_route(id, 1) == 0);
        CHECK(voice_fix_route(id, 0) == 0);
    }
    printf("route: id 57 live intercepts, every other call goes through\n");
}

static void case_join(void)
{
    char buf[512];
    int n;
    /* The SE directory joined with the file name: one string, no
     * separator added or removed -- the original's "%s%s". */
    n = voice_fix_join(buf, sizeof buf, "D:\\Media\\Sounds\\SE\\", "pv_yoyob.dat");
    CHECK(strcmp(buf, "D:\\Media\\Sounds\\SE\\pv_yoyob.dat") == 0);
    CHECK(n == (int)strlen("D:\\Media\\Sounds\\SE\\pv_yoyob.dat"));
    /* The guest path the boot check looks for is that same join of
     * the SE directory and the file name. */
    CHECK(strcmp(VOICE_FIX_GUEST_PATH, "D:\\Media\\Sounds\\SE\\pv_yoyob.dat") == 0);
    /* A prefix with no trailing separator stays as it is: the join
     * adds nothing of its own. */
    voice_fix_join(buf, sizeof buf, "D:\\Media\\Sounds\\SE", "pv_yoyob.dat");
    CHECK(strcmp(buf, "D:\\Media\\Sounds\\SEpv_yoyob.dat") == 0);
    /* Bounded: a small buffer keeps a terminated prefix of the
     * join, never a byte past its end. */
    {
        char small[8];
        memset(small, 0xAA, sizeof small);
        voice_fix_join(small, sizeof small, "D:\\Media\\Sounds\\SE\\", "pv_yoyob.dat");
        CHECK(small[7] == '\0');
        CHECK(strcmp(small, "D:\\Medi") == 0);
    }
    printf("join: SE directory + pv_yoyob.dat, the original's join, bounded\n");
}

static void case_map(void)
{
    /* The write only with the row on AND the file on the disc. */
    CHECK(voice_fix_should_write(1, 1) == 1);
    CHECK(voice_fix_should_write(1, 0) == 0);   /* no file: leave the map */
    CHECK(voice_fix_should_write(0, 1) == 0);   /* row off: leave the map */
    CHECK(voice_fix_should_write(0, 0) == 0);
    /* The plan's addresses and ids. */
    CHECK(VOICE_FIX_ENTRY_VA == 0x001EE6D4u);
    CHECK(VOICE_FIX_ENTRY_VA - VOICE_FIX_MAP_VA ==
          (unsigned)VOICE_FIX_ENTRY_INDEX * 4u);
    CHECK(VOICE_FIX_NEW_ID == 57);
    CHECK(VOICE_FIX_NEW_ID == 0x39);
    CHECK(VOICE_FIX_STOCK_ID == 0x13);
    CHECK(VOICE_FIX_PATH_BUF_VA == 0x002589F8u);
    CHECK(VOICE_FIX_PREFIX_PTR_VA == 0x00224FE0u);
    printf("map: write 57 to entry 7 only when on and the file is there\n");
}

int main(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "";
    if (!strcmp(c, "route")) case_route();
    else if (!strcmp(c, "join")) case_join();
    else if (!strcmp(c, "map")) case_map();
    else { printf("unknown case '%s'\n", c); return 2; }
    if (fails) { printf("%s: %d FAILURES\n", c, fails); return 1; }
    return 0;
}
