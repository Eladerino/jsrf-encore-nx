/*
 * Widescreen menus' maths (nv2a_wide.c): how much the Xbox's 4:3 frame
 * squeezes a wider view, which draws are the title's 2D overlays and are
 * squeezed with it, where their window clip, a framed 3D view and a menu
 * part moved to a screen edge go then, and the marks the game side puts
 * in the push buffer around a menu's parts (port/widescreen_menus.h) and
 * the side fill that carries a plain menu's edge colours out to the
 * screen's sides.
 *
 * Ported from spriteice's JSRF-PC (commit cb69b65), GPL-2.0-or-later,
 * used here under this project's GPL-3.0-only; see NOTICE. Encore's
 * differences: the mark rides the port's NO_OPERATION marker instead of
 * a method of its own, with the magic below; the shapes, the raster and
 * the HUD scale are Encore's own already and are not here.
 *
 * Plain C, with nothing of GL's or SDL's, so a test links it
 * (tests/wide_menus).
 */
#ifndef NV2A_WIDE_H
#define NV2A_WIDE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Shapes, width over height: the Xbox's own, and 16:9. */
#define NV2A_WIDE_4_3  (4.0f / 3.0f)
#define NV2A_WIDE_16_9 (16.0f / 9.0f)

/* The Xbox frame's size, in its own pixels. */
#define NV2A_WIDE_FRAME_W 640u
#define NV2A_WIDE_FRAME_H 480u

/* The inputs D3D's screen-space (XYZRHW) pass-through program reads: the
 * title's 2D -- the HUD, text, menus, and its copies of whole frames --
 * comes through it. */
#define NV2A_WIDE_SCREEN_SPACE_INPUTS 0x1F9Bu

/* A draw narrower than this, in NDC (whose whole screen is 2.0), both ways,
 * is an overlay; one as wide or as tall is a backdrop, a fade, a frame. */
#define NV2A_WIDE_OVERLAY_SPAN 1.8f

/* A window clip narrower than this, in the title's pixels, is a 3D view
 * inside a 2D frame; one as wide is the scene. */
#define NV2A_WIDE_FRAMED_MAX_W 600u

/* The shape a = width / height as widescreen takes it: 4:3 at the least,
 * and 4:3 for NaN. */
float nv2a_wide_clamp(float a);

/* s, how much the 4:3 frame squeezes a view of shape a: (4/3) / a, exactly
 * 0.75 at 16:9, so that 16:9's picture is what it always was, and 1 (no
 * squeeze) at 4:3 and below. */
float nv2a_wide_squeeze_of(float a);

/* Whether a surface w x h is the Xbox's 640x480 frame, the one widescreen
 * widens and whose 2D it squeezes. */
int nv2a_wide_frame_sized(uint32_t w, uint32_t h);

/* A screen-space draw's extent, ext = { x low, x high, y low, y high } in
 * the units its viewport divides by, turned into NDC in place through that
 * viewport (offset and scale, x then y), whatever units those are. A scale
 * of about 0 counts as half the Xbox's frame. */
void nv2a_wide_extent_ndc(float ext[4], const float vp_off[2], const float vp_scale[2]);

/* Whether a screen-space draw of extent ext (NDC, as above) is an overlay,
 * squeezed to keep its shape: narrower than NV2A_WIDE_OVERLAY_SPAN both
 * ways. */
int nv2a_wide_overlay(const float ext[4]);

/* A window clip's columns *x0 to *x1 (the far one exclusive) on a surface
 * surf_w wide, squeezed by s about the surface's centre: the near edge down
 * to a whole pixel, the far one up, and neither below 0. */
void nv2a_wide_clip_x(uint32_t surf_w, float s, uint32_t *x0, uint32_t *x1);

/* A 3D view inside a 2D frame -- a window clip x0..x1 by y0..y1, both
 * inclusive, narrower than NV2A_WIDE_FRAMED_MAX_W -- moved toward the centre
 * with its squeezed frame: how far, in the title's pixels. 0 for a clip that
 * is empty or as wide as the scene. */
float nv2a_wide_shift(uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1, float s);

/* A squeezed overlay in a viewport that isn't the whole frame -- a split
 * screen's HUD, in its player's viewport -- lined up with the rest of the
 * frame. (1 - s) times its centre's distance from the frame's, over s. 0 for
 * one centred on the frame, at s 1 (4:3), for a centre that isn't a number,
 * for a half width that isn't above 0, and for a viewport that isn't inside
 * the frame. */
