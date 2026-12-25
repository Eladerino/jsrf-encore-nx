/* The Android GRAPHICS page's RENDER SCALE and TEXTURE ANISOTROPY getters
 * latch (optimization pass 4, Sheet row 1172): the first get reads the
 * settings file, later gets do not, and a pick updates both the file and
 * the latch. The menu core is included whole so its static getters are in
 * reach; what these rows never call is left unresolved. */
#include "../../src/nv2a_dk/nv2a_dk_menu.c"

const char *recomp_version(void) { return "0.0.0-test"; }
int recomp_music_volume(void) { return 100; }
uint32_t recomp_music_now_id(void) { return 0xFFFFFFFFu; }
int nv2a_widescreen(void) { return 0; }      /* options_set asks, to keep the wide line */
int nv2a_wide_stretch(void) { return 0; }

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static int file_has(const char *line)
{
    char b[512];
    int n = 0;
    FILE *f = fopen(getenv("JSRF_SETTINGS_FILE"), "r");
    if (!f) return 0;
    while (fgets(b, sizeof b, f)) { b[strcspn(b, "\r\n")] = 0; n += !strcmp(b, line); }
    fclose(f);
    return n;
}

int main(void)
{
    const char *path = getenv("JSRF_SETTINGS_FILE");
    /* The file says 3X and 4X anisotropy. */
    CHECK(gscale_get(0) == 2);
    CHECK(ganiso_get(0) == 2);
    /* The file goes away: the latched values stay, no re-read. */
    CHECK(remove(path) == 0);
    CHECK(gscale_get(0) == 2);
    CHECK(ganiso_get(0) == 2);
    /* A pick applies at once and is written to the file. */
    gscale_set(0, 0);
    CHECK(gscale_get(0) == 0 && file_has("scale=1") == 1);
    ganiso_set(0, 4);
    CHECK(ganiso_get(0) == 4 && file_has("aniso=16") == 1);
    ganiso_set(0, 0);
    CHECK(ganiso_get(0) == 0 && file_has("aniso=1") == 1);
    /* Out-of-range scale picks clamp the way the getter always did. */
    gscale_set(0, 3);
    CHECK(gscale_get(0) == 3 && file_has("scale=4") == 1);
    printf("gfx_getters: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
