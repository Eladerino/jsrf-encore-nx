#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <EGL/egl.h>
#include "check.h"
#include "nv2a_pace_egl.h"
#include "nv2a_pace_meter.h"

static int s_surface = 1;               /* the window; 0: none */
static int s_ext = 1, s_keeps = 1, s_present = 1;
static int s_on;                        /* the window that keeps times */
static uint64_t s_next = 7;
static double s_clock_off;
static char s_a, s_b;

EGLDisplay eglGetCurrentDisplay(void) { return &s_a; }
EGLSurface eglGetCurrentSurface(EGLint w) { (void)w; return s_surface ? &s_b + s_surface : 0; }
const char *eglQueryString(EGLDisplay d, EGLint n)
{ (void)d; (void)n; return s_ext ? "EGL_KHR_image EGL_ANDROID_get_frame_timestamps EGL_ANDROID_presentation_time" : "EGL_KHR_image"; }
EGLint eglGetError(void) { return 0x3000; }
EGLBoolean eglSurfaceAttrib(EGLDisplay d, EGLSurface s, EGLint n, EGLint v)
{ (void)d; (void)v; if (!s_keeps || n != 0x3430) return 0; s_on = (int)((char *)s - &s_b); return 1; }
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static EGLBoolean next_id(EGLDisplay d, EGLSurface s, uint64_t *id)
{ (void)d; if ((char *)s - &s_b != s_on) return 0; *id = s_next++; return 1; }
static EGLBoolean timing(EGLDisplay d, EGLSurface s, EGLint n, const EGLint *name, int64_t *v)
{ (void)d; (void)s; if (n != 1 || *name != 0x3432) return 0; *v = 8333333; return 1; }
static EGLBoolean stamps(EGLDisplay d, EGLSurface s, uint64_t id, EGLint n, const EGLint *name, int64_t *v)
{
    (void)d; (void)s;
    if (id < 5 || n != 2 || name[0] != 0x3435 || name[1] != (s_present ? 0x343A : 0x3436)) return 0;
    v[0] = (int64_t)((now_s() + s_clock_off) * 1e9);
    v[1] = id == 8 ? -2 : id == 9 ? -1 : v[0] + 10000000;
    return 1;
}
static EGLBoolean supported(EGLDisplay d, EGLSurface s, EGLint n) { (void)d; (void)s; return n != 0x343A || s_present; }
static int64_t s_at; static int s_told, s_takes = 1;
static EGLBoolean present_at(EGLDisplay d, EGLSurface s, int64_t t)
{ (void)d; (void)s; if (!s_takes) return 0; s_at = t; s_told++; return 1; }
void (*eglGetProcAddress(const char *n))(void)
{
    if (!strcmp(n, "eglPresentationTimeANDROID")) return (void (*)(void))present_at;
    if (!strcmp(n, "eglGetNextFrameIdANDROID")) return (void (*)(void))next_id;
    if (!strcmp(n, "eglGetCompositorTimingANDROID")) return (void (*)(void))timing;
    if (!strcmp(n, "eglGetFrameTimestampsANDROID")) return (void (*)(void))stamps;
    if (!strcmp(n, "eglGetFrameTimestampSupportedANDROID")) return (void (*)(void))supported;
    return 0;
}

static void normal(void)
{
    uint64_t id = 0;
    double r, s;
    s_surface = 0;
    CHECK(pace_egl_next(&id) == -1, "no window, no number, and no giving up");
    s_surface = 1;
    CHECK(pace_egl_next(&id) == 2 && id == 7, "the first frame of a window says so");
    CHECK(pace_egl_next(&id) == 1 && id == 8, "the next has the next number");
    CHECK(fabs(pace_egl_refresh() - 1.0 / 120.0) < 1e-6, "the display's refresh");
    CHECK(pace_egl_ask(7, &r, &s) && r > 0.0 && fabs(s - r - 0.010) < 1e-6, "when it was finished and shown, in seconds");
    CHECK(pace_egl_ask(8, &r, &s) && r > 0.0 && s == PM_PENDING, "one not shown yet");
    CHECK(pace_egl_ask(9, &r, &s) && s == PM_NEVER, "one that never will be");
    CHECK(!pace_egl_ask(3, &r, &s) && r == PM_PENDING, "one too old to be known");
    s_surface = 2;
    CHECK(pace_egl_next(&id) == 2, "a new window is noticed");
    s_on = 0;           /* a new one at the old one's address: its times aren't on */
    CHECK(pace_egl_next(&id) == -1 && pace_egl_next(&id) == 2, "also one at the same address");
}
static void no_ext(void)   { uint64_t id; s_ext = 0; CHECK(!pace_egl_next(&id) && !pace_egl_next(&id), "without the extension it says so and stops"); }
static void refused(void)  { uint64_t id; int i, r = -1; s_keeps = 0; for (i = 0; i < 3 && r; i++) r = pace_egl_next(&id);
                             CHECK(i == 3 && !r, "a window that won't keep times is given up on"); }
static void latch(void)    { uint64_t id; double r, s; s_present = 0; (void)pace_egl_next(&id);
                             CHECK(pace_egl_ask(id, &r, &s) && s > 0.0, "without the display's times, the compositor's");
                             CHECK(!pace_egl_display(), "which it says"); }
static void clocks(void)   { uint64_t id; double r, s; s_clock_off = 5000.0; (void)pace_egl_next(&id);
                             CHECK(!pace_egl_ask(id, &r, &s) && !pace_egl_next(&id), "times on another clock are not used"); }

static void show(void)
{
    uint64_t id;
    (void)pace_egl_next(&id);
    CHECK(pace_egl_display(), "the times are the display's");
    CHECK(pace_egl_show(0.0) && !s_told, "a window never given a time isn't touched");
    CHECK(pace_egl_show(12.5) && s_at == 12500000000ll, "a time, in nanoseconds");
    CHECK(pace_egl_show(0.0) && s_at == INT64_MIN && s_told == 2, "and none again, as Android says it");
    CHECK(pace_egl_show(0.0) && s_told == 2, "which it is told once");
    (void)pace_egl_show(13.0); s_surface = 2;
    CHECK(pace_egl_show(0.0) && s_told == 3, "nor is a new window touched");
    s_surface = 0;
    CHECK(pace_egl_show(14.0) && s_told == 3, "no window: nothing, and no giving up");
    s_surface = 2; s_takes = 0;
    CHECK(!pace_egl_show(14.0) && !pace_egl_show(0.0), "a window that won't be told is given up on");
}
static void no_show(void)  { s_ext = 0; CHECK(!pace_egl_show(9.0) && !pace_egl_show(9.0) && !s_told, "a phone without it isn't asked"); }

int main(void)
{
    static void (*const all[])(void) = { normal, no_ext, refused, latch, clocks, show, no_show };
    unsigned i;
    printf("pace_tail egl\n");
    for (i = 0; i < sizeof all / sizeof *all; i++) {    /* each from the start: the file has state */
        int st = 1;
        fflush(stdout);
        if (!fork()) { all[i](); fflush(stdout); _exit(failures != 0); }
        wait(&st);
        failures += st != 0;
    }
    return failures != 0;
}
