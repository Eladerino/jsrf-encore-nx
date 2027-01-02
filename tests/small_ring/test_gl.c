/*
 * The ring small draws are written into (nv2a_gfx_gl.c, RECOMP_GL_SMALL_RING),
 * on a headless EGL context: the same frames drawn the old way, by the ring
 * and each in turn have to come out the same to the last pixel. Run by run.py
 * with the variable set each way; the picture's sum is what it compares.
 *
 * The frames mix what the game does: three vertex layouts of different sizes
 * one after another, kept buffers in between, attributes that are constants,
 * a draw issued twice from one send, and enough of it to fill the ring's
 * store several times over.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#if defined(NV2A_GLES)
#  include <GLES3/gl32.h>
#else
#  define GL_GLEXT_PROTOTYPES 1
#  include <GL/gl.h>
#  include <GL/glext.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "nv2a_backend.h"

#define W 256
#define H 192
#define FRAMES 260              /* more than two turns of 120 */
#define DRAWS 600

int  nv2a_gfx_gl_cost_on(void);
void nv2a_gfx_gl_cost_end(double drawing_ms);
void nv2a_gfx_gl_cost_begin(void);

#if defined(NV2A_GLES)
void *SDL_GL_GetProcAddress(const char *proc);
void *SDL_GL_GetProcAddress(const char *proc) { return (void *)eglGetProcAddress(proc); }
#endif

static int context(void)
{
    static const EGLint cfga[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
#if defined(NV2A_GLES)
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
#else
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
#endif
        EGL_NONE
    };
    static const EGLint pba[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
#if defined(NV2A_GLES)
    static const EGLint ctxa[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE };
#else
    static const EGLint ctxa[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE
    };
#endif
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLConfig cfg;
    EGLint n, maj, mnr;
    EGLSurface s;
    EGLContext c;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, &maj, &mnr)) return 0;
#if defined(NV2A_GLES)
    eglBindAPI(EGL_OPENGL_ES_API);
#else
    eglBindAPI(EGL_OPENGL_API);
#endif
    if (!eglChooseConfig(d, cfga, &cfg, 1, &n) || n < 1) return 0;
    s = eglCreatePbufferSurface(d, cfg, pba);
    c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ctxa);
    if (c == EGL_NO_CONTEXT) return 0;
    return eglMakeCurrent(d, s, s, c);
}

/* run.py has the linker send these of nv2a_gfx_gl.c's calls here, to be a
 * driver that the ring has to put up with (RING_TEST):
 *   slow   every vertex array bound costs a tenth of a millisecond
 *   nomap  a buffer can't be mapped
 *   busy   the graphics chip is never done with anything */
static int ring_test(const char *what)
{
    static const char *e;
    static int asked;
    if (!asked) { asked = 1; e = getenv("RING_TEST"); }
    return e && !strcmp(e, what);
}
static void wait_us(long us);
void __real_glBindVertexArray(GLuint a);
void __wrap_glBindVertexArray(GLuint a);
void __wrap_glBindVertexArray(GLuint a)
{
    if (ring_test("slow")) wait_us(100);
    __real_glBindVertexArray(a);
}
void *__real_glMapBufferRange(GLenum t, GLintptr at, GLsizeiptr n, GLbitfield f);
void *__wrap_glMapBufferRange(GLenum t, GLintptr at, GLsizeiptr n, GLbitfield f);
static unsigned g_maps;
void *__wrap_glMapBufferRange(GLenum t, GLintptr at, GLsizeiptr n, GLbitfield f)
{
    g_maps++;
    return ring_test("nomap") ? NULL : __real_glMapBufferRange(t, at, n, f);
}
GLenum __real_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 ns);
GLenum __wrap_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 ns);
static unsigned g_waits;
GLenum __wrap_glClientWaitSync(GLsync s, GLbitfield f, GLuint64 ns)
{
    if (ns) g_waits++;                  /* it may ask, and never wait */
    return ring_test("busy") ? GL_TIMEOUT_EXPIRED : __real_glClientWaitSync(s, f, ns);
}

static uint32_t g_rnd;
static float rnd(void)                  /* 0 to 1, the same in every run */
{
    g_rnd = g_rnd * 1664525u + 1013904223u;
    return (float)(g_rnd >> 8) / 16777216.0f;
}

static uint64_t sum(uint64_t h, const uint8_t *p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}

static void wait_us(long us)
{
    double until = ms() + (double)us / 1000.0;
    while (ms() < until) {}
}

