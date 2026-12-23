/* lazy_cfg.h -- first-use resolution of a saved setting.
 *
 * The D rows keep their values in the settings file, and the menu
 * pushes them into the engine when it opens (the *_seed calls in
 * src/nv2a_dk/nv2a_dk_menu.c). Before the first open the engine's
 * holders ran on their defaults, or on the RECOMP_ variable alone,
 * so a saved choice was ignored after a restart until the menu had
 * been opened once (row 899's finding; row 967 fix 2). The holders
 * now resolve on first use instead, in the menu's own order: the
 * RECOMP_ variable if set, else the settings file through
 * encore_cfg_get, else the default.
 *
 * encore_cfg_get is the menu core's reader: it opens and scans the
 * settings file on every call, so it needs no load step of its own.
 * It is weak here -- a build without the menu core has no settings
 * file, and resolution falls through to the default, as before. */
#ifndef LAZY_CFG_H
#define LAZY_CFG_H

#include <stdlib.h>   /* getenv, atoi */

extern int encore_cfg_get(const char *key, int def) __attribute__((weak));

/* env is the RECOMP_ variable's name, or NULL when the setting has
 * none. The returned value is unclamped; callers clamp as they did. */
static inline int lazy_cfg_int(const char *env, const char *key, int def)
{
    const char *e = env ? getenv(env) : NULL;
    if (e) return atoi(e);
    return encore_cfg_get ? encore_cfg_get(key, def) : def;
}

#endif /* LAZY_CFG_H */
