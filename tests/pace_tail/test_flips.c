/* A flip in both orders on a simulated phone. See run.py. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "check.h"
#include "nv2a_pace_meter.h"
#include "nv2a_pace_egl.h"
#include "nv2a_pace_show.h"

/* The account of what a frame's draws cost (draw_cost.h) is off here. */
static double g_cost_draw_s;
static int  nv2a_gfx_gl_cost_on(void) { return 0; }
static void nv2a_gfx_gl_cost_end(double drawing_ms) { (void)drawing_ms; }
static void nv2a_gfx_gl_cost_begin(void) {}

/* ---- the clock, the GPU, the display ---------------------------------------- */
static double T = 100.0;
static double mono_now(void) { return T += 0.5e-6; }
static double prof_now(void) { return T; }
static double rnd(double lo, double hi)
{
    static uint32_t x = 2463534242u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return lo + (hi - lo) * (x / 4294967296.0);
}
static char s_log[64];                  /* what was called, in order */
static void note(char c) { size_t n = strlen(s_log); if (n + 1 < sizeof s_log && !(c == 'W' && n && s_log[n - 1] == 'W')) s_log[n] = c; }
static int sim_nanosleep(const struct timespec *ts, void *left)
{
    (void)left;
    note('W');
    T += (double)ts->tv_sec + (double)ts->tv_nsec * 1e-9 + rnd(0.00005, 0.0003);
    return 0;
}

static double s_refresh = 1.0 / 60.0;
static double s_gpu_ms, s_gpu_free, s_done;     /* this frame's work; when the GPU is free; when it was finished */
static int s_sent;
static void gpu_start(void)
{
    if (s_sent) return;
    s_sent = 1;
    s_gpu_free = fmax(T, s_gpu_free) + s_gpu_ms / 1000.0;
    s_done = s_gpu_free;
}
#define KEEP 4096
static struct { double queued, ready, shown, wanted; } s_buf[KEEP];
static double s_wanted, s_slip;             /* asked for the next swap; one refresh in how many the compositor misses */
static int s_can_show = 1, s_display = 1;
static uint64_t s_ids = 1, s_latched;           /* the next number; the newest shown so far */
static double s_vsync = 100.0;
static double s_ahead;                  /* in refreshes: how long before a frame is seen the compositor thinks it will be */
static double s_sneak;                  /* one in how many it takes before it is finished, as some do */
static int s_deep = 1, s_every = 1;     /* refreshes from taken to seen; it only takes one at every so many, less than 0 the ones between */
/* The compositor takes the newest frame that is finished and not wanted later
 * than the refresh it is for, if it hasn't yet; an older one is gone then. What it takes is on screen a refresh later. */
static void display_to(double t)
{
    static unsigned n;
    for (; s_vsync <= t; s_vsync += s_refresh) {
        uint64_t i = s_ids - 1;
        double seen = s_vsync + s_deep * s_refresh, soon;
        if ((++n + (s_every < 0)) % (unsigned)abs(s_every)) continue;
        if (s_slip > 0.0 && rnd(0.0, 1.0) < s_slip) continue;
        soon = s_sneak > 0.0 && rnd(0.0, 1.0) < s_sneak ? seen - 0.0015 : s_vsync;
        while (i > s_latched && (s_buf[i % KEEP].queued > s_vsync || s_buf[i % KEEP].ready > soon
                                 || s_buf[i % KEEP].wanted >= seen - s_ahead * s_refresh)) i--;
        if (i <= s_latched) continue;
        while (++s_latched < i) s_buf[s_latched % KEEP].shown = PM_NEVER;
        s_buf[i % KEEP].shown = seen;
    }
}
static int s_asked;
int pace_egl_next(uint64_t *id) { s_asked++; *id = s_ids; return s_ids == 1 ? 2 : 1; }
int pace_egl_ask(uint64_t id, double *ready, double *shown)
{
    display_to(T);
    *ready = s_buf[id % KEEP].ready <= T ? s_buf[id % KEEP].ready : PM_PENDING;
    *shown = s_buf[id % KEEP].shown <= T ? s_buf[id % KEEP].shown : PM_PENDING;
    return 1;
}
int pace_egl_show(double when) { if (!s_can_show) return 0; s_wanted = when; return 1; }
int pace_egl_display(void) { return s_display; }
static double s_says;                   /* what the system says a refresh is, if not what it is */
double pace_egl_refresh(void) { return s_says > 0.0 ? s_says : s_refresh; }

