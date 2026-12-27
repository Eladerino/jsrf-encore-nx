/* encore_env.c -- see encore_env.h for the design. */
#define _GNU_SOURCE 1
#define _POSIX_C_SOURCE 200809L

#include "encore_env.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The fixed table: every key set at run time by the menu core
 * (src/nv2a_dk/nv2a_dk_menu.c: the DkSwitch tables, the GL Developer
 * table's shared keys and the direct rows), the GL Developer page
 * (src/nv2a_gl/nv2a_gl.c, incl. the resolution-restart pair) -- the
 * debug server's set command also routes through here, for whatever
 * RECOMP_/JSRF_ name it is handed (an unlisted one takes the
 * unknown-key path in encore_env_set). */
typedef struct {
    const char *key;
    _Atomic(const char *) val;   /* owned by the slot; never freed */
    _Atomic int state;           /* 0 never set, 1 has value, 2 unset */
} EnvSlot;

static EnvSlot s_slots[] = {
    /* The menu core's Developer switches (k_sw). */
    { "JSRF_LOG", 0, 0 },
    { "JSRF_SAMPLE", 0, 0 },
    { "JSRF_LOG_DIRECT", 0, 0 },
    { "JSRF_SPIN_LOG", 0, 0 },
    { "RECOMP_NV2A_FLUSH_ACK", 0, 0 },
    { "RECOMP_MUTE", 0, 0 },
    { "RECOMP_PB_CALLSNAP", 0, 0 },
    { "RECOMP_PB_SEMLOG", 0, 0 },
    { "RECOMP_MENU_STICK_BOTH", 0, 0 },
    { "JSRF_FENCE_LOG", 0, 0 },
    { "RECOMP_PB_WALKFIX", 0, 0 },
    { "RECOMP_PB_TAILSCAN", 0, 0 },
    { "RECOMP_PB_BULK", 0, 0 },
    { "RECOMP_PB_NOCALL", 0, 0 },
    { "RECOMP_PB_SCAN", 0, 0 },
    { "RECOMP_PB_EAGER", 0, 0 },
    { "RECOMP_NV2A_ACK_PRIO", 0, 0 },
    { "RECOMP_FENCE_MIRROR", 0, 0 },
    { "JSRF_DKSERVER", 0, 0 },
    { "RECOMP_ACHIEVEMENTS", 0, 0 },
    { "JSRF_SAVE_BACKUPS", 0, 0 },
    { "RECOMP_GRFI_REMOVE", 0, 0 },
    { "RECOMP_GRFI_RANDOM", 0, 0 },
    { "RECOMP_GRFI_KEEP_TAGS", 0, 0 },
    /* The Deko3D page's switches (k_dk_sw). */
    { "RECOMP_DK_THREAD", 0, 0 },
    { "RECOMP_DK_DATA_CACHED", 0, 0 },
    { "RECOMP_DK_COMPRESS", 0, 0 },
    { "RECOMP_DK_HEARTBEAT", 0, 0 },
    { "RECOMP_DK_COMPILE", 0, 0 },
    { "RECOMP_DK_MIPS", 0, 0 },
    { "RECOMP_DK_BORDER", 0, 0 },
    { "RECOMP_DK_FOG", 0, 0 },
    { "RECOMP_DK_CULL", 0, 0 },
    { "RECOMP_DK_POLY_OFFSET", 0, 0 },
    { "RECOMP_DK_LIGHTING", 0, 0 },
    { "RECOMP_DK_TEXGEN", 0, 0 },
    { "RECOMP_DK_PIXEL_ALIGN", 0, 0 },
    { "RECOMP_DK_SURF_ALPHA", 0, 0 },
    /* The GL Developer page's own keys (k_dev, beyond the shared ones). */
    { "RECOMP_GL_PROFILE", 0, 0 },
    { "RECOMP_SHADER_CACHE", 0, 0 },
    { "RECOMP_WIDE_FX_FULL", 0, 0 },
    { "RECOMP_GL_CRC32HASH", 0, 0 },
    { "RECOMP_PB_OVERLAP", 0, 0 },
    { "RECOMP_GL_MERGEPROBE", 0, 0 },
    /* The menu core's direct rows. */
    { "RECOMP_NINTENDO_LAYOUT", 0, 0 },
    { "RECOMP_DK_POST_CRT", 0, 0 },
    { "RECOMP_DK_POST_VIGNETTE", 0, 0 },
    { "RECOMP_DK_POST_AA", 0, 0 },
    { "RECOMP_DK_POST_SHARPEN", 0, 0 },
    { "RECOMP_VSYNC", 0, 0 },
    { "RECOMP_DK_GPU_MS", 0, 0 },
    { "RECOMP_MENU_LOOK", 0, 0 },
    { "RECOMP_WIDESCREEN", 0, 0 },
    { "JSRF_WIDE_STRETCH", 0, 0 },
    { "RECOMP_WS_HUD", 0, 0 },
    { "RECOMP_WS_HOLD43", 0, 0 },
    { "RECOMP_WS_CULLING", 0, 0 },
    { "RECOMP_WIDE_MENUS", 0, 0 },
    { "RECOMP_DK_PRECISE_DEPTH", 0, 0 },
    { "RECOMP_DK_DXT_FIX", 0, 0 },
    { "RECOMP_DK_ANISO", 0, 0 },
    { "RECOMP_DK_HUD", 0, 0 },
    { "RECOMP_RCAM_WALLTEST", 0, 0 },
    { "RECOMP_CAM_GRAFFITI", 0, 0 },
    { "RECOMP_CUTSCENE_SKIP", 0, 0 },
    { "RECOMP_GRAFFITI_IMPORT", 0, 0 },
    { "RECOMP_GRFI_IMPORT", 0, 0 },
    { "RECOMP_APU_HRTF", 0, 0 },
    { "RECOMP_DK_GPU_SLOW_MS", 0, 0 },
    { "RECOMP_DK_HITCH_MS", 0, 0 },
    { "RECOMP_DK_TEX_EVERY", 0, 0 },
    { "RECOMP_DK_TEX_MB", 0, 0 },
    { "RECOMP_DK_ZCLAMP", 0, 0 },
    { "RECOMP_DK_NODRAW", 0, 0 },
    { "RECOMP_DK_TRACE", 0, 0 },
    { "RECOMP_DK_AT_PROVE", 0, 0 },
    { "RECOMP_DK_EZ_TEST", 0, 0 },
    /* The GL resolution-restart pair (sdl_restart_at). */
    { "RECOMP_GL_SCALE", 0, 0 },
    { "RECOMP_FULLSCREEN", 0, 0 },
};

#define ENV_SLOT_COUNT (sizeof s_slots / sizeof s_slots[0])

static _Atomic int s_frozen;
static _Atomic int s_unknown_said;

static EnvSlot *env_find(const char *key)
{
    size_t i;
    for (i = 0; i < ENV_SLOT_COUNT; i++)
        if (!strcmp(s_slots[i].key, key)) return &s_slots[i];
    return NULL;
}

static char *env_dup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void env_real_set(const char *key, const char *val)
{
#if defined(_WIN32)
    _putenv_s(key, val ? val : "");
#else
    if (val) setenv(key, val, 1);
    else unsetenv(key);
#endif
}

void encore_env_set(const char *key, const char *val)
{
    EnvSlot *slot;
    if (!key || !*key) return;
    slot = env_find(key);
    if (!slot) {
        if (!atomic_load_explicit(&s_frozen, memory_order_acquire)) {
            if (!atomic_exchange_explicit(&s_unknown_said, 1, memory_order_acq_rel))
                fprintf(stderr, "[ENV] unknown key %s: no overlay slot; using setenv before startup\n", key);
            env_real_set(key, val);
        } else {
            fprintf(stderr, "[ENV] setenv after startup: %s\n", key);
        }
        return;
    }
    if (val) {
        char *copy = env_dup(val);
        if (!copy) return;   /* out of memory: keep the old value */
        /* Publish the pointer first, then the state: a reader that
         * sees state 1 acquire-loads the pointer that goes with it.
         * The old string is deliberately leaked (see the header). */
        atomic_store_explicit(&slot->val, (const char *)copy, memory_order_release);
        atomic_store_explicit(&slot->state, 1, memory_order_release);
    } else {
        atomic_store_explicit(&slot->state, 2, memory_order_release);
    }
}

const char *encore_env_get(const char *key)
{
    EnvSlot *slot;
    int state;
    if (!key) return NULL;
    slot = env_find(key);
    if (!slot) return getenv(key);
    state = atomic_load_explicit(&slot->state, memory_order_acquire);
    if (state == 0) return getenv(key);
    if (state == 2) return NULL;
    return atomic_load_explicit(&slot->val, memory_order_acquire);
}

void encore_env_freeze(void)
{
    atomic_store_explicit(&s_frozen, 1, memory_order_release);
}

void encore_env_export_all(void)
{
    size_t i;
    for (i = 0; i < ENV_SLOT_COUNT; i++) {
        int state = atomic_load_explicit(&s_slots[i].state, memory_order_acquire);
        if (state == 1)
            env_real_set(s_slots[i].key,
                         atomic_load_explicit(&s_slots[i].val, memory_order_acquire));
        else if (state == 2)
            env_real_set(s_slots[i].key, NULL);
    }
}

int jsrf_dbg_on(void)
{
    static _Atomic int s_on = -1;
    int v = atomic_load_explicit(&s_on, memory_order_acquire);
    if (v < 0) {
        v = getenv("JSRF_DBG") ? 1 : 0;
        atomic_store_explicit(&s_on, v, memory_order_release);
    }
    return v;
}