float nv2a_wide_overlay_shift(float centre, float half, float s);

/* The game side's marks. Encore's marker is a NO_OPERATION the port
 * injects in stream order (ws_inject_words in port/recomp_manual.c), as
 * the boost tag (0x575342xx) already rides; a menu mark's value is
 * NV2A_WIDE_MARK_TAG with the piece and the code nv2a_wide_hud_mark makes
 * of its side and flags. The executors take such a value out of the
 * stream before the software-method trap, in both renderers. */
#define NV2A_WIDE_MARK_TAG 0x574D0000u   /* "WM" */

/* A part's side; NONE is the end of its draws. ACROSS is a menu part that
 * goes across the whole width instead (port/widescreen_menus.h): a
 * background grid or bar, laid out for the 4:3 screen and stretched to the
 * wide one. Its 3D is stretched about the screen's centre
 * (nv2a_wide_across_stretch), its 2D left unsqueezed, which stretches it
 * the same way, and neither is clipped to the 4:3 screen. WHOLE is text
 * that runs the whole width, a menu's ticker: its 2D is squeezed, as any
 * text is, whatever its span, so its letters keep their shape, but it isn't
 * moved or clipped to the 4:3 screen. LEFT_HALF and RIGHT_HALF are a menu's
 * backdrop, a grid, which the game side draws twice: each copy is moved
 * out by whole steps of its grid (nv2a_wide_half_shift), the left one left
 * and the right one right, and shown only on its half of the screen
 * (nv2a_wide_half_clip_x), so the grid carries on to the screen's edges
 * with its cells square: nothing is stretched or squeezed. FILL isn't a
 * piece's side but the frame's: a plain menu draws in it, and its sides
 * are filled (nv2a_wide_fill_cols). OVER is a part of such a menu that
 * moves over its sides, the moving rectangles of the garage's menus and
 * the loading screens: stretched as a part drawn across is, it shows on
 * the sides over the fill, which carries out only what is under it
 * (nv2a_wide_fill_copy), and it doesn't keep the frame from being filled.
 * BARS is a part whose bars go across: drawn as anything else is (its 2D
 * squeezed, its 3D widened with the scene) and not clipped to the 4:3
 * screen, but a bar in its 3D (nv2a_wide_bar: a plain rectangle, much
 * taller than wide) is stretched about the screen's centre as a part drawn
 * across is. The game parks such bars just past the 4:3 edges, out of
 * sight on the console, and sweeps them in from there: stretched, they're
 * parked past the wide screen's edges and sweep in from those. Its
 * full-screen 2D is fitted as a filled frame's is (nv2a_wide_fill_fits).
 * It moves nothing and fills nothing. STRIP, like FILL, is the frame's,
 * not a piece's: a filled frame's menu has a thin strip of art along the
 * top of the picture, at the 4:3 screen's left edge, which the fill would
 * carry out across the left side (the garage menus' tan strip); its piece
 * is how far into the 4:3 picture the strip runs, in title pixels, and the
 * strip's rows, from the left edge of the screen to there, take the colour
 * of the row under it (nv2a_wide_fill_strip). LINES is a menu's 3D map,
 * the pause menus' and the race preview's: drawn as it is, widened with
 * the scene, but shown only in the light grid, not over the dark grid
 * along its top (NV2A_WIDE_LINES_TOP), and the pause map's yellow lines
 * (nv2a_wide_lines) are carried out past the wide screen's edges. It moves
 * nothing. MIDDLE is a part in the middle of the screen: widescreen menus
 * leave it where it is, as an unmarked draw. */
enum { NV2A_WIDE_HUD_LEFT = -1, NV2A_WIDE_HUD_NONE = 0, NV2A_WIDE_HUD_RIGHT = 1,
       NV2A_WIDE_HUD_ACROSS = 2, NV2A_WIDE_HUD_WHOLE = 3, NV2A_WIDE_HUD_LEFT_HALF = 4,
       NV2A_WIDE_HUD_RIGHT_HALF = 5, NV2A_WIDE_HUD_FILL = 6, NV2A_WIDE_HUD_OVER = 7,
       NV2A_WIDE_HUD_BARS = 8, NV2A_WIDE_HUD_STRIP = 9, NV2A_WIDE_HUD_LINES = 10,
       NV2A_WIDE_HUD_MIDDLE = 11 };

