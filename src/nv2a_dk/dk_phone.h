/* dk_phone.h -- the Encore phone: what it does, with no drawing in it.
 *
 * A 2002 flip phone that comes up in play and never stops it. The D-pad is
 * all it takes: Up opens it, Up and Down pick, Right goes in or does the
 * thing, Left goes back and, from standby, shuts it. The rest of the pad
 * stays the skater's. A new track makes the shut phone look in from the
 * bottom edge with the name on its outer display.
 *
 * It has three shells (PH_SHELL_*): the flip phone, and a watch and a radio
 * with the same screens inside, which Marouanbou asked for (issues 81 to 83).
 * Those two have other drawings and one screen, where a new song shows too.
 *
 * ph_step runs it at 60 steps a second whatever the frame rate and says
 * which drawing to show and what is on the two displays (dk_phone_lcd.h);
 * dk_phone_imgui.cpp puts that on the screen. What the rows read and do
 * comes through PhHost, so the tests can stand in for the game. */
#ifndef DK_PHONE_H
#define DK_PHONE_H

#include "dk_phone_lcd.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The D-pad, in the pad's own bits (XBOX_GAMEPAD_DPAD_*). */
enum { PH_UP = 1, PH_DOWN = 2, PH_LEFT = 4, PH_RIGHT = 8 };

enum { PH_CHARM_CASSETTE, PH_CHARM_CAN, PH_CHARM_WHEEL, PH_CHARM_RICE, PH_CHARM_NONE, PH_CHARMS };
enum { PH_COVER_PEARL, PH_COVER_DECK, PH_COVER_SPRAY, PH_COVER_CYAN, PH_COVER_SILVER, PH_COVERS };
enum { PH_SHELL_PHONE, PH_SHELL_WATCH, PH_SHELL_RADIO, PH_SHELLS };

/* Switches the HUD and SETUP rows turn over. */
enum {
    PH_SW_HUD, PH_SW_FPS, PH_SW_FPS_MS, PH_SW_DRAWS, PH_SW_TAPE, PH_SW_LOCATION,
    PH_SW_VOLUME, PH_SW_MUTE, PH_SW_MENU_MUSIC, PH_SW_COVER, PH_SW_CHARM, PH_SW_SOUNDS, PH_SW_SHUFFLE, PH_SW_HOME,
    PH_SW_MUSIC, PH_SW_EFFECTS, PH_SW_CHARACTER, PH_SW_NPC, PH_SW_SOUL, PH_SW_SHELL, PH_SW_COUNT
};