int main(void)
{
    static const char *vs = NV2A_GLSL_VERSION
        "layout(location = 0) in vec4 pos;\nlayout(location = 3) in vec4 col;\n"
        "layout(location = 9) in vec4 tint;\nout vec4 v_c;\n"
        "void main() { gl_Position = pos; v_c = col * 0.75 + tint * 0.25; }\n";
    static const char *fs = NV2A_GLSL_VERSION
        "in vec4 v_c;\nout vec4 c;\nvoid main() { c = vec4(v_c.rgb, 1.0); }\n";
    static uint8_t px[W * H * 4];
    static const float black[4] = { 0, 0, 0, 1 };
    /* Which of the three attributes a layout has arrays for, and where. */
    static const struct { int stride, pos, col, tint; } lay[3] = {
        { 12, 0, 4, 8 }, { 8, 4, 0, -1 }, { 20, 0, 16, 8 }
    };
    const Nv2aGfx *G;
    uint64_t h = 0xCBF29CE484222325ull;
    uint32_t prog, rt, kept;
    double spent = 0.0;
    int frame, d, i, err, failures = 0;

    if (!context()) { printf("SKIP\n"); return 0; }
    G = nv2a_gfx_gl();
    if (!G->init()) { printf("FAIL: init\n"); return 1; }
    prog = G->prog_new(vs, fs, "small draws");
    rt = G->target_new(W, H);
    kept = G->vbuf_new(0);
    { float v[6 * 12];
      uint16_t ix[6] = { 0, 1, 2, 3, 4, 5 };
      for (i = 0; i < 6 * 12; i++) v[i] = (i % 12) < 2 ? ((i * 7) % 11) / 5.5f - 1.0f
                                        : (i % 12) == 2 ? 0.0f : (i % 12) == 3 ? 1.0f : (i % 5) / 5.0f;
      G->vbuf_fill(kept, v, sizeof v, ix, sizeof ix); }
    g_rnd = 7;
    if (nv2a_gfx_gl_cost_on()) { nv2a_gfx_gl_cost_end(0.0); nv2a_gfx_gl_cost_begin(); }
    for (frame = 0; frame < FRAMES; frame++) {
        Nv2aRenderState rs;
        double t0 = ms();
        memset(&rs, 0, sizeof rs);
        G->target_bind(rt);
        G->clear(7, black, 1.0f, 0, NULL);
        G->prog_use(prog);
        G->state(&rs);
        for (d = 0; d < DRAWS; d++) {
            float v[30 * 20], cattr[16][4];
            int at[16], l = (int)(rnd() * 3.0f), n = 3 * (1 + (int)(rnd() * 9.99f)), k;
            uint32_t mask = 0;
            float x = rnd() * 2.0f - 1.0f, y = rnd() * 2.0f - 1.0f;
            memset(cattr, 0, sizeof cattr);
            for (i = 0; i < 16; i++) at[i] = -1;
            at[0] = lay[l].pos; at[3] = lay[l].col; at[9] = lay[l].tint;
            if (at[9] < 0) { mask = 1u << 9; for (i = 0; i < 4; i++) cattr[9][i] = rnd(); }
            for (i = 0; i < n * lay[l].stride; i++) v[i] = rnd();
            for (k = 0; k < n; k++) {
                float *p = v + k * lay[l].stride + lay[l].pos;
                p[0] = x + rnd() * 0.3f; p[1] = y + rnd() * 0.3f; p[2] = 0.0f; p[3] = 1.0f;
            }
            G->vertices(v, (uint32_t)n, (uint32_t)lay[l].stride, at, mask, (const float (*)[4])cattr);
            G->draw(NV2A_PRIM_TRIANGLES, (uint32_t)n);
            if (d % 50 == 7) G->draw(NV2A_PRIM_TRIANGLES, 3);   /* again, from the same send */
            if (d % 37 == 5) {                                  /* a kept one, in order and by index */
                for (i = 0; i < 16; i++) at[i] = -1;
                at[0] = 0; at[3] = 4; at[9] = 8;
                G->vbuf_bind(kept, 12, at, 0, (const float (*)[4])cattr);
                if (d & 1) G->draw(NV2A_PRIM_TRIANGLES, 6);
                else       G->draw_indexed(NV2A_PRIM_TRIANGLES, 6, 0);
            }
        }
        spent += ms() - t0;
        if (frame % 2) glFinish();                  /* a chip that keeps up, mostly */
        if (nv2a_gfx_gl_cost_on()) { nv2a_gfx_gl_cost_end(ms() - t0); nv2a_gfx_gl_cost_begin(); }
        /* Most frames are not read back: reading one waits for its draws, and
         * a ring that wrote over vertices still to be drawn would get away
         * with it. */
        if (frame % 13 != 12) continue;
        if (!G->target_read(rt, 0, 0, W, H, 0, px)) { printf("FAIL: read back\n"); return 1; }
        h = sum(h, px, sizeof px);
    }
    { int lit = 0;
      for (i = 0; i < W * H; i++) lit += px[i * 4] || px[i * 4 + 1] || px[i * 4 + 2];
      if (lit < W * H / 4) { failures++; printf("FAIL: only %d pixels drawn\n", lit); } }
    while ((err = (int)glGetError()) != GL_NO_ERROR) { failures++; printf("FAIL: GL error 0x%x\n", err); }
    G->report();
    printf("MAPS %u WAITS %u\n", g_maps, g_waits);
    printf("SUM %016llx\n", (unsigned long long)h);
    printf("TIME %.2f ms a frame\n", spent / FRAMES);
    return failures ? 1 : 0;
}
