/* See nv2a_pace_egl.h. PACE_EGL_TEST: tests/pace_meter, against an EGL of
 * its own. Everywhere else but Android these functions do nothing. */
#include "nv2a_pace_egl.h"

#if defined(__ANDROID__) || defined(PACE_EGL_TEST)

#include <EGL/egl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "nv2a_pace_meter.h"

/* The extension's own names and types, so that no header has to have them. */
#define TIMESTAMPS             0x3430
#define COMPOSITE_INTERVAL     0x3432
#define RENDERING_COMPLETE     0x3435
#define COMPOSITION_LATCH      0x3436
#define DISPLAY_PRESENT        0x343A
typedef EGLBoolean (EGLAPIENTRYP NextFrameFn)(EGLDisplay, EGLSurface, uint64_t *);
typedef EGLBoolean (EGLAPIENTRYP TimingFn)(EGLDisplay, EGLSurface, EGLint, const EGLint *, int64_t *);
typedef EGLBoolean (EGLAPIENTRYP StampsFn)(EGLDisplay, EGLSurface, uint64_t, EGLint, const EGLint *, int64_t *);
typedef EGLBoolean (EGLAPIENTRYP SupportedFn)(EGLDisplay, EGLSurface, EGLint);
typedef EGLBoolean (EGLAPIENTRYP PresentAtFn)(EGLDisplay, EGLSurface, int64_t);

static NextFrameFn p_next;
static TimingFn    p_timing;
static StampsFn    p_stamps;
static int         s_state;             /* 0 not looked, 1 there, -1 not */
static EGLSurface  s_surf;              /* the one that keeps times now */
static EGLint      s_names[2];
static int         s_refused, s_clock_ok;

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static int give_up(const char *why)
{
    fprintf(stderr, "[PACE] this phone can't say when frames are shown: %s\n", why);
    s_state = -1;
    return 0;
}

int pace_egl_next(uint64_t *id)
{
    EGLDisplay d;
    EGLSurface s;
    int fresh = 0;
    if (s_state < 0) return 0;
    d = eglGetCurrentDisplay();
    s = eglGetCurrentSurface(EGL_DRAW);
    if (d == EGL_NO_DISPLAY || s == EGL_NO_SURFACE) return -1;
    if (!s_state) {
        const char *x = eglQueryString(d, EGL_EXTENSIONS);
        if (!x || !strstr(x, "EGL_ANDROID_get_frame_timestamps")) return give_up("no frame timestamps in its EGL");
        p_next   = (NextFrameFn)eglGetProcAddress("eglGetNextFrameIdANDROID");
        p_timing = (TimingFn)eglGetProcAddress("eglGetCompositorTimingANDROID");
        p_stamps = (StampsFn)eglGetProcAddress("eglGetFrameTimestampsANDROID");
        if (!p_next || !p_stamps) return give_up("its EGL names them but doesn't have them");
        s_state = 1;
    }
    if (s != s_surf) {
        SupportedFn sup = (SupportedFn)eglGetProcAddress("eglGetFrameTimestampSupportedANDROID");
        if (!eglSurfaceAttrib(d, s, TIMESTAMPS, EGL_TRUE)) {
            (void)eglGetError();
            return ++s_refused >= 3 ? give_up("the window won't keep them") : -1;
        }
        /* Shown: when it began to scan out, or if this display can't tell,
         * when the compositor took it, which is as even. */
        s_names[0] = RENDERING_COMPLETE;
        s_names[1] = !sup || sup(d, s, DISPLAY_PRESENT) ? DISPLAY_PRESENT : COMPOSITION_LATCH;
        fprintf(stderr, "[PACE] timing frames to the %s\n",
                s_names[1] == DISPLAY_PRESENT ? "display" : "compositor (the display's own times aren't to be had)");
        s_surf = s;
        fresh = 1;
    }
    if (!p_next(d, s, id)) {
        (void)eglGetError();
        s_surf = EGL_NO_SURFACE;        /* the same address, another window */
        return ++s_refused >= 30 ? give_up("frames have no number") : -1;
    }
    return fresh ? 2 : 1;
}

int pace_egl_ask(uint64_t id, double *ready, double *shown)
{
    int64_t v[2] = { -2, -2 };
    double *out[2] = { ready, shown };
    int i;
    *ready = *shown = PM_PENDING;
    if (s_state <= 0 || s_surf == EGL_NO_SURFACE) return 0;
    if (!p_stamps(eglGetCurrentDisplay(), s_surf, id, 2, s_names, v)) { (void)eglGetError(); return 0; }
    for (i = 0; i < 2; i++) *out[i] = v[i] == -2 ? PM_PENDING : v[i] <= 0 ? PM_NEVER : (double)v[i] * 1e-9;
    /* The extension doesn't name its clock. Android's is the monotonic one;
     * a phone where it isn't would only give nonsense. */
    if (!s_clock_ok && *ready > 0.0) {
        if (fabs(now_s() - *ready) > 2.0) return give_up("its times are on another clock");
        s_clock_ok = 1;
    }
    return 1;
}

/* The time stays with the window until another is given, so a window that was
 * ever given one is told so when the next frame has none: Android's own "no
 * time" (NATIVE_WINDOW_TIMESTAMP_AUTO), the least number there is. */
int pace_egl_show(double when)
{
    static PresentAtFn p_at;
    static int state;                   /* 0 not looked, 1 there, -1 not */
    static EGLSurface told;
    EGLDisplay d;
    EGLSurface s;
    if (state < 0) return 0;
    d = eglGetCurrentDisplay();
    s = eglGetCurrentSurface(EGL_DRAW);
    if (d == EGL_NO_DISPLAY || s == EGL_NO_SURFACE || (when <= 0.0 && s != told)) return 1;
    if (!state) {
        const char *x = eglQueryString(d, EGL_EXTENSIONS);
        if (x && strstr(x, "EGL_ANDROID_presentation_time"))
            p_at = (PresentAtFn)eglGetProcAddress("eglPresentationTimeANDROID");
        state = p_at ? 1 : -1;
        if (!p_at) fprintf(stderr, "[PACE] this phone can't be told when to show a frame\n");
        if (!p_at) return 0;
    }
    if (!p_at(d, s, when > 0.0 ? (int64_t)(when * 1e9) : INT64_MIN)) {
        (void)eglGetError();
        fprintf(stderr, "[PACE] the window won't be told when to show a frame\n");
        state = -1;
        return 0;
    }
    told = when > 0.0 ? s : EGL_NO_SURFACE;
    return 1;
}

int pace_egl_display(void) { return s_state > 0 && s_names[1] == DISPLAY_PRESENT; }

double pace_egl_refresh(void)
{
    const EGLint name = COMPOSITE_INTERVAL;
    int64_t v = 0;
    if (s_state <= 0 || s_surf == EGL_NO_SURFACE || !p_timing) return 0.0;
    if (!p_timing(eglGetCurrentDisplay(), s_surf, 1, &name, &v)) { (void)eglGetError(); return 0.0; }
    return v > 3000000 && v < 60000000 ? (double)v * 1e-9 : 0.0;
}

#else

int pace_egl_next(uint64_t *id) { (void)id; return 0; }
int pace_egl_ask(uint64_t id, double *ready, double *shown) { (void)id; (void)ready; (void)shown; return 0; }
int pace_egl_show(double when) { (void)when; return 0; }
int pace_egl_display(void) { return 0; }
double pace_egl_refresh(void) { return 0.0; }

#endif