/* Whether a draw between the marks of a part whose bars go across
 * (NV2A_WIDE_HUD_BARS), of n vertices whose positions come in w wide and h
 * tall, is a bar: a plain rectangle (no more than NV2A_WIDE_BAR_VERTS
 * vertices, two triangles) at least NV2A_WIDE_BAR_TALL times as tall as it
 * is wide. Not for a draw with no height, or one whose sizes aren't
 * numbers. */
#define NV2A_WIDE_BAR_VERTS 6u
#define NV2A_WIDE_BAR_TALL  8.0f
int nv2a_wide_bar(uint32_t n, float w, float h);

/* Whether a 3D draw of n vertices between the marks of a part drawn across
 * (NV2A_WIDE_HUD_ACROSS) at squeeze s is the part's grid, drawn as a
 * backdrop's copies are instead of stretched. Only where the backdrop is
 * drawn twice too (nv2a_wide_half_move not 0); 0 for anything else. */
#define NV2A_WIDE_SLAB_VERTS 64u
int nv2a_wide_slab(uint32_t n, float s);

/* The pause menus' map (NV2A_WIDE_HUD_LINES) draws its yellow lines as one
 * model whose positions span at least NV2A_WIDE_LINES_SPAN on some axis:
 * each position's coordinate at least an eighth of that span from 0 is made
 * NV2A_WIDE_LINES_LONGER times as far out (nv2a_wide_lines_coord), so each
 * line runs on to the screen's edge. They are shown only from row
 * NV2A_WIDE_LINES_TOP down: the top of the grey bar, under which the menus'
 * light grid starts, not over the dark grid above it. */
#define NV2A_WIDE_LINES_SPAN   200.0f
#define NV2A_WIDE_LINES_LONGER 8.0f
#define NV2A_WIDE_LINES_TOP    47u
int nv2a_wide_lines(float span);
float nv2a_wide_lines_coord(float c, float span);

/* A mark's flag: the piece draws in a viewport of its own, a strip that cuts
 * off what rolls past its edges. Its 2D fills that viewport, so measured
 * there it would be a backdrop and left unsqueezed: it is squeezed whatever
 * its span, and moved from that viewport's centre, not the frame's. */
#define NV2A_WIDE_HUD_OWN_VIEW 1u

/* A mark's flag: the piece is one of a menu's parts at a side, on a
 * backdrop drawn in two copies (NV2A_WIDE_HUD_LEFT_HALF and _RIGHT_HALF).
 * It moves with its side's copy of the grid, by whole steps of it
 * (nv2a_wide_hud_grid_shift), not by exactly the screen's margin, so it
 * sits on the same cell as on the console's 4:3 screen. */
#define NV2A_WIDE_HUD_ON_GRID 2u

/* A mark's flags for a chain of sliding parts over a filled frame's sides
 * (NV2A_WIDE_HUD_OVER): the still part that carries the chain is marked
 * NV2A_WIDE_HUD_ANCHOR: where its own origin lands (nv2a_wide_origin_x) is
 * kept, as the anchor, until the next or the frame's end. It and what it
 * carries are marked NV2A_WIDE_HUD_FROM_ANCHOR, and stretched alike about
 * that anchor instead (nv2a_wide_anchor_off). */
#define NV2A_WIDE_HUD_ANCHOR      4u
#define NV2A_WIDE_HUD_FROM_ANCHOR 8u

/* A mark's flag for a part drawn across (NV2A_WIDE_HUD_ACROSS) that has no
 * grid in it: all of its 3D is stretched, however many vertices a draw of
 * it has (nv2a_wide_slab isn't asked). It goes with ACROSS alone and no
 * other flag: with those its mark is a value of its own. */
#define NV2A_WIDE_HUD_PLAIN       64u

/* The mark's value for piece (0 to 255, which the log names), side and
 * flags (any of the NV2A_WIDE_HUD_ flags above, or 0). NV2A_WIDE_HUD_PLAIN
 * counts with NV2A_WIDE_HUD_ACROSS only, and no other flag goes with it. */
uint32_t nv2a_wide_hud_mark(unsigned piece, int side, unsigned flags);

/* A value read on the marker as a menu mark: 1, with its piece, side and
 * flags, or 0 for a value that isn't one. */
int nv2a_wide_hud_read(uint32_t value, unsigned *piece, int *side, unsigned *flags);

/* How far a draw between the marks of a piece on side moves to that side's
 * edge (0 for any side but LEFT and RIGHT), as the wideShift the shader
 * takes off its x (the title's pixels), for a draw whose viewport is
 * centred at centre (the title's pixels: the frame's 320 for a full view).
 * 0 for no side, at s 1 (4:3), and for a centre that isn't a number. */
