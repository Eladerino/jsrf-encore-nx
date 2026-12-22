/*
 * The picture treatments on OpenGL and OpenGL ES: see nv2a_post.h.
 *
 * The looks are the Switch renderer's (nv2a_dk.c): the same step tables, the
 * same maths, so a step reads the same on a phone as on the Switch. What is
 * different is everything around the maths. A phone's driver is strict where
 * a desktop's forgives, and the ways a pass like this goes black on one are
 * few and known; each has its answer here:
 *
 *   - Shaders a GLSL ES 3.00 compiler refuses (binding layouts, locations on
 *     varyings, a missing precision): the shaders are GLSL ES 3.00, version
 *     line and all, which every ES 3.x device must take.
 *   - A uniform block nothing is bound to, read as zeros (brightness 0):
 *     plain uniforms, set with glUniform every frame.
 *   - A texture the unit cannot sample -- a sampler object with a mipmap
 *     filter left on the unit, a texture parameter not meant for this: the
 *     pass binds a sampler of its own (linear, clamped, no mipmaps) on a unit
 *     nothing else uses, and fetches at an explicit level 0.
 *   - The draw state a blit ignores and a draw does not: depth and stencil
 *     tests against a window depth buffer whose contents after a swap are
 *     undefined on a tiled GPU, blending, culling, rasterizer discard,
 *     coverage: all off for the draw, all put back after.
 *   - Vertex arrays: none. The triangle is made from gl_VertexID, in a vertex
 *     array object of the pass's own.
 *
 * And then the check that covers what is not on that list: before its first
 * frame the pass draws a test card into a little image of its own and reads
 * it back. Anything but the grey it should be, or any GL error, and the pass
 * stands down for the session with a line in the log; the window gets the
 * blit, never a black frame.
 */
#include "nv2a_post.h"

#define GL_GLEXT_PROTOTYPES 1
#if defined(NV2A_GLES)
#  undef GL_GLEXT_PROTOTYPES
#  include <GLES3/gl3.h>
#elif defined(NV2A_GL_USE_CGL) || (defined(NV2A_GL_USE_SDL) && defined(__APPLE__))
#  include <OpenGL/gl3.h>
#elif defined(_WIN32)
#  include <epoxy/gl.h>
#else
#  include <GL/gl.h>
#  include <GL/glext.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned nv2a_gfx_gl_fbo_texture(unsigned fbo, uint32_t *pw, uint32_t *ph);   /* nv2a_gfx_gl.c */

/* ---- the steps ----------------------------------------------------------- */

static int s_crt = -1, s_vig = -1, s_aa = -1, s_sharp = -1;

/* D4: BRIGHTNESS and the game's gamma ramp, pushed from
 * port/recomp_manual.c (weak, like the menu's doors: absent means
 * 1.00 and the identity ramp, and the pass is skipped exactly as
 * before). u_grade.z carries the curve's exponent (0 = no curve),
 * u_grade.w the ramp switch; the ramp itself rides a 256x1 table
 * texture on unit 9, re-uploaded when its version changes. */
__attribute__((weak)) float    encore_brightness_value(void);
__attribute__((weak)) int      encore_game_ramp_identity(void);
__attribute__((weak)) unsigned encore_game_ramp_version(void);
__attribute__((weak)) void     encore_game_ramp_copy(uint8_t out[768]);

static int step_env(const char *var, int max)
{
    const char *e = getenv(var);
    int v = e ? atoi(e) : 0;
    return v < 0 ? 0 : v > max ? max : v;
}
static int step_clamp(int v, int max) { return v < 0 ? 0 : v > max ? max : v; }

int nv2a_post_crt(void)
{
    if (s_crt < 0) s_crt = step_env("RECOMP_DK_POST_CRT", 4);
    return s_crt;
}
int nv2a_post_vig(void)
{
    if (s_vig < 0) s_vig = step_env("RECOMP_DK_POST_VIGNETTE", 4);
    return s_vig;
}
int nv2a_post_aa(void)
{
    if (s_aa < 0) s_aa = step_env("RECOMP_DK_POST_AA", 1);
    return s_aa;
}
int nv2a_post_sharp(void)
{
    if (s_sharp < 0) s_sharp = step_env("RECOMP_DK_POST_SHARPEN", 3);
    return s_sharp;
}
void nv2a_post_set_crt(int step)   { s_crt = step_clamp(step, 4); }
void nv2a_post_set_vig(int step)   { s_vig = step_clamp(step, 4); }
void nv2a_post_set_aa(int step)    { s_aa = step_clamp(step, 1); }
void nv2a_post_set_sharp(int step) { s_sharp = step_clamp(step, 3); }

