/*
 * The NV2A's back half, in OpenGL 3.3 core.
 *
 * Everything in here was in nv2a_gl.c until the Metal backend arrived, and
 * moved rather than changed: the same calls, the same state caching, the same
 * reasons, now behind the device interface in nv2a_backend.h so that the other
 * API can stand beside it. The front half (nv2a_gl.c) still owns every cache
 * and every decision; this file owns the GL objects.
 *
 * The context is not made here. nv2a_gl.c brings one up (EGL headless, SDL on
 * Linux, CGL on a Mac), makes it current on the pushbuffer thread, and only
 * then calls init(). Presenting to a window stays there too, because it is a
 * property of how the context was made.
 */

#include "nv2a_backend.h"
#include "nv2a_shader_cache.h"
#include "nv2a_smaa.h"
#include "draw_cost.h"

#define GL_GLEXT_PROTOTYPES 1
#if defined(NV2A_GLES)
   /* OpenGL ES 3.2 (Android; Linux/Mesa for testing): see nv2a_gl.c. */
#  undef GL_GLEXT_PROTOTYPES
#  include <GLES3/gl32.h>
#  include <GLES2/gl2ext.h>
#  include <SDL2/SDL.h>     /* SDL_GL_GetProcAddress, for EXT_clip_control: ES is always SDL's */
#  ifndef GL_LOWER_LEFT_EXT
#    define GL_LOWER_LEFT_EXT  0x8CA1
#  endif
#  ifndef GL_ZERO_TO_ONE_EXT
#    define GL_ZERO_TO_ONE_EXT 0x935F
#  endif
   /* The NDK's gl2ext.h predates EXT_depth_clamp (Mesa's has it). */
#  ifndef GL_DEPTH_CLAMP_EXT
#    define GL_DEPTH_CLAMP_EXT 0x864F
#  endif
#elif defined(NV2A_GL_USE_CGL) || (defined(NV2A_GL_USE_SDL) && defined(__APPLE__))
#  include <OpenGL/gl3.h>
#  include <OpenGL/gl3ext.h>
#elif defined(_WIN32)
#  include <epoxy/gl.h>     /* opengl32.dll stops at 1.1: see nv2a_gl.c */
#else
#  include <GL/gl.h>
#  include <GL/glext.h>
#endif

/* EXT_texture_compression_s3tc's formats (tex_new_dxt), for headers that
 * lack them. */
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#  define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#  define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#  define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>      /* QueryPerformanceCounter, for the shader cache's budget */
#else
#  include <time.h>
#endif

#if defined(NV2A_GLES)
/* Whether the context has an extension (asked once per name by the caller). */
static int gles_has_ext(const char *name)
{
    GLint n = 0, i;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (i = 0; i < n; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (e && !strcmp(e, name)) return 1;
    }
    return 0;
}
static int gles_has_depth_clamp(void)
{
    static int has = -1;
    if (has < 0) {
        has = gles_has_ext("GL_EXT_depth_clamp");
        fprintf(stderr, "  [GL] GL_EXT_depth_clamp: %s\n", has ? "yes" : "no (draws are clipped)");
    }
    return has;
}
#endif
#include <string.h>

/* Texture units 0..3 are the combiner stages. Creating or reading a texture
 * binds it somewhere, and it used to be wherever the active unit happened to
 * be -- which is how an upload on stage 1 once rebound stage 0 for that draw.
 * A unit no shader samples keeps that out of the way. */
#define SCRATCH_UNIT 7

/* ---- render targets ------------------------------------------------------ */

#define MAX_TARGETS 64
static struct {
    GLuint   fbo, tex, rb;
    /* Multisampled (samples()): the framebuffer drawn into, with its colour
     * and depth/stencil. fbo, tex and rb then hold the picture resolved from
     * it, which is behind it while `drawn` is set. 0 when not multisampled. */
    GLuint   msfbo, mscol, msds;
    int      drawn;
    int      flat;                  /* never multisampled: SMAA's own target */
    uint32_t pw, ph;
    int      used;
} g_rt[MAX_TARGETS];
static uint32_t g_cur_rt;           /* handle bound for drawing, 0 none */
static GLuint   g_vao, g_vbo;
static GLuint   g_copy_tex;         /* target_snapshot()'s copy */
static uint32_t g_copy_w, g_copy_h;
static int      g_copies;
static int      g_samples = 1;      /* every target's, samples() */
static int      g_resolves;

static int rt_ok(uint32_t h) { return h && h <= MAX_TARGETS && g_rt[h - 1].used; }

/* The framebuffer target h is drawn into. */
static GLuint draw_fbo(uint32_t h)
{
    return g_rt[h - 1].msfbo ? g_rt[h - 1].msfbo : g_rt[h - 1].fbo;
}

static void scratch_bind(GLuint tex)
{
    glActiveTexture(GL_TEXTURE0 + SCRATCH_UNIT);
    glBindTexture(GL_TEXTURE_2D, tex);
}

/*
 * Multisampling, as spriteice wrote it for the OpenGL backend (e406839 in
 * the fork): each target is drawn into a multisampled framebuffer of its own,
 * and its texture holds the picture resolved from it -- by a blit, made only
 * when something reads the picture and only if it was drawn into since.
 */

/* Copy target slot i's buffers in `mask`, whole, from one of its
 * framebuffers to the other. The scissor is the one fragment operation that
 * applies to a blit, and a draw may have set it and be about to use it. */
static void blit(int i, GLuint from, GLuint to, GLbitfield mask)
{
    GLboolean sc = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    glBlitFramebuffer(0, 0, (GLint)g_rt[i].pw, (GLint)g_rt[i].ph,
                      0, 0, (GLint)g_rt[i].pw, (GLint)g_rt[i].ph, mask, GL_NEAREST);
    if (sc) glEnable(GL_SCISSOR_TEST);
}

/* Bring target h's texture up to what has been drawn into it. GL samples,
 * copies, reads and scales only a single-sampled picture, so every path that
 * does one of those resolves first; nothing drawn since costs nothing. */
static void resolve(uint32_t h)
{
    if (!g_rt[h - 1].msfbo || !g_rt[h - 1].drawn) return;
    blit((int)h - 1, g_rt[h - 1].msfbo, g_rt[h - 1].fbo, GL_COLOR_BUFFER_BIT);
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    g_rt[h - 1].drawn = 0;
    g_resolves++;
}

/*
 * Reversed depth (nv2a_vsh.c, depth_defines; the comparisons and clears are
 * the front half's). Two things of the device's: a clip volume with z from 0
 * to w, as the console's -- through OpenGL's own -1..1 the far end's
 * precision would be lost again on the way to the buffer -- which takes
 * glClipControl (OpenGL 4.5 or ARB_clip_control; OpenGL ES with
 * EXT_clip_control); and a 32-bit floating-point depth buffer. A Mac's OpenGL
 * (4.1) has no glClipControl and stays as it was.
 */
static GLenum g_depth_fmt = GL_DEPTH24_STENCIL8;

#if !defined(NV2A_GLES) && !defined(NV2A_GL_USE_CGL) && !defined(__APPLE__) && !defined(_WIN32)
/* The context's version and extensions, without a loader. */
static int glx_version_at_least(int maj, int mnr)
{
    const char *v = (const char *)glGetString(GL_VERSION);
    int a = 0, b = 0;
    if (!v || sscanf(v, "%d.%d", &a, &b) != 2) return 0;
    return a > maj || (a == maj && b >= mnr);
}
static int glx_has_ext(const char *name)
{
    GLint n = 0, i;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (i = 0; i < n; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (e && !strcmp(e, name)) return 1;
    }
    return 0;
}
#endif

static int glx_zrev(int want)
{
    int ok = 0;
    if (!want) return 0;
    while (glGetError() != GL_NO_ERROR) ;
#if defined(NV2A_GLES)
    if (gles_has_ext("GL_EXT_clip_control")) {
        typedef void (*ClipControlFn)(GLenum, GLenum);
        ClipControlFn cc = (ClipControlFn)SDL_GL_GetProcAddress("glClipControlEXT");
        if (cc) { cc(GL_LOWER_LEFT_EXT, GL_ZERO_TO_ONE_EXT); ok = 1; }
    }
#elif defined(NV2A_GL_USE_CGL) || defined(__APPLE__)
    ok = 0;
#elif defined(_WIN32)
    if (epoxy_gl_version() >= 45 || epoxy_has_gl_extension("GL_ARB_clip_control")) {
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
        ok = 1;
    }
#else
    if (glx_version_at_least(4, 5) || glx_has_ext("GL_ARB_clip_control")) {
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
        ok = 1;
    }
#endif
    if (ok && glGetError() != GL_NO_ERROR) ok = 0;
    if (ok) g_depth_fmt = GL_DEPTH32F_STENCIL8;
    fprintf(stderr, "  [GL] glClipControl: %s\n", ok ? "yes -- depth reversed, 32-bit float"
                                                     : "no -- depth kept as the console keeps it");
    return ok;
}

static void ms_free(int i)
{
    if (g_rt[i].msfbo) glDeleteFramebuffers(1, &g_rt[i].msfbo);
    if (g_rt[i].mscol) glDeleteRenderbuffers(1, &g_rt[i].mscol);
    if (g_rt[i].msds)  glDeleteRenderbuffers(1, &g_rt[i].msds);
    g_rt[i].msfbo = g_rt[i].mscol = g_rt[i].msds = 0;
}

/* Target slot i's multisampled buffers, n samples a pixel, bound; 0 and
 * none made if the device will not have that many at its size. */
static int ms_new(int i, int n)
{
    GLsizei pw = (GLsizei)g_rt[i].pw, ph = (GLsizei)g_rt[i].ph;
    glGenFramebuffers(1, &g_rt[i].msfbo);
    glGenRenderbuffers(1, &g_rt[i].mscol);
    glGenRenderbuffers(1, &g_rt[i].msds);
    glBindRenderbuffer(GL_RENDERBUFFER, g_rt[i].mscol);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, GL_RGBA8, pw, ph);
    glBindRenderbuffer(GL_RENDERBUFFER, g_rt[i].msds);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, n, g_depth_fmt, pw, ph);
    glBindFramebuffer(GL_FRAMEBUFFER, g_rt[i].msfbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, g_rt[i].mscol);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, g_rt[i].msds);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        return 1;
    ms_free(i);
    /* The refusal is said by the caller; the error it left would be pinned
     * on the frame by the front half's error check. */
    while (glGetError() != GL_NO_ERROR) ;
    return 0;
}

static uint32_t target_new(uint32_t pw, uint32_t ph, int flat)
{
    int i;
    for (i = 0; i < MAX_TARGETS; i++) if (!g_rt[i].used) break;
    if (i == MAX_TARGETS) {
        fprintf(stderr, "  [GL] out of render targets\n");
        return 0;
    }
    glGenFramebuffers(1, &g_rt[i].fbo);
    glGenTextures(1, &g_rt[i].tex);
    glGenRenderbuffers(1, &g_rt[i].rb);
    scratch_bind(g_rt[i].tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)pw, (GLsizei)ph, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindRenderbuffer(GL_RENDERBUFFER, g_rt[i].rb);
    /* With a stencil: the title keeps its shadow counts there. */
    glRenderbufferStorage(GL_RENDERBUFFER, g_depth_fmt,
                          (GLsizei)pw, (GLsizei)ph);
    glBindFramebuffer(GL_FRAMEBUFFER, g_rt[i].fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, g_rt[i].tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, g_rt[i].rb);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "  [GL] framebuffer incomplete at %ux%u\n", pw, ph);
        glDeleteFramebuffers(1, &g_rt[i].fbo);
        glDeleteTextures(1, &g_rt[i].tex);
        glDeleteRenderbuffers(1, &g_rt[i].rb);
        if (rt_ok(g_cur_rt))
            glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
        return 0;
    }
    g_rt[i].pw = pw; g_rt[i].ph = ph; g_rt[i].used = 1; g_rt[i].flat = flat;
    /* Multisampled like the rest, or -- the device refusing that many at
     * this size -- drawn single-sampled, which is still the right picture. */
    if (g_samples > 1 && !flat && !ms_new(i, g_samples))
        fprintf(stderr, "  [GL] %d samples refused at %ux%u: that target is not multisampled\n",
                g_samples, pw, ph);
    /* Creating it bound it; the target being drawn into stays the target. */
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    return (uint32_t)i + 1;
}

static uint32_t glx_target_new(uint32_t pw, uint32_t ph)
{
    return target_new(pw, ph, 0);
}

static void glx_target_free(uint32_t h)
{
    if (!rt_ok(h)) return;
    glDeleteFramebuffers(1, &g_rt[h - 1].fbo);
    glDeleteTextures(1, &g_rt[h - 1].tex);
    glDeleteRenderbuffers(1, &g_rt[h - 1].rb);
    ms_free((int)h - 1);
    memset(&g_rt[h - 1], 0, sizeof g_rt[0]);
    if (g_cur_rt == h) g_cur_rt = 0;
}

static void glx_target_bind(uint32_t h)
{
    if (!rt_ok(h)) return;
    glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(h));
    glViewport(0, 0, (GLsizei)g_rt[h - 1].pw, (GLsizei)g_rt[h - 1].ph);
    g_cur_rt = h;
}

static uint32_t glx_target_texture(uint32_t h)
{
    if (!rt_ok(h)) return 0;
    resolve(h);
    return g_rt[h - 1].tex;
}