/* ---- what the cuts call ------------------------------------------------------- */
#define NV2A_GL_USE_SDL 1
#define NV2A_GLES 1
#define XBOXRECOMP_MENU 1
#undef __linux__                        /* Android's wait, not the desktop's */
typedef unsigned GLuint, GLenum; typedef int GLint; typedef unsigned char GLboolean;
enum { GL_SCISSOR_TEST, GL_VIEWPORT, GL_SCISSOR_BOX, GL_COLOR_WRITEMASK, GL_READ_FRAMEBUFFER_BINDING,
       GL_DRAW_FRAMEBUFFER_BINDING, GL_READ_FRAMEBUFFER, GL_DRAW_FRAMEBUFFER, GL_COLOR_BUFFER_BIT,
       GL_LINEAR, GL_DEPTH, GL_STENCIL, GL_FALSE = 0, GL_TRUE = 1 };
typedef struct { int vp[4], box[4], rfb, dfb, scissor, mask[4]; } GlState;
static GlState s_gl;
static int s_ww = 2340, s_wh = 1080, s_wrong;
static void four(int *to, int a, int b, int c, int d) { to[0] = a; to[1] = b; to[2] = c; to[3] = d; }
static GLboolean glIsEnabled(GLenum e) { (void)e; return (GLboolean)s_gl.scissor; }
static void glGetIntegerv(GLenum e, GLint *v)
{
    if (e == GL_VIEWPORT) memcpy(v, s_gl.vp, sizeof s_gl.vp);
    else if (e == GL_SCISSOR_BOX) memcpy(v, s_gl.box, sizeof s_gl.box);
    else *v = e == GL_READ_FRAMEBUFFER_BINDING ? s_gl.rfb : s_gl.dfb;
}
static void glGetBooleanv(GLenum e, GLboolean *v) { int i; (void)e; for (i = 0; i < 4; i++) v[i] = (GLboolean)s_gl.mask[i]; }
static void glEnable(GLenum e) { (void)e; s_gl.scissor = 1; }
static void glDisable(GLenum e) { (void)e; s_gl.scissor = 0; }
static void glColorMask(int a, int b, int c, int d) { four(s_gl.mask, a, b, c, d); }
static void glViewport(int a, int b, int c, int d) { four(s_gl.vp, a, b, c, d); }
static void glScissor(int a, int b, int c, int d) { four(s_gl.box, a, b, c, d); }
static void glBindFramebuffer(GLenum e, GLuint f) { if (e == GL_READ_FRAMEBUFFER) s_gl.rfb = (int)f; else s_gl.dfb = (int)f; }
static void glClearColor(float a, float b, float c, float d) { (void)a; (void)b; (void)c; (void)d; }
static void glClear(int b) { (void)b; }
static void glBlitFramebuffer(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; note('B'); }
static void glInvalidateFramebuffer(GLenum t, int n, const GLenum *w) { (void)n; (void)w; if (t != GL_DRAW_FRAMEBUFFER || s_gl.dfb) s_wrong++; }
static void glFlush(void) { note('F'); gpu_start(); }
static void *g_window = &s_gl;
static void SDL_GL_GetDrawableSize(void *w, int *a, int *b) { (void)w; *a = s_ww; *b = s_wh; }
static unsigned long s_swaps;
static void SDL_GL_SwapWindow(void *w)
{
    (void)w;
    note('S');
    gpu_start();
    display_to(T);                      /* the refreshes before this frame was queued */
    s_buf[s_ids % KEEP].queued = T; s_buf[s_ids % KEEP].ready = s_done; s_buf[s_ids % KEEP].shown = 1e9; s_buf[s_ids % KEEP].wanted = s_wanted;
    s_ids++; s_swaps++;
}
static int nv2a_wide_scene(void) { return 1; }
static int nv2a_wide_stretch(void) { return 0; }
static float nv2a_wide_aspect(void) { return 16.0f / 9.0f; }
static int nv2a_post_present(GLuint f, int a, int b, int c, int d, int e, int g, int h, int i)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; (void)g; (void)h; (void)i; return 0; }
static int nv_window_pref_show_fps(void) { return 1; }
static void xbox_MenuCorner(const char *t) { (void)t; }
static void xbox_MenuFrame(void) { }
static void xbox_MenuDraw(void) { note('M'); if (s_gl.dfb) s_wrong++; T += rnd(0.0008, 0.0014); }