/* The Switch renderer's tables (nv2a_dk.c, POSTPASS-DIAGNOSIS rebalance),
 * kept equal to them: a step is meant to look the same everywhere. */
static const float k_crt[5][3] = {      /* scanline depth, grille, brightness */
    { 0.00f, 0.000f, 1.00f }, { 0.38f, 0.025f, 1.22f }, { 0.55f, 0.04f, 1.25f },
    { 0.70f, 0.06f, 1.32f }, { 0.85f, 0.09f, 1.38f },
};
static const float k_grade[5][2] = {    /* saturation, contrast, by CRT step */
    { 1.00f, 1.00f }, { 1.16f, 1.06f }, { 1.28f, 1.10f },
    { 1.36f, 1.13f }, { 1.45f, 1.16f },
};
static const float k_sharp[4] = { 0.00f, 0.35f, 0.65f, 1.00f };
static const float k_vig[5] = { 1.00f, 0.82f, 0.64f, 0.42f, 0.18f };
#define VIG_EXP 2.6f
#define VIG_RAD 0.90f

/* ---- the shaders --------------------------------------------------------- */

/* GLSL ES 3.00 on every OpenGL ES device (3.0, 3.1 and 3.2 all take it);
 * GLSL 3.30 on desktop OpenGL, where the bodies below mean the same. */
#if defined(NV2A_GLES)
#  define POST_HEAD "#version 300 es\n"                                       \
    "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\n"
#else
#  define POST_HEAD "#version 330 core\n"
#endif

/* One triangle over the whole viewport (which is the frame's rectangle in
 * the window), from the vertex number alone. The picture's coordinates run
 * 0..1 over the rectangle, scaled to the part of the texture that is the
 * picture; row 0 of the texture at the bottom, as the blit puts it. */
static const char k_vs[] =
    "uniform vec4 u_uvs;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
    "    v_uv = (p * 0.5 + 0.5) * u_uvs.xy;\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n";

/* The Switch's fragment shader, step for step (nv2a_dk.c, kPostFsGlsl),
 * with:
 *   - the frame pixel for the raster maths from gl_FragCoord, measured from
 *     the rectangle's top left as on the Switch (u_dst.y is the rectangle's
 *     top edge in window coordinates, which count from the bottom);
 *   - every fetch at level 0, so nothing rests on derivatives inside the
 *     anti-aliasing's per-pixel branch, and held inside the picture's own
 *     texels, so that where the texture is larger than the picture nothing
 *     from beyond its edge is filtered in;
 *   - the effects at 0 skipped rather than run as identities, and the
 *     vignette's distance kept off 0, where pow() may not be defined. */