/* Sampling the surface being drawn into: GL forbids reading a texture that is
 * attached to the framebuffer being written (a feedback loop, undefined), so
 * the picture as it stands is copied out first and the copy is sampled. */
static uint32_t glx_target_snapshot(uint32_t h)
{
    uint32_t pw, ph;
    if (!rt_ok(h)) return 0;
    /* Multisampled, it is drawn into buffers of its own that the texture is
     * not attached to: resolved, the texture is the copy. */
    if (g_rt[h - 1].msfbo) {
        resolve(h);
        return g_rt[h - 1].tex;
    }
    pw = g_rt[h - 1].pw; ph = g_rt[h - 1].ph;
    if (!g_copy_tex) glGenTextures(1, &g_copy_tex);
    scratch_bind(g_copy_tex);
    if (g_copy_w != pw || g_copy_h != ph) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)pw, (GLsizei)ph, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        g_copy_w = pw; g_copy_h = ph;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rt[h - 1].fbo);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, (GLsizei)pw, (GLsizei)ph);
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    g_copies++;
    return g_copy_tex;
}

#if defined(NV2A_GLES)
/* OpenGL ES reads back RGBA bytes and nothing else for certain: BGRA is
 * made here, in place. */
static void rgba_to_bgra(uint8_t *p, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++, p += 4) { uint8_t t = p[0]; p[0] = p[2]; p[2] = t; }
}
#endif

static int glx_target_read(uint32_t h, uint32_t x, uint32_t y, uint32_t w,
                           uint32_t ht, int bgra, void *out)
{
    if (!rt_ok(h) || !out) return 0;
    resolve(h);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rt[h - 1].fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
#if defined(NV2A_GLES)
    glReadPixels((GLint)x, (GLint)y, (GLsizei)w, (GLsizei)ht, GL_RGBA, GL_UNSIGNED_BYTE, out);
    if (bgra) rgba_to_bgra((uint8_t *)out, (size_t)w * ht);
#else
    glReadPixels((GLint)x, (GLint)y, (GLsizei)w, (GLsizei)ht,
                 bgra ? GL_BGRA : GL_RGBA,
                 bgra ? GL_UNSIGNED_INT_8_8_8_8_REV : GL_UNSIGNED_BYTE, out);
#endif
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_READ_FRAMEBUFFER, draw_fbo(g_cur_rt));
    return 1;
}

static int glx_target_read_depth(uint32_t h, uint32_t pw, uint32_t ph, float *out)
{
#if defined(NV2A_GLES)
    /* OpenGL ES cannot read a depth buffer back (a debugging dump only). */
    (void)h; (void)pw; (void)ph; (void)out;
    return 0;
#endif
    if (!rt_ok(h) || !out) return 0;
    if (g_rt[h - 1].msfbo)
        blit((int)h - 1, g_rt[h - 1].msfbo, g_rt[h - 1].fbo, GL_DEPTH_BUFFER_BIT);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rt[h - 1].fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, (GLsizei)pw, (GLsizei)ph, GL_DEPTH_COMPONENT, GL_FLOAT, out);
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    return 1;
}

/* ---- textures ------------------------------------------------------------ */

/* A renderer that draws on the processor: Mesa's llvmpipe and softpipe,
 * SwiftShader, Apple's and Microsoft's software renderers. */
static int glx_soft_renderer(const char *r)
{
    static const char *const soft[] = { "llvmpipe", "softpipe", "swiftshader", "software",
                                        "basic render", NULL };
    char lc[256];
    size_t i;
    int k;
    if (!r) return 0;
    for (i = 0; r[i] && i < sizeof lc - 1; i++)
        lc[i] = (char)(r[i] >= 'A' && r[i] <= 'Z' ? r[i] - 'A' + 'a' : r[i]);
    lc[i] = 0;
    for (k = 0; soft[k]; k++)
        if (strstr(lc, soft[k])) return 1;
    return 0;
}

/* Whether the driver takes DXT1, 3 and 5 as they are: S3TC, an extension
 * every desktop driver has and few phones do. Asked once.
 *
 * Not on a software renderer, which takes them but decompresses a block at
 * every sample it reads: there a texture the front half decoded once draws
 * faster. On llvmpipe the attract demo ran at 7.5 frames a second with them as
 * they are and 10.5 with them decoded, as before.
 *
 * Nor, for now, on Apple's OpenGL (the Mac's second backend, after Metal): in
 * the Fortified Residential Zone two frames where the level changes took 157
 * and 130 ms with them as they are, against 38 and 27 decoded, the time going
 * neither to textures nor to shaders. Until that is understood they are
 * decoded there as before. RECOMP_GL_DXT=1 hands them over in both cases. */
static int glx_s3tc(void)
{
    static int has = -1;
    if (has < 0) {
        const char *r = (const char *)glGetString(GL_RENDERER), *v = getenv("RECOMP_GL_DXT");
#if defined(NV2A_GLES)
        has = gles_has_ext("GL_EXT_texture_compression_s3tc");
#else
        GLint k, n = 0;
        has = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (k = 0; k < n && !has; k++) {
            const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)k);
            if (e && !strcmp(e, "GL_EXT_texture_compression_s3tc")) has = 1;
        }
#endif
        if (has && glx_soft_renderer(r) && !(v && atoi(v) == 1)) {
            has = 0;
            fprintf(stderr, "  [GL] %s takes DXT textures but draws them faster decoded "
                            "(RECOMP_GL_DXT=1: as they are)\n", r);
        }
#if defined(__APPLE__)
        if (has && !(v && atoi(v) == 1)) {
            has = 0;
            fprintf(stderr, "  [GL] Apple's OpenGL: DXT textures decoded, as before "
                            "(RECOMP_GL_DXT=1: as they are)\n");
        }
#endif
    }
    return has;
}

/* Level `l` of the bound texture, w x h: RGBA8 texels (`dxt` 0), or DXT1, 3
 * or 5's blocks. The bytes it took. */
static size_t glx_tex_level(GLint l, uint32_t w, uint32_t h, int dxt, const void *p)
{
    static const GLenum s3tc_of[6] = { 0, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0,
                                       GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0,
                                       GL_COMPRESSED_RGBA_S3TC_DXT5_EXT };
    size_t n;
    if (!dxt) {
        glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, p);
        return (size_t)w * h * 4;
    }
    n = (size_t)((w + 3) / 4) * ((h + 3) / 4) * (dxt == 1 ? 8 : 16);
    glCompressedTexImage2D(GL_TEXTURE_2D, l, s3tc_of[dxt], (GLsizei)w, (GLsizei)h, 0,
                           (GLsizei)n, p);
    return n;
}

/* tex_new's and tex_new_dxt's texture: RGBA8 texels, or DXT blocks. */
static uint32_t glx_tex_make(uint32_t w, uint32_t h, int dxt, const void *rgba,
                             const Nv2aSampler *s)
{
    static const GLint wrap_of[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
    GLuint t = 0;
    GLenum mn, mg;
    size_t n;

    glGenTextures(1, &t);
    if (!t) return 0;
    scratch_bind(t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    n = glx_tex_level(0, w, h, dxt, rgba);
    mg = s->mag_linear ? GL_LINEAR : GL_NEAREST;
    if (s->mip && s->levels > 1 && rgba) {
        /* The title's own chain, level after level as rgba holds it. */
        const uint8_t *p = (const uint8_t *)rgba + n;
        uint32_t l, wl = w, hl = h;
        for (l = 1; l < s->levels; l++) {
            wl = wl > 1 ? wl / 2 : 1;
            hl = hl > 1 ? hl / 2 : 1;
            p += glx_tex_level((GLint)l, wl, hl, dxt, p);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)s->levels - 1);
    } else if (s->mip) {
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    if (s->mip) {
        mn = s->mip == 1 ? (s->min_linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
                         : (s->min_linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
        if (s->aniso > 1) {
            /* Asked once: a driver without the extension flags the query as
             * an error, and every upload repeating it would pin errors on
             * the draws the GL error check looks at. */
            static GLfloat cap = -1.0f;
            GLfloat a = (GLfloat)s->aniso;
            if (cap < 0.0f) { cap = 1.0f; glGetFloatv(0x84FF, &cap); }   /* MAX_TEXTURE_MAX_ANISOTROPY */
            if (a > cap) a = cap;
            if (a > 1.0f) glTexParameterf(GL_TEXTURE_2D, 0x84FE, a);
        }
    } else {
        mn = s->min_linear ? GL_LINEAR : GL_NEAREST;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)mn);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)mg);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_of[s->wrap_s < 3 ? s->wrap_s : 0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_of[s->wrap_t < 3 ? s->wrap_t : 0]);
    return t;
}

static uint32_t glx_tex_new(uint32_t w, uint32_t h, const void *rgba,
                            const Nv2aSampler *s)
{
    return glx_tex_make(w, h, 0, rgba, s);
}

/* DXT as the title stored it, where the driver takes S3TC (spriteice's).
 * Not for a chain the driver would make itself from level 0: OpenGL ES makes
 * none from a compressed one. */
static uint32_t glx_tex_new_dxt(uint32_t w, uint32_t h, int dxt, const void *blocks,
                                const Nv2aSampler *s)
{
    if (!glx_s3tc() || !blocks || (dxt != 1 && dxt != 3 && dxt != 5)
     || (s->mip && s->levels < 2))
        return 0;
    return glx_tex_make(w, h, dxt, blocks, s);
}

/* Whether tex_new_dxt would take these, without making anything: for the
 * threaded device, which answers on the caller's thread. The S3TC check
 * reads the context's extensions once, so the first call is made where the
 * context is current. */
int nv2a_gfx_gl_dxt_ok(int dxt, const void *blocks, const Nv2aSampler *s);
int nv2a_gfx_gl_dxt_ok(int dxt, const void *blocks, const Nv2aSampler *s)
{
    return !(!glx_s3tc() || !blocks || (dxt != 1 && dxt != 3 && dxt != 5)
             || (s->mip && s->levels < 2));
}

/* How many kept vertex buffers vbuf_new hands out before it says no
 * (MAX_VBUFS, below), for the threaded device, which counts them itself. */
int nv2a_gfx_gl_vbufs_max(void);

static void glx_tex_free(uint32_t t)
{
    GLuint n = t;
    if (n) glDeleteTextures(1, &n);
}

static int glx_tex_read(uint32_t t, uint32_t w, uint32_t h, void *bgra)
{
    (void)w; (void)h;
    if (!t || !bgra) return 0;
#if defined(NV2A_GLES)
    /* No glGetTexImage in OpenGL ES: read it through a framebuffer of its
     * own, then put the read framebuffer back. */
    {
        static GLuint fb;
        GLint prev = 0;
        if (!fb) glGenFramebuffers(1, &fb);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prev);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, bgra);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)prev);
        rgba_to_bgra((uint8_t *)bgra, (size_t)w * h);
    }
#else
    scratch_bind(t);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, bgra);
#endif
    return 1;
}

/* ---- programs and uniforms ----------------------------------------------- */

#define MAX_PROGS 4096
struct prog_ushadow { uint64_t have; uint32_t v[NV2A_U_COUNT][4]; };  /* see glx_uniform_f */
static int g_bin_ok;             /* program binaries are saved and loaded */
static struct {
    GLuint prog;
    GLint  loc[NV2A_U_COUNT];
    /* How many elements of c[] the program kept (a compiler trims an array
     * read only at fixed indices to the highest one read), if element k sits
     * at location loc + k; 0 if not known to, and then it is only ever
     * uploaded whole. */
    GLint  csize;
    int    used;
    struct prog_ushadow *ush;   /* its small uniforms as last sent: glx_uniform_f */
} *g_prog;
static uint32_t g_cur_prog;      /* handle in use, 0 none */

#if defined(NV2A_GLES)
/* The shading language the context takes: 300, 310 or 320 (ES 3.0 to 3.2).
 * The emitters write "#version 320 es" (NV2A_GLSL_VERSION) and use nothing
 * newer than ES 3.0 does, so an older context -- the Android emulator on a
 * Mac offers 3.0 -- gets the same source under its own version line.
 * RECOMP_GLSL_ES=300|310|320 overrides it, to test that on a newer one. */
static int gles_glsl(void)
{
    static int v;
    if (!v) {
        const char *e = getenv("RECOMP_GLSL_ES");
        GLint maj = 3, mnr = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &maj);
        glGetIntegerv(GL_MINOR_VERSION, &mnr);
        v = (maj > 3 || (maj == 3 && mnr >= 2)) ? 320 : (maj == 3 && mnr == 1) ? 310 : 300;
        if (e && (atoi(e) == 300 || atoi(e) == 310 || atoi(e) == 320)) v = atoi(e);
        fprintf(stderr, "  [GL] OpenGL ES %d.%d: shaders as GLSL ES %d\n", (int)maj, (int)mnr, v);
    }
    return v;
}
#endif

static GLuint compile(GLenum stage, const char *src, const char *what)
{
    GLuint s = glCreateShader(stage);
    GLint ok = 0;
#if defined(NV2A_GLES)
    char *own = NULL;
    if (gles_glsl() != 320 && !strncmp(src, "#version 320 es", 15)) {
        size_t n = strlen(src);
        if ((own = (char *)malloc(n + 1)) != NULL) {
            memcpy(own, src, n + 1);
            own[10] = gles_glsl() == 310 ? '1' : '0';     /* "#version 3?0 es" */
            src = own;
        }
    }
#endif
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        GLsizei n = 0;
        glGetShaderInfoLog(s, sizeof log, &n, log);
        fprintf(stderr, "  [GL] %s failed to compile:\n%.*s\n", what, (int)n, log);
        if (getenv("RECOMP_GL_DUMP_SHADER"))
            fprintf(stderr, "----- source -----\n%s\n------------------\n", src);
        glDeleteShader(s);
#if defined(NV2A_GLES)
        free(own);
#endif
        return 0;
    }
