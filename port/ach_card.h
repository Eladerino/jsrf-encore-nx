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
 *     array (sheet row 927, binding): the page gets 131,072 verts
 *     (80,000 to 105,000, more as tracks are done; the shared kit buffer's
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
    float line;     /* > 0: wraps at widest, this far from line to line */
} ach_sans;

/* The page's two layouts. CARD is INLAY-CARD-SPEC-v2's, two sides at
 * a time, centred on a frame wider than 16:9. PHONE is the same card
 * laid out for a finger: one side at a time, the four sides as
 * buttons, and the picked track's words in a pane of their own. */
enum { ACH_LAYOUT_CARD, ACH_LAYOUT_PHONE };

/* What a place on the page does when it is tapped, in frame pixels.
 * The drawing hands these over, so a tap always lands on what is
 * drawn. */
enum {
    ACH_Z_NONE = -1,
    ACH_Z_ROW = 0,          /* + the track, 0..39 */
    ACH_Z_SIDE = 100,       /* + the side, 0..3 */
    ACH_Z_CLOSE = 200       /* back to the menu's own page */
};
typedef struct { float x0, y0, x1, y1; int what; } ach_zone;

typedef struct {
    int layout;             /* ACH_LAYOUT_* */
    int sel;                /* the picked track, 0..39; its side shows */
    int pad;                /* a controller is in: show its L and R */
    const char *paused;     /* why the run is paused, or NULL */
    float fw, fh;           /* the frame, in pixels */
} ach_page_in;

typedef struct {
    float scale;            /* card units to pixels, for the sans lines */
    const ach_sans *sans;
    int sans_n;
    const ach_zone *zones;  /* PHONE only; CARD is the pad's */
    int zone_n;
    int rebuilt;            /* 1 when this call drew, 0 when it kept */
} ach_page_out;

#define ACH_CARD_PAGE_CAP   131072  /* every track done: ~105,000 */
#define ACH_CARD_BANNER_CAP 16384   /* spec: banner needs ~9,700 */

/* The surfaces' own buffers (caller does not own the arrays). */
HkBuf *ach_card_page_buffer(void);
HkBuf *ach_card_banner_buffer(void);
void ach_card_release(void);

/* Draw the page into the page buffer and hand back its lettering and
 * its tap zones. The page is about 80,000 vertices, so it is drawn
 * once and kept: a call with the same frame, pick and progress
 * returns what is already in the buffer. Returns vertices held. */
int ach_card_draw_page(const ach_state *st, const ach_page_in *in, ach_page_out *out);

/* The zone under a point, or ACH_Z_NONE. */
int ach_card_zone_at(const ach_page_out *out, float x, float y);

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
