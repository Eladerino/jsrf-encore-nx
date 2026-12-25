/* encore_env.h -- the run-time environment overlay (Master list item 15).
 *
 * setenv() on one thread racing getenv() on another is undefined: glibc
 * may rewrite the environ array (and free the old strings) while a
 * reader is walking it, so a reader can see a half-written entry or a
 * pointer that is freed under it. The Encore menu flips engine
 * variables from the render thread while the game, APU and camera code
 * read them on theirs, which is exactly that race.
 *
 * The overlay is the fix for the keys that may change at run time.
 * Each such key has a fixed slot here holding an atomically published
 * string: a writer duplicates the new value and release-stores the
 * pointer, and the old string is NEVER freed (a few bytes per toggle),
 * so a reader's acquire-loaded pointer can never be freed or
 * half-rewritten. Readers of these keys use encore_env_get(), which
 * answers from the slot when the key was set through the overlay and
 * falls back to getenv() otherwise, so a value the launcher put in
 * the environment at start is honoured exactly as before.
 *
 * Startup exports (the launchers, before any engine thread exists)
 * stay plain setenv(): single-threaded, no race. Once the port mains
 * call encore_env_freeze() -- just before the engine/renderer threads
 * start -- a set through the overlay for a key that has no slot can no
 * longer fall back to a real setenv (that would reintroduce the race):
 * it logs "[ENV] setenv after startup: KEY" and the value is dropped.
 * Before the freeze, an unknown key logs once and uses setenv, as
 * before, so early boot code (and the debug server, which may be
 * asked for any RECOMP_/JSRF_ name before the freeze in some paths)
 * keeps working.
 *
 * encore_env_export_all() copies the overlay values back into the
 * real environment; recomp_restart_self() calls it just before exec,
 * so the relaunched process inherits the player's live choices.
 *
 * jsrf_dbg_on() also lives here: JSRF_DBG used to be a getenv() on
 * hot paths (every XInput poll, every APC queue, ...). It is latched
 * on first use -- debug logging is a launch-time choice, not a menu
 * row -- and every uncached hot-path site now asks this instead.
 */
#ifndef ENCORE_ENV_H
#define ENCORE_ENV_H

#ifdef __cplusplus
extern "C" {
#endif

/* Set an overlay key (val NULL unsets it). See the header comment for
 * the unknown-key and after-freeze rules. */
void encore_env_set(const char *key, const char *val);

/* The overlay-aware getenv(): the slot's value when the key was set
 * through the overlay (NULL when it was unset through it), otherwise
 * plain getenv(key). The returned pointer is never freed. */
const char *encore_env_get(const char *key);

/* Mark the end of startup: after this, unknown keys may no longer be
 * written to the real environment. Idempotent. */
void encore_env_freeze(void);

/* Copy every overlay value into the real environment (and remove the
 * ones unset through the overlay). For the restart path, just before
 * exec; call single-threaded. */
void encore_env_export_all(void);

/* JSRF_DBG, read once at first use and latched for the run. */
int jsrf_dbg_on(void);

#ifdef __cplusplus
}
#endif

#endif /* ENCORE_ENV_H */
