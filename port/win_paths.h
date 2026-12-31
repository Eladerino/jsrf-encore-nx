/* win_paths.h -- the Windows launcher's settings path, as the engine reads
 * its other files from it.
 *
 * Everything Encore keeps lives beside the settings file, and the code that
 * finds it cuts JSRF_SETTINGS_FILE at its last '/'. The Windows launcher
 * hands the path over with backslashes, so on Windows nothing was found
 * there: a choice the menu keeps in options.txt was not saved, the song and
 * graffiti folders and the graffiti ledger were looked for in the game's
 * folder (the engine's working directory), and a tag could not be removed,
 * its backup having nowhere to go. win_paths_settle turns the path round
 * once, before anything reads it; Windows opens either form.
 *
 * What a player already has in the game's folder from before stays in use:
 * a folder or a ledger found there, with none beside the settings file, is
 * named in its own variable. Nothing is moved or copied.
 *
 * Plain C, so tests/win_paths runs it on any host. */
#ifndef WIN_PATHS_H
#define WIN_PATHS_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void win_paths_settle(void (*set)(const char *key, const char *val),
                             int (*there)(const char *path))
{
    static const struct { const char *var, *leaf; } keep[] = {
        { "JSRF_CUSTOM_TRACKS",    "custom_tracks" },
        { "JSRF_GRAFFITI_IMPORT",  "mods/graffiti-import" },
        { "JSRF_GRAFFITI_LEDGER",  "graffiti_ledger.txt" },
    };
    const char *sf = getenv("JSRF_SETTINGS_FILE");
    char path[1024], full[1100], *p, *slash;
    size_t i;
    if (!sf || !*sf || strlen(sf) >= sizeof path) return;
    strcpy(path, sf);
    for (p = path; *p; p++) if (*p == '\\') *p = '/';
    if (strcmp(path, sf)) set("JSRF_SETTINGS_FILE", path);
    slash = strrchr(path, '/');
    if (!slash) return;
    slash[1] = 0;
    for (i = 0; i < sizeof keep / sizeof keep[0]; i++) {
        const char *own = getenv(keep[i].var);
        if (own && *own) continue;
        snprintf(full, sizeof full, "%s%s", path, keep[i].leaf);
        if (there(full) || !there(keep[i].leaf)) continue;
        set(keep[i].var, keep[i].leaf);
        fprintf(stderr, "[WIN] %s is in the game's folder from before: used from there\n", keep[i].leaf);
    }
}

#endif /* WIN_PATHS_H */