float nv2a_wide_hud_shift(int side, float s, int squeezed, float centre);

/* That move for a piece marked NV2A_WIDE_HUD_ON_GRID: scaled from the
 * screen's margin to the backdrop copies' move, nv2a_wide_half_move (whole
 * steps of the grid). The margin's own move where the backdrop isn't drawn
 * twice (nv2a_wide_half_move 0). */
float nv2a_wide_hud_grid_shift(int side, float s, int squeezed, float centre);

/* How much a 3D draw between the marks of a part drawn across
 * (NV2A_WIDE_HUD_ACROSS) is stretched, about the screen's centre: 1/s.
 * 1, no stretch, at s 1 (4:3) and for an s that isn't between 0 and 1. */
float nv2a_wide_across_stretch(float s);

/* Where a fixed-function draw's own origin, (0, 0, 0, 1) through its
 * composite matrix, lands across the surface, in NDC (-1 to 1), as the
 * shader puts it: px over pw (the matrix's x and w for it), plus the
 * viewport offset off_x, less shift (wideShift), in pixels of a surface w
 * wide. 1, with *x; 0, *x untouched, for a pw of 0 or a width of 0, or
 * anything that isn't a number. */
int nv2a_wide_origin_x(float px, float pw, float off_x, float shift, float w, float *x);

/* The offset in x, in NDC (wideOff), that makes a draw stretched about the
 * screen's centre by 1 + across (wideAcross) stretched about anchor (NDC)
 * instead: the shader takes x to x (1 + across) + off, which leaves the
 * anchor where it is for an off of -anchor x across. 0 for an anchor or an
 * across that isn't a number. */
float nv2a_wide_anchor_off(float anchor, float across);

/* A menu's backdrop (NV2A_WIDE_HUD_LEFT_HALF and _RIGHT_HALF) is a grid that
 * repeats every NV2A_WIDE_HALF_STEP of the title's pixels, as the game lays
 * its 4:3 screen out: two of the pause menus' cells, each 20.115 of them
 * (measured at 4:3, 16:9 and 21:9), not 20: a step of 40 left the halves
 * 0.07 of a cell out of step at 16:9 and 0.13 at 21:9. The grid has a line
 * at the 4:3 screen's centre. */
#define NV2A_WIDE_HALF_STEP 40.23f

/* How far each copy of the backdrop moves out at squeeze s, in the title's
 * pixels: the whole number of NV2A_WIDE_HALF_STEPs nearest to what the parts
 * at the screen's edges move, (1/s - 1) x 320, so the halves meet at the
 * screen's middle with the grid lined up: three steps (120.7) at 16:9, six
 * (241.4) at 21:9. 0, the backdrop drawn once as the game draws it, at 4:3
 * and for an s that isn't between 0 and 1. The game side draws the backdrop
 * twice only where this isn't 0. */
float nv2a_wide_half_move(float s);

/* That move, for a draw between the marks of a copy on side, as the
 * wideShift the shader takes off its x (the frame's title pixels).
 * Positive (to the left) for LEFT_HALF, negative for RIGHT_HALF, and 0 for
 * any other side and wherever nv2a_wide_half_move is 0. */
float nv2a_wide_half_shift(int side, float s, int squeezed);

/* A half's clip (NV2A_WIDE_HUD_LEFT_HALF or _RIGHT_HALF): columns *x0 to
 * *x1 cut at the seam (nv2a_wide_half_seam), which the left half ends at
 * and the right half starts at. A clip wholly on the other half comes out
 * empty (*x0 == *x1); any other side leaves it as it is. */
void nv2a_wide_half_clip_x(uint32_t surf_w, float s, int side, uint32_t *x0, uint32_t *x1);

/* The column of a surface surf_w wide at which the backdrop's halves meet
 * at squeeze s: half a cell left of the middle, to the nearest column. The
 * middle, surf_w / 2, for an s that isn't between 0 and 1. */
uint32_t nv2a_wide_half_seam(uint32_t surf_w, float s);

/* That draw's window clip, columns *x0 to *x1 (the far one exclusive) on a
 * surface surf_w wide: squeezed about the centre as nv2a_wide_clip_x does,
 * then moved with the piece (only for LEFT and RIGHT), so the screen's own
 * edge takes the 4:3 edge's place. */
