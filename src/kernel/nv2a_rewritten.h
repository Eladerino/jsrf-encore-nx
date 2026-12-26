/* nv2a_rewritten.h -- the port's own code changed a texture in place.
 *
 * A renderer keeps a texture it has uploaded and notices a change by looking
 * at a sample of its bytes: 64 of them (nv2a_gl.c) or about 250 words
 * (nv2a_dk.c). A small change in a big picture can fall between the samples.
 * Code that writes a texture's guest memory itself says so here, after the
 * bytes are in place, and the renderer makes what covers them again once the
 * frame it is on has ended.
 *
 * One thread posts (the game's) and one takes (the renderer's or the
 * executor's). A post with no room left becomes one for all of memory. */
#ifndef NV2A_REWRITTEN_H
#define NV2A_REWRITTEN_H

#include <stdint.h>

void nv2a_rewritten_post(uint32_t va, uint32_t bytes);
/* The next range posted, oldest first; 0 when there is none. */
int  nv2a_rewritten_take(uint32_t *va, uint32_t *bytes);

#endif
