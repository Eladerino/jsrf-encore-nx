/* Row 967 fix 2: the D items' engine holders resolve their saved
 * setting on first use (port/lazy_cfg.h), so a restart no longer
 * needs the menu opened once before the saved values act.
 *
 * This drives the resolver with the exact (variable, key, default)
 * triples the engine getters call it with -- the volume call from
 * src/apu/apu_core.c, the brightness call from
 * port/recomp_manual.c, and the rest -- against a settings file
 * this test writes, read back by a stand-in encore_cfg_get that
 * runs the menu core's own scan (tests/lazy_cfg/stub_cfg.c). No
 * menu is opened and nothing calls a menu seed anywhere in this
 * test: first use alone has to find the saved values. */
#define _POSIX_C_SOURCE 200809L   /* setenv/unsetenv under -std=c11 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lazy_cfg.h"

static int s_fail;

#define CHECK(label, got, want) do { \
    int g_ = (got), w_ = (want); \
    if (g_ != w_) { printf("FAIL %s: got %d, want %d\n", label, g_, w_); s_fail++; } \
    else printf("ok %s = %d\n", label, g_); \
} while (0)

static const char *k_envs[] = {
    "RECOMP_MUTE", "RECOMP_APU_HRTF", "RECOMP_VOICE_FIX", "RECOMP_FOV",
    "RECOMP_STICK_DEADZONE", "RECOMP_STICK_ORIGINAL", "RECOMP_CAM_SPEED",
    "RECOMP_CAM_INVERT_X", "RECOMP_CAM_INVERT_Y", NULL
};

static void clear_env(void)
{
    int i;
    for (i = 0; k_envs[i]; i++) unsetenv(k_envs[i]);
}

static char s_file[256];

static void write_file(const char *text)
{
    FILE *f;
    snprintf(s_file, sizeof s_file, "/tmp/lazy-cfg-settings-%d.txt", (int)getpid());
    f = fopen(s_file, "w");
    if (!f) { printf("FAIL: cannot write %s\n", s_file); exit(2); }
    fputs(text, f);
    fclose(f);
    setenv("JSRF_SETTINGS_FILE", s_file, 1);
}

/* The getters' own calls, in one place, so the cases below read as
 * the list of what was fixed. */
static void check_all(int vol, int duck, int mbg, int muted, int hrtf,
                      int bright, int vfix, int fov, int dz, int orig,
                      int cspd, int cinvx, int cinvy)
{
    CHECK("volume",        lazy_cfg_int(NULL, "volume", 100), vol);
    CHECK("menu_duck",     lazy_cfg_int(NULL, "menu_duck", 1), duck);
    CHECK("mute_background", lazy_cfg_int(NULL, "mute_background", 1), mbg);
    CHECK("muted",         lazy_cfg_int("RECOMP_MUTE", "muted", 0), muted);
    CHECK("hrtf_3d",       lazy_cfg_int("RECOMP_APU_HRTF", "hrtf_3d", 0), hrtf);
    CHECK("brightness",    lazy_cfg_int(NULL, "brightness", 100), bright);
    CHECK("voice_fix",     lazy_cfg_int("RECOMP_VOICE_FIX", "voice_fix", 1), vfix);
    CHECK("fov",           lazy_cfg_int("RECOMP_FOV", "fov", 75), fov);
    CHECK("stick_deadzone", lazy_cfg_int("RECOMP_STICK_DEADZONE", "stick_deadzone", 12), dz);
    CHECK("stick_original", lazy_cfg_int("RECOMP_STICK_ORIGINAL", "stick_original", 0), orig);
    CHECK("cam_speed",     lazy_cfg_int("RECOMP_CAM_SPEED", "cam_speed", 100), cspd);
    CHECK("cam_invert_x",  lazy_cfg_int("RECOMP_CAM_INVERT_X", "cam_invert_x", 0), cinvx);
    CHECK("cam_invert_y",  lazy_cfg_int("RECOMP_CAM_INVERT_Y", "cam_invert_y", 0), cinvy);
}

static int case_saved(void)
{
    clear_env();
    write_file("volume=35\n"
               "menu_duck=0\n"
               "mute_background=0\n"
               "muted=1\n"
               "hrtf_3d=1\n"
               "brightness=130\n"
               "voice_fix=0\n"
               "fov=90\n"
               "stick_deadzone=25\n"
               "stick_original=1\n"
               "cam_speed=150\n"
               "cam_invert_x=1\n"
               "cam_invert_y=0\n");
    /* Every value below differs from its default in the direction
     * that proves the file was read (voice_fix most of all: the
     * row defaults ON, the save says OFF). */
    check_all(35, 0, 0, 1, 1, 130, 0, 90, 25, 1, 150, 1, 0);
    remove(s_file);
    if (!s_fail) printf("saved: first use finds the file's values, no menu open\n");
    return s_fail != 0;
}

static int case_defaults(void)
{
    clear_env();
    snprintf(s_file, sizeof s_file, "/tmp/lazy-cfg-settings-%d.txt", (int)getpid());
    remove(s_file);
    setenv("JSRF_SETTINGS_FILE", s_file, 1);   /* names a file that is not there */
    check_all(100, 1, 1, 0, 0, 100, 1, 75, 12, 0, 100, 0, 0);
    if (!s_fail) printf("defaults: no file, the defaults the engine always used\n");
    return s_fail != 0;
}

static int case_env(void)
{
    clear_env();
    write_file("fov=90\nvoice_fix=0\n");
    setenv("RECOMP_FOV", "66", 1);
    setenv("RECOMP_VOICE_FIX", "1", 1);
    CHECK("fov (env over file)", lazy_cfg_int("RECOMP_FOV", "fov", 75), 66);
    CHECK("voice_fix (env over file)", lazy_cfg_int("RECOMP_VOICE_FIX", "voice_fix", 1), 1);
    remove(s_file);
    if (!s_fail) printf("env: the RECOMP_ variable still wins over the file\n");
    return s_fail != 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: %s saved|defaults|env\n", argv[0]); return 2; }
    if (!strcmp(argv[1], "saved")) return case_saved();
    if (!strcmp(argv[1], "defaults")) return case_defaults();
    if (!strcmp(argv[1], "env")) return case_env();
    printf("unknown case %s\n", argv[1]);
    return 2;
}