void nv2a_wide_hud_clip_x(uint32_t surf_w, float s, int side, uint32_t *x0, uint32_t *x1);

/* Whether a screen-space draw's viewport, of scale vp_scale_x (half its
 * width), spans the whole frame, as one player's HUD does: as wide as
 * NV2A_WIDE_FRAMED_MAX_W at least, or with no scale (the whole surface). */
int nv2a_wide_hud_whole_view(float vp_scale_x);

/* The side fill. A plain menu -- one with no parts to move, whose rows end
 * in flat colour at the 4:3 screen's edges -- sits in the middle 4:3 of the
 * wide screen. The game side marks each frame such a menu draws in
 * (NV2A_WIDE_HUD_FILL, written as the menu's draw starts, in order with its
 * draws: no end mark, the frame's flip ends it), and on that frame:
 *   - the menu's full-screen art is fitted into the 4:3 screen with the rest
 *     of the menu, keeping its shape (nv2a_wide_fill_fits);
 *   - at the flip, the column of pixels just inside each 4:3 edge is copied
 *     out across that side (nv2a_wide_fill_cols).
 * The art is fitted from the start of the frame after a filled one too, as
 * another object may draw it before the menu does. A frame with a part
 * moved to an edge isn't filled, so the fill never paints over it. A frame
 * with no mark is left as it is. */

/* Whether a screen-space draw of extent ext (NDC, as nv2a_wide_overlay
 * takes it) is squeezed on a filled frame: an overlay, as on any frame, or
 * full-screen art, which is textured and samples no surface the title drew
 * into. Untextured layers, fades and bars stay full width. */
int nv2a_wide_fill_fits(const float ext[4], int textured, int samples_surface);

/* The fill on a filled frame drawn at a raster pw wide and widened at
 * squeeze s: the 4:3 screen's columns, *x0 to *x1 (the far one exclusive);
 * and the column copied across each side, *src_l across 0 to *src_l, and
 * *src_r across *src_r + 1 to pw. Each source is the column that holds the
 * middle of the second title pixel in from its edge (NV2A_WIDE_FILL_SOURCE
 * title pixels in). Returns 0, with nothing to fill and the outputs
 * untouched, at s 1 (4:3), for an s that isn't between 0 and 1, and for a
 * raster too narrow to have sides. */
#define NV2A_WIDE_FILL_SOURCE 1.5
int nv2a_wide_fill_cols(uint32_t pw, float s, uint32_t *x0, uint32_t *x1,
                        uint32_t *src_l, uint32_t *src_r);

/* A strip's rows (NV2A_WIDE_HUD_STRIP) at the top of a filled frame drawn
 * at a raster pw x ph widened at squeeze s, running width title pixels into
 * the 4:3 picture: the strip is the picture's top NV2A_WIDE_STRIP_ROWS
 * title rows, and its raster rows, *r0 (0) to *r1 (the far one exclusive),
 * take row *r1's colour, from the screen's left edge to *x1 (exclusive).
 * Returns 0, with the outputs untouched, wherever nv2a_wide_fill_cols does,
 * for a height of 0, and where the strip would reach the 4:3 screen's
 * right edge. */
#define NV2A_WIDE_STRIP_ROWS 6u
int nv2a_wide_fill_strip(uint32_t pw, uint32_t ph, float s, unsigned width, uint32_t *x1,
                         uint32_t *r0, uint32_t *r1);

/* The side fill drawn draw by draw. On a frame with a part over its sides
 * (NV2A_WIDE_HUD_OVER), copying columns at the flip would paint over that
 * part. So from the menu's mark on, each of the menu's draws (but the parts
 * over the sides) is drawn in the middle, from source to source, and again
 * on each side, magnified about that side's source column (K = 2 x raster
 * width) until the one pixel there covers the side.
 *
 * For side NV2A_WIDE_HUD_NONE (the middle), LEFT or RIGHT, on a raster pw
 * wide at squeeze s: its columns, *x0 to *x1 (the far one exclusive), the
 * source column the side's copy shows, *src (none for the middle: the far
 * edge, *x1), and the map the copy's x takes in NDC, x' = *k x + *off.
 * Returns 0, with the outputs untouched, wherever nv2a_wide_fill_cols does,
 * and for any other side. */
int nv2a_wide_fill_copy(uint32_t pw, float s, int side, uint32_t *x0, uint32_t *x1,
                        uint32_t *src, float *k, float *off);

#ifdef __cplusplus
}
#endif

#endif
