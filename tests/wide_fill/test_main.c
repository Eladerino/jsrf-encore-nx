/* See run.py. The device itself, on a context of its own. */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include "nv2a_gfx_gl.c"
#include "nv2a_wide.h"

static int s_failures;
#define CHECK(c) do { if (!(c)) { s_failures++; \
    fprintf(stderr, "wide_fill: line %d: %s\n", __LINE__, #c); } } while (0)

static int context(void)
{
    static const EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                 EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
    static const EGLint cx[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                                 EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                 EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    EGLConfig cf = 0;
    EGLContext c;
    EGLint n = 0, a, b;
    if (!eglInitialize(d, &a, &b) || !eglBindAPI(EGL_OPENGL_API)) return 0;
    eglChooseConfig(d, ca, &cf, 1, &n);
    c = eglCreateContext(d, n ? cf : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, cx);
    return c != EGL_NO_CONTEXT && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
}

static uint8_t *s_px;
static uint32_t s_w, s_h;
/* Columns x0..x1, rows y0..y1 from the top, all of one colour. */
static void paint(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, float r, float g, float b)
{
    glScissor((GLint)x0, (GLint)(s_h - y1), (GLsizei)(x1 - x0), (GLsizei)(y1 - y0));
    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}
static long wrong(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, int r, int g, int b)
{
    long n = 0;
    uint32_t x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            const uint8_t *p = s_px + 4u * ((size_t)(s_h - 1u - y) * s_w + x);
            n += p[0] != r || p[1] != g || p[2] != b;
        }
    return n;
}

static void one(uint32_t w, uint32_t h, float s)
{
    uint32_t rt = glx_target_new(w, h), l, r, sl, sr, x1, r0, r1;
    s_w = w; s_h = h;
    s_px = (uint8_t *)malloc((size_t)w * h * 4u);
    CHECK(nv2a_wide_fill_cols(w, s, &l, &r, &sl, &sr));
    CHECK(nv2a_wide_fill_strip(w, h, s, 8u, &x1, &r0, &r1));
    glx_target_bind(rt);
    glEnable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    paint(0, w, 0, h, 0, 0, 0);
    paint(l, l + 16, 0, h, 1, 0, 0);            /* the picture: red, green, blue */
    paint(l + 16, r - 16, 0, h, 0, 1, 0);
    paint(r - 16, r, 0, h, 0, 0, 1);
    paint(l, x1, 0, r1, 1, 1, 0);               /* the strip: yellow */
    glx_fill_sides(rt, sl, sr);
    glx_fill_strip(rt, x1, r1);
    CHECK(glGetError() == GL_NO_ERROR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rt[rt - 1].fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, s_px);
    CHECK(wrong(0, l + 16, 0, h, 255, 0, 0) == 0);          /* the left side, its strip gone */
    CHECK(wrong(l + 16, r - 16, 0, h, 0, 255, 0) == 0);     /* the picture, untouched */
    CHECK(wrong(r - 16, w, 0, h, 0, 0, 255) == 0);          /* the right side */
    free(s_px);
    glx_target_free(rt);
}

int main(void)
{
    if (!context()) { printf("wide_fill: skipped, no OpenGL context here\n"); return 77; }
    glx_init();
    one(1280, 960, 0.75f);              /* 2x, 16:9 */
    one(640, 480, 0.75f);
    one(1920, 1440, 4.0f / 7.0f);       /* 3x, the phone's 21:9 */
    if (s_failures) return 1;
    printf("wide_fill: all cases pass\n");
    return 0;
}