static int g_is_gl = 1, s_thread;
static int nv2a_gfx_thread_on(void) { return s_thread; }
static int sdl_cfg_get(const char *k, int d) { (void)k; return d; }
static int PROF_ON(void) { return 1; }
static struct { double pace, present; } g_prof;
#define PROF_T0() double _t0 = prof_now()
#define PROF_ADD(f) (g_prof.f += prof_now() - _t0)
static struct { uint32_t draws, frames; } S;
static struct { double (*pipeline_ms)(void); void (*gpu_ms)(double *, double *); } s_dev, *G = &s_dev;
static struct { unsigned compiles, tex_new, tex_dxt; double compile_s, compile_worst, tex_s, idle_s, pso_ms0, gpu_busy0, gpu_wait0; uint32_t draws0; } g_hf;
static struct { unsigned long long hitches, logged, compiles; } g_ht;
static int xbox_guest_lock_drop(void) { return 1; }
static void xbox_guest_lock_retake(int h) { (void)h; }
static void xbox_nv2a_vblank_service(void) { }
#pragma GCC diagnostic ignored "-Waddress"

#include "cut_flips.h"
static void cache_idle_frame(void) { note('I'); }

/* ---- the game --------------------------------------------------------------------- */
static double s_cpu_lo = 0.004, s_cpu_hi = 0.007, s_gpu_lo = 4.0, s_gpu_hi = 8.0;
static void flip(void)
{
    int is_frame = 1;
    GlState was;
    T += rnd(s_cpu_lo, s_cpu_hi);
    s_gpu_ms = rnd(s_gpu_lo, s_gpu_hi); s_sent = 0;
    S.draws += 400; S.frames++;
    four(s_gl.vp, 0, 0, 1280, 960); four(s_gl.box, 1, 2, 3, 4); four(s_gl.mask, 1, 1, 1, 0);
    s_gl.rfb = 7; s_gl.dfb = 9; s_gl.scissor = 1;
    was = s_gl;
#include "cut_present.h"
    { PROF_T0();
      if (tail) sdl_present_paced(5, 1280, 960);
      else      sdl_present(5, 1280, 960);
      PROF_ADD(present); }
    if (memcmp(&was, &s_gl, sizeof was)) s_wrong++;
}
static const char *calls(void) { memset(s_log, 0, sizeof s_log); flip(); return s_log; }
static void setup(const char *tail)
{
    if (tail) setenv("RECOMP_PACE_TAIL", tail, 1); else unsetenv("RECOMP_PACE_TAIL");
    unsetenv("RECOMP_FPS"); unsetenv("RECOMP_PACE_VBLANK"); unsetenv("RECOMP_PACE_METER"); unsetenv("RECOMP_PACE_SHOW");
}

static void old_order(void)
{
    int i;
    setup(NULL);
    for (i = 0; i < 20; i++) flip();
    CHECK(!strcmp(calls(), "IWBMS"), "nothing set: wait, draw, swap (%s)", s_log);
    CHECK(s_asked == 0 && !g_pt.m.n, "and the system is asked nothing");
    s_ww = 0;
    CHECK(!strcmp(calls(), "IW"), "no window: wait and that's all (%s)", s_log);
    CHECK(!s_wrong, "the renderer's GL state is as it was after each");
}
static void new_order(void)
{
    int i;
    double pace, all, t0;
    setup("1");
    for (i = 0; i < 20; i++) flip();
    CHECK(!strcmp(calls(), "BMFIWS"), "pace_tail=1: draw, hand over, wait, swap (%s)", s_log);
    CHECK(s_asked == 0, "and the system is asked nothing");
    pace = g_prof.pace; all = g_prof.present; t0 = T;
    for (i = 0; i < 60; i++) flip();
    pace = g_prof.pace - pace; all = g_prof.present - all;
    CHECK(pace > 0.3 && all > 0.03 && all < 0.12 && fabs(T - t0 - 1.0) < 0.01,
          "the profile keeps waiting (%.0f ms) and presenting (%.0f ms) apart", pace * 1e3, all * 1e3);
    s_thread = 1;
    CHECK(!strcmp(calls(), "IWBMS"), "with the device on its own thread: the old order (%s)", s_log);
    s_thread = 0; s_ww = 0;
    CHECK(!strcmp(calls(), "IW"), "no window: wait and that's all (%s)", s_log);
    s_ww = 2340; g_fps_period = 0.0;
    CHECK(!strcmp(calls(), "BMFIS"), "no cap: no wait (%s)", s_log);
    CHECK(!s_wrong, "the renderer's GL state is as it was after each");
}