#if defined(NV2A_GLES)
    free(own);
#endif
    return s;
}

/* Compile and link: a GL program object, or 0 having said why. */
static GLuint glx_build_once(const char *vsrc, const char *fsrc, const char *what)
{
    GLuint vs, fs, prog;
    GLint ok = 0;

    vs = compile(GL_VERTEX_SHADER, vsrc, what);
    if (!vs) return 0;
    fs = compile(GL_FRAGMENT_SHADER, fsrc, what);
    if (!fs) { glDeleteShader(vs); return 0; }
    prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    if (g_bin_ok) glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok) {
        char log[4096]; GLsizei n = 0;
        glGetProgramInfoLog(prog, sizeof log, &n, log);
        fprintf(stderr, "  [GL] %s: link failed:\n%.*s\n", what, (int)n, log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

/* ...and, should a driver refuse the invariant position the vertex programs
 * declare (nv2a_vsh.c, vsh_invariant -- standard since GLSL 1.30 and GLSL ES
 * 3.00, but a driver may still balk), the same program without it: a picture
 * with a little z-fighting rather than none at all. */
static GLuint glx_build(const char *vsrc, const char *fsrc, const char *what)
{
    static const char inv[] = "invariant gl_Position;\n";
    const char *at;
    GLuint prog = glx_build_once(vsrc, fsrc, what);
    if (!prog && (at = strstr(vsrc, inv)) != NULL) {
        size_t n = strlen(vsrc), k = (size_t)(at - vsrc);
        char *alt = (char *)malloc(n + 1);
        if (alt) {
            memcpy(alt, vsrc, k);
            memcpy(alt + k, at + sizeof inv - 1, n - k - (sizeof inv - 1) + 1);
            fprintf(stderr, "  [GL] %s: building it again without the invariant position\n", what);
            prog = glx_build_once(alt, fsrc, what);
            free(alt);
        }
    }
    return prog;
}

/* A linked program into the table, with its uniforms looked up. */
static uint32_t glx_adopt(GLuint prog)
{
    int i, id;
    if (!g_prog) {
        g_prog = calloc(MAX_PROGS, sizeof *g_prog);
        if (!g_prog) { glDeleteProgram(prog); return 0; }
    }
    for (i = 0; i < MAX_PROGS; i++) if (!g_prog[i].used) break;
    if (i == MAX_PROGS) { fprintf(stderr, "  [GL] out of program slots\n"); glDeleteProgram(prog); return 0; }
    g_prog[i].prog = prog;
    g_prog[i].used = 1;
    /* A freshly linked program holds zeros, not what an earlier program in
     * this slot was sent. */
    free(g_prog[i].ush);
    g_prog[i].ush = calloc(1, sizeof *g_prog[i].ush);
    /* Where this program keeps each uniform, looked up once. A name looked
     * up in one place and not another is a uniform that silently stays at
     * zero, so there is exactly one list: nv2a_uniform_desc. */
    for (id = 0; id < NV2A_U_COUNT; id++)
        g_prog[i].loc[id] = glGetUniformLocation(prog, nv2a_uniform_desc[id].name);
    /* Part of c[] at a time (uniform_f_part) only where the locations are
     * known to run on from c[0]: every driver lays an array out that way,
     * but the specification promises it only for explicit locations, so it
     * is checked at both ends rather than assumed. */
    g_prog[i].csize = 0;
    if (g_prog[i].loc[NV2A_U_C] >= 0) {
        char nm[48];
        const GLchar *names[1];
        GLuint ui = GL_INVALID_INDEX;
        GLint sz = 0, l0 = g_prog[i].loc[NV2A_U_C];
        snprintf(nm, sizeof nm, "%s[0]", nv2a_uniform_desc[NV2A_U_C].name);
        names[0] = nm;
        glGetUniformIndices(prog, 1, names, &ui);
        if (ui != GL_INVALID_INDEX)
            glGetActiveUniformsiv(prog, 1, &ui, GL_UNIFORM_SIZE, &sz);
        if (sz > 0) {
            int ok = 1;
            if (sz > 1) {
                snprintf(nm, sizeof nm, "%s[1]", nv2a_uniform_desc[NV2A_U_C].name);
                ok = glGetUniformLocation(prog, nm) == l0 + 1;
                snprintf(nm, sizeof nm, "%s[%d]", nv2a_uniform_desc[NV2A_U_C].name, (int)sz - 1);
                ok = ok && glGetUniformLocation(prog, nm) == l0 + sz - 1;
            }
            if (ok) g_prog[i].csize = sz;
        }
    }
    return (uint32_t)i + 1;
}

/* ---- the shader cache (nv2a_shader_cache.h) ----------------------------------
 *
 * A program the game asks for is, in order: one already built ahead of it
 * (g_warm: from the cache, on a frame with little to draw), one this driver
 * compiled in an earlier run and saved (a program binary: loading one takes a
 * fraction of a millisecond where compiling takes several, and on some
 * drivers tens), or compiled now -- and then saved both ways for next time.
 * Programs the cache has without a binary (another driver, or one that keeps
 * none) are queued and built by cache_idle, a few per loading-screen frame. */
#define MAX_WARM 4096
static struct { uint64_t key; GLuint prog; } g_warm[MAX_WARM];
static int g_nwarm;
/* Keys the game has asked for this run: cache_idle has no need to build them. */
static uint64_t g_asked[MAX_WARM];
static int g_nasked;
static int *g_todo, g_ntodo, g_itodo;
static struct { unsigned warm, bin, bin_bad, compiled, saved, idle_built; double idle_ms; } g_cst;

static double glx_now_ms(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec * 1e-6;
#endif
}

static GLuint warm_take(uint64_t key)
{
    int i;
    for (i = 0; i < g_nwarm; i++)
        if (g_warm[i].key == key) {
            GLuint p = g_warm[i].prog;
            g_warm[i] = g_warm[--g_nwarm];
            return p;
        }
    return 0;
}

static void save_binary(uint64_t key, GLuint prog)
{
    GLint len = 0;
    GLenum format = 0;
    GLsizei got = 0;
    void *buf;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &len);
    if (len <= 0 || len > (8 << 20) || !(buf = malloc((size_t)len))) return;
    glGetProgramBinary(prog, len, &got, &format, buf);
    if (got > 0) { nv2a_sc_bin_put(key, buf, (uint32_t)got, (uint32_t)format); g_cst.saved++; }
    free(buf);
}

/* A saved binary for key, linked: the program, or 0 (none, or refused -- a
 * driver update -- and then forgotten). */
static GLuint load_binary(uint64_t key)
{
    uint32_t len = 0, format = 0;
    void *data = nv2a_sc_bin_get(key, &len, &format);
    GLuint prog;
    GLint ok = 0;
    if (!data) return 0;
    prog = glCreateProgram();
    glProgramBinary(prog, (GLenum)format, data, (GLsizei)len);
    free(data);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(prog);
        nv2a_sc_bin_drop(key);
        g_cst.bin_bad++;
        return 0;
    }
    return prog;
}

static int asked(uint64_t key)
{
    int i;
    for (i = 0; i < g_nasked; i++) if (g_asked[i] == key) return 1;
    return 0;
}

static uint32_t glx_prog_new(const char *vsrc, const char *fsrc, const char *what)
{
    uint64_t key = nv2a_sc_is_open() ? nv2a_sc_key(vsrc, fsrc) : 0;
    GLuint prog = 0;
    if (key && g_nasked < MAX_WARM && !asked(key)) g_asked[g_nasked++] = key;
    if (key) {
        if ((prog = warm_take(key)) != 0) g_cst.warm++;
        else if (g_bin_ok && (prog = load_binary(key)) != 0) g_cst.bin++;
    }
    if (!prog) {
        prog = glx_build(vsrc, fsrc, what);
        if (!prog) return 0;
        g_cst.compiled++;
        if (key) {
            nv2a_sc_add(key, vsrc, fsrc);
            if (g_bin_ok) save_binary(key, prog);
        }
    }
    return glx_adopt(prog);
}

/* Whether this context can hand back and take program binaries:
 * ARB_get_program_binary (core since OpenGL 4.1 and OpenGL ES 3.0) with at
 * least one format -- some drivers support the calls and offer none. */
static int glx_binaries_supported(void)
{
    GLint maj = 0, mnr = 0, n = 0;
    int have = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &mnr);
#if defined(NV2A_GLES)
    have = maj >= 3;
#else
    have = maj > 4 || (maj == 4 && mnr >= 1);
    if (!have) {
        GLint k, ne = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &ne);
        for (k = 0; k < ne && !have; k++) {
            const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)k);
            if (e && !strcmp(e, "GL_ARB_get_program_binary")) have = 1;
        }
    }
#endif
    if (have) glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &n);
    return have && n > 0;
}