/* The world outside. Any function may be missing: its row shows grey. */
typedef struct {
    int  (*tracks)(void);                       /* the game's own songs and sets */
    const char *(*track)(int i);
    int  (*track_now)(void);                    /* the one playing, or -1 */
    void (*track_play)(int i);
    void (*track_next)(void);
    void (*track_random)(void);
    int  (*own)(void);                          /* the player's own tracks */
    const char *(*own_name)(int i);
    void (*own_play)(int i);
    int  (*areas)(void);                        /* a soundtrack for each area */
    const char *(*area)(int i);
    int  (*choices)(void);                      /* 0 is the game's own music */
    const char *(*choice)(int j);
    int  (*area_get)(int i);
    void (*area_set)(int i, int j);
    int  (*skater_ready)(void);                 /* a change could start here and now */
    int  (*skaters)(void);                      /* those met so far */
    const char *(*skater)(int i);
    int  (*skater_now)(void);                   /* the one skating, or -1 */
    void (*skater_pick)(int i);
    const char *(*sw_text)(int sw);             /* what a switch reads now; NULL: not in this build */
    void (*sw_next)(int sw);                    /* on to its next value */
    void (*full_menu)(void);
    const char *version;
    /* GRAFFITI: the five sizes, and the designs there are for each. */
    int  (*grfi_can)(void);                     /* a design can be changed here and now */
    void (*grfi_open)(void);                    /* the page is being opened: look again */
    int  (*grfi_ready)(void);                   /* the lists have been read */
    int  (*grfi_count)(int size);
    const char *(*grfi_name)(int size, int i, int *mine);
    int  (*grfi_now)(int size);                 /* the one on it, or -1 */
    void (*grfi_set)(int size, int i);
    int  (*grfi_result)(void);                  /* PH_GRFI_*, of the last grfi_set */
    void (*grfi_fresh)(void);                   /* it changed: read what is on them again */
    const PhTag *(*grfi_tag)(int size, int i, int *state);  /* its picture, and PH_TAG_*: asked for until it is there */
    /* The pause screen's map, small, and what is on it now. */
    int  (*map_state)(void);                    /* PH_MAPS_* */
    const PhMap *(*map)(void);                  /* good until it is asked for again */
    int  (*map_marks)(PhMarks *k);
    /* The first screen's Up and Down. */
    void (*track_restart)(void);                /* the song playing, from its start */
    void (*track_back)(void);                   /* the one before it, or the same again when there is none */
    int  (*zoom)(void);                         /* the map's there, kept: -1 all of it, 0, 1 close in */
    void (*zoom_set)(int z);
    int  (*garage)(void);                       /* the Garage: there Roboy's menu is what changes skaters */
    float (*place)(void);                       /* PLACE: how far across it stands, 0 to 1; below 0, it can't be moved */
    void (*track_shuffle)(void);                /* a shuffle pick now, over the SHUFFLE row's pool */
    /* A switch with a column of values (the volumes): Right on its row
     * opens the column, Up and Down step through it, Left goes back and
     * Right sets. sw_values is how many values; 0, the switch just turns
     * over through sw_next as the rest do. */
    int  (*sw_values)(int sw);
    const char *(*sw_value)(int sw, int i);     /* a value's text, by its place */
    int  (*sw_at)(int sw);                      /* the place of the value it is on */
    void (*sw_set)(int sw, int i);              /* put it on the value at a place */
} PhHost;

enum { PH_MAPS_NONE, PH_MAPS_READING, PH_MAPS_READY };
enum { PH_GRFI_NONE, PH_GRFI_WAIT, PH_GRFI_DONE, PH_GRFI_LATE, PH_GRFI_GONE, PH_GRFI_LOAD };

/* What PhFrame.settle asks for. */
enum { PH_PLACE_RESET = 1, PH_PLACE_KEEP = 2 };

/* What this frame knows. */
typedef struct {
    int  on;                                    /* the setting */
    int  in_play;                               /* it may open and stay open */
    int  hit;                                   /* the skater was just hurt, or a spray began */
    unsigned held;                              /* the D-pad now */
    const unsigned char *press;                 /* presses since the last frame, in order */
    int  presses;
    const char *area, *goal, *track;            /* as the game has them, UTF-8 */
    unsigned track_serial;                      /* changes when a song starts */
    int  tags_show, tags_done, tags_total;      /* the area's spots, done of total, as the HUD tile counts them */
    int  hour, minute, wday, mday;              /* the clock; wday 0 is Sunday */
    int  shell;                                 /* PH_SHELL_* */
} PhInfo;

/* Its sounds, as port/phone_tone.h has them. */
enum { PH_TONE_MOVE, PH_TONE_IN, PH_TONE_BACK, PH_TONE_NO, PH_TONE_OPEN, PH_TONE_SHUT, PH_TONE_SNAP, PH_TONE_SONG };

typedef struct {
    int  drawing;                               /* PH_D_* (dk_phone_geom.h), or -1 for nothing */
    int  key;                                   /* the lit key, one PH_* direction or 0 */
    float cord, charm;                          /* degrees from straight down, right positive */
    int  screen, outer;                         /* which display to show */
    unsigned screen_serial, outer_serial;       /* change when its picture does */
    unsigned tones;                             /* the sounds to start now, one bit each (port/phone_tone.h's order) */
    float slide;                                /* PLACE: how far to move it across now, in phone pixels, right positive */
    int  settle;                                /* and PH_PLACE_*: put it back where it starts, keep where it is */
} PhFrame;

/* The menu core's side (nv2a_dk_menu.c): what the rows do, the setting, the cover
 * and the charm. */
