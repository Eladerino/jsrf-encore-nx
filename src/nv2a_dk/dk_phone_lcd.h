/* dk_phone_lcd.h -- everything on the Encore phone's two displays.
 *
 * Whole pixels, no smoothing, no libraries: 132 x 176 inside, 92 x 26
 * outside, three bytes a pixel. Nothing here knows about the game, the
 * renderer or time; the caller says what to show (dk_phone.c). The look was
 * approved on Dec 24, 2026; tests/phone_lcd holds it to the
 * approved pictures pixel for pixel. */
#ifndef DK_PHONE_LCD_H
#define DK_PHONE_LCD_H

#include <stdint.h>
#include "dk_phone_map.h"
#include "dk_phone_tag.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PH_LCD_W 132
#define PH_LCD_H 176
#define PH_OUT_W 92
#define PH_OUT_H 26
#define PH_APPS  6
#define PH_ROWS  9      /* the most rows a list shows at once */

enum { PH_MAP, PH_MUSIC, PH_GRAFFITI, PH_SKATER, PH_HUD, PH_SETUP };

typedef struct { uint8_t px[PH_LCD_H][PH_LCD_W][3]; } PhLcd;
typedef struct { uint8_t px[PH_OUT_H][PH_OUT_W][3]; } PhOuter;

/* The two soft keys: lit while their direction is held down. */
typedef struct { int left, right; } PhKeys;

typedef struct {
    const char *clock, *dow, *day;      /* "21:47", "THU", "24" */
    const char *area, *goal, *track;    /* "" leaves the piece out */
    const char *tags;                   /* "12/30": the area's spots done of total, at the right of its tape; NULL leaves it out */
    float reel;                         /* the reels' angle */
    float prog;                         /* tape wound across, 0 to 1 */
    int   scroll;                       /* pixels the tape's label has moved */
    int   frames;                       /* on this screen, for a long area name */
    PhKeys keys;
    int   print;                        /* the map in the tape's place, edge to edge, with its marks */
    int   zoom;                         /* of it: -1 all of the area, 0 round you, 1 close in, with the places' names */
    int   hint;                         /* what Up and Down do: 1 zoom, 2 change songs, 0 nothing */
    int   up, down, dim;                /* lit while pressed; dim: bit 0 Up, bit 1 Down, has nothing left to do */
    const PhMap *map;                   /* NULL while it is being read */
    const PhMarks *marks;
} PhStandby;

typedef struct {
    const char *clock, *sub[PH_APPS];
    unsigned dim;                       /* bit n: app n can't be opened now */
    int   sel, tick;                    /* tick: the picked icon's own clock */
    double grow;                        /* the paint across the picked row, 0 to 1 */
    int   flash;
    PhKeys keys;
} PhMenu;

typedef struct {
    const char *title, *clock, *right;  /* right: what the right key does */
    const char *row[PH_ROWS], *val[PH_ROWS];
    unsigned dim;                       /* bit n: row n can't be used now */
    int   rows, sel;                    /* rows shown, and the picked one among them */
    int   more_up, more_down;           /* the list goes on past the edge */
    const char *foot[3];
    int   feet;
    double grow;
    int   flash;
    int   frames;                       /* on this row, for a long name */
    int   tape;                         /* MUSIC: the cassette over the rows */
    const char *track;
    float reel, prog;
    int   scroll;
    PhKeys keys;
} PhList;

/* GRAFFITI: the five sizes and the design on each. say: a line in the
 * status bar's place, "" for the bar. */
typedef struct {
    const char *clock, *right, *say;
    const char *size[PH_SIZES], *name[PH_SIZES];    /* name: "No. 12", "MINE" */
    const PhTag *tag[PH_SIZES];                     /* NULL while it is being read */
    int   sel;
    double grow;
    int   flash;
    PhKeys keys;
} PhSizes;

/* One size's designs: the picked one on a wall, over the list of them. */
#define PH_DESIGNS 5
typedef struct {
    const char *title, *clock, *count, *right, *say;
    const char *row[PH_DESIGNS];
    int   rows, sel, now;               /* now: the row of the one on it, or -1 */
    int   mine;                         /* the row the player's own begin at, or -1 */
    int   more_up, more_down;
    const PhTag *tag;
    const char *none;                   /* on the wall when there is no picture */
    double grow;
    int   flash, frames;
    PhKeys keys;
} PhDesigns;

/* MAP: the pause screen's map, all of it or the part around you. */
typedef struct {
    const char *clock, *area, *right;
    const PhMap *map;                   /* NULL while it is being read */
    const PhMarks *marks;
    int   close, frames;
    PhKeys keys;
} PhMapPage;

/* PLACE: a small screen with you and the phone on it, and what the keys do. */
#define PH_PLACE_ROWS 118               /* where its two rows begin, 15 each: RESET, then DONE */
typedef struct {
    const char *clock;
    float at;                           /* how far across it stands, 0 to 1 */
    int   touch;                        /* say it for a finger */
    PhKeys keys;
    int   shell;                        /* what stands there: 0 the phone, 1 the watch, 2 the radio */
} PhPlacePage;

void ph_lcd_place(PhLcd *s, const PhPlacePage *a);
void ph_lcd_standby(PhLcd *s, const PhStandby *a);
void ph_lcd_menu(PhLcd *s, const PhMenu *a);
void ph_lcd_list(PhLcd *s, const PhList *a);
void ph_lcd_sizes(PhLcd *s, const PhSizes *a);
void ph_lcd_designs(PhLcd *s, const PhDesigns *a);
void ph_lcd_map(PhLcd *s, const PhMapPage *a);
void ph_lcd_dark(PhLcd *s);             /* the lid is up, the light isn't on yet */
void ph_lcd_flash(PhLcd *s);            /* the one bright frame of the light coming on */
void ph_lcd_bars(PhLcd *s);             /* the bars alone, before standby */
/* Step k (0 to 3) of one screen pushing another off; back comes from the left. */
void ph_lcd_push(PhLcd *out, const PhLcd *from, const PhLcd *to, int k, int back);
/* The watch or the radio up for a new song: the song's name in the part of the screen that shows. */
void ph_lcd_peek(PhLcd *s, const char *clock, const char *line, int scroll);
void ph_lcd_outer(PhOuter *s, const char *clock, const char *line, int scroll, int note);

/* Names from outside (songs, files) in letters the phone has: accents come
 * off, anything else becomes '?'. up: capitals, for the big letters. */
void ph_text(char *out, int n, const char *utf8, int up);
int  ph_text_width(const char *s);      /* small letters */
int  ph_head_width(const char *s);      /* the tape label's */

#ifdef __cplusplus
}
#endif
#endif