static void glx_cache_open(const char *dir, const char *tag)
{
    int i, n, queued = 0;
    const char *nobin = getenv("RECOMP_SHADER_BINARIES");
    if (!nv2a_sc_open(dir, tag)) return;
    /* RECOMP_SHADER_BINARIES=0: no program binaries, only the sources --
     * for a driver whose binaries misbehave, and to try the other path. */
    g_bin_ok = glx_binaries_supported() && !(nobin && !atoi(nobin));
    if (g_bin_ok) {
        char drv[768];
        snprintf(drv, sizeof drv, "%s|%s|%s", (const char *)glGetString(GL_VENDOR),
                 (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
        if (!nv2a_sc_bin_open(drv)) g_bin_ok = 0;
    }
    n = nv2a_sc_count();
    g_todo = n ? (int *)malloc((size_t)n * sizeof *g_todo) : NULL;
    for (i = 0; g_todo && i < n; i++) {
        uint64_t key; const char *v, *f;
        if (!nv2a_sc_entry(i, &key, &v, &f)) continue;
        if (g_bin_ok && nv2a_sc_bin_has(key)) continue;     /* loaded when asked for */
        g_todo[g_ntodo++] = i;
        queued++;
    }
    fprintf(stderr, "  [SHADERS] OpenGL: program binaries %s; %d programs to build on loading screens\n",
            g_bin_ok ? "kept" : (nobin && !atoi(nobin)) ? "off (RECOMP_SHADER_BINARIES=0)"
                                                       : "not available from this driver", queued);
}

/* Build queued programs while the time spent, plus what one usually takes,
 * stays inside the budget -- but always at least one, so that a driver slower
 * than the budget still gets through the queue, a program a frame. */
static int glx_cache_idle(double budget_ms)
{
    static double avg = 3.0;            /* ms a build takes, a running mean */
    double t0, t;
    int built = 0;
    if (g_itodo >= g_ntodo || g_nwarm >= MAX_WARM) return 0;
    t0 = glx_now_ms();
    while (g_itodo < g_ntodo && g_nwarm < MAX_WARM && (!built || glx_now_ms() - t0 + avg < budget_ms)) {
        uint64_t key; const char *v, *f;
        GLuint prog;
        int i = g_todo[g_itodo++], k, have = 0;
        if (!nv2a_sc_entry(i, &key, &v, &f)) continue;
        for (k = 0; k < g_nwarm; k++) if (g_warm[k].key == key) { have = 1; break; }
        if (have || asked(key)) continue;
        t = glx_now_ms();
        prog = glx_build(v, f, "a cached program");
        avg += 0.2 * (glx_now_ms() - t - avg);
        built++;
        if (!prog) continue;
        if (g_bin_ok) save_binary(key, prog);
        g_warm[g_nwarm].key = key; g_warm[g_nwarm].prog = prog; g_nwarm++;
        g_cst.idle_built++;
    }
    g_cst.idle_ms += glx_now_ms() - t0;
    return g_nwarm < MAX_WARM ? g_ntodo - g_itodo : 0;
}

static int prog_ok(uint32_t h) { return g_prog && h && h <= MAX_PROGS && g_prog[h - 1].used; }

static void glx_prog_free(uint32_t h)
{
    if (!prog_ok(h)) return;
    glDeleteProgram(g_prog[h - 1].prog);
    g_prog[h - 1].used = 0;
    g_prog[h - 1].prog = 0;
    free(g_prog[h - 1].ush);
    g_prog[h - 1].ush = NULL;
    if (g_cur_prog == h) g_cur_prog = 0;
}

static int glx_prog_uses(uint32_t h, int id)
{
    return prog_ok(h) && id >= 0 && id < NV2A_U_COUNT && g_prog[h - 1].loc[id] >= 0;
}

/* For the threaded device (nv2a_gfx_thread.c), on the thread that owns the
 * context: which uniforms a program reads (bit per Nv2aUniformId) and the
 * length of its constant array, what prog_uses and uniform_f_part ask. */
int nv2a_gfx_gl_prog_info(uint32_t h, uint64_t *uses, int *csize);
int nv2a_gfx_gl_prog_info(uint32_t h, uint64_t *uses, int *csize)
{
    int id;
    *uses = 0; *csize = 0;
    if (!prog_ok(h)) return 0;
    for (id = 0; id < NV2A_U_COUNT; id++)
        if (g_prog[h - 1].loc[id] >= 0) *uses |= 1ull << id;
    *csize = g_prog[h - 1].csize;
    return 1;
}

static void glx_prog_use(uint32_t h)
{
    if (!prog_ok(h)) return;
    glUseProgram(g_prog[h - 1].prog);
    g_cur_prog = h;
}

/* The small uniforms (16 bytes or less: the scalars, the vectors, a 2x2
 * matrix, every int and sampler) as each program was last sent them.
 *
 * The draw path sets them on every draw whether they changed or not --
 * position mode, fog, the alpha test, each stage's scale and offset, the
 * samplers -- and almost none of them change from one draw to the next.
 * A glUniform call is not free on Mesa even when the value is the same:
 * the location is validated and remapped, the value converted and copied,
 * and the stage's constants marked dirty for the next draw. A uniform's
 * value belongs to the program object and lasts as long as it does, so
 * a value this program already holds is skipped here, compared bit for
 * bit. Arrays and matrices bigger than 16 bytes (c[], the fixed-function
 * matrices, the lights) always go through. RECOMP_GL_UNIFORM_SKIP=0 sends
 * every call, as before. */
static unsigned long g_ush_sent, g_ush_skipped;

static int ush_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_GL_UNIFORM_SKIP"); on = !(e && e[0] == '0'); }
    return on;
}

/* 1 if this program already holds these bytes for id; otherwise records
 * them as what it will hold and returns 0. */
static int ush_same(int id, const void *v, size_t bytes)
{
    struct prog_ushadow *u = g_prog[g_cur_prog - 1].ush;
    uint64_t bit = 1ull << id;
    if (!u || !ush_on()) { g_ush_sent++; return 0; }
    if (bytes > sizeof u->v[0]) {          /* not kept: forget any old record */
        u->have &= ~bit;
        g_ush_sent++;
        return 0;
    }
    if ((u->have & bit) && !memcmp(u->v[id], v, bytes)) { g_ush_skipped++; return 1; }
    memcpy(u->v[id], v, bytes);
    u->have |= bit;
    g_ush_sent++;
    return 0;
}

/* For the GL profile: glUniform calls made, and skipped as unchanged. */
void nv2a_gfx_gl_uniform_counts(unsigned long *sent, unsigned long *skipped);
void nv2a_gfx_gl_uniform_counts(unsigned long *sent, unsigned long *skipped)
{
    *sent = g_ush_sent;
    *skipped = g_ush_skipped;
}

static void glx_uniform_f(int id, const float *v, int n)
{
    GLint loc;
    size_t bytes;
    if (!prog_ok(g_cur_prog) || id < 0 || id >= NV2A_U_COUNT) return;
    loc = g_prog[g_cur_prog - 1].loc[id];
    if (loc < 0) return;
    switch (nv2a_uniform_desc[id].type) {
    case NV2A_UT_FLOAT: bytes = 4;  break;
    case NV2A_UT_VEC2:  bytes = 8;  break;
    case NV2A_UT_VEC3:  bytes = 12; break;
    default:            bytes = 16; break;   /* VEC4, MAT2 */
    }
    if (n < 1) return;
    if (ush_same(id, v, bytes * (size_t)n)) return;
    switch (nv2a_uniform_desc[id].type) {
    case NV2A_UT_FLOAT: glUniform1fv(loc, n, v); break;
    case NV2A_UT_VEC2:  glUniform2fv(loc, n, v); break;
    case NV2A_UT_VEC3:  glUniform3fv(loc, n, v); break;
    case NV2A_UT_VEC4:  glUniform4fv(loc, n, v); break;
    case NV2A_UT_MAT2:  glUniformMatrix2fv(loc, n, GL_FALSE, v); break;
    default: break;
    }
}

static void glx_uniform_i(int id, int v)
{
    GLint loc;
    if (!prog_ok(g_cur_prog) || id < 0 || id >= NV2A_U_COUNT) return;
    loc = g_prog[g_cur_prog - 1].loc[id];
    if (loc < 0 || ush_same(id, &v, sizeof v)) return;
    glUniform1i(loc, v);
}

/* Part of c[]: the constants that changed since this program last had them,
 * rather than all 192 every time any one did. */
static int glx_uniform_f_part(int id, int first, const float *v, int n)
{
    static int off = -1;
    GLint loc, size;
    /* RECOMP_GL_CONST_PART=0: always the whole file, as before. */
    if (off < 0) { const char *e = getenv("RECOMP_GL_CONST_PART"); off = (e && e[0] == '0') ? 1 : 0; }
    if (off) return 0;
    if (!prog_ok(g_cur_prog) || id != NV2A_U_C || first < 0 || n < 0) return 0;
    loc = g_prog[g_cur_prog - 1].loc[id];
    if (loc < 0) return 1;                  /* not read at all */
    size = g_prog[g_cur_prog - 1].csize;
    if (size <= 0) return 0;
    if (first >= size) return 1;            /* past what the program reads */
    if (first + n > size) n = size - first;
    if (n > 0) glUniform4fv(loc + first, n, v);
    return 1;
}

static void glx_texture(int unit, uint32_t tex)
{
    glActiveTexture((GLenum)(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, (GLuint)tex);
}

/* ---- state --------------------------------------------------------------- */

/* Last state actually pushed to GL.
 *
 * A title issues thousands of small batches a frame and changes almost
 * nothing between them, so the honest cost of a draw here is not the
 * triangles, it is the hundred redundant GL calls around them: sixteen
 * attribute pointers, three kilobytes of constants and half a dozen state
 * toggles, per draw, all identical to the last one. Remembering what was set
 * turns that into a handful of calls. */
static struct {
    uint32_t layout;        /* g_vao's arrays: which are enabled, where each sits */
    int      layout_valid;
    uint32_t draw_layout;   /* the last draw's, whichever vertex array it used */
    int      draw_valid;
    uint32_t const_mask;    /* attributes currently set as constants */
    float    const_attr[16][4];   /* and the values they were set to */
    int      depth_test, depth_func, depth_mask;
    int      blend_enable, blend_src, blend_dst;
    int      valid;
} g_last;
static int g_last_cm_reset;        /* a clear forced the colour mask on */
static int g_last_stencil_reset;   /* a clear changed the stencil write mask */
static int g_last_poff = -1;       /* the polygon offset last set: -1 unknown */
static float g_last_poff_f, g_last_poff_u;
static int g_last_clamp = -1;      /* GL_DEPTH_CLAMP as last set */

static GLenum gl_blend(uint32_t f)
{
    switch (f) {
    case 0x0000: return GL_ZERO;
    case 0x0001: return GL_ONE;
    case 0x0300: return GL_SRC_COLOR;
    case 0x0301: return GL_ONE_MINUS_SRC_COLOR;
    case 0x0302: return GL_SRC_ALPHA;
    case 0x0303: return GL_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return GL_DST_ALPHA;
    case 0x0305: return GL_ONE_MINUS_DST_ALPHA;
    case 0x0306: return GL_DST_COLOR;
    case 0x0307: return GL_ONE_MINUS_DST_COLOR;
    case 0x0308: return GL_SRC_ALPHA_SATURATE;
    default:     return GL_ONE;
    }
}

static GLenum gl_depth_func(uint32_t f)
{
    switch (f) {
    case 0x0200: return GL_NEVER;   case 0x0201: return GL_LESS;
    case 0x0202: return GL_EQUAL;   case 0x0203: return GL_LEQUAL;
    case 0x0204: return GL_GREATER; case 0x0205: return GL_NOTEQUAL;
    case 0x0206: return GL_GEQUAL;  case 0x0207: return GL_ALWAYS;
    default:     return GL_LEQUAL;
    }
}

/* NV097_SET_STENCIL_OP_V_*: OpenGL's own values (INCRSAT and DECRSAT are
 * GL_INCR and GL_DECR, which saturate). Anything else keeps. */
static GLenum gl_stencil_op(uint32_t v)
{
    switch (v) {
    case 0x0000: case 0x1E00: case 0x1E01: case 0x1E02: case 0x1E03:
    case 0x150A: case 0x8507: case 0x8508:
        return (GLenum)v;
    default:
        return GL_KEEP;
    }
}

static void glx_state_invalidate(void)
{
    g_last.depth_test = g_last.depth_func = g_last.depth_mask = -1;
    g_last.blend_enable = g_last.blend_src = g_last.blend_dst = -1;
    g_last_cm_reset = 1;
    g_last_stencil_reset = 1;
    g_last_clamp = -1;
    g_last_poff = -1;
}

/* The per-draw state, still compared against what was last set rather than
 * set outright: these are the calls a title makes thousands of times a frame
 * with the same values, and OpenGL charges for each one. */
static void glx_state(const Nv2aRenderState *rs)
{
    if (rs->depth_test != g_last.depth_test || rs->depth_func != g_last.depth_func) {
        if (rs->depth_test) {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(gl_depth_func((uint32_t)rs->depth_func));
        } else glDisable(GL_DEPTH_TEST);
        g_last.depth_test = rs->depth_test;
        g_last.depth_func = rs->depth_func;
    }
    if (rs->depth_write != g_last.depth_mask) {
        glDepthMask(rs->depth_write ? GL_TRUE : GL_FALSE);
        g_last.depth_mask = rs->depth_write;
    }
    /* Past the far plane: clamp or cull, as the title asked -- with
     * RECOMP_GL_DEPTHCLAMP=1/0 to force it either way for the experiment
     * that matters: does the distant road come back when nothing beyond the
     * far plane is thrown away. */
    { static int force = -2;
      int clamp;
      if (force == -2) { const char *v = getenv("RECOMP_GL_DEPTHCLAMP");
                         force = v ? atoi(v) : -1; }
      /* A w-buffered draw must not be clipped on the program's z either:
       * its depth comes from w in the fragment stage, and the console's
       * range test is against w, which this title's clip range never
       * rejects. Clamp instead, and let the fragment shader overwrite. */
      clamp = force >= 0 ? force
            : ((rs->zclamp & 0xF0u) || rs->w_buffer) ? 1 : 0;
      if (clamp != g_last_clamp) {
#if defined(NV2A_GLES)
          /* OpenGL ES has depth clamping only as GL_EXT_depth_clamp (same
           * enum). Without it the draw is clipped as GL would anyway. */
          if (gles_has_depth_clamp()) {
              if (clamp) glEnable(GL_DEPTH_CLAMP_EXT); else glDisable(GL_DEPTH_CLAMP_EXT);
          }
#else
          if (clamp) glEnable(GL_DEPTH_CLAMP); else glDisable(GL_DEPTH_CLAMP);
#endif
          g_last_clamp = clamp;
      } }
    { static uint32_t last_cm = 0xFFFFFFFFu;
      uint32_t cm = rs->color_mask ? rs->color_mask : 0x01010101u;
      if (g_last_cm_reset) { last_cm = 0xFFFFFFFFu; g_last_cm_reset = 0; }
      if (cm != last_cm) {
          glColorMask((cm >> 16) & 1 ? GL_TRUE : GL_FALSE,
                      (cm >>  8) & 1 ? GL_TRUE : GL_FALSE,
                      (cm      ) & 1 ? GL_TRUE : GL_FALSE,
                      (cm >> 24) & 1 ? GL_TRUE : GL_FALSE);
          last_cm = cm;
      } }
    { static int nob = -1;
      if (nob < 0) nob = getenv("RECOMP_GL_NOBLEND") ? 1 : 0;
      if (nob) { glDisable(GL_BLEND); g_last.blend_enable = -1; } }
    if (rs->blend_enable != g_last.blend_enable
     || rs->blend_src != g_last.blend_src || rs->blend_dst != g_last.blend_dst) {
        if (rs->blend_enable) {
            glEnable(GL_BLEND);
            glBlendFunc(gl_blend((uint32_t)rs->blend_src),
                        gl_blend((uint32_t)rs->blend_dst));
        } else glDisable(GL_BLEND);
        g_last.blend_enable = rs->blend_enable;
        g_last.blend_src = rs->blend_src;
        g_last.blend_dst = rs->blend_dst;
    }
    /*
     * Stencil.
     *
     * JSRF draws its shadows with stencil volumes: each shadow volume twice
     * with colour writes off (blend ZERO/ONE), depth GEQUAL, incrementing
     * the stencil on one pass and decrementing it on the other; then one
     * full-screen black quad at alpha ~0.98 that the stencil test lets
     * through only where the count is non-zero. The surfaces carry an 8-bit
     * stencil (depth24/stencil8) and the state is applied here.
     */
    { static int valid; static Nv2aRenderState last;
      if (g_last_stencil_reset) { valid = 0; g_last_stencil_reset = 0; }
      if (!valid || rs->stencil_test != last.stencil_test
       || (rs->stencil_test
           && (rs->stencil_func != last.stencil_func || rs->stencil_ref != last.stencil_ref
            || rs->stencil_rmask != last.stencil_rmask || rs->stencil_wmask != last.stencil_wmask
            || rs->stencil_op[0] != last.stencil_op[0] || rs->stencil_op[1] != last.stencil_op[1]
            || rs->stencil_op[2] != last.stencil_op[2]))) {
          if (rs->stencil_test) {
              uint32_t f = rs->stencil_func;
              if (f < 0x200 || f > 0x207) f = 0x207;           /* ALWAYS */
              glEnable(GL_STENCIL_TEST);
              glStencilFunc((GLenum)f, (GLint)(rs->stencil_ref & 0xFFu),
                            (GLuint)(rs->stencil_rmask & 0xFFu));
              glStencilOp(gl_stencil_op(rs->stencil_op[0]),
                          gl_stencil_op(rs->stencil_op[1]),
                          gl_stencil_op(rs->stencil_op[2]));
              glStencilMask((GLuint)(rs->stencil_wmask & 0xFFu));
          } else {
              glDisable(GL_STENCIL_TEST);
          }
          last = *rs; valid = 1;
      } }
    /* Polygon offset, for filled polygons (the front half has turned it round
     * for reversed depth). */
    if (rs->poly_offset != g_last_poff
     || (rs->poly_offset && (rs->poly_offset_factor != g_last_poff_f
                          || rs->poly_offset_units != g_last_poff_u))) {
        if (rs->poly_offset) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(rs->poly_offset_factor, rs->poly_offset_units);
        } else glDisable(GL_POLYGON_OFFSET_FILL);
        g_last_poff = rs->poly_offset;
        g_last_poff_f = rs->poly_offset_factor;
        g_last_poff_u = rs->poly_offset_units;
    }

    g_last.valid = 1;

    /*
     * Culling. RECOMP_GL_NOCULL turns it off, because "geometry is missing"
     * and "geometry that should be hidden is not" look nothing alike, and
     * having both pictures separates them in one run; RECOMP_GL_CULLFLIP
     * turns the winding over.
     *
     * The registers hold OpenGL's own enumerants: 0x900 is GL_CW, 0x901
     * GL_CCW, 0x404 GL_FRONT, 0x405 GL_BACK, 0x408 GL_FRONT_AND_BACK. The
     * NV2A is a GeForce 3 and its driver spoke GL, so the values pass
     * straight through -- the winding included: the transform mirrors y, but
     * the console's own viewport transform has the same negative scale, so
     * the hardware sees the reflected winding too and the register already
     * accounts for it. Correcting again culled the visible side of every
     * surface, which left the city as the dark insides of its own buildings.
     */
    {
        static int cull = -1, flip = -1;
        if (cull < 0) { cull = getenv("RECOMP_GL_NOCULL") ? 0 : 1;
                        flip = getenv("RECOMP_GL_CULLFLIP") ? 1 : 0; }
        { static uint32_t seen_en[2], seen_cf[8], seen_ff[4]; static uint64_t n;
          static int on = -2;
          if (on == -2) on = getenv("RECOMP_GL_CULL_MAP") ? 1 : 0;
          if (on) {
              seen_en[rs->cull_enable ? 1 : 0]++;
              seen_cf[(rs->cull_face - 0x404) & 7]++;
              seen_ff[(rs->front_face - 0x900) & 3]++;
              if (++n % 50000 == 0)
                  fprintf(stderr, "  [GL] cull: off %u on %u | face F%u B%u "
                          "FB%u other%u | front CW%u CCW%u other %u/%u\n",
                          seen_en[0], seen_en[1], seen_cf[0], seen_cf[1],
                          seen_cf[4], seen_cf[2] + seen_cf[3] + seen_cf[5]
                          + seen_cf[6] + seen_cf[7],
                          seen_ff[0], seen_ff[1], seen_ff[2], seen_ff[3]);
          } }
        if (!cull || !rs->cull_enable) {
            glDisable(GL_CULL_FACE);
        } else {
            int ccw = (rs->front_face == 0x901);
            glEnable(GL_CULL_FACE);
            if (flip) ccw = !ccw;
            glFrontFace(ccw ? GL_CCW : GL_CW);
            glCullFace(rs->cull_face == 0x404 ? GL_FRONT
                     : rs->cull_face == 0x408 ? GL_FRONT_AND_BACK : GL_BACK);
        }
    }

    /* The window clip, as a scissor. The rectangle arrives top-down; GL's
     * run bottom-up, so the y is turned over against the target's height. */
    if (rs->scissor_enable && rt_ok(g_cur_rt)) {
        GLint ph = (GLint)g_rt[g_cur_rt - 1].ph;
        GLint gy = ph - (GLint)rs->scissor[3];
        if (gy < 0) gy = 0;
        glEnable(GL_SCISSOR_TEST);
        glScissor((GLint)rs->scissor[0], gy,
                  (GLsizei)(rs->scissor[2] - rs->scissor[0]),
                  (GLsizei)(rs->scissor[3] - rs->scissor[1]));
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
}

/* ---- vertices and draws -------------------------------------------------- */

/* The layout of a vertex: the stride and where each array-fed attribute
 * sits. The offsets and stride are a property of the layout, not of the
 * buffer, so a vertex array's pointers are re-specified only when it
 * changes. */
static uint32_t layout_of(uint32_t stride_floats, const int attr_at[16])
{
    uint32_t k = stride_floats * 2654435761u, i;
    for (i = 0; i < 16; i++)
        k = k * 17u + (uint32_t)(attr_at[i] + 1);
    return k;
}

/* The bound vertex array's attribute arrays, from the buffer bound to
 * GL_ARRAY_BUFFER. */
static void set_pointers(uint32_t stride_floats, const int attr_at[16])
{
    uint32_t i;
    for (i = 0; i < 16; i++) {
        if (attr_at[i] >= 0) {
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE,
                (GLsizei)(stride_floats * sizeof(float)),
                (const void *)(uintptr_t)((uint32_t)attr_at[i] * sizeof(float)));
        } else {
            glDisableVertexAttribArray(i);
        }
    }
}

/* An attribute the program reads with no array behind it is one value for
 * the whole draw. GL has a per-attribute constant for exactly this, so it
 * costs one call rather than four floats in every vertex. Values are
 * compared per attribute: the sticky attributes move with every draw, and
 * comparing the whole table re-sent every constant. A draw laid out
 * differently from the last -- which arrays there are, and which attributes
 * are constants: the same program drawn twice with a different attribute
 * supplied as a constant is a different layout -- sends them all, because an
 * attribute read from an array leaves its constant undefined in older GL. */
static void set_consts(uint32_t draw_layout, uint32_t const_mask,
                       const float const_attr[16][4])
{
    uint32_t i;
    if (!g_last.draw_valid || g_last.draw_layout != draw_layout) {
        g_last.draw_layout = draw_layout;
        g_last.draw_valid = 1;
        g_last.const_mask = ~const_mask;   /* force the constants below */
    }
    if (const_mask) {
        int all = (g_last.const_mask != const_mask);
        for (i = 0; i < 16; i++)
            if ((const_mask & (1u << i))
                && (all || memcmp(g_last.const_attr[i], const_attr[i],
                                  sizeof const_attr[i]))) {
                glVertexAttrib4fv(i, const_attr[i]);
                memcpy(g_last.const_attr[i], const_attr[i], sizeof const_attr[i]);
            }
        g_last.const_mask = const_mask;
    }
}

/* ---- small draws --------------------------------------------------------- *
 *
 * Draws under 32 vertices are not kept between frames (nv2a_gl.c, VC_MIN_N),
 * and nor are inline ones: each is converted and sent every frame, and sending
 * one gave g_vbo a whole new store for a few hundred bytes. 99th Street's
 * widest view has over five hundred such draws a picture, ten times Shibuya's.
 *
 * The ring is one store that they are written into one after another. It is
 * mapped once, for good (EXT/ARB_buffer_storage), so a draw costs a copy and
 * no call to the driver. It is in four parts, one for each frame in turn, and
 * a frame only gets its part when the graphics chip is done with the last one
 * that had it. A fence says so; it is asked, never waited for, and a frame
 * that can't have its part goes the old way, as does what no longer fits.
 *
 * The first try (test build vc276) mapped the piece each draw needed with
 * glMapBufferRange, UNSYNCHRONIZED, and gave the store up when full. An Adreno
 * 830 took about two and a half milliseconds for each: a title screen of 667
 * draws went from 37 ms a frame to 1,600. What the driver does in that time is
 * not known (copying the whole store would take about that long), but it is
 * why nothing here calls it per draw, and why there is a limit: when sending
 * has taken RING_SLOW_MS in one frame, the rest of that frame goes the old
 * way, and the third time the ring is given up for the run.
 *
 * This one halved the time between frames there, on that phone: 34.8 to 17.5 ms
 * in 99th Street's widest view, with sending down from 19.2 to 0.1 ms and the
 * graphics chip at 6.4 ms either way (test build vc277, 120 frames of each in
 * turn). So Android has it on (jsrf_android.c); nothing else has been measured.
 *
 * RECOMP_GL_SMALL_RING: 0 as before (the default but for Android), 1 the ring,
 * ab each in turn. Either starts
 * RECOMP_GL_SMALL_RING_AFTER seconds into the run (90), past the title and
 * into the game. ab and RECOMP_GL_DRAWCOST=1 also write what the draws cost to
 * the log, every ten seconds (draw_cost.h). All three names are in
 * vc_debug_switch's list (nv2a_gl.c): one that isn't turns the vertex cache
 * off, and every draw in the game becomes a small one.
 */
#define RING_PARTS 4
#define RING_PART  (2u << 20)
#define RING_SLOW_MS 25.0
#define RING_STRIKES 3
static struct {
    GLuint   vao, vbo;
    uint8_t *map;
    uint32_t at, end;                   /* this frame's part: next byte, its end */
    int      part;                      /* its number, -1 none */
    GLsync   fence[RING_PARTS];
    uint32_t layout;
    int      laid_out;
    int      made;                      /* 0 not tried, 1 there, -1 not to be had */
    int      strikes;                   /* frames in which sending was slow */
    int      armed;                     /* the wait at the start is over */
    double   t0;
    double   sent;                      /* ms, this frame */
    unsigned long draws, frames, busy, full;
    const char *why;                    /* given up, and why */
} g_ring = { .part = -1 };
static int      g_ring_mode = -1;       /* 0 off, 1 on, 2 each in turn */
static int      g_ring_now;             /* this frame has a part of the ring */
static GLint    g_first;                /* glx_draw's first vertex */

static struct {
    int       on;                       /* -1 until asked */
    DcAccount a;
    double    sent, t_end, t_begin, t_told;
    unsigned  draws, small;
    /* The graphics chip's time, asked for a frame at a time and read when it
     * has come: never waited for. */
#define DC_QUERIES 8
    GLuint    q[DC_QUERIES];
    int       where[DC_QUERIES];
    uint8_t   state[DC_QUERIES];        /* 0 free, 1 open, 2 asked */
    int       open, gpu;
} g_dc = { .on = -1, .open = -1 };

/* DC_TIME: what a query of the graphics chip's time is called here. */
#if defined(NV2A_GLES)
#  define DC_TIME 0x88BFu               /* GL_TIME_ELAPSED_EXT, in ES's core queries */
#else
#  define DC_TIME GL_TIME_ELAPSED
#endif

static int ring_mode(void)
{
    if (g_ring_mode < 0) {
        const char *e = getenv("RECOMP_GL_SMALL_RING");
        g_ring_mode = !e ? 0 : !strcmp(e, "ab") ? 2 : atoi(e) != 0;
    }
    return g_ring_mode;
}

static double ring_after(void)          /* seconds */
{
    const char *e = getenv("RECOMP_GL_SMALL_RING_AFTER");
    return e && *e ? atof(e) : 90.0;
}

/* A store that stays mapped, if this driver has them. */
#define RING_KEEP (GL_MAP_WRITE_BIT | 0x0040u | 0x0080u)    /* ..._PERSISTENT_BIT, ..._COHERENT_BIT */
static int ring_storage(GLsizeiptr bytes)
{
#if defined(NV2A_GLES)
    typedef void (*StorageFn)(GLenum, GLsizeiptr, const void *, GLbitfield);
    StorageFn fn = gles_has_ext("GL_EXT_buffer_storage")
        ? (StorageFn)SDL_GL_GetProcAddress("glBufferStorageEXT") : NULL;
    if (!fn) return 0;
    fn(GL_ARRAY_BUFFER, bytes, NULL, RING_KEEP);
    return 1;
#elif defined(NV2A_GL_USE_CGL) || defined(__APPLE__)
    (void)bytes;
    return 0;                           /* OpenGL 4.1 at most */
#elif defined(_WIN32)
    if (epoxy_gl_version() < 44 && !epoxy_has_gl_extension("GL_ARB_buffer_storage")) return 0;
    glBufferStorage(GL_ARRAY_BUFFER, bytes, NULL, RING_KEEP);
    return 1;
#else
    GLint n = 0, i;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (i = 0; i < n; i++) {
        const char *e = (const char *)glGetStringi(GL_EXTENSIONS, (GLuint)i);
        if (e && !strcmp(e, "GL_ARB_buffer_storage")) {
            glBufferStorage(GL_ARRAY_BUFFER, bytes, NULL, RING_KEEP);
            return 1;
        }
    }
    return 0;
#endif
}

static void ring_give_up(const char *why)
{
    g_ring.why = why;
    g_ring_now = 0;
    fprintf(stderr, "[GL] small draws: the ring is given up for this run, and they are sent one at a "
                    "time as before: %s\n", why);
}

static int ring_make_bound(void)
{
    glGenVertexArrays(1, &g_ring.vao);
    glGenBuffers(1, &g_ring.vbo);
    if (!g_ring.vao || !g_ring.vbo) return 0;
    glBindVertexArray(g_ring.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_ring.vbo);
    if (!ring_storage((GLsizeiptr)RING_PARTS * RING_PART)) return 0;
    g_ring.map = (uint8_t *)glMapBufferRange(GL_ARRAY_BUFFER, 0, (GLsizeiptr)RING_PARTS * RING_PART, RING_KEEP);
    if (!g_ring.map) { (void)glGetError(); return 0; }
    return 1;
}

static int ring_make(void)
{
    GLint vao = 0, vbo = 0;             /* what was bound stays bound */
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &vbo);
    g_ring.made = ring_make_bound() ? 1 : -1;
    glBindVertexArray((GLuint)vao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)vbo);
    return g_ring.made == 1;
}

