/*
 * The renderer's host-facing API for the Deko3D build.
 *
 * Code outside the renderer calls a handful of renderer functions by name:
 * port/main.c hands the renderer the collected shader seed,
 * nv2a_pb_exec_dk.c asks whether logging is quiet, and
 * port/recomp_manual.c drives its widescreen work off the renderer's
 * wide state. In the OpenGL build src/nv2a_gl/nv2a_gl.c
 * answers all of these; the Deko3D build does not link that file, so this
 * one answers them here, with the same option semantics on Switch. It is
 * compiled only into Deko3D builds (src/kernel/CMakeLists.txt), so the
 * OpenGL build's own definitions are never duplicated.
 */
#include <stdio.h>
#include "../platform/encore_env.h" /* item 15: readers go through the overlay (Review 3) */
#include <stdlib.h>
#include <string.h>

/* ---- the shader seed (port/main.c) -------------------------------------
 * The seed is a list of shaders collected by playing the game, which the
 * OpenGL renderer uses to build its shader cache ahead of time. The
 * Deko3D renderer builds its pack from the game's own XBE instead
 * (dk_compile.c) and has no seed import, so the bytes are kept, unused,
 * for parity with the OpenGL build's hand-off. */
static const void *s_seed_data;
static size_t      s_seed_len;

void nv2a_set_shader_seed(const void *data, size_t len)
{
    s_seed_data = data;
    s_seed_len = len;
    (void)s_seed_data;
    (void)s_seed_len;
}

/* ---- quiet logging (src/kernel/nv2a_pb_exec_dk.c) -----------------------
 * RECOMP_QUIET=1 silences the executor's unhandled-method notes and its
 * report. Read once; options.txt lines reach this code as environment
 * variables, as everywhere else in the port. */
int xbox_log_quiet(void)
{
    static int quiet = -1;
    if (quiet < 0) {
        const char *v = getenv("RECOMP_QUIET");
        quiet = (v && atoi(v) != 0) ? 1 : 0;
    }
    return quiet;
}

/* ---- widescreen state (port/recomp_manual.c) ----------------------------
 * The same state and readings as src/nv2a_gl/nv2a_gl.c, minus the window
 * and menu parts, which the Deko3D build does not have. On Switch the
 * loader turns options.txt's widescreen= line into RECOMP_WIDESCREEN
 * (port/switch/jsrf_switch.c), which is what decides here. */
static int g_wide = -1;

static float g_wide_aspect = 16.0f / 9.0f, g_wide_s = 0.75f;

void nv2a_set_wide_aspect(float a)
{
    /* Deko3D true wide is 16:9 only: the presenter un-squeezes to
     * 16:9, so honouring a wider RECOMP_WIDE_ASPECT in the squeeze
     * alone would show the wrong shape. */
    (void)a;
    g_wide_aspect = 16.0f / 9.0f;
    g_wide_s = 0.75f;
}

float nv2a_wide_aspect(void) { return g_wide_aspect; }
float nv2a_wide_squeeze(void) { return g_wide_s; }

int nv2a_widescreen(void)
{
    if (g_wide < 0) {
        const char *v = encore_env_get("RECOMP_WIDESCREEN");
        int said = v && *v;
        if (said) g_wide = atoi(v) != 0;
        else g_wide = 0;
        /* Merge migration (2026-11-15): the stretch look is part of
         * widescreen now, so a JSRF_WIDE_STRETCH=1 line left in an
         * options file from before the merge reads as widescreen on.
         * The Switch loader does the same to the environment itself;
         * this covers any start path that reaches here first. Only
         * when widescreen itself is absent: an explicit widescreen=0
         * beside stretch=1 is the menu's 4:3, and must stay 4:3. */
        if (!said && (v = encore_env_get("JSRF_WIDE_STRETCH")) != NULL && atoi(v) != 0)
            g_wide = 1;
        if ((v = getenv("RECOMP_WIDE_ASPECT")) != NULL && atof(v) > 0.0)
            nv2a_set_wide_aspect((float)atof(v));
    }
    return g_wide;
}

void nv2a_set_widescreen(int on) { g_wide = on ? 1 : 0; }

/* A title can keep a screen 4:3 (JSRF keeps its title and boot logos that
 * way); such a screen is not one the game side widened. Starts at 1: a
 * title that never says anything is widened throughout. */
static volatile int g_wide_scene = 1;

void nv2a_set_wide_scene(int on) { g_wide_scene = on ? 1 : 0; }

/* The stretch look is a state of its own again (2026-11-24, WIDE5 step 1):
 * the Nov 15 merge folded it into widescreen, which made nv2a_wide_scene()
 * false under every option combination by construction and killed the
 * guest-side widening. Three modes now, all through the existing pieces:
 * widescreen off is 4:3 letterbox; on with stretch on is the shipped
 * stretch fill; on with stretch off is true wide (the guest widens the
 * camera and present() un-squeezes). Stretch defaults ON -- the shipped
 * behaviour -- and is latched once from JSRF_WIDE_STRETCH (options.txt's
 * `stretch=` line, mapped by the Switch loader); the menu writes it live
 * via nv2a_set_wide_stretch() only for a live 4:3/stretch change;
 * a change involving true wide is stored for the next start (menu). A pre-merge JSRF_WIDE_STRETCH=1 line still
 * reads as widescreen on through the migration in nv2a_widescreen(). */
static int g_wide_stretch = -1;

int nv2a_wide_stretch(void)
{
    if (g_wide_stretch < 0) {
        const char *v = encore_env_get("JSRF_WIDE_STRETCH");
        g_wide_stretch = !(v && *v && atoi(v) == 0);
    }
    return g_wide_stretch;
}

void nv2a_set_wide_stretch(int on)
{
    g_wide_stretch = on ? 1 : 0;
    fprintf(stderr, "[WIDE] wide_stretch: latch=%d\n", g_wide_stretch);
}

int nv2a_wide_scene(void)
{
    return !nv2a_wide_stretch() && nv2a_widescreen() && g_wide_scene;
}

/* ---- true wide (the squeeze; the only true-wide architecture) ----------
 * Widescreen on with stretch off. There is no mode key: the earlier
 * per-draw classification is not in this build, so nothing can select
 * it by default, by menu or by a stale options line.
 *
 * RECOMP_WS_HUD / RECOMP_WS_HOLD43 are the feature gates in the
 * explicit default-on form ("on unless the value is 0"), latched
 * once, so they apply from the next start. */
int nv2a_ws_true_wide(void)
{
    return nv2a_widescreen() && !nv2a_wide_stretch();
}

int nv2a_ws_hud_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = encore_env_get("RECOMP_WS_HUD");
        on = !(v && v[0] == '0');
    }
    return on;
}

int nv2a_ws_hold43_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = encore_env_get("RECOMP_WS_HOLD43");
        on = !(v && v[0] == '0');
    }
    return on;
}

/* Wide culling is opt-in and off by default, unlike the HUD and
 * hold-4:3 gates above: only an explicit RECOMP_WS_CULLING=1 turns it
 * on, so an absent or legacy options file stays off. Latched once at
 * first use, like those gates, so a menu change applies from the next
 * start and the culling planes can never switch rules mid-session. */
int nv2a_ws_culling_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = encore_env_get("RECOMP_WS_CULLING");
        on = (v && v[0] == '1') ? 1 : 0;
        fprintf(stderr, "[WS] wide culling setting %s (RECOMP_WS_CULLING=%d, "
                        "opt-in, default off, restart-latched)\n",
                on ? "on" : "off", on);
    }
    return on;
}
