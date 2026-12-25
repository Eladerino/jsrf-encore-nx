/* lazy_cfg.h -- first-use resolution of a saved setting.
 *
 * The D rows keep their values in the settings file, and the menu
 * pushes them into the engine when it opens (the *_seed calls in
 * src/nv2a_dk/nv2a_dk_menu.c). Before the first open the engine's
 * holders ran on their defaults, or on the RECOMP_ variable alone,
 * so a saved choice was ignored after a restart until the menu had
 * been opened once (row 899's finding; row 967 fix 2). The holders
 * now resolve on first use instead, in this order: the RECOMP_
 * variable if set, else the settings file through encore_cfg_get,
 * else the default. (The menu's own row caches read the file
 * alone, so with a variable set the engine starts on the variable
 * and the first menu open pushes the file's value over it --
 * Review 2; harmless for players, who have no variable.)
 *
 * encore_cfg_get is the menu core's reader: it opens and scans the
 * settings file on every call, so it needs no load step of its own.
 * Every menu build defines it (nv2a_dk_menu.c, outside the Android
 * block since the Review 2 fix). It is weak here -- a build
 * without the menu core has no settings file, and resolution
 * falls through to the default, as before; that case now logs
 * once, so a build that loses the reader is provable from a log.
 *
 * First use happens on whichever thread asks first, and the
 * caller latches the answer for the run: the platform mains set
 * JSRF_SETTINGS_FILE before the engine threads start, and a first
 * use before that would latch the default instead. */
#ifndef LAZY_CFG_H
#define LAZY_CFG_H

#include <stdlib.h>   /* getenv, atoi */
#include "../src/platform/encore_env.h" /* item 15: the env leg reads through the overlay */
#include <stdio.h>    /* the one-time no-reader log, below */

extern int encore_cfg_get(const char *key, int def) __attribute__((weak));

/* env is the RECOMP_ variable's name, or NULL when the setting has
 * none. The returned value is unclamped; callers clamp as they did. */
static inline int lazy_cfg_int(const char *env, const char *key, int def)
{
    const char *e = env ? encore_env_get(env) : NULL;
    if (e) return atoi(e);
    if (!encore_cfg_get) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "[CFG] no settings reader linked; D rows use defaults until the menu opens\n");
        }
        return def;
    }
    return encore_cfg_get(key, def);
}

#endif /* LAZY_CFG_H */