/* A frame starts: whether it may use the ring, and which part is its own. */
static void ring_frame(int wanted)
{
    int next;
    g_ring_now = 0;
    g_ring.sent = 0.0;
    if (!wanted || g_ring.why) return;
    if (!g_ring.made && !ring_make()) { ring_give_up("this driver has no buffers that stay mapped"); return; }
    next = (g_ring.part + 1) % RING_PARTS;
    if (g_ring.fence[next]) {
        GLenum r = glClientWaitSync(g_ring.fence[next], 0, 0);
        if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) { g_ring.busy++; return; }
        glDeleteSync(g_ring.fence[next]);
        g_ring.fence[next] = NULL;
    }
    g_ring.part = next;
    g_ring.at = (uint32_t)next * RING_PART;
    g_ring.end = g_ring.at + RING_PART;
    g_ring.frames++;
    g_ring_now = 1;
}

/* It ends: the part is the graphics chip's until the fence says otherwise. */
static void ring_frame_end(void)
{
    if (g_ring.part < 0 || g_ring.fence[g_ring.part] || g_ring.made != 1) return;
    g_ring.fence[g_ring.part] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!g_ring.fence[g_ring.part] && !g_ring.why) ring_give_up("no fence could be made");
}

/* Put the vertices in the ring and bind it. 0: it could not be, and the draw
 * goes the old way. */
