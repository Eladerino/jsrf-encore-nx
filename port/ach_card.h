/* ach_card.h -- the Mixtape inlay card: page and banner drawing.
 *
 * Stage 3 of the achievements build, drawn to INLAY-CARD-SPEC-v2.md.
 * The drawing is card-reference.c's, copied number for number (the
 * spec says its numbers win); what changed is the plumbing:
 *
 *   - the track table comes from the live ach_state (progress and
 *     unlocked flags), not the reference's static sample values;
 *   - plain type (the reference's sans() lines, which a second pass
 *     sets in the menu's own font) is collected into ach_sans
 *     entries for the menu side to set;
 *   - each surface draws into its OWN HkBuf with its OWN vertex
 *     array (sheet row 927, binding): the page gets 100,352 verts
 *     (the spec counts ~81,000; the shared kit buffer's
 *     HK_MAX_VERTS is 32,768 and is never touched), the banner
 *     16,384 (spec ~9,700). Both arrays are allocated only while a
 *     surface is on screen and freed by ach_card_release().
 *
 * The kit's primitives were static inside dk_hudkit.c when this
 * was written, so the first build included dk_hudkit.c like
 * card-reference.c does. The bridge Brandon approved (Handoffs
 * row 955) exported them instead: this file's .c now calls them
 * through dk_hudkit.h and links against the kit's own object, in
 * the menu composite as in the host test (tests/ach_card), which
 * checks the vertex counts against the spec.
 */
#ifndef ACH_CARD_H
#define ACH_CARD_H

#include <stdint.h>
#include "achievements.h"
#include "dk_hudkit.h"   /* HkBuf / HkVert: the surfaces' own buffers */

#ifdef __cplusplus
extern "C" {
#endif

/* One plain-type line for the menu font pass: text at (x, baseline)
 * in 1280x720 card space, size in the same units, colour as #rrggbb,
 * align 's' start / 'm' middle / 'e' end, widest (0 = no shrink). */
typedef struct {
    char text[96];
    float x, y, size;
    char col[8];
    char align;
    float widest;
    int is_desc;    /* the banner's description (wraps, spec C3 rule) */
} ach_sans;

#define ACH_CARD_PAGE_CAP   100352  /* spec: page needs ~81,000 */
#define ACH_CARD_BANNER_CAP 16384   /* spec: banner needs ~9,700 */

/* The surfaces' own buffers (caller does not own the arrays). */
HkBuf *ach_card_page_buffer(void);
HkBuf *ach_card_banner_buffer(void);
void ach_card_release(void);

/* Draw the page (sides pair 0 = A+B, 1 = C+D; sel = selected track
 * index 0..39; paused_reason or NULL) into the page buffer, and the
 * plain-type lines into sans (at most sans_cap). Returns vertices
 * written. scale is the kit scale (1.5 for a 1920x1080 frame, as in
 * the reference); fw/fh are the frame's device pixels. */
int ach_card_draw_page(const ach_state *st, int pair, int sel,
                       const char *paused_reason, float scale,
                       float fw, float fh,
                       ach_sans *sans, int sans_cap, int *sans_n);

/* Draw the banner for a track (or the old-save summary when track
 * is -2 and count is the number found) at the spec's slide position
 * (x = 28 settled; the caller animates x and the reel angle). */
int ach_card_draw_banner(const ach_state *st, int track, int summary_count,
                         float x, float reel_turn, float scale,
                         ach_sans *sans, int sans_cap, int *sans_n);

#ifdef __cplusplus
}
#endif
#endif /* ACH_CARD_H */