static double s_hz;
static void compare(void)
{
    const PmArm *o = &g_pt.m.arm[PM_OLD], *w = &g_pt.m.arm[PM_NEW];
    unsigned long bad_o, bad_w;
    double t0;
    int i;
    char line[512];
    setup("ab");
    s_refresh = 1.0 / s_hz;
    s_vsync = 100.0;
    t0 = T;
    for (i = 0; i < 4 * 3600; i++) flip();
    printf("  %.2f Hz\n", s_hz);
    for (i = 0; i < 2; i++) if (pm_line(&g_pt.m, i, line, sizeof line)) printf("    %s\n", line);
    bad_o = (unsigned long)(o->longer + o->shorter + o->never);
    bad_w = (unsigned long)(w->longer + w->shorter + w->never);
    CHECK(fabs((T - t0) - 240.0) < 0.1, "a minute of game takes a minute");
    CHECK(o->frames > 7000 && w->frames > 7000 && !o->unknown && !w->unknown, "every frame has its answer");
    CHECK(w->ready_ok > w->ready_n * 99 / 100 && o->ready_ok < o->ready_n / 10,
          "new: ready when due; old: not begun by then");
    CHECK(w->screen_sum / (double)w->screen_n < o->screen_sum / (double)o->screen_n + 0.0005, "and on screen no later");
    CHECK(bad_w <= bad_o, "%lu frames uneven, against %lu", bad_w, bad_o);
}
/* A city: the game comes to the flip a millisecond or three before the frame
 * is due and the GPU takes four to nine more, so at 120 Hz it is finished on
 * either side of a refresh. Now and then a frame is late of itself, and now
 * and then the system misses a refresh. */