static const char k_fs[] =
    "uniform sampler2D u_image;\n"
    "uniform sampler2D u_lut;\n"     /* D4: the game ramp, 256x1 */
    "uniform vec4 u_dst;\n"     /* x0, top edge, w, h: window pixels */
    "uniform vec4 u_crt;\n"     /* scanline period, depth, grille, brightness */
    "uniform vec4 u_vig;\n"     /* corner value, exponent, radius, - */
    "uniform vec4 u_grade;\n"   /* saturation, contrast, -, - */
    "uniform vec4 u_fx;\n"      /* texel w, texel h, anti-aliasing, sharpen dose */
    "uniform vec4 u_clamp;\n"   /* the picture's first and last texel centres */
    "in vec2 v_uv;\n"
    "out vec4 o_color;\n"
    "const vec3 k_luma = vec3(0.299, 0.587, 0.114);\n"
    "vec3 tap(vec2 uv) { return textureLod(u_image, clamp(uv, u_clamp.xy, u_clamp.zw), 0.0).rgb; }\n"
    "void main() {\n"
    "    vec3 c = tap(v_uv);\n"
    "    if (u_fx.z > 0.5 || u_fx.w > 0.0) {\n"
    "        vec3 tNW = tap(v_uv + vec2(-u_fx.x, -u_fx.y));\n"
    "        vec3 tNE = tap(v_uv + vec2( u_fx.x, -u_fx.y));\n"
    "        vec3 tSW = tap(v_uv + vec2(-u_fx.x,  u_fx.y));\n"
    "        vec3 tSE = tap(v_uv + vec2( u_fx.x,  u_fx.y));\n"
    "        if (u_fx.z > 0.5) {\n"
    "            float lNW = dot(tNW, k_luma);\n"
    "            float lNE = dot(tNE, k_luma);\n"
    "            float lSW = dot(tSW, k_luma);\n"
    "            float lSE = dot(tSE, k_luma);\n"
    "            float lM  = dot(c,   k_luma);\n"
    "            float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));\n"
    "            float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));\n"
    "            if (lMax - lMin > max(0.03125, lMax * 0.125)) {\n"
    "                vec2 dir;\n"
    "                dir.x = -((lNW + lNE) - (lSW + lSE));\n"
    "                dir.y =  ((lNW + lSW) - (lNE + lSE));\n"
    "                float dirReduce = max((lNW + lNE + lSW + lSE) * (0.25 * 0.125), 1.0 / 128.0);\n"
    "                float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);\n"
    "                dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u_fx.xy;\n"
    "                vec3 rgbA = 0.5 * (tap(v_uv + dir * (1.0 / 3.0 - 0.5)) +\n"
    "                                   tap(v_uv + dir * (2.0 / 3.0 - 0.5)));\n"
    "                vec3 rgbB = rgbA * 0.5 + 0.25 * (tap(v_uv + dir * -0.5) +\n"
    "                                                 tap(v_uv + dir * 0.5));\n"
    "                float lB = dot(rgbB, k_luma);\n"
    "                c = (lB < lMin || lB > lMax) ? rgbA : rgbB;\n"
    "            }\n"
    "        }\n"
    "        if (u_fx.w > 0.0) {\n"
    "            vec3 blur = 0.25 * (tNW + tNE + tSW + tSE);\n"
    "            c = clamp(c + u_fx.w * (c - blur), 0.0, 1.0);\n"
    "        }\n"
    "    }\n"
    "    vec2 lp = vec2(gl_FragCoord.x - u_dst.x, u_dst.y - gl_FragCoord.y);\n"
    "    if (u_crt.y > 0.0 || u_crt.z > 0.0) {\n"
    "        float scan = 1.0 - u_crt.y * step(1.0 - 1.0 / u_crt.x, fract(lp.y / u_crt.x));\n"
    "        vec3 grille = vec3(1.0 - u_crt.z);\n"
    "        float gph = mod(lp.x, 3.0);\n"
    "        if (gph < 1.0) grille.r = 1.0 + 2.0 * u_crt.z;\n"
    "        else if (gph < 2.0) grille.g = 1.0 + 2.0 * u_crt.z;\n"
    "        else grille.b = 1.0 + 2.0 * u_crt.z;\n"
    "        c *= scan * grille * u_crt.w;\n"
    "        float lum = dot(c, k_luma);\n"
    "        c = mix(vec3(lum), c, u_grade.x);\n"
    "        c = (c - 0.5) * u_grade.y + 0.5;\n"
    "    }\n"
    "    if (u_vig.x < 1.0) {\n"
    "        vec2 q = (lp - 0.5 * u_dst.zw) / (u_dst.zw * u_vig.z);\n"
    "        float r = clamp(length(q), 0.0001, 1.0);\n"
    "        c *= 1.0 - (1.0 - u_vig.x) * pow(r, u_vig.y);\n"
    "    }\n"
    "    if (u_grade.w > 0.5) {\n"
    "        vec3 lc;\n"
    "        lc.r = texture(u_lut, vec2(c.r, 0.5)).r;\n"
    "        lc.g = texture(u_lut, vec2(c.g, 0.5)).g;\n"
    "        lc.b = texture(u_lut, vec2(c.b, 0.5)).b;\n"
    "        c = lc;\n"
    "    }\n"
    "    if (u_grade.z != 0.0) c = pow(max(c, vec3(0.0)), vec3(u_grade.z));\n"
    "    o_color = vec4(clamp(c, 0.0, 1.0), 1.0);\n"
    "}\n";