static int ring_put(const float *v, uint32_t nverts, uint32_t stride_floats,
                    const int attr_at[16], uint32_t layout)
{
    uint32_t stride = stride_floats * (uint32_t)sizeof(float), at;
    if (!stride || !nverts) return 0;
    /* On a whole vertex of this layout, so that the arrays stay where they
     * are and only the draw's first vertex moves. */
    at = (g_ring.at + stride - 1) / stride * stride;
    if (at >= g_ring.end || nverts > (g_ring.end - at) / stride) { g_ring.full++; return 0; }
    memcpy(g_ring.map + at, v, (size_t)nverts * stride);
    g_ring.at = at + nverts * stride;
    glBindVertexArray(g_ring.vao);
    if (!g_ring.laid_out || g_ring.layout != layout) {
        glBindBuffer(GL_ARRAY_BUFFER, g_ring.vbo);
        set_pointers(stride_floats, attr_at);
        g_ring.layout = layout;
        g_ring.laid_out = 1;
    }
    g_first = (GLint)(at / stride);
    g_ring.draws++;
    return 1;
}

static int dc_on(void)
{
    if (g_dc.on < 0) {
        const char *e = getenv("RECOMP_GL_DRAWCOST");
        g_dc.on = (e && atoi(e)) || ring_mode() == 2;
    }
    return g_dc.on;
}

/* For nv2a_gl.c: whether the two calls round the swap are wanted. */
int nv2a_gfx_gl_cost_on(void) { return dc_on() || ring_mode(); }

/* Whether the wait at the start is over, counted from the first swap. */
static int ring_armed(double now)
{
    if (g_ring.armed) return 1;
    if (g_ring.t0 <= 0.0) {
        g_ring.t0 = now;
        if (ring_mode())
            fprintf(stderr, "[GL] small draws: sent one at a time for the first %.0f seconds, then %s "
                            "(RECOMP_GL_SMALL_RING)\n", ring_after(),
                    g_ring_mode == 2 ? "that way and through the ring in turn" : "through the ring");
    }
    if (ring_mode() && now - g_ring.t0 < ring_after() * 1000.0) return 0;
    g_ring.armed = 1;
    if (ring_mode()) fprintf(stderr, "[GL] small draws: the ring starts now\n");
    return 1;
}

static int dc_has_gpu_time(void)
{
#if defined(NV2A_GLES)
    return gles_has_ext("GL_EXT_disjoint_timer_query");
#else
    return 1;                           /* core since 3.3 */
#endif
}

/* Just before the window's swap: the frame's draws are all in. `drawing_ms`
 * is the time the front half spent in them. */
void nv2a_gfx_gl_cost_end(double drawing_ms)
{
    double now = glx_now_ms();
    DcFrame f;
    int where, i;
    GLint disjoint = 0;
    ring_frame_end();
    if (!dc_on() || !g_ring.armed) { g_dc.t_end = now; return; }
    if (g_dc.open >= 0) glEndQuery(DC_TIME);
    /* The swap this frame is charged with is the one before it: a full queue
     * makes that one wait. */
    f.apart = g_dc.t_end > 0.0 ? now - g_dc.t_end : 0.0;
    f.swap = g_dc.t_end > 0.0 && g_dc.t_begin > 0.0 ? g_dc.t_begin - g_dc.t_end : 0.0;
    f.sent = g_dc.sent;
    f.drawing = drawing_ms;
    f.draws = g_dc.draws;
    f.small = g_dc.small;
    /* A ring frame that had no part of the ring, or lost it, was neither. */
    where = g_dc.a.way == DC_RING && !g_ring_now ? -1 : dc_frame(&g_dc.a, &f);
    if (g_dc.open >= 0) {
        g_dc.where[g_dc.open] = where;
        g_dc.state[g_dc.open] = 2;
        g_dc.open = -1;
    }
    g_dc.t_end = now;
#if defined(NV2A_GLES)
    /* The chip changed speed or was used by something else meanwhile: what it
     * timed then means nothing. Asking clears it. */
    if (g_dc.gpu > 0) glGetIntegerv(0x8FBB /* GL_GPU_DISJOINT_EXT */, &disjoint);
#endif
    for (i = 0; i < DC_QUERIES; i++) {
        GLuint ready = 0, ns = 0;
        if (g_dc.state[i] != 2) continue;
        glGetQueryObjectuiv(g_dc.q[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) continue;
        glGetQueryObjectuiv(g_dc.q[i], GL_QUERY_RESULT, &ns);
        g_dc.state[i] = 0;
        /* Nothing and seconds are the driver saying it does not know. */
        if (!disjoint && ns && ns < 1000000000u) dc_gpu(&g_dc.a, g_dc.where[i], ns / 1e6);
    }
    if (g_dc.t_told <= 0.0) g_dc.t_told = now;
    if (now - g_dc.t_told >= 10000.0) { g_dc.t_told = now; dc_report(&g_dc.a, stderr); }
}

/* Just after it: the next frame starts here. */
void nv2a_gfx_gl_cost_begin(void)
{
    double now = glx_now_ms();
    int i, ring;
    if (!ring_armed(now)) return;
    /* A ring that was given up leaves the account of the old way running. */
    ring = ring_mode() && !g_ring.why;
    if (dc_on()) ring = dc_next(&g_dc.a, ring ? g_ring_mode : 0) == DC_RING;
    ring_frame(ring);
    g_dc.sent = 0.0;
    g_dc.draws = g_dc.small = 0;
    if (!dc_on()) return;
    if (!g_dc.gpu) {
        g_dc.gpu = dc_has_gpu_time() ? 1 : -1;
        if (g_dc.gpu > 0) glGenQueries(DC_QUERIES, g_dc.q);
    }
    if (g_dc.gpu > 0)
        for (i = 0; i < DC_QUERIES; i++)
            if (!g_dc.state[i]) {
                glBeginQuery(DC_TIME, g_dc.q[i]);
                g_dc.state[i] = 1;
                g_dc.open = i;
                break;
            }
    g_dc.t_begin = now;
}

static void glx_vertices_sent(const float *v, uint32_t nverts, uint32_t stride_floats,
                         const int attr_at[16], uint32_t const_mask,
                         const float const_attr[16][4])
{
    uint32_t layout;

    if (g_ring_now) {
        layout = layout_of(stride_floats, attr_at);
        if (ring_put(v, nverts, stride_floats, attr_at, layout)) {
            set_consts(layout * 65599u + const_mask, const_mask, const_attr);
            return;
        }
    }
    g_first = 0;
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)nverts * stride_floats * sizeof(float),
                 v, GL_STREAM_DRAW);
    /* The buffer is re-created every draw; the pointers into it only change
     * with the layout. */
    layout = layout_of(stride_floats, attr_at);
    if (!g_last.layout_valid || g_last.layout != layout) {
        set_pointers(stride_floats, attr_at);
        g_last.layout = layout;
        g_last.layout_valid = 1;
    }
    set_consts(layout * 65599u + const_mask, const_mask, const_attr);
}

static void glx_vertices(const float *v, uint32_t nverts, uint32_t stride_floats,
                         const int attr_at[16], uint32_t const_mask,
                         const float const_attr[16][4])
{
    double t0;
    if (!g_ring_now && g_dc.on <= 0) {
        glx_vertices_sent(v, nverts, stride_floats, attr_at, const_mask, const_attr);
        return;
    }
    t0 = glx_now_ms();
    glx_vertices_sent(v, nverts, stride_floats, attr_at, const_mask, const_attr);
    t0 = glx_now_ms() - t0;
    g_dc.sent += t0;
    g_dc.small++;
    if (g_ring_now && (g_ring.sent += t0) >= RING_SLOW_MS) {
        g_ring_now = 0;
        if (++g_ring.strikes >= RING_STRIKES) ring_give_up("sending took too long in three frames");
    }
}

/* ---- kept vertex buffers ------------------------------------------------- *
 *
 * The vertex cache's buffers (nv2a_gl.c decides what goes in them and when
 * they are stale). Each has a vertex array of its own, so a draw from one
 * that is still laid out as last time is a bind and a draw: its pointers and
 * its index buffer are vertex-array state and stay put. They are filled
 * through GL_COPY_WRITE_BUFFER, which no vertex array records, so filling one
 * never disturbs the vertex array a draw is about to use.
 */
#define MAX_VBUFS 16384
int nv2a_gfx_gl_vbufs_max(void) { return MAX_VBUFS; }
static struct {
    GLuint   vao, vbo, ibo;
    uint32_t layout;
    uint8_t  used, laid_out, stream;
} *g_vb;
static uint32_t *g_vb_free, g_vb_nfree, g_vb_top;

static int vb_ok(uint32_t h) { return g_vb && h && h <= g_vb_top && g_vb[h - 1].used; }

static uint32_t glx_vbuf_new(int stream)
{
    uint32_t i;
    if (!g_vb) {
        g_vb = calloc(MAX_VBUFS, sizeof *g_vb);
        g_vb_free = calloc(MAX_VBUFS, sizeof *g_vb_free);
        if (!g_vb || !g_vb_free) { free(g_vb); free(g_vb_free); g_vb = NULL; g_vb_free = NULL; return 0; }
    }
    if (g_vb_nfree) i = g_vb_free[--g_vb_nfree];
    else if (g_vb_top < MAX_VBUFS) i = g_vb_top++;
    else return 0;
    memset(&g_vb[i], 0, sizeof g_vb[i]);
    glGenVertexArrays(1, &g_vb[i].vao);
    glGenBuffers(1, &g_vb[i].vbo);
    if (!g_vb[i].vao || !g_vb[i].vbo) {
        if (g_vb[i].vao) glDeleteVertexArrays(1, &g_vb[i].vao);
        if (g_vb[i].vbo) glDeleteBuffers(1, &g_vb[i].vbo);
        g_vb_free[g_vb_nfree++] = i;
        return 0;
    }
    g_vb[i].used = 1;
    g_vb[i].stream = (uint8_t)(stream ? 1 : 0);
    return i + 1;
}

static void glx_vbuf_free(uint32_t h)
{
    if (!vb_ok(h)) return;
    glDeleteVertexArrays(1, &g_vb[h - 1].vao);
    glDeleteBuffers(1, &g_vb[h - 1].vbo);
    if (g_vb[h - 1].ibo) glDeleteBuffers(1, &g_vb[h - 1].ibo);
    memset(&g_vb[h - 1], 0, sizeof g_vb[0]);
    g_vb_free[g_vb_nfree++] = h - 1;
}

static void glx_vbuf_fill(uint32_t h, const float *v, uint32_t vbytes,
                          const void *idx, uint32_t ibytes)
{
    if (!vb_ok(h)) return;
    /* The stream buffer is refilled for nearly every draw; the rest hold
     * what a level draws every frame. */
    if (v) {
        glBindBuffer(GL_COPY_WRITE_BUFFER, g_vb[h - 1].vbo);
        glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)vbytes, v,
                     g_vb[h - 1].stream ? GL_STREAM_DRAW : GL_STATIC_DRAW);
    }
    if (idx) {
        if (!g_vb[h - 1].ibo) {
            glGenBuffers(1, &g_vb[h - 1].ibo);
            /* The index buffer is vertex-array state: attached once. */
            glBindVertexArray(g_vb[h - 1].vao);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_vb[h - 1].ibo);
        }
        glBindBuffer(GL_COPY_WRITE_BUFFER, g_vb[h - 1].ibo);
        glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)ibytes, idx,
                     g_vb[h - 1].stream ? GL_STREAM_DRAW : GL_STATIC_DRAW);
    }
    glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
}

