/* dk_ws_keep.h -- true wide's stencil keep rule (nv2a_dk.c, ws_squeeze_set),
 * kept apart from the renderer so a host test can hold it
 * (tests/ws_stencil_keep).
 *
 * True wide squeezes every 640x480 draw by k about the centre and present()
 * stretches the frame back by 1/k, so a draw left at k = 1 shows 1/k times
 * further from the centre than the world it belongs to: right at the centre,
 * wrong toward the edges, sliding as the camera pans. Keeping a draw full
 * width is only right for a screen-space pass that must cover the whole
 * frame, which is a flat draw (pre-transformed, or D3D's XYZRHW pass-through
 * program). JSRF's shadow volumes are fixed-function 3D draws with the
 * stencil test on (nv2a_gl.c, RECOMP_GL_VOLDUMP), so a rule keyed on the
 * stencil enable alone kept them at k = 1 and their marks, and the shadows,
 * landed off their casters. The full-screen darkening quad that reads those
 * marks is flat, so it is still kept. */
#ifndef DK_WS_KEEP_H
#define DK_WS_KEEP_H

#include <stdint.h>

/* RECOMP_WS_STENCIL_FLAT: on unless the value starts with 0, which brings
 * back v0.6.0's rule (every stencil-tested draw kept) for an A/B flight. */
static inline int dk_ws_stencil_flat_from_env(const char *v)
{
    return !(v && v[0] == '0');
}

/* 1 when a stencil-tested draw stays full width. A 3D one is squeezed with
 * the world unless flat_only is 0. */
static inline int dk_ws_stencil_keep(int flat, int has_depth, uint32_t stencil_test,
                                     int flat_only)
{
    if (!has_depth || !stencil_test)
        return 0;
    return flat || !flat_only;
}

#endif