/* The texture unit the pass samples on: past the title's four stages, the
 * renderer's scratch unit (7) and SMAA's (4..6), and inside the sixteen
 * every OpenGL ES 3.0 and OpenGL 3.3 device has for a fragment shader. */
#define POST_UNIT 8
#define POST_LUT_UNIT 9   /* D4: the gamma ramp table */

static int    s_state;          /* 0 not tried, 1 ready, -1 stood down for the session */
static GLuint s_prog, s_vao, s_smp;
static GLint  s_loc_uvs, s_loc_dst, s_loc_crt, s_loc_vig, s_loc_grade, s_loc_fx, s_loc_clamp;
static GLuint s_lut_tex, s_lut_smp;   /* D4: the ramp table's texture and sampler */

int nv2a_post_ok(void) { return s_state >= 0; }

static GLuint post_compile(GLenum stage, const char *body, const char *what)
{
    const char *src[2];
    GLuint s = glCreateShader(stage);
    GLint ok = 0;
    if (!s) return 0;
    src[0] = POST_HEAD;
    src[1] = body;
    glShaderSource(s, 2, src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetShaderInfoLog(s, (GLsizei)sizeof log, &n, log);
        fprintf(stderr, "  [GL] post pass: the %s shader did not compile:\n%.*s\n",
                what, (int)n, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static int post_build(void)
{
    GLuint vs, fs;
    GLint ok = 0, cur = 0;
    vs = post_compile(GL_VERTEX_SHADER, k_vs, "vertex");
    if (!vs) return 0;
    fs = post_compile(GL_FRAGMENT_SHADER, k_fs, "fragment");
    if (!fs) { glDeleteShader(vs); return 0; }
    s_prog = glCreateProgram();
    glAttachShader(s_prog, vs);
    glAttachShader(s_prog, fs);
    glLinkProgram(s_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGetProgramiv(s_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        GLsizei n = 0;
        glGetProgramInfoLog(s_prog, (GLsizei)sizeof log, &n, log);
        fprintf(stderr, "  [GL] post pass: the shaders did not link:\n%.*s\n", (int)n, log);
        glDeleteProgram(s_prog);
        s_prog = 0;
        return 0;
    }
    s_loc_uvs   = glGetUniformLocation(s_prog, "u_uvs");
    s_loc_dst   = glGetUniformLocation(s_prog, "u_dst");
    s_loc_crt   = glGetUniformLocation(s_prog, "u_crt");
    s_loc_vig   = glGetUniformLocation(s_prog, "u_vig");
    s_loc_grade = glGetUniformLocation(s_prog, "u_grade");
    s_loc_fx    = glGetUniformLocation(s_prog, "u_fx");
    s_loc_clamp = glGetUniformLocation(s_prog, "u_clamp");
    glGetIntegerv(GL_CURRENT_PROGRAM, &cur);
    glUseProgram(s_prog);
    glUniform1i(glGetUniformLocation(s_prog, "u_image"), POST_UNIT);
    glUniform1i(glGetUniformLocation(s_prog, "u_lut"), POST_LUT_UNIT);
    glUseProgram((GLuint)cur);

    glGenTextures(1, &s_lut_tex);
    glGenSamplers(1, &s_lut_smp);
    glSamplerParameteri(s_lut_smp, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(s_lut_smp, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(s_lut_smp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s_lut_smp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenVertexArrays(1, &s_vao);
    glGenSamplers(1, &s_smp);
    glSamplerParameteri(s_smp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(s_smp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(s_smp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s_smp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(s_smp, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    return s_vao && s_smp;
}

/* ---- the state around the draw ------------------------------------------ */

/* The switches a draw obeys and a blit does not. */
static const GLenum k_caps[] = {
    GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE, GL_RASTERIZER_DISCARD,
    GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE, GL_POLYGON_OFFSET_FILL,
};
#define N_CAPS ((int)(sizeof k_caps / sizeof k_caps[0]))

typedef struct {
    GLint prog, vao, active, tex, smp;
    GLboolean cap[N_CAPS];
} PostSaved;

static void state_save(PostSaved *sv)
{
    int i;
    glGetIntegerv(GL_CURRENT_PROGRAM, &sv->prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &sv->vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &sv->active);
    glActiveTexture(GL_TEXTURE0 + POST_UNIT);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &sv->tex);
    glGetIntegerv(GL_SAMPLER_BINDING, &sv->smp);
    for (i = 0; i < N_CAPS; i++) {
        sv->cap[i] = glIsEnabled(k_caps[i]);
        if (sv->cap[i]) glDisable(k_caps[i]);
    }
}

static void state_restore(const PostSaved *sv)
{
    int i;
    for (i = 0; i < N_CAPS; i++) if (sv->cap[i]) glEnable(k_caps[i]);
    glActiveTexture(GL_TEXTURE0 + POST_UNIT);
    glBindSampler(POST_UNIT, (GLuint)sv->smp);
    glBindTexture(GL_TEXTURE_2D, (GLuint)sv->tex);
    glActiveTexture((GLenum)sv->active);
    glBindVertexArray((GLuint)sv->vao);
    glUseProgram((GLuint)sv->prog);
}

/* One draw of the pass into the framebuffer bound for drawing: tex, of which
 * the part u x v (0..1) is the picture, texels tw x th; the rectangle in the
 * target, from its bottom left; the scanline period in target pixels. */
static void post_draw(GLuint tex, float u, float v, float tw, float th,
                      int dx, int dy, int dw, int dh, float period,
                      int crt, int vig, int aa, int sharp,
                      float bexp, const uint8_t *ramp)
{
    glViewport(dx, dy, dw, dh);
    glUseProgram(s_prog);
    glUniform4f(s_loc_uvs, u, v, 0.0f, 0.0f);
    glUniform4f(s_loc_dst, (float)dx, (float)(dy + dh), (float)dw, (float)dh);
    glUniform4f(s_loc_crt, period, k_crt[crt][0], k_crt[crt][1], k_crt[crt][2]);
    glUniform4f(s_loc_vig, k_vig[vig], VIG_EXP, VIG_RAD, 0.0f);
    glUniform4f(s_loc_grade, k_grade[crt][0], k_grade[crt][1], bexp, ramp ? 1.0f : 0.0f);
    glUniform4f(s_loc_fx, 1.0f / tw, 1.0f / th, aa ? 1.0f : 0.0f, k_sharp[sharp]);
    glUniform4f(s_loc_clamp, 0.5f / tw, 0.5f / th, u - 0.5f / tw, v - 0.5f / th);
    if (ramp) {   /* D4: a fresh game ramp for the table texture */
        uint8_t rgba[256 * 4];
        int i;
        for (i = 0; i < 256; i++) {
            rgba[i * 4 + 0] = ramp[i];
            rgba[i * 4 + 1] = ramp[256 + i];
            rgba[i * 4 + 2] = ramp[512 + i];
            rgba[i * 4 + 3] = 255;
        }
        glActiveTexture(GL_TEXTURE0 + POST_LUT_UNIT);
        glBindTexture(GL_TEXTURE_2D, s_lut_tex);
        glBindSampler(POST_LUT_UNIT, s_lut_smp);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 1, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, rgba);
    }
    glBindVertexArray(s_vao);
    glActiveTexture(GL_TEXTURE0 + POST_UNIT);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindSampler(POST_UNIT, s_smp);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* ---- the test card ------------------------------------------------------- */

/* An 8x8 card, its left half a dark grey and its right half a light one --
 * an edge for the anti-aliasing to find -- drawn through the pass with every
 * effect on at its first step into a second 8x8 image, and read back. The
 * card averages 0.5; through those steps the average comes back near 0.47
 * (scanlines darken, the CRT's brightness gives most of it back, the
 * vignette takes a little at the corners). Black, white or an error is a
 * driver this pass cannot trust. Called inside the pass's saved state. */
#define CARD 8
static int post_probe(char *why, size_t why_n)
{
    GLuint tex[2] = { 0, 0 }, fbo[2] = { 0, 0 };
    GLint rfb = 0, dfb = 0, pack_buf = 0, unpack_buf = 0;
    GLint pk_align = 4, pk_row = 0, pk_rows = 0, pk_pix = 0;
    GLint sbox[4];
    GLfloat clear[4];
    GLboolean sc;
    GLenum err, first_err = GL_NO_ERROR;
    unsigned char px[CARD * CARD * 4];
    long sum = 0;
    int i, ok = 1, a_ok = 1;

    while ((err = glGetError()) != GL_NO_ERROR)
        fprintf(stderr, "  [GL] post pass: GL error 0x%04x pending before the test card\n", (unsigned)err);

    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack_buf);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack_buf);
    glGetIntegerv(GL_PACK_ALIGNMENT, &pk_align);
    glGetIntegerv(GL_PACK_ROW_LENGTH, &pk_row);
    glGetIntegerv(GL_PACK_SKIP_ROWS, &pk_rows);
    glGetIntegerv(GL_PACK_SKIP_PIXELS, &pk_pix);
    glGetIntegerv(GL_SCISSOR_BOX, sbox);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    sc = glIsEnabled(GL_SCISSOR_TEST);

    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_PACK_SKIP_ROWS, 0);
    glPixelStorei(GL_PACK_SKIP_PIXELS, 0);

    glGenTextures(2, tex);
    glGenFramebuffers(2, fbo);
    glActiveTexture(GL_TEXTURE0 + POST_UNIT);
    for (i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, CARD, CARD, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            snprintf(why, why_n, "its test image is incomplete");
            ok = 0;
        }
    }
    if (ok) {
        /* The card: two clears, the second confined to the right half. */
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
        glViewport(0, 0, CARD, CARD);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.3f, 0.3f, 0.3f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        glScissor(CARD / 2, 0, CARD / 2, CARD);
        glClearColor(0.7f, 0.7f, 0.7f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        /* Through the pass, every effect at step 1, the scanline period
         * the Switch uses at 720 lines. */
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
        post_draw(tex[0], 1.0f, 1.0f, (float)CARD, (float)CARD,
                  0, 0, CARD, CARD, 2.0f, 1, 1, 1, 1, 0.0f, NULL);
        glReadPixels(0, 0, CARD, CARD, GL_RGBA, GL_UNSIGNED_BYTE, px);
        while ((err = glGetError()) != GL_NO_ERROR)
            if (first_err == GL_NO_ERROR) first_err = err;
        for (i = 0; i < CARD * CARD; i++) {
            sum += px[i * 4 + 0] + px[i * 4 + 1] + px[i * 4 + 2];
            if (px[i * 4 + 3] != 255) a_ok = 0;
        }
        sum /= CARD * CARD * 3;
        if (first_err != GL_NO_ERROR) {
            snprintf(why, why_n, "GL error 0x%04x drawing its test card", (unsigned)first_err);
            ok = 0;
        } else if (sum < 40 || sum > 215 || !a_ok) {
            snprintf(why, why_n, "its test card came back %s (average %ld of 255, expected about 120)",
                     sum < 40 ? "black" : sum > 215 ? "white" : "without its alpha", sum);
            ok = 0;
        } else
            snprintf(why, why_n, "test card average %ld of 255", sum);
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)rfb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)dfb);
    glDeleteFramebuffers(2, fbo);
    glDeleteTextures(2, tex);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack_buf);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack_buf);
    glPixelStorei(GL_PACK_ALIGNMENT, pk_align);
    glPixelStorei(GL_PACK_ROW_LENGTH, pk_row);
    glPixelStorei(GL_PACK_SKIP_ROWS, pk_rows);
    glPixelStorei(GL_PACK_SKIP_PIXELS, pk_pix);
    glScissor(sbox[0], sbox[1], sbox[2], sbox[3]);
    if (sc) glEnable(GL_SCISSOR_TEST);
    glClearColor(clear[0], clear[1], clear[2], clear[3]);
    return ok;
}

/* ---- the pass ------------------------------------------------------------ */

static void stand_down(const char *why)
{
    s_state = -1;
    fprintf(stderr, "  [GL] post pass: %s; the picture is shown without it\n", why);
}

int nv2a_post_present(unsigned src_fbo, int sw, int sh,
                      int dx, int dy, int dw, int dh, int ww, int wh)
{
    int crt = nv2a_post_crt(), vig = nv2a_post_vig();
    int aa = nv2a_post_aa(), sharp = nv2a_post_sharp();
    uint32_t tw = 0, th = 0;
    GLuint tex;
    PostSaved sv;
    float period;
    (void)ww;

    /* D4: the pass also runs for BRIGHTNESS alone, or for a
     * captured game ramp that is not the identity. At 1.00 with an
     * identity ramp -- the default -- it is skipped entirely,
     * exactly as before. */
    float bright = encore_brightness_value ? encore_brightness_value() : 1.0f;
    int ramp_ident = encore_game_ramp_identity ? encore_game_ramp_identity() : 1;
    static unsigned s_lut_ver;
    static uint8_t s_ramp[768];
    const uint8_t *ramp = NULL;
    if (!crt && !vig && !aa && !sharp && bright == 1.0f && ramp_ident) return 0;
    if (!ramp_ident && encore_game_ramp_copy && encore_game_ramp_version) {
        unsigned v = encore_game_ramp_version();
        if (v != s_lut_ver) { encore_game_ramp_copy(s_ramp); ramp = s_ramp; s_lut_ver = v; }
    }
    if (s_state < 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return 0;
    if (s_state == 0) {
        const char *e = getenv("RECOMP_GL_POST");
        if (e && e[0] == '0') { stand_down("off (RECOMP_GL_POST=0)"); return 0; }
    }
    tex = nv2a_gfx_gl_fbo_texture(src_fbo, &tw, &th);
    if (!tex || tw < (uint32_t)sw || th < (uint32_t)sh) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "  [GL] post pass: the frame (framebuffer %u) has no texture to sample; "
                    "shown without it\n", src_fbo);
        }
        return 0;
    }

    state_save(&sv);
    if (s_state == 0) {
        char why[160] = "";
        const char *r = (const char *)glGetString(GL_RENDERER);
        const char *ver = (const char *)glGetString(GL_VERSION);
        fprintf(stderr, "  [GL] post pass: first use, on %s (%s)\n",
                r ? r : "an unnamed device", ver ? ver : "no version");
        if (!post_build()) {
            state_restore(&sv);
            stand_down("its shaders could not be built");
            return 0;
        }
        if (getenv("RECOMP_GL_POST_PROBE") && getenv("RECOMP_GL_POST_PROBE")[0] == '0')
            snprintf(why, sizeof why, "test card skipped (RECOMP_GL_POST_PROBE=0)");
        else if (!post_probe(why, sizeof why)) {
            state_restore(&sv);
            stand_down(why);
            return 0;
        }
        s_state = 1;
        fprintf(stderr, "  [GL] post pass ready (%s): CRT FILTER, VIGNETTE, ANTI-ALIASING, SHARPEN\n", why);
    }

    /* The scanline period in window pixels, scaled with the window's height
     * as the Switch scales it with its screen's (2 at 720 lines, 3 at 1080),
     * and never under 2, below which a scanline is no longer a line. */
    period = 2.0f * (float)wh / 720.0f;
    if (period < 2.0f) period = 2.0f;
    post_draw(tex, (float)sw / (float)tw, (float)sh / (float)th, (float)tw, (float)th,
              dx, dy, dw, dh, period, crt, vig, aa, sharp,
              bright != 1.0f ? 1.0f / bright : 0.0f, ramp);
    state_restore(&sv);

    { static int last = -1, said;
      int now = crt | vig << 4 | aa << 8 | sharp << 12;
      if (now != last && said < 16) {
          said++;
          fprintf(stderr, "  [GL] post pass: CRT %d, VIGNETTE %d, ANTI-ALIASING %d, SHARPEN %d "
                  "(%dx%d frame into %dx%d)\n", crt, vig, aa, sharp, sw, sh, dw, dh);
      }
      last = now; }
    return 1;
}