static void glx_vbuf_bind(uint32_t h, uint32_t stride_floats, const int attr_at[16],
                          uint32_t const_mask, const float const_attr[16][4])
{
    uint32_t layout;
    if (!vb_ok(h)) return;
    layout = layout_of(stride_floats, attr_at);
    g_first = 0;
    glBindVertexArray(g_vb[h - 1].vao);
    if (!g_vb[h - 1].laid_out || g_vb[h - 1].layout != layout) {
        glBindBuffer(GL_ARRAY_BUFFER, g_vb[h - 1].vbo);
        set_pointers(stride_floats, attr_at);
        g_vb[h - 1].laid_out = 1;
        g_vb[h - 1].layout = layout;
    }
    set_consts(layout * 65599u + const_mask, const_mask, const_attr);
}

static void glx_draw_indexed(int prim, uint32_t count, int idx32);

static GLenum gl_prim_of(int p)
{
    switch (p) {
    case NV2A_PRIM_POINTS:         return GL_POINTS;
    case NV2A_PRIM_LINES:          return GL_LINES;
    case NV2A_PRIM_LINE_LOOP:      return GL_LINE_LOOP;
    case NV2A_PRIM_LINE_STRIP:     return GL_LINE_STRIP;
    case NV2A_PRIM_TRIANGLE_STRIP: return GL_TRIANGLE_STRIP;
    case NV2A_PRIM_TRIANGLE_FAN:   return GL_TRIANGLE_FAN;
    default:                       return GL_TRIANGLES;
    }
}

static void glx_draw(int prim, uint32_t count)
{
    glDrawArrays(gl_prim_of(prim), g_first, (GLsizei)count);
    g_dc.draws++;
    if (g_cur_rt) g_rt[g_cur_rt - 1].drawn = 1;
}

static void glx_draw_indexed(int prim, uint32_t count, int idx32)
{
    glDrawElements(gl_prim_of(prim), (GLsizei)count,
                   idx32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, (const void *)0);
    g_dc.draws++;
    if (g_cur_rt) g_rt[g_cur_rt - 1].drawn = 1;
}

/* ---- clears -------------------------------------------------------------- */

static void glx_clear(unsigned mask, const float rgba[4], float depth,
                      uint32_t stencil, const uint32_t rect[4])
{
    GLbitfield bits = 0;

    if (mask & 1u) {
        glClearColor(rgba[0], rgba[1], rgba[2], rgba[3]);
        /* The console's clear picks its channels from the CLEAR_SURFACE mask
         * and ignores COLOR_MASK; GL's honours the write mask. Force it on
         * for the clear and let the next draw re-apply the title's. */
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        g_last_cm_reset = 1;
        bits |= GL_COLOR_BUFFER_BIT;
    }
    if (mask & 2u) {
#if defined(NV2A_GLES)
        glClearDepthf(depth);
#else
        glClearDepth((double)depth);
#endif
        glDepthMask(GL_TRUE);
        g_last.depth_mask = -1;   /* the clear forced it; re-apply next draw */
        bits |= GL_DEPTH_BUFFER_BIT;
    }
    if (mask & 4u) {
        glClearStencil((GLint)(stencil & 0xFFu));
        glStencilMask(0xFFu);
        g_last_stencil_reset = 1; /* the write mask; re-apply next draw */
        bits |= GL_STENCIL_BUFFER_BIT;
    }
    if (!bits) return;

    /* A clear is bounded by the clear rectangle, not by the surface: titles
     * clear sub-rectangles constantly -- a letterbox bar, a panel behind some
     * text -- and ignoring the rectangle wipes the whole frame every time.
     * It arrives top-down; GL's scissor runs bottom-up. */
    if (rect && rt_ok(g_cur_rt)) {
        GLint ph = (GLint)g_rt[g_cur_rt - 1].ph;
        GLint x = (GLint)rect[0];
        GLint y = ph - (GLint)rect[3];
        GLsizei w = (GLsizei)rect[2] - (GLsizei)rect[0];
        GLsizei h = (GLsizei)rect[3] - (GLsizei)rect[1];
        if (y < 0) { h += y; y = 0; }
        glEnable(GL_SCISSOR_TEST);
        glScissor(x, y, w > 0 ? w : 0, h > 0 ? h : 0);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glClear(bits);
    glDisable(GL_SCISSOR_TEST);
    if (g_cur_rt) g_rt[g_cur_rt - 1].drawn = 1;
}

/* ---- the rest ------------------------------------------------------------ */

static int glx_init(void)
{
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glBindVertexArray(g_vao);
    glx_state_invalidate();
    /* AMD's driver on Mesa (radeonsi): the programs without the invariant
     * position, which has been found to do more harm than good there (not
     * measured here: no such GPU). Before the first program, which is the
     * last moment it can be decided. RECOMP_GL_INVARIANT=1 keeps it. */
    { const char *r = (const char *)glGetString(GL_RENDERER);
      if (r && strstr(r, "radeonsi") && !getenv("RECOMP_GL_INVARIANT")) {
          nv2a_vsh_glsl_invariant = 0;
          fprintf(stderr, "  [GL] %s: the vertex programs without the invariant position "
                          "(RECOMP_GL_INVARIANT=1 keeps it)\n", r);
      } }
    return 1;
}

/* The window is fed by nv2a_gl.c, which knows how the context was made. */
static void glx_present(uint32_t rt, uint32_t pw, uint32_t ph)
{
    (void)rt; (void)pw; (void)ph;
}

static void glx_report(void)
{
    if (ring_mode())
        fprintf(stderr, "  [GL] %lu small draws went through the ring in %lu frames; %lu frames found their "
                "part of it still in use, %lu draws found theirs full%s%s\n", g_ring.draws, g_ring.frames,
                g_ring.busy, g_ring.full, g_ring.why ? "; given up: " : "", g_ring.why ? g_ring.why : "");
    if (g_dc.on > 0) dc_report(&g_dc.a, stderr);
    if (g_copies)
        fprintf(stderr, "  [GL] %d copies of a surface sampled while drawn into\n", g_copies);
    if (g_resolves)
        fprintf(stderr, "  [GL] %d multisampled pictures resolved (%d samples a pixel at the end)\n",
                g_resolves, g_samples);
    if (nv2a_sc_is_open()) {
        int progs = 0, bins = 0, added = 0;
        nv2a_sc_stats(&progs, &bins, &added);
        fprintf(stderr, "  [SHADERS] programs asked for: %u built ahead (%u of them on loading screens, "
                "%.0f ms), %u from saved binaries%s, %u compiled then; %u binaries saved; on disk %d "
                "programs (%d new), %d binaries\n",
                g_cst.warm, g_cst.idle_built, g_cst.idle_ms, g_cst.bin,
                g_cst.bin_bad ? " (some refused: a driver update)" : "", g_cst.compiled,
                g_cst.saved, progs, added, bins);
    }
}

/* For nv2a_gl.c's GL-only paths (the SDL window's blit, the occlusion-query
 * probe): the framebuffer object behind a target, holding its picture --
 * resolved, when it is multisampled, which cannot be scaled into a window. */
unsigned nv2a_gfx_gl_fbo(uint32_t rt)
{
    if (!rt_ok(rt)) return 0;
    resolve(rt);
    return g_rt[rt - 1].fbo;
}

/* For the window's post pass (nv2a_post.c): the colour texture behind a
 * framebuffer object nv2a_gfx_gl_fbo() handed out, with its full size -- the
 * pass samples it in place of blitting it, and needs the size to sample only
 * the part the blit would have copied. 0 when the object is no target's. */
unsigned nv2a_gfx_gl_fbo_texture(unsigned fbo, uint32_t *pw, uint32_t *ph)
{
    int i;
    if (!fbo) return 0;
    for (i = 0; i < MAX_TARGETS; i++)
        if (g_rt[i].used && g_rt[i].fbo == (GLuint)fbo) {
            if (pw) *pw = g_rt[i].pw;
            if (ph) *ph = g_rt[i].ph;
            return g_rt[i].tex;
        }
    return 0;
}

/* ---- multisampling ------------------------------------------------------- */

static int glx_samples_max(void)
{
    GLint n = 1;
    glGetIntegerv(GL_MAX_SAMPLES, &n);
    return n > 1 ? (int)n : 1;
}

/*
 * Every target drawn with n samples a pixel from now on (1: none), between
 * frames. Each target's picture, depth and stencil is resolved into its own
 * framebuffer, its multisampled buffers are made again at the new count, and
 * what they held is copied back into every sample: through the single-sampled
 * framebuffer, because GL will not blit between two counts. A count the
 * device refuses for any target gives way to half of it, down to none.
 *
 * OpenGL ES will not blit into a multisampled framebuffer at all, so there
 * the count is only taken while there are no targets (at start).
 */
static int glx_samples(int n)
{
    const GLbitfield all = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
    int i, max = glx_samples_max();
    if (n > max) n = max;
    if (n < 1) n = 1;
    if (n == g_samples) return n;
#if defined(NV2A_GLES)
    for (i = 0; i < MAX_TARGETS; i++)
        if (g_rt[i].used) return g_samples;
#endif
    for (i = 0; i < MAX_TARGETS; i++)
        if (g_rt[i].msfbo) {
            blit(i, g_rt[i].msfbo, g_rt[i].fbo, all);
            ms_free(i);
        }
    for (; n > 1; n /= 2) {
        for (i = 0; i < MAX_TARGETS; i++)
            if (g_rt[i].used && !g_rt[i].flat && !ms_new(i, n)) break;
        if (i == MAX_TARGETS) break;
        fprintf(stderr, "  [GL] %d samples refused at %ux%u\n", n, g_rt[i].pw, g_rt[i].ph);
        for (i = 0; i < MAX_TARGETS; i++) ms_free(i);
    }
    for (i = 0; i < MAX_TARGETS; i++) {
        if (g_rt[i].msfbo) blit(i, g_rt[i].fbo, g_rt[i].msfbo, all);
        g_rt[i].drawn = 0;
    }
    if (rt_ok(g_cur_rt))
        glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    g_samples = n;
    return n;
}

/* ---- SMAA (nv2a_smaa.h) ----------------------------------------------------
 *
 * Three passes over the frame being shown, each one triangle over a target of
 * the frame's size: its edges into an RG8 image, the blending weights into an
 * RGBA8 one, and the frame blended by them into a target of this backend's
 * own, which the window then shows. The title's surfaces are untouched, and
 * so is everything it can observe; a multisampled frame is resolved first.
 * The pass leaves the backend as the next draw expects it, as target_fxaa did
 * in spriteice's fork: the program in use and the target being drawn into
 * bound again (with its viewport), and the state the front half gives every
 * draw set again in full (state_invalidate). Units 4 to 6 hold its textures;
 * the title's combiner stages sample 0 to 3 and nothing samples those.
 */
#define SMAA_UNIT 4
static struct {
    GLuint   prog[3];
    GLint    rt_loc[3];
    GLuint   vao;
    GLuint   area, search;              /* the look-up textures */
    GLuint   edges, edges_fbo;          /* pass 1's image */
    GLuint   weights, weights_fbo;      /* pass 2's */
    uint32_t out;                       /* the target pass 3 draws into */
    uint32_t w, h;
    int      bad;                       /* it would not build: frames as they are */
} g_sm;

static const char *const smaa_pass_name[3] = { "SMAA edges", "SMAA weights", "SMAA blend" };

static void smaa_sampler(GLuint prog, const char *name, int unit)
{
    GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0) glUniform1i(loc, unit);
}

