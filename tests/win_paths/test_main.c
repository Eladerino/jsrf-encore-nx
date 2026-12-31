/* Run with: python tests/win_paths/run.py */
#if !defined(_WIN32)
#define _GNU_SOURCE
#endif
#include "win_paths.h"

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static char s_env[4][2][256];
static int s_n, s_order_ok = 1;
static const char *s_have[4];

static void put_env(const char *k, const char *v)
{
#if defined(_WIN32)
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1); else unsetenv(k);
#endif
}
static void set(const char *k, const char *v)
{
    if (s_n >= 4) { s_order_ok = 0; return; }
    snprintf(s_env[s_n][0], 256, "%s", k);
    snprintf(s_env[s_n++][1], 256, "%s", v);
    put_env(k, v);
}
static int there(const char *path)
{
    for (int i = 0; i < 4; i++) if (s_have[i] && !strcmp(s_have[i], path)) return 1;
    return 0;
}
static void run(const char *settings, const char *h0, const char *h1, const char *h2)
{
    static const char *const k[] = { "JSRF_CUSTOM_TRACKS", "JSRF_GRAFFITI_IMPORT", "JSRF_GRAFFITI_LEDGER" };
    for (int i = 0; i < 3; i++) put_env(k[i], NULL);
    put_env("JSRF_SETTINGS_FILE", settings);
    s_n = 0;
    s_have[0] = h0; s_have[1] = h1; s_have[2] = h2;
    win_paths_settle(set, there);
}

int main(void)
{
    /* what the launcher sends: turned round, and nothing else named */
    run("C:\\Games\\JSRF Encore\\settings", NULL, NULL, NULL);
    CHECK(s_n == 1 && !strcmp(getenv("JSRF_SETTINGS_FILE"), "C:/Games/JSRF Encore/settings"));
    /* already so: left as it is */
    run("C:/Games/JSRF Encore/settings", NULL, NULL, NULL);
    CHECK(s_n == 0);
    /* what was kept in the game's folder before stays in use... */
    run("C:\\J\\settings", "custom_tracks", "graffiti_ledger.txt", NULL);
    CHECK(s_n == 3 && !strcmp(getenv("JSRF_CUSTOM_TRACKS"), "custom_tracks")
          && !strcmp(getenv("JSRF_GRAFFITI_LEDGER"), "graffiti_ledger.txt") && !getenv("JSRF_GRAFFITI_IMPORT"));
    /* ...unless there is one beside the settings */
    run("C:\\J\\settings", "custom_tracks", "C:/J/custom_tracks", NULL);
    CHECK(s_n == 1 && !getenv("JSRF_CUSTOM_TRACKS"));
    /* no settings file, or one with no folder: nothing to do */
    run(NULL, "custom_tracks", NULL, NULL); CHECK(s_n == 0);
    run("settings", "custom_tracks", NULL, NULL); CHECK(s_n == 0);
    /* a place the player named is the player's */
    put_env("JSRF_CUSTOM_TRACKS", "D:/songs");
    put_env("JSRF_SETTINGS_FILE", "C:\\J\\settings");
    s_n = 0; s_have[0] = "custom_tracks";
    win_paths_settle(set, there);
    CHECK(!strcmp(getenv("JSRF_CUSTOM_TRACKS"), "D:/songs"));
    CHECK(s_order_ok);
    printf("win_paths: %d failed\n", fails);
    return fails != 0;
}