static double s_late;                   /* one frame in how many the game is late with */
static void city_flip(void)
{
    double next = g_pace_due > 0.0 ? g_pace_due + 1.0 / 60.0 : T + 0.016;
    double at = next - rnd(0.001, 0.003);
    if (s_late > 0.0 && rnd(0.0, 1.0) < s_late) at = next + rnd(0.002, 0.012);
    s_cpu_lo = s_cpu_hi = fmax(at - T, 0.002);
    flip();
}
static double uneven(const PmArm *a)
{
    return 100.0 * (double)(a->longer - a->longer_late + a->shorter - a->shorter_late) / (double)(a->right + a->longer + a->shorter);
}
static void city(int show, PmArm *o, PmArm *w, PaceShow *p)
{
    char line[512];
    int i, fd[2], st;
    memset(o, 0, sizeof *o); memset(w, 0, sizeof *w); memset(p, 0, sizeof *p);
    if (pipe(fd)) { failures++; return; }
    if (!fork()) {
        setup("ab");
        if (show) setenv("RECOMP_PACE_SHOW", "1", 1);
        s_refresh = 1.0 / s_hz; s_vsync = 100.0;
        s_gpu_lo = 4.0; s_gpu_hi = 9.0;
        for (i = 0; i < 4 * 3600; i++) city_flip();
        if (write(fd[1], &g_pt.m.arm[0], sizeof *o) < 0 || write(fd[1], &g_pt.m.arm[1], sizeof *w) < 0
            || write(fd[1], &g_pt.show, sizeof *p) < 0) _exit(1);
        for (i = 0; i < 2; i++) if (pm_line(&g_pt.m, i, line, sizeof line)) printf("    %s\n", line);
        if (show_line(&g_pt.show, line, sizeof line)) printf("    %s\n", line);
        if (s_wrong) _exit(1);
        fflush(stdout); _exit(0);
    }
    if (read(fd[0], o, sizeof *o) != sizeof *o || read(fd[0], w, sizeof *w) != sizeof *w || read(fd[0], p, sizeof *p) != sizeof *p) failures++;
    wait(&st); failures += st != 0;
}
static void shown(void)
{
    PmArm o, w, o2, w2;
    PaceShow p;
    double n = s_hz / 60.0;
    int whole = fabs(n - floor(n + 0.5)) < 0.01;
    printf("  a city, %.2f Hz, %s\n", s_hz, s_late > 0.0 ? "some frames late" : "every frame on time");
    fflush(stdout);
    city(0, &o, &w, &p);
    CHECK(!p.asked, "pace_show not set: nothing asked for");
    city(1, &o2, &w2, &p);
    CHECK(p.asked > 6500 && w2.frames > 7000, "asked for nearly every frame of the new order, and no other (%lu)", p.asked);
    /* A late frame that is never shown leaves the next to follow a gap, which
     * the account puts on that one: up to half in a hundred here. */
    if (whole) CHECK(uneven(&w2) < 0.35 + (s_late > 0.0 ? 0.5 : 0.0), "%.2f%% uneven where the game kept up, against %.2f%% without and %.2f%% in the old order",
                     uneven(&w2), uneven(&w), uneven(&o));
    else CHECK(uneven(&w2) <= uneven(&w) + 0.1, "no more uneven than without (%.2f%%, %.2f%%)", uneven(&w2), uneven(&w));
    CHECK(w2.never <= w.never + 15, "%llu never shown, against %llu", (unsigned long long)w2.never, (unsigned long long)w.never);
    CHECK(1000.0 * p.hold_sum / (double)p.asked < (p.hold + 1.3 / s_hz) * 1000.0 && p.hold <= 0.0251, "held %.1f ms, no more than it takes",
          1000.0 * p.hold_sum / (double)p.asked);
}
/* What a window or a phone may do to it. */
static void shown_odd(void)
{
    int i;
    setup("1"); setenv("RECOMP_PACE_SHOW", "1", 1);
    s_refresh = 1.0 / 120.0; s_vsync = 100.0; s_gpu_lo = 4.0; s_gpu_hi = 9.0;
    for (i = 0; i < 600; i++) city_flip();
    CHECK(g_pt.show.asked > 400 && s_wanted > T - 0.1, "pace_tail=1 pace_show=1, no account asked for: frames have a time");
    sdl_swap();
    CHECK(s_wanted == 0.0, "a swap that is no frame of the game has none");
    s_refresh = 1.0 / 60.0;
    for (i = 0; i < 600; i++) city_flip();
    { unsigned long a = g_pt.show.after, b = g_pt.show.before, n = g_pt.show.on_it;
      for (i = 0; i < 1200; i++) city_flip();
      CHECK(fabs(g_pt.show.refresh - 1.0 / 60.0) < 1e-6 && g_pt.show.on_it - n > 1190 && g_pt.show.after - a + g_pt.show.before - b < 5,
            "the display goes from 120 to 60 Hz: learned again, and even"); }
    g_fps_period = 0.0;
    { unsigned long n = g_pt.show.asked;
      for (i = 0; i < 60; i++) flip();
      CHECK(g_pt.show.asked == n && s_wanted == 0.0, "no cap: nothing asked for"); }
    g_fps_period = 1.0 / 60.0; s_display = 0;
    { unsigned long n = g_pt.show.asked;
      for (i = 0; i < 60; i++) city_flip();
      CHECK(g_pt.show.asked == n && s_wanted == 0.0, "a display that doesn't give its times: nothing asked for"); }
    s_display = 1; s_can_show = 0; s_wanted = 0.0;
    city_flip();
    { unsigned long n = g_pt.show.asked, c = g_pt.show.counted;
      for (i = 0; i < 60; i++) city_flip();
      CHECK(s_wanted == 0.0 && !pm_at(&g_pt.m, 0)->target && g_pt.show.asked == n && g_pt.show.counted == c,
            "a phone that can't be asked: as without, and no more counted"); }
    CHECK(!s_wrong, "the renderer's GL state is as it was after each");
}
/* Phones where a time asked for is not the refresh it is shown at, all along or
 * from some moment on: as on one at 120 Hz, where nearly every frame came a
 * refresh after the one meant, however much longer it was given. Now and then
 * they take a frame before it is finished, which makes them look quicker. */
