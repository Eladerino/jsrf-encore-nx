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
static struct { double queued, ready, shown; } s_buf[KEEP];
static uint64_t s_ids = 1, s_latched;           /* the next number; the newest shown so far */
static double s_vsync = 100.0;
/* The compositor takes the newest frame that is finished, if it hasn't yet;
 * an older one is gone then. What it takes is on screen a refresh later. */
static void display_to(double t)
{
    for (; s_vsync <= t; s_vsync += s_refresh) {
        uint64_t i = s_ids - 1;
        while (i > s_latched && (s_buf[i % KEEP].queued > s_vsync || s_buf[i % KEEP].ready > s_vsync)) i--;
        if (i <= s_latched) continue;
        while (++s_latched < i) s_buf[s_latched % KEEP].shown = PM_NEVER;
        s_buf[i % KEEP].shown = s_vsync + s_refresh;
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
double pace_egl_refresh(void) { return s_refresh; }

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
    s_buf[s_ids % KEEP].queued = T; s_buf[s_ids % KEEP].ready = s_done; s_buf[s_ids % KEEP].shown = 1e9;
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
    unsetenv("RECOMP_FPS"); unsetenv("RECOMP_PACE_VBLANK"); unsetenv("RECOMP_PACE_METER");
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
/* A game that can't keep up is not made slower, or faster. */
static void slow(void)
{
    double t[2];
    int k, i;
    s_cpu_lo = 0.018; s_cpu_hi = 0.022; s_gpu_lo = 12.0; s_gpu_hi = 15.0;
    for (k = 0; k < 2; k++) {
        int fd[2], st;
        if (pipe(fd)) { failures++; return; }
        if (!fork()) {
            double t0;
            setup(k ? "1" : "0");
            t0 = T;
            for (i = 0; i < 600; i++) flip();
            t0 = T - t0;
            if (write(fd[1], &t0, sizeof t0) != sizeof t0) _exit(1);
            _exit(0);
        }
        if (read(fd[0], &t[k], sizeof t[k]) != sizeof t[k]) failures++;
        wait(&st);
    }
    CHECK(fabs(t[1] / t[0] - 1.0) < 0.01, "a game too slow for 60 runs as fast either way (%.1f and %.1f fps)",
          600 / t[0], 600 / t[1]);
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
    alone(old_order); alone(new_order); alone(slow);
    for (i = 0; i < sizeof hz / sizeof *hz; i++) { s_hz = hz[i]; alone(compare); }
    return failures != 0;
}
