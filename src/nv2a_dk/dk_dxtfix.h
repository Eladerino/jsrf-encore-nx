/* The DXT edge fix (nv2a_dk.c, tex_get): BC1 art with transparent texels
 * re-encoded as BC3 so its edges do not darken under filtering.
 *
 * In BC1's three-colour mode a transparent texel decodes as black with
 * alpha 0, and bilinear filtering blends that black into the art beside
 * it: a dark fringe, visible once the picture is drawn above 640x480.
 * dk_bc1_to_bc3 gives each transparent texel the colour of the opaque
 * texels next to it and moves the transparency into BC3's own alpha
 * block, so the GPU still samples it natively, at twice the memory of
 * the BC1 it replaces. Blocks without transparency keep their colour
 * bits exactly where BC1's four-colour mode allows. */
#ifndef DK_DXTFIX_H
#define DK_DXTFIX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1 if any block of a w x h BC1 level has a transparent texel. */
int dk_bc1_has_transparency(const uint8_t *bc1, uint32_t w, uint32_t h);

/* Re-encode a w x h BC1 level into out, which holds twice the BC1
 * level's bytes. Returns 0 only when it cannot allocate its scratch. */
int dk_bc1_to_bc3(const uint8_t *bc1, uint32_t w, uint32_t h, uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif
