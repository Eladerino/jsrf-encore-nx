/*
 * The picture treatments on OpenGL and OpenGL ES: the Graphics page's
 * POST-PROCESSING rows (CRT FILTER, VIGNETTE, ANTI-ALIASING, SHARPEN), as
 * the Switch renderer draws them (nv2a_dk.c, post_present), for the windows
 * this backend presents into -- Android's above all.
 *
 * The pass replaces the window's blit: where sdl_present() would copy the
 * finished frame into the window, the pass draws it there through a shader,
 * sampling the frame and shading it on the way, into the same letterboxed
 * rectangle. Everything drawn after it -- the frame rate, the menu -- stays
 * clean. All four steps at 0 and the blit runs exactly as it always did.
 *
 * Written for phone drivers rather than ported as is. The Switch shaders are
 * GLSL 4.60 with binding layouts and a uniform block; under GLSL ES 3.00 that
 * either does not compile or reads a block nothing was bound to (all zeros:
 * a black frame). Here the shaders are GLSL ES 3.00 to the letter: plain
 * uniforms, explicit-LOD fetches, a sampler of the pass's own, no vertex
 * buffers. Every piece of GL state the draw needs is set, and everything it
 * changes is put back. And before the first frame is drawn through it, the
 * pass draws a grey test card into a little image of its own and reads it
 * back: a driver that turns that black, or fails to build the shaders, never
 * gets the window -- the blit carries on and the log says why.
 */
#ifndef NV2A_POST_H
#define NV2A_POST_H

#ifdef __cplusplus
extern "C" {
#endif

/* The steps, as the menu rows and options.txt know them: CRT FILTER and
 * VIGNETTE 0..4, ANTI-ALIASING 0..1, SHARPEN 0..3. Read from the environment
 * at first use (RECOMP_DK_POST_CRT, RECOMP_DK_POST_VIGNETTE,
 * RECOMP_DK_POST_AA, RECOMP_DK_POST_SHARPEN -- the Switch build's names, so
 * one options.txt serves both), then set live; the next frame shows it. */
int  nv2a_post_crt(void);
int  nv2a_post_vig(void);
int  nv2a_post_aa(void);
int  nv2a_post_sharp(void);
void nv2a_post_set_crt(int step);
void nv2a_post_set_vig(int step);
void nv2a_post_set_aa(int step);
void nv2a_post_set_sharp(int step);

/* 1 when the pass is usable on this device (or not yet tried), 0 once it has
 * been turned away -- the menu can say so beside the rows. */
int  nv2a_post_ok(void);

/* Draw the frame through the pass into the framebuffer bound for drawing
 * (the window's): the source is the framebuffer object src_fbo, of which the
 * sw x sh corner is the picture; the destination is the rectangle dx,dy
 * dw x dh, in window pixels from the bottom left, of a ww x wh window.
 * Returns 1 when drawn; 0 when every step is off or the pass cannot run, and
 * the caller blits as before. The GL context must be current; the viewport,
 * scissor and framebuffer bindings are the caller's to restore. */
int  nv2a_post_present(unsigned src_fbo, int sw, int sh,
                       int dx, int dy, int dw, int dh, int ww, int wh);

#ifdef __cplusplus
}
#endif

#endif /* NV2A_POST_H */