/* A texture for SMAA, w x h, bound to the scratch unit. */
static GLuint smaa_tex(GLint ifmt, GLenum fmt, uint32_t w, uint32_t h, const void *px, GLint filter)
{
    GLuint t = 0;
    glGenTextures(1, &t);
    scratch_bind(t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, (GLsizei)w, (GLsizei)h, 0, fmt, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

/* The programs and the look-up textures, once. */
static int smaa_build(void)
{
    double t0 = glx_now_ms();
    int p;
    for (p = 0; p < 3; p++) {
        char *vs = nv2a_smaa_glsl_source(p, 0), *fs = nv2a_smaa_glsl_source(p, 1);
        g_sm.prog[p] = (vs && fs) ? glx_build(vs, fs, smaa_pass_name[p]) : 0;
        free(vs);
        free(fs);
        if (!g_sm.prog[p]) return 0;
        glUseProgram(g_sm.prog[p]);
        g_sm.rt_loc[p] = glGetUniformLocation(g_sm.prog[p], "smaaRt");
        smaa_sampler(g_sm.prog[p], "colorTex", SMAA_UNIT);
        smaa_sampler(g_sm.prog[p], "edgesTex", SMAA_UNIT);
        smaa_sampler(g_sm.prog[p], "areaTex", SMAA_UNIT + 1);
        smaa_sampler(g_sm.prog[p], "searchTex", SMAA_UNIT + 2);
        smaa_sampler(g_sm.prog[p], "blendTex", SMAA_UNIT + 1);
    }
    glGenVertexArrays(1, &g_sm.vao);
    g_sm.area = smaa_tex(GL_RG8, GL_RG, NV2A_SMAA_AREA_W, NV2A_SMAA_AREA_H,
                         nv2a_smaa_area(), GL_LINEAR);
    g_sm.search = smaa_tex(GL_R8, GL_RED, NV2A_SMAA_SEARCH_W, NV2A_SMAA_SEARCH_H,
                           nv2a_smaa_search(), GL_NEAREST);
    fprintf(stderr, "  [GL] SMAA: built in %.0f ms\n", glx_now_ms() - t0);
    return 1;
}

static void smaa_unsize(void)
{
    if (g_sm.edges_fbo)   glDeleteFramebuffers(1, &g_sm.edges_fbo);
    if (g_sm.weights_fbo) glDeleteFramebuffers(1, &g_sm.weights_fbo);
    if (g_sm.edges)       glDeleteTextures(1, &g_sm.edges);
    if (g_sm.weights)     glDeleteTextures(1, &g_sm.weights);
    glx_target_free(g_sm.out);
    g_sm.edges_fbo = g_sm.weights_fbo = g_sm.edges = g_sm.weights = 0;
    g_sm.out = 0;
    g_sm.w = g_sm.h = 0;
}

/* The two images and the target, at the frame's size. */
static int smaa_size(uint32_t pw, uint32_t ph)
{
    int ok;
    smaa_unsize();
    g_sm.edges = smaa_tex(GL_RG8, GL_RG, pw, ph, NULL, GL_LINEAR);
    g_sm.weights = smaa_tex(GL_RGBA8, GL_RGBA, pw, ph, NULL, GL_LINEAR);
    glGenFramebuffers(1, &g_sm.edges_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_sm.edges_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_sm.edges, 0);
    ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &g_sm.weights_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_sm.weights_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_sm.weights, 0);
    ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    /* Flat: one triangle over the whole of it gains nothing from samples. */
    g_sm.out = ok ? target_new(pw, ph, 1) : 0;
    if (rt_ok(g_cur_rt)) glBindFramebuffer(GL_FRAMEBUFFER, draw_fbo(g_cur_rt));
    if (!g_sm.out) { smaa_unsize(); return 0; }
    g_sm.w = pw; g_sm.h = ph;
    fprintf(stderr, "  [GL] SMAA: the frame shown at %ux%u\n", pw, ph);
    return 1;
}

static void smaa_bind(int unit, GLuint tex)
{
    glActiveTexture((GLenum)(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, tex);
}

static uint32_t glx_target_smaa(uint32_t h)
{
    uint32_t pw, ph;
    float rt[4];
    if (!rt_ok(h) || g_sm.bad) return h;
    pw = g_rt[h - 1].pw; ph = g_rt[h - 1].ph;
    if (!g_sm.prog[2] && !smaa_build()) {
        g_sm.bad = 1;
        fprintf(stderr, "  [GL] SMAA: no programs; frames are shown without it\n");
        glUseProgram(prog_ok(g_cur_prog) ? g_prog[g_cur_prog - 1].prog : 0);
        return h;
    }
    if ((g_sm.w != pw || g_sm.h != ph || !rt_ok(g_sm.out)) && !smaa_size(pw, ph)) {
        g_sm.bad = 1;
        fprintf(stderr, "  [GL] SMAA: no images at %ux%u; frames are shown without it\n", pw, ph);
        return h;
    }
    resolve(h);                     /* multisampled: its picture, up to date */
    rt[0] = 1.0f / (float)pw; rt[1] = 1.0f / (float)ph; rt[2] = (float)pw; rt[3] = (float)ph;

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(g_sm.vao);
    glViewport(0, 0, (GLsizei)pw, (GLsizei)ph);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    /* 1: the edges. A pixel without one is discarded: cleared first. */
    glBindFramebuffer(GL_FRAMEBUFFER, g_sm.edges_fbo);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(g_sm.prog[0]);
    glUniform4fv(g_sm.rt_loc[0], 1, rt);
    smaa_bind(SMAA_UNIT, g_rt[h - 1].tex);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    /* 2: the weights, only where there are edges; the rest stays 0. */
    glBindFramebuffer(GL_FRAMEBUFFER, g_sm.weights_fbo);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(g_sm.prog[1]);
    glUniform4fv(g_sm.rt_loc[1], 1, rt);
    smaa_bind(SMAA_UNIT, g_sm.edges);
    smaa_bind(SMAA_UNIT + 1, g_sm.area);
    smaa_bind(SMAA_UNIT + 2, g_sm.search);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    /* 3: the frame, blended by them, into the target that is shown. */
    glBindFramebuffer(GL_FRAMEBUFFER, g_rt[g_sm.out - 1].fbo);
    glUseProgram(g_sm.prog[2]);
    glUniform4fv(g_sm.rt_loc[2], 1, rt);
    smaa_bind(SMAA_UNIT, g_rt[h - 1].tex);
    smaa_bind(SMAA_UNIT + 1, g_sm.weights);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    /* Back as the title's next draw expects it: its program and target, and
     * the state it gives every draw set again in full. (Every draw binds its
     * own vertex array: vertices(), vbuf_bind().) */
    glActiveTexture(GL_TEXTURE0 + SCRATCH_UNIT);
    glUseProgram(prog_ok(g_cur_prog) ? g_prog[g_cur_prog - 1].prog : 0);
    glx_state_invalidate();
    if (rt_ok(g_cur_rt)) glx_target_bind(g_cur_rt);
    return g_sm.out;
}

/* ---- widescreen menus' side fill (nv2a_wide.h) ------------------------------
 *
 * A plain menu drawn in the 4:3 picture, shown on a wide frame: each side
 * takes the colours of one column just inside the picture's edge, and a
 * strip at the top left takes those of the row under it. OpenGL ES will not
 * blit a framebuffer onto itself, so the column or row is blitted out to a
 * scratch texture first -- between two different framebuffers, which it
 * will -- and drawn back, scissored to the pixels it covers. Desktop GL
 * takes the same road.
 */
static struct {
    GLuint   prog, vao;
    GLint    rect_loc, uv_loc, surf_loc;
    GLuint   tex, fbo;              /* 2 x ph: the left column, then the right */
    GLuint   row_tex, row_fbo;      /* pw x 1: the row under a strip */
    uint32_t pw, ph;                /* the raster size they were made for */
    int      bad;
} g_fill;

static const char *const fill_vsrc =
    NV2A_GLSL_VERSION
    "uniform vec4 fillRect;\n"     /* x0, y0, x1, y1, raster pixels */
    "uniform vec4 fillUv;\n"       /* u0, v0, u1, v1 */
    "uniform vec2 fillSurf;\n"     /* the raster's size */
    "out vec2 vUv;\n"
    "void main()\n"
    "{\n"
    "    vec2 t = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "    vec2 p = mix(fillRect.xy, fillRect.zw, t);\n"
    "    vUv = mix(fillUv.xy, fillUv.zw, t);\n"
    "    gl_Position = vec4(p * 2.0 / fillSurf - 1.0, 0.0, 1.0);\n"
    "}\n";
static const char *const fill_fsrc =
    NV2A_GLSL_VERSION
    "uniform sampler2D fillTex;\n"
    "in vec2 vUv;\n"
    "out vec4 fragColor;\n"
    "void main() { fragColor = texture(fillTex, vUv); }\n";

static int fill_build(void)
{
    GLint loc;
    g_fill.prog = glx_build(fill_vsrc, fill_fsrc, "the side fill");
    if (!g_fill.prog) return 0;
    g_fill.rect_loc = glGetUniformLocation(g_fill.prog, "fillRect");
    g_fill.uv_loc = glGetUniformLocation(g_fill.prog, "fillUv");
    g_fill.surf_loc = glGetUniformLocation(g_fill.prog, "fillSurf");
    loc = glGetUniformLocation(g_fill.prog, "fillTex");
    glUseProgram(g_fill.prog);
    if (loc >= 0) glUniform1i(loc, SCRATCH_UNIT);
    glUseProgram(prog_ok(g_cur_prog) ? g_prog[g_cur_prog - 1].prog : 0);
    glGenVertexArrays(1, &g_fill.vao);
    glGenTextures(1, &g_fill.tex);
    glGenFramebuffers(1, &g_fill.fbo);
    glGenTextures(1, &g_fill.row_tex);
    glGenFramebuffers(1, &g_fill.row_fbo);
    return 1;
}

/* One scratch image, w x h, on a framebuffer of its own. Nearest: what is
 * read back is one column or one row, never a mix with its neighbour. */
static void fill_image(GLuint tex, GLuint fbo, uint32_t w, uint32_t h)
{
    scratch_bind(tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
}

/* The program and the scratch images ready for target h, its picture
 * resolved, and the scissor off for the copies out of it. */
static int fill_ready(uint32_t h)
{
    uint32_t pw = g_rt[h - 1].pw, ph = g_rt[h - 1].ph;
    if (!g_fill.prog && !fill_build()) { g_fill.bad = 1; return 0; }
    if (g_fill.pw != pw || g_fill.ph != ph) {
        fill_image(g_fill.tex, g_fill.fbo, 2u, ph);
        fill_image(g_fill.row_tex, g_fill.row_fbo, pw, 1u);
        g_fill.pw = pw; g_fill.ph = ph;
    }
    resolve(h);                     /* multisampled: its picture, up to date */
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_rt[h - 1].fbo);
    return 1;
}

/* From here, draws from scratch image tex into target h's picture. */
static void fill_begin(uint32_t h, GLuint tex)
{
    float surf[2] = { (float)g_rt[h - 1].pw, (float)g_rt[h - 1].ph };
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(g_fill.vao);
    glBindFramebuffer(GL_FRAMEBUFFER, g_rt[h - 1].fbo);
    glViewport(0, 0, (GLsizei)g_rt[h - 1].pw, (GLsizei)g_rt[h - 1].ph);
    glUseProgram(g_fill.prog);
    glUniform2fv(g_fill.surf_loc, 1, surf);
    scratch_bind(tex);
}

/* The raster rectangle (x0, y0)-(x1, y1), GL's rows, painted from the
 * scratch image's (u0, v0)-(u1, v1). The triangle that covers it runs past
 * its right and its top, so the scissor is the rectangle's. */
static void fill_rect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                      float u0, float v0, float u1, float v1)
{
    float rect[4] = { (float)x0, (float)y0, (float)x1, (float)y1 };
    float uv[4] = { u0, v0, u1, v1 };
    if (x1 <= x0 || y1 <= y0) return;
    glScissor((GLint)x0, (GLint)y0, (GLsizei)(x1 - x0), (GLsizei)(y1 - y0));
    glUniform4fv(g_fill.rect_loc, 1, rect);
    glUniform4fv(g_fill.uv_loc, 1, uv);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* Back as the title's next draw expects it, as the SMAA pass leaves it. */
static void fill_end(void)
{
    glDisable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0 + SCRATCH_UNIT);
    glUseProgram(prog_ok(g_cur_prog) ? g_prog[g_cur_prog - 1].prog : 0);
    glx_state_invalidate();
    if (rt_ok(g_cur_rt)) glx_target_bind(g_cur_rt);
}

static void glx_fill_sides(uint32_t rt, uint32_t src_l, uint32_t src_r)
{
    uint32_t pw, ph;
    if (!rt_ok(rt) || g_fill.bad) return;
    pw = g_rt[rt - 1].pw; ph = g_rt[rt - 1].ph;
    if (!(0 < src_l && src_l < src_r && src_r + 1u < pw)) return;
    if (!fill_ready(rt)) return;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fill.fbo);
    glBlitFramebuffer((GLint)src_l, 0, (GLint)src_l + 1, (GLint)ph,
                      0, 0, 1, (GLint)ph, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBlitFramebuffer((GLint)src_r, 0, (GLint)src_r + 1, (GLint)ph,
                      1, 0, 2, (GLint)ph, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    fill_begin(rt, g_fill.tex);
    fill_rect(0, 0, src_l, ph, 0.25f, 0.0f, 0.25f, 1.0f);
    fill_rect(src_r + 1u, 0, pw, ph, 0.75f, 0.0f, 0.75f, 1.0f);
    fill_end();
}

/* rows and x1 count from the picture's top left; GL's rows from its bottom. */
static void glx_fill_strip(uint32_t rt, uint32_t x1, uint32_t rows)
{
    uint32_t pw, ph;
    GLint src;
    if (!rt_ok(rt) || g_fill.bad) return;
    pw = g_rt[rt - 1].pw; ph = g_rt[rt - 1].ph;
    if (!(0 < x1 && x1 < pw && 0 < rows && rows < ph)) return;
    if (!fill_ready(rt)) return;
    src = (GLint)(ph - 1u - rows);  /* the first row under the strip */
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_fill.row_fbo);
    glBlitFramebuffer(0, src, (GLint)x1, src + 1, 0, 0, (GLint)x1, 1,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    fill_begin(rt, g_fill.row_tex);
    fill_rect(0, ph - rows, x1, ph, 0.0f, 0.5f, (float)x1 / (float)pw, 0.5f);
    fill_end();
}

static const Nv2aGfx g_gl = {
    "opengl", NV2A_LANG_GLSL, 1,
    glx_init,
    glx_target_new, glx_target_free, glx_target_bind, glx_target_texture,
    glx_target_snapshot, glx_target_read, glx_target_read_depth,
    glx_tex_new, glx_tex_free, glx_tex_read,
    glx_prog_new, glx_prog_free, glx_prog_uses, glx_prog_use,
    glx_uniform_f, glx_uniform_i,
    glx_texture, glx_state, glx_state_invalidate,
    glx_vertices, glx_draw, glx_clear, glx_present, glx_report,
    glx_vbuf_new, glx_vbuf_free, glx_vbuf_fill, glx_vbuf_bind, glx_draw_indexed,
    glx_uniform_f_part,
    NULL,                       /* pipeline_ms: the link covers it */
    glx_cache_open, glx_cache_idle,
    glx_target_smaa,
    glx_samples_max, glx_samples,
    glx_zrev,
    NULL,                       /* gpu_ms */
    glx_tex_new_dxt,
    glx_fill_sides, glx_fill_strip,
};

const Nv2aGfx *nv2a_gfx_gl(void) { return &g_gl; }