static struct { const char *what; double ahead; int deep, every; double more; } s_phones[] = {
    { "as before",                                     0.00, 1, 1, 1.0 },
    { "it counts frames as shown 2 ms early",          0.25, 1, 1, 1.0 },
    { "5 ms early",                                    0.60, 1, 1, 1.0 },
    { "a whole refresh early",                         1.00, 1, 1, 1.0 },
    { "it takes two refreshes, and counts them",       0.00, 2, 1, 9.0 },
    { "it takes two and counts one",                   1.00, 2, 1, 9.0 },
    { "it only shows this game at every other one",    0.00, 1, 2, 9.0 },
    { "or at the ones between",                        0.00, 1, -2, 9.0 },
}, *s_phone;
static double s_phase;
static void shown_phone(void)
{
    const PmArm *w = &g_pt.m.arm[PM_NEW];
    PmArm was;
    char line[512];
    double on, odd, first;
    int i;
    setup("1"); setenv("RECOMP_PACE_SHOW", "1", 1);
    s_refresh = 1.0 / 120.0; s_vsync = 100.0 + s_phase * s_refresh; s_gpu_lo = 4.0; s_gpu_hi = 9.0; s_sneak = 0.2;
    for (i = 0; i < 3600; i++) city_flip();
    first = 1000.0 * w->screen_sum / (double)w->screen_n;
    s_ahead = s_phone->ahead; s_deep = s_phone->deep; s_every = s_phone->every;
    for (i = 0; i < 1800; i++) city_flip();
    was = *w;
    for (i = 0; i < 7200; i++) city_flip();
    on = 1000.0 * (w->screen_sum - was.screen_sum) / (double)(w->screen_n - was.screen_n);
    odd = 100.0 * (double)(w->longer + w->shorter + w->never - was.longer - was.shorter - was.never) / 7200.0;
    if (show_line(&g_pt.show, line, sizeof line)) printf("    %s\n", line);
    CHECK(odd < 0.35 && on < first + s_phone->more, "%s: %.2f%% uneven, on screen %.1f ms after due, %.1f before", s_phone->what, odd, on, first);
}
static void shown_old(void)
{
    int i;
    setup(NULL); setenv("RECOMP_PACE_SHOW", "1", 1);
    for (i = 0; i < 200; i++) city_flip();
    s_cpu_lo = s_cpu_hi = 0.004;
    CHECK(!strcmp(calls(), "IWBMS") && !s_asked && !g_pt.show.asked, "pace_show=1 without pace_tail changes nothing (%s)", s_log);
}

/* A game that can't keep up is not made slower, or faster. */
static void slow(void)
{
    double t[3];
    int k, i;
    s_cpu_lo = 0.018; s_cpu_hi = 0.022; s_gpu_lo = 12.0; s_gpu_hi = 15.0;
    for (k = 0; k < 3; k++) {
        int fd[2], st;
        if (pipe(fd)) { failures++; return; }
        if (!fork()) {
            double t0;
            setup(k ? "1" : "0");
            if (k == 2) setenv("RECOMP_PACE_SHOW", "1", 1);
            t0 = T;
            for (i = 0; i < 600; i++) flip();
            t0 = T - t0;
            if (write(fd[1], &t0, sizeof t0) != sizeof t0) _exit(1);
            _exit(0);
        }
        if (read(fd[0], &t[k], sizeof t[k]) != sizeof t[k]) failures++;
        wait(&st);
    }
    CHECK(fabs(t[1] / t[0] - 1.0) < 0.01 && fabs(t[2] / t[0] - 1.0) < 0.01,
          "a game too slow for 60 runs as fast in every way (%.1f, %.1f and %.1f fps)", 600 / t[0], 600 / t[1], 600 / t[2]);
}

static void alone(void (*f)(void))
{
    int st = 1;
    fflush(stdout);
    if (!fork()) { f(); fflush(stdout); _exit(failures != 0); }
    wait(&st);
    failures += st != 0;
}
int main(void)
{
    static const double hz[] = { 60.0, 59.94, 60.06, 90.0, 120.0, 119.88, 144.0, 240.0 };
    unsigned i;
    printf("pace_tail flips\n");
    if (!freopen("/dev/null", "w", stderr)) return 1;
    alone(old_order); alone(new_order); alone(slow); alone(shown_odd); alone(shown_old);
    for (i = 0; i < sizeof hz / sizeof *hz; i++) { s_hz = hz[i]; alone(compare); alone(shown); }
    for (i = 0; i < sizeof s_phones / sizeof *s_phones; i++) for (s_phase = 0.0; s_phase < 1.0; s_phase += 0.25) { s_phone = &s_phones[i]; alone(shown_phone); }
    s_hz = 120.0; s_late = 0.05; alone(shown); s_slip = 0.0005; alone(shown);
    s_hz = 120.3; s_says = 1.0 / 120.0; alone(shown);
    return failures != 0;
}