const PhHost *dk_menu_phone_host(void);
int dk_menu_phone_on(void);
int dk_menu_phone_cover(void);
int dk_menu_phone_shell(void);                  /* its SHELL row: PH_SHELL_* */
int dk_menu_phone_charm(void);
int dk_menu_phone_sounds(void);                 /* its KEY SOUNDS row */
int dk_menu_phone_home(void);                   /* its HOME row: 0 the tape, 1 the map */
/* Where the player put it with PLACE, as a part of the way across the picture,
 * or below 0 where they never did. Android's touch controls being up is a
 * place of its own (touch). A set moves it at once; keep writes it down. */
float dk_menu_phone_place(int touch);
void dk_menu_phone_place_set(int touch, float part);
void dk_menu_phone_place_keep(void);
int dk_menu_phone_hud_off(void);                /* its HUD row is off, for this session */

#define PH_DEPTH 6

typedef struct {
    int  state;                                 /* PHS_* (dk_phone.c) */
    int  step, tick;                            /* within the state's run of drawings */
    int  shell;                                 /* PH_SHELL_*, as last told */
    int  screen[PH_DEPTH], depth;               /* the screens gone into; screen[0] is standby */
    int  sel[16], top[16];                      /* the picked row and the first shown, by screen */
    int  area;                                  /* the area whose soundtrack is being picked */
    int  level_sw;                              /* the switch whose column of values is open */
    int  size, want;                            /* GRAFFITI: the size, and the design being set on it */
    int  grfi, grfi_t;                          /* how that stands: PH_GRFI_*, and steps left to say how it ended */
    int  yours_y;                               /* where the line over the player's own is; past the end for none */
    int  map_close;                             /* MAP: the part around you */
    PhMarks marks;
    unsigned char queue[4];
    int  queued;
    unsigned held;
    int  hold;                                  /* steps Up or Down has been down */
    int  press, press_t;                        /* a Left or Right going down, and steps left */
    int  key, key_t;
    int  push_t, push_back;                     /* steps into a push, -1 for none */
    int  grow_t, row_t;                         /* since the pick moved */
    int  wind_t, wind_back;                     /* steps left of a tape change, and whether it runs backwards */
    float wind_from;                            /* how far along the tape was when it began to */
    int  back_t;                                /* steps left in which another Down is the song before */
    int  clock_t;                               /* steps since the phone was first run */
    float reel;
    int  track_t;                               /* steps since the song began */
    unsigned track_serial;
    int  track_seen;
    double a, v, b, w;                          /* the charm's two swings and their speeds */
    int  last_drawing;
    float acc;
    int  touch, touch_moved;                    /* a finger on it: down, and gone past a tap */
    float touch_x, touch_y;                     /* where it was last counted from */
    int  by_touch;                              /* a finger was the last thing used on it */
    float slide;                                /* PLACE's, since the last frame */
    int  settle, placing;
    int  dirty;
    unsigned tones;                             /* asked for since the last frame */
    char track[96], track_low[96], area_name[64], area_small[64], goal[200];
    PhLcd lcd, from, to;
    PhOuter out;
    PhFrame f;
} Phone;

void ph_init(Phone *p, int last_app);
const PhFrame *ph_step(Phone *p, const PhHost *h, const PhInfo *in, float dt);
int  ph_is_up(const Phone *p);                  /* open, or on its way: the D-pad is the phone's */
int  ph_last_app(const Phone *p);
void ph_shut(Phone *p);                         /* from any screen, the ordinary way */

/* A finger on the phone (Android's touch controls), in phone pixels from the
 * hinge axis of the open phone. A swipe is the D-pad: along the screen, down
 * or up a row for each row's height it goes; across, in or back. A tap picks
 * the row under it, and goes in on the picked one; the captions and the keys
 * do what they say. On PLACE's page a finger anywhere on it drags it along. */
enum { PH_TOUCH_DOWN, PH_TOUCH_MOVE, PH_TOUCH_UP, PH_TOUCH_CANCEL };
void ph_touch(Phone *p, const PhHost *h, float x, float y, int what);

#ifdef __cplusplus
}
#endif
#endif
