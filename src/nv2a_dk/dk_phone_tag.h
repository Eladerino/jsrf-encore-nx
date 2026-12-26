/* dk_phone_tag.h -- a graffiti design, small enough for the phone.
 *
 * The game keeps every design as one DXT3 picture the size of its canvas:
 * the stock ones as a file each, a saved one as a block of its save. This
 * makes the two small pictures the phone's GRAFFITI shows from one of those,
 * and knows nothing of files, saves or threads. */
#ifndef DK_PHONE_TAG_H
#define DK_PHONE_TAG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PH_SIZES 5                          /* SS, S, M, L, XL */
enum { PH_TAG_ROW, PH_TAG_BIG, PH_TAG_PICS };   /* beside its size, and over the list */
enum { PH_TAG_NONE, PH_TAG_READING, PH_TAG_READY };

typedef struct {
    struct { int w, h; uint8_t *px; } pic[PH_TAG_PICS];     /* red, green, blue, cover: already times the cover */
    int solid;                              /* how much of the canvas is covered, percent */
} PhTag;

/* How many bytes a size's canvas takes; 0 for no such size. */
size_t ph_tag_bytes(int size);
/* The room a picture kind is given (PH_TAG_ROW / PH_TAG_BIG), in
 * picture pixels: the strip a surface reserves for it, so the
 * picture can land without anything moving. 0 x 0 for no such kind. */
void ph_tag_room(int pic, int *w, int *h);
/* The small pictures from a canvas; NULL when n is too few or memory is out. */
PhTag *ph_tag_make(const uint8_t *dxt3, size_t n, int size);
void ph_tag_free(PhTag *t);

#ifdef __cplusplus
}
#endif
#endif
