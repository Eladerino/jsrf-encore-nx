/* The menu core's encore_cfg_get, stood in for: the same scan the
 * real one runs (src/nv2a_dk/nv2a_dk_menu.c's cfg_get -- the file
 * JSRF_SETTINGS_FILE names, key= lines, the last match wins, atoi),
 * so the test reads a real settings file exactly as the game
 * would. Deliberately a strong definition in its own translation
 * unit: port/lazy_cfg.h declares the symbol weak, and this is the
 * one definition the test links. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int encore_cfg_get(const char *key, int def)
{
    char path[1024], line[1200];
    const char *f = getenv("JSRF_SETTINGS_FILE");
    size_t kl = strlen(key);
    int v = def;
    FILE *in;
    if (!f || !*f) return def;
    snprintf(path, sizeof path, "%s", f);
    if (!(in = fopen(path, "r"))) return def;
    while (fgets(line, sizeof line, in))
        if (!strncmp(line, key, kl) && line[kl] == '=') v = atoi(line + kl + 1);
    fclose(in);
    return v;
}
